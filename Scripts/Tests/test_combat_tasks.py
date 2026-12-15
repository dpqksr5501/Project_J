import runpy
import unittest
from collections import defaultdict
from pathlib import Path

report = runpy.run_path(str(Path(__file__).resolve().parents[1]/'Validation'/'Summarize-CombatTasks.py'))


class CombatTaskTests(unittest.TestCase):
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
