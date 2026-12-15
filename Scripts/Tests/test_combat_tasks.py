import runpy
import tempfile
import unittest
from collections import defaultdict
from pathlib import Path

report = runpy.run_path(str(Path(__file__).resolve().parents[1]/'Validation'/'Summarize-CombatTasks.py'))


class CombatTaskTests(unittest.TestCase):
    def test_render_fence_is_a_gt_scope_and_not_an_idle_sample(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'Lanes.csv'
            path.write_text('ThreadId,TimerName,StartTime,EndTime,Depth\n'
                            '1,Frame,1,1.02,0\n'
                            '1,Sync_RenderingThread,1.002,1.008,1\n'
                            '1,GameThreadWaitForTask,1.003,1.007,2\n'
                            '1,GameThreadWaitForTask,1.009,1.010,1\n'
                            '2,Sync_RenderingThread,1.002,1.008,1\n'
                            '2,GameThreadWaitForTask,1.003,1.007,2\n')
            fences = []
            _, sleeps, _ = report['read_lanes'](path, {1:'GameThread', 2:'RenderThread 0'},
                                                1, {99:[(1.001,)]*232}, fences)
            self.assertEqual(fences, [(1.003, 1.007)])
            self.assertFalse(sleeps)

    def test_occlusion_wait_requires_both_parents_and_intersects_independent_lanes(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder/'Threads.csv').write_text('Id,Name,Group\n4,GPU0-Graphics0,GPU\n')
            header = 'ThreadId,TimerName,StartTime,EndTime,Depth\n'
            (folder/'Graphics.csv').write_text(header + '4,ViewOcclusionTests,1.002,1.003,2\n')
            (folder/'WorkerWaits.csv').write_text(header +
                '7,GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack,0.99,1.01,1\n'
                '7,RHIGetRenderQueryResult_GPU_Wait,0.99,1.01,2\n'
                '7,SyncPoint_Wait,0.999,1.005,3\n8,SyncPoint_Wait,1,1.01,1\n'
                '7,SyncPoint_Wait,1.007,1.009,1\n')
            lanes = {2:'RenderThread 0', 3:'RHIThread'}
            sleeps = {2:[(1.001, 1.009, 'WaitForTasks', ('WaitForVisibilityTasks',))],
                      3:[(1.002, 1.006, 'WaitForTasks', ())]}
            fences = [(1.004, 1.012)]
            result = report['render_sync'](folder, {1:(1.,1.01)}, lanes, sleeps, fences)
            self.assertEqual(result['waits'], 1)
            for name, ms in [('query_wait',5), ('rt_and_query',4), ('rhi_and_rt_and_query',3),
                             ('gt_render_fence_scope',6), ('gt_fence_and_rhi_and_rt_and_query',1),
                             ('gpu_tests_during_query',1)]:
                self.assertAlmostEqual(result['ms'][name]['mean'], ms)
            (folder/'Graphics.csv').write_text(header)
            with self.assertRaisesRegex(ValueError, 'No graphics'):
                report['render_sync'](folder, {1:(1.,1.01)}, lanes, sleeps, fences)

    def test_nested_wait_intervals_are_not_added(self):
        self.assertAlmostEqual(report['union_ms']([(1, 1.002), (1.001, 1.0011), (1.004, 1.005)]), 3)

    def test_join_by_mesh_and_explicit_prerequisite(self):
        tasks, edges, work, marks, threads = {}, defaultdict(list), {}, [], {}
        for key in range(232):
            worker, done = key*2, key*2+1
            role = 1 if not key else 2 if key < 200 else 3
            work[key] = [(1.01, worker)]
            tasks[worker] = dict(L=0, Q=1, S=1, F=1.02)
            tasks[done] = dict(L=.01, Q=1.02, S=2, F=3)
            threads[worker] = 6
            edges[done] = [worker]
            marks.append((2.01, 2, key, role, done))

        def match():
            return report['match_pairs']([11], 2, edges, {11: marks}, work, tasks, threads)

        self.assertEqual(len(match()), 232)
        edges[1] = [2]
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            match()
        edges[1] = []
        self.assertEqual(len(match()), 232)
        work[0] = [(2.5, 0)]
        with self.assertRaisesRegex(ValueError, 'Missing'):
            match()
        marks.pop()
        with self.assertRaisesRegex(ValueError, 'coverage'):
            match()

    def test_overlapping_worker_waits_are_clipped_per_task(self):
        jobs = [(1., 1.005, 11), (1.001, 1.002, 12), (1.006, 1.008, 13)]
        waits = [(0., 1.), (1., 1.002), (1.001, 1.003), (1.004, 1.006)]
        result = dict(report['overlaps'](jobs, waits))
        self.assertEqual(set(result), {11, 12})
        self.assertAlmostEqual(result[11], 4)
        self.assertAlmostEqual(result[12], 1)

    def test_next_start_uses_only_observed_same_lane_after_end(self):
        tasks = {11: dict(S=.5), 12: dict(S=1.1), 13: dict(S=1.2)}
        threads = {11: 40, 12: 18, 13: 40}
        find = report['next_started']
        start = find(40, 1., tasks, threads, {}, {13: (18, 12)}, {12: [11]})
        self.assertEqual((start['task'], start['scheduled_on'], start['in_task']), (13, 18, 12))
        self.assertEqual(start['caller_prerequisites'], [11])
        self.assertIsNone(find(40, 2., tasks, threads, {}, {}, {}))
