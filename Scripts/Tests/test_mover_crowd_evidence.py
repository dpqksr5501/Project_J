"""Role-specific validation of saved observer evidence without starting Unreal."""
import csv
import hashlib
import io
import json
from pathlib import Path
import runpy
import tempfile
import unittest


crowd = runpy.run_path(str(Path(__file__).parents[1] / 'Validation/Summarize-MoverCrowd.py'))
summarize = crowd['summarize']


class ObserverEvidence(unittest.TestCase):
    def test_mixed_statistics_preserve_separate_populations(self):
        stats = crowd['stats']
        client, server, actors = stats([11., 10., 12.]), stats([33., 34.]), stats([201.])
        frame = dict(frame_delta_ms=client)
        run = dict(manifest={'run': 'case'},
                   phases={'move_pivot': {'distribution': {'steady': frame}},
                           'jump_land': {'distribution': {'full': frame, 'launch': frame, 'landing_window': frame}}},
                   mixed_combat={'profile': {'after_last_montage': frame,
                       'mixed': dict(frame, gt_ms=client, render_ms=client, rhi_ms=client, gpu_ms=client),
                       'scopes': {'PhysicalUsedMB': client}}},
                   remote_receipts={'attack_max_age_ms': actors},
                   attack_server_window={'server_phase_frame_ms': server, 'server_phase_scopes': {}},
                   local_delivery_timing={'5': {'actor_peak_gaps_ms': {'decode': None},
                       'decode_minus_batch_end_ms': stats([-.1]), 'observation_after_decode_ms': actors}})
        stream = io.StringIO()
        write = crowd['write_mixed_statistics']
        write([run], stream)
        rows = {(r['window'], r['counter']): r for r in csv.DictReader(io.StringIO(stream.getvalue()))}
        self.assertEqual(rows['mixed', 'frame_delta_ms']['samples'], '3')
        self.assertEqual(rows['server', 'server_phase_frame_ms']['samples'], '2')
        self.assertEqual(rows['remote', 'attack_max_age_ms']['samples'], '1')
        self.assertEqual(rows['delivery', 'decode_minus_batch_end_ms']['mean'], '-0.100000')
        self.assertNotIn(('delivery', 'decode_max_gap_ms'), rows)
        self.assertEqual(rows['mixed', 'gt_ms']['p95'], '12.000000')
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            write([run, run], io.StringIO())
        run['mixed_combat']['profile']['after_last_montage'] = None
        with self.assertRaisesRegex(ValueError, 'recovery'):
            write([run], io.StringIO())

    def test_mixer_thread_set_counters_are_not_summed(self):
        peak = crowd['mixer_peak_samples']
        fields = ['Audio/NumActiveSources', 'GameThreadTime', 'Audio/NumActiveSources']
        self.assertEqual(peak(fields, [['8', '12', '8'], ['0', '13', '3'], ['4', '14', '0']]), [8, 3, 4])
        self.assertEqual(peak(fields[:1], [['0']]), [0])
        for row in (['1'], ['1', '2', ''], ['-1', '2', '3'], ['NaN', '2', '3']):
            with self.assertRaises(ValueError):
                peak(fields, [row])

    def test_each_event_budget_applies_to_each_run(self):
        runs = [dict(run=name, mixed_combat={'profile': {'scopes': {'RHI/DrawCalls': {'p95': calls}}}},
                     remote_receipts={'attack_actors_over_250ms': count})
                for name, calls, count in (('A', 10, 0), ('B', 11, 1))]
        limits = ['mixed_combat.profile.scopes.RHI/DrawCalls.p95=10', 'remote_receipts.attack_actors_over_250ms=0']
        check = crowd['check_event_limits']
        self.assertTrue(check(runs[:1], limits)['passed'])
        result = check(runs, limits)
        self.assertFalse(result['passed'])
        self.assertEqual([(r['run'], r['measured']) for r in result['failures']], [('B', 11), ('B', 1)])
        for malformed in ([], limits * 2, ['manifest.port=1'], ['mixed_combat.no_such_data=0'],
                          ['mixed_combat.profile=3'], ['mixed_combat=nan'], ['phases=-1'], ['phases=inf']):
            with self.assertRaises(ValueError):
                check(runs, malformed)
        for invalid in (False, None, float('nan'), -1):
            runs[1]['remote_receipts']['attack_actors_over_250ms'] = invalid
            with self.assertRaises(ValueError):
                check(runs, limits)

    def test_mixed_frame_holes_break_over_budget_streak(self):
        rows = [dict(trajectory_interval_end_frame=i, frame_delta_ms=t, gt_ms=2, render_ms=3,
                     rhi_ms=1, gpu_ms=4) for i, t in ((1, 19), (2, 34), (4, 40), (5, 1000 / 60))]
        dist = crowd['frame_distribution'](rows)
        self.assertEqual(dist['over_60hz'], dict(count=3, fraction=.75, longest=2))
        self.assertEqual(dist['over_30hz']['longest'], 1)
        self.assertEqual(dist['frame_delta_ms']['maximum'], 40)
        with self.assertRaises(ValueError):
            crowd['frame_distribution'](rows + rows[-1:])

    def test_jump_window_preserves_onset_and_capture_holes(self):
        samples = [dict(phase_game_s=t, frame_delta_ms=dt) for t, dt in
                   ((0, 50), (.1, 40), (.2, 1000), (.3, 60), (.75, 20), (1., 54), (1.75, 10))]
        for i, row in enumerate(samples):
            row.update(trajectory_interval_start_frame=i, trajectory_interval_end_frame=i+1,
                       trajectory_local_calls_interval=1, trajectory_gt_calls_interval=5,
                       trajectory_gt_ms_interval=1.25, trajectory_local_ms_interval=.25)
        samples[0].update(trajectory_interval_end_frame=4, trajectory_gt_ms_interval=50)
        actual = crowd['jump_frame_costs'](samples, {2})
        launch = actual['launch']
        self.assertEqual(launch['frame_ms']['samples'], 3)
        self.assertEqual(launch['longest_streak'], 2)
        self.assertEqual(launch['longest_streak_ms'], 90)
        self.assertAlmostEqual(launch['excess_ms'], 50)
        self.assertEqual(launch['remote_trajectory'], dict(intervals=2, calls=8, peak_ms=1, us_per_call=250))
        self.assertEqual(actual['landing_window']['frame_ms']['samples'], 1)
        self.assertEqual(actual['full']['over_30fps'], 4)
        self.assertIsNone(crowd['jump_frame_costs'](samples, {5})['landing_window'])
        samples[1]['trajectory_local_calls_interval'] = 6
        with self.assertRaises(ValueError):
            crowd['jump_frame_costs'](samples, set())

    def test_batch_coverage_counts_unique_remotes_and_empty_interior_batches(self):
        measure = crowd['observed_batch_coverage']
        self.assertIsNone(measure({}))
        entries = {i: [(1, 0, 0, 0, 0, 3), (2, 0, 0, 0, 0, 3)] for i in range(500)}
        entries[0].append((3, 0, 0, 0, 0, 5))
        result = measure(entries)
        self.assertEqual((result['samples'], result['minimum'], result['maximum'], result['mean']),
                         (3, 0, 500, 167))

    def test_distance_receipts_swap_autonomous_slot_and_keep_transitions(self):
        roster, poses, receipts = (self.root/name for name in ('roster', 'poses', 'receipts'))
        roster.write_text('actor_index,actor_id,local\n0,11,0\n1,12,1\n2,13,0\n')
        poses.write_text('phase,actor,observer_distance_tier\n4,1,1\n5,0,0\n5,1,2\n5,2,2\n5,2,1\n')
        header = 'actor_id,attack_max_age_ms\n'
        receipts.write_text(header + '11,260\n13,100\n')
        measure = crowd['distance_receipts']
        groups = measure(roster, poses, receipts)
        self.assertEqual(groups['2']['over250'], 1)
        self.assertEqual(groups['changed']['p95'], 100)
        for invalid in ('11,260\n', '11,260\n11,270\n', '12,260\n13,100\n', '11,nan\n13,100\n'):
            receipts.write_text(header + invalid)
            with self.assertRaises(ValueError):
                measure(roster, poses, receipts)

    def test_engagement_joins_owner_by_actor_and_rejects_missing_or_duplicate_marks(self):
        server = self.root/'Server'
        server.mkdir(exist_ok=True)
        (server/'engagement.csv').write_text(
            'index,actor_id,input_s,active_s,d0_cm,d1_cm\n'
            '0,101,0,10.04,0,210\n1,102,0,10.05,210,0\n' +
            ''.join(f'{i},{101+i},10,10.02,900,{550 if i == 2 else 551}\n' for i in range(2, 200)))
        (self.frames.parent/'delivery-decode.csv').write_text('phase,actor_id,serial,decode_s\n')
        (self.root/'Client1.log').write_text('ENGAGEMENT_OWNER actor=102 input=10.01\n')
        peer = self.root/'Client2.log'
        receipts = [dict(actor_id=a, first_montage_clock=10.125, attack_max_age_ms=155)
                    for a in reversed(range(101, 301)) if a != 102]
        def join():
            return crowd['engagement_timing'](self.root, dict(observer_pawn_actor_id='102'), receipts)
        mark = 'ENGAGEMENT_OWNER actor=101 input=10.025\n'
        peer.write_text(mark)
        result = join()
        self.assertAlmostEqual(result['peer']['input_to_montage_ms']['mean'], 100)
        self.assertEqual(result['near']['actors'], 1)
        self.assertEqual(result['far']['actors'], 197)
        self.assertEqual(result['active_actors'], 200)
        self.assertAlmostEqual(result['observer_input_to_active_flush_ms'], 40)
        for invalid in ('', mark*2, mark.replace('101', '103'), mark.replace('10.025', '11.0')):
            peer.write_text(invalid)
            with self.assertRaises(ValueError):
                join()

    def test_engagement_keeps_peer_separate_and_skips_missing_serials(self):
        groups = {'near': {51: (90, 180), 52: (150, 220)}, 'peer': {53: (240, 260)}}
        rows = [dict(actor_id=a, serial=s, decode_s=t, phase=p)
                for a, s, t, p in [(51, 1, 1, '4'), (51, 2, 2, '5'), (53, 8, 2, '5'),
                                   (51, 3, 2.125, '5'), (52, 1, 2.125, '5'), (51, 5, 2.5, '5')]]
        result = crowd['engagement_groups'](groups, rows)
        self.assertEqual(result['near']['input_to_montage_ms']['mean'], 120)
        self.assertEqual(result['near']['actors_with_pairs'], 1)
        self.assertEqual(result['near']['decode_ms']['mean'], 125)
        self.assertIsNone(result['peer']['decode_ms'])
        self.assertEqual(result['peer']['input_to_montage_ms']['mean'], 240)

    def test_local_delivery_batch_and_observation_are_separate(self):
        flush = self.root/'delivery-flush.csv'
        decode = self.root/'delivery-decode.csv'
        flush.write_text('slot,server_ms,flush_s,last_packet,send_s\n'
                         '0,30,1.5,9,1.4\n1,30,1.1,7,1.0\n1,60,1.3,8,1.2\n1,90,1.5,9,1.4\n')
        rows = ('phase,actor_id,serial,server_ms,decode_s,sample_s,last_packet\n'
                '4,55,6,30,1.02,1.03,7\n4,55,7,60,1.25,1.28,8\n'
                '5,55,8,60,1.25,1.29,8\n5,55,10,90,1.44,1.52,10\n')
        decode.write_text(rows)
        def join():
            return crowd['delivery_timing'](flush, decode, 1, {55: (2, 2)})
        result = join()
        for key, expected in [('server_batch', 200), ('decode', 230), ('observation', 250)]:
            self.assertAlmostEqual(result['4']['actor_peak_gaps_ms'][key]['p95'], expected)
            self.assertAlmostEqual(result['4']['consecutive_mean_ms'][key], expected)
        self.assertEqual(result['4']['consecutive_over250']['decode'], 0)
        self.assertEqual(result['4']['consecutive_batch_gap_counts'], {'1': 1})
        self.assertEqual(result['5']['consecutive_batch_gap_counts'], {})
        self.assertIsNone(result['5']['consecutive_mean_ms']['decode'])
        self.assertEqual(result['5']['skipped_nonconsecutive_pairs'], 1)
        self.assertIsNone(result['5']['actor_peak_gaps_ms']['decode'])
        for invalid in [rows.replace('7,60,', '7,61,'), rows.replace('1.28', 'nan'),
                        rows.replace('7,60,', '6,60,'), rows.rsplit('5,55,10', 1)[0]]:
            decode.write_text(invalid)
            with self.assertRaises(ValueError):
                join()
        decode.write_text(rows)
        with self.assertRaises(ValueError):
            flush.write_text(flush.read_text() + '1,30,1.1,7,1.0\n')
            join()

    def test_public_motion_schedule_and_evidence(self):
        probe = crowd['public_motion_probe']
        path = self.root / 'public-motion.csv'
        header = ('phase,tick,clock_s,encode_us,rows,body_bytes,ready,quantization_cm,held_cm,gap_ms,'
                  'airborne_mismatch,action_mismatch,attacking,active_montages\n')
        rows = [f'{i//6+1},{i},{1+i/30},50,47,752,{min(24,(i+1)*12)+min(175,(i+1)*35)},0.7,30,167,0,0,0,0\n'
                for i in range(36)]
        data = header + ''.join(rows)
        path.write_text(data)
        self.assertAlmostEqual(probe(path)['5']['simulated_body_Bps'], 22560.)
        for bad in (data.replace('752', '751', 1), data.replace('0.7,30', 'nan,30', 1),
                    data.replace('752,199', '752,198', 1), data.replace(rows[4], ''), data[:-len(rows[-1])]):
            path.write_text(bad)
            with self.assertRaises(ValueError):
                probe(path)

    def test_frame_receipt_and_server_join(self):
        lib = crowd
        frames = [dict(receipt_clock_s=str(t), receipt_peak_ms='260', receipt_count='2', montages='3',
                       receipt_over250='1', receipt_changes=str(t-1)) for t in (1, 2)]
        actors = [dict(attack_samples='2', attack_changes=str(i), attack_max_age_ms='260') for i in (0, 1)]
        series = lib['receipt_frames'](frames, actors)
        log = self.root / 'server.csv'
        log.write_text('EVENTS,FrameTime,Iris/AvgPendingObjectCount,Iris/AvgReplicatedRootObjectCount,Iris/AvgDeltaCompressedObjectCount,ProjectJNPBlobDelta/DeltaAttemptCount\n'
                       'ProjectJAttackTick=0.1,10,600,1,1,123\nProjectJAttackTick=1.1,10,60,12,10,16\n'
                       'ProjectJAttackTick=1.2,10,40,14,8,\nProjectJAttackTick=2.7,10,600,1,1,456\n')
        (self.root / 'iris-csv-validation.json').write_text(json.dumps(
            dict(capture=str(log), passed=True, sha256=hashlib.sha256(log.read_bytes()).hexdigest())))
        joined = lib['iris_attack_window'](self.root, series)
        self.assertEqual(joined['Iris/AvgPendingObjectCount']['p50'], 50)
        self.assertAlmostEqual(joined['server_marker_gaps_ms']['p50'], 100.)
        phase = joined['server_phase_marker_gaps_ms']
        self.assertEqual(phase['samples'], 3)
        self.assertEqual(phase['peak_start_index'], 2)
        self.assertAlmostEqual(phase['maximum'], 1500.)
        self.assertEqual(joined['server_phase_frame_ms']['samples'], 4)
        self.assertEqual(joined['server_phase_frame_ms']['maximum'], 10)
        self.assertAlmostEqual(phase['first_intervals'][0], 1000.)
        self.assertEqual(joined['observer_gaps_ms']['p50'], 1000.)
        self.assertEqual(joined['np_attempt_totals'], {'DeltaAttemptCount': 16})
        frames[1]['receipt_changes'] = '2'
        with self.assertRaisesRegex(ValueError, 'mismatch'):
            lib['receipt_frames'](frames, actors)
        frames[1]['receipt_count'] = '1'
        with self.assertRaisesRegex(ValueError, 'Invalid combat frame'):
            lib['receipt_frames'](frames, actors)
        log.write_text('truncated')
        with self.assertRaisesRegex(ValueError, 'identity'):
            lib['iris_attack_window'](self.root, series)

    def test_server_waits_keep_last_frame_and_only_count_exclusive_gt_scopes(self):
        log = self.root/'server.csv'
        prefix = 'Exclusive/GameThread/EventWait'
        header = ('EVENTS,FrameTime,Iris/AvgPendingObjectCount,Iris/AvgReplicatedRootObjectCount,'
                  f'Iris/AvgDeltaCompressedObjectCount,{prefix},{prefix}/PrePhysics,Exclusive/RenderThread/EventWait\n')
        rows = ('ProjectJAttackTick=1.1,10,60,12,10,1,,80\nProjectJAttackTick=1.2,10,60,12,10,1,2,80\n'
                'ProjectJAttackTick=1.3,10,60,12,10,2,6,90\n')
        def report(content):
            log.write_text(content)
            (self.root/'iris-csv-validation.json').write_text(json.dumps(
                dict(capture=str(log), passed=True, sha256=hashlib.sha256(log.read_bytes()).hexdigest())))
            return crowd['iris_attack_window'](self.root, [(1.,), (1.25,)])
        metrics = report(header + rows)['server_phase_gt_event_wait_ms']
        self.assertEqual((metrics['samples'], metrics['p50'], metrics['maximum'], metrics['peak_frame_index']), (3, 3, 8, 2))
        self.assertEqual(metrics['by_scope'][prefix + '/PrePhysics']['maximum'], 6)
        # The last marked frame is outside the receipt window, but still part of the phase.
        phase = report(header + rows.replace('1.3,10,', '1.3,48,'))['server_phase_frame_ms']
        self.assertEqual((phase['maximum'], phase['peak_frame_index']), (48, 2))
        for bad in ('', '0', '-1', 'nan'):
            with self.assertRaises(ValueError):
                report(header + rows.replace('1.3,10,', f'1.3,{bad},'))
        for bad in (header.replace('/PrePhysics', '') + rows, header + rows.replace('2,6,90', '2'),
                    header + rows.replace('2,6,90', '2,-1,90'), header + rows.replace('2,6,90', '2,nan,90')):
            with self.assertRaises(ValueError):
                report(bad)

    def test_parallel_np_counters_need_both_thread_groups(self):
        log = self.root / 'server.csv'
        prefix = 'ProjectJNPBlobDelta/'
        for worker, second in [('AllWorkers', '4'), ('Missing', '4'), ('AllWorkers', '-1')]:
            with self.subTest(worker=worker, second=second):
                log.write_text('EVENTS,FrameTime,Iris/AvgPendingObjectCount,Iris/AvgReplicatedRootObjectCount,Iris/AvgDeltaCompressedObjectCount,'
                               f'{prefix}GameThread/DeltaEncodeCPU,{prefix}{worker}/DeltaEncodeCPU,'
                               f'{prefix}DeltaAttemptCount,{prefix}DeltaAttemptCount\n'
                               f'ProjectJAttackTick=1.1,10,60,12,10,1,1,3,{second}\n'
                               'ProjectJAttackTick=1.3,10,60,12,10,1,1,1,\n')
                (self.root / 'iris-csv-validation.json').write_text(json.dumps(
                    dict(capture=str(log), passed=True, sha256=hashlib.sha256(log.read_bytes()).hexdigest())))
                if worker == 'AllWorkers' and second == '4':
                    joined = crowd['iris_attack_window'](self.root, [(1.,), (2.,)])
                    self.assertEqual(joined['np_attempt_totals'], {'DeltaAttemptCount': 8})
                else:
                    with self.assertRaisesRegex(ValueError, 'NP attempt counter'):
                        crowd['iris_attack_window'](self.root, [(1.,), (2.,)])

    def test_np_success_cost_excludes_retries_and_rejects_impossible_counts(self):
        log = self.root/'server.csv'
        for errors in [1, 5, 6]:
            log.write_text('EVENTS,FrameTime,Iris/AvgPendingObjectCount,Iris/AvgReplicatedRootObjectCount,Iris/AvgDeltaCompressedObjectCount,'
                           'ProjectJNPBlobDelta/SerializerAttemptCount,ProjectJNPBlobDelta/SerializerErrorOrOverflowCount,'
                           'ProjectJNPBlobDelta/SerializerSuccessfulAttemptBits\n'
                           f'ProjectJAttackTick=1.1,10,60,12,10,3,{errors},60\n'
                           'ProjectJAttackTick=1.3,10,60,12,10,2,,20\n')
            (self.root/'iris-csv-validation.json').write_text(json.dumps(
                dict(capture=str(log), passed=True, sha256=hashlib.sha256(log.read_bytes()).hexdigest())))
            if errors == 1:
                joined = crowd['iris_attack_window'](self.root, [(1.,), (2.,)])
                self.assertEqual(joined['np_serializer'],
                                 dict(active_ticks=2, successes=4, successes_per_tick=2., bits_per_success=20.))
            else:
                with self.assertRaisesRegex(ValueError, 'Inconsistent NP'):
                    crowd['iris_attack_window'](self.root, [(1.,), (2.,)])

    def test_server_attack_marker_corruption_cannot_create_a_stall(self):
        log = self.root / 'server.csv'
        meta = self.root / 'iris-csv-validation.json'
        for event in ('', 'ProjectJAttackTick=1.2bad', 'ProjectJAttackTick=1.1',
                      'ProjectJAttackTick=1.2##11;ProjectJAttackTick=bad'):
            with self.subTest(event=event):
                log.write_text('EVENTS,FrameTime,Iris/AvgPendingObjectCount,Iris/AvgReplicatedRootObjectCount,Iris/AvgDeltaCompressedObjectCount\n'
                               'ProjectJAttackTick=1.1##10,10,60,12,10\n'
                               f'{event},10,40,14,8\nProjectJAttackTick=1.3##12,10,60,12,10\n')
                meta.write_text(json.dumps(dict(capture=str(log), passed=True,
                                                sha256=hashlib.sha256(log.read_bytes()).hexdigest())))
                with self.assertRaisesRegex(ValueError, 'server'):
                    crowd['iris_attack_window'](self.root, [(1.,), (2.,)])

    def test_partial_attack_still_requires_all_jump_receipts(self):
        read = crowd['remote_receipts']
        roster = self.root / 'roster.csv'
        path = self.root / 'receipts.csv'
        roster.write_text('actor_id,role,local\n200,2,1\n' + ''.join(f'{i},1,0\n' for i in range(1,200)))
        title = ('actor_id,role,stable,total,observed,distinct,coalesced,max_age_ms,max_gap_ms,over250,'
                 'ended_stale,first_montage_s,attack_samples,attack_changes,onset_age_ms,attack_max_age_ms\n')
        data = [f'{i},1,1,11,10,4,2,125,196,0,0,' + ('0.3,6,3,50,120\n' if i > 170 else '-1,0,0,-1,0\n')
                for i in range(1,200)]
        path.write_text(title + ''.join(data))
        result = read(path, roster, attackers=30)
        self.assertEqual((result['actors'], result['remote_attackers']), (199, 29))
        with self.assertRaises(ValueError):
            read(path, roster, attackers=50)
        path.write_text(title + ''.join(data[1:]))
        with self.assertRaises(ValueError):
            read(path, roster, attackers=30)
        path.write_text(title + ''.join(data).replace('-1,0,0,-1,0', '-1,1,0,50,60', 1))
        with self.assertRaises(ValueError):
            read(path, roster, attackers=30)

    def test_all_proxy_receipts_match_roster_and_distinguish_open_stalls(self):
        read = crowd['remote_receipts']
        roster = self.root / 'roster.csv'
        path = self.root / 'receipts.csv'
        roster.write_text('actor_id,role,local\n200,2,1\n' + ''.join(f'{i},1,0\n' for i in range(1,200)))
        title = 'actor_id,role,stable,total,observed,distinct,coalesced,max_age_ms,max_gap_ms,over250,ended_stale,first_montage_s\n'
        rows = [f'{i},1,1,11,10,4,2,125,196,0,0,0.3\n' for i in range(1,200)]
        rows[-1] = '199,1,1,11,10,4,2,300,310,2,1,0.45\n'
        path.write_text(title + ''.join(rows))
        result = read(path, roster)
        self.assertEqual(result['actors_stale_at_end'], 1)
        self.assertEqual(result['pre_receipt_samples'], 199)
        self.assertEqual(result['coalesced_serials'], 398)
        self.assertAlmostEqual(result['onset_spread_ms'], 150.)
        cohort = crowd['validate_remote_cohort']
        (self.root/'Client1/rendered-roster.csv').write_text(roster.read_text())
        (self.frames.parent/'remote-receipts.csv').write_text(path.read_text())
        witness = self.frames.parent/'motion-observer-phase4.csv'
        witness.write_text('phase,actor_id,role,identity_stable,samples,invalid_samples\n'
                           + ''.join(f'4,{i},1,1,11,0\n' for i in range(1,200)))
        self.assertEqual(cohort(self.root), result)
        with self.assertRaisesRegex(ValueError, 'combatReceipts'):
            cohort(self.root, max_remote_age_ms=250)
        (self.root/'manifest.json').write_text('{"combatReceipts":true}')
        with self.assertRaisesRegex(ValueError, 'Missing combat'):
            cohort(self.root)
        extended = title.strip() + ',attack_samples,attack_changes,onset_age_ms,attack_max_age_ms\n'
        extended += ''.join(r.strip() + ',10,4,30,270\n' for r in rows)
        path.write_text(extended)
        result = read(path, roster)
        self.assertEqual(result['attack_actors_over_250ms'], 199)
        self.assertEqual(result['attack_onset_over_250ms'], 0)
        self.assertEqual(result['attack_actors_over_250ms_plus_60hz_frame'], 199)
        self.assertEqual(result['attack_actors_over_250ms_plus_30hz_frame'], 0)
        path.write_text(extended.replace(',10,4,30,270', ',10,4,250,250', 1)
                        .replace(',10,4,30,270', ',10,4,251,300', 1)
                        .replace(',10,4,30,270', ',10,4,40,301', 1))
        result = read(path, roster)
        self.assertEqual(result['attack_actors_over_250ms'], 198)
        self.assertEqual(result['attack_onset_over_250ms'], 1)
        self.assertEqual(result['attack_actors_over_250ms_plus_30hz_frame'], 2)
        self.assertEqual(result['attack_actors_over_300ms'], 1)
        self.assertNotIn('remote_age_check', result)
        single = read(path, roster, max_remote_age_ms=300)['remote_age_check']
        self.assertEqual(single, dict(limit_ms=300, jump_peak_ms=300, jump_actors_over_limit=0,
                                     attack_peak_ms=301, attack_actors_over_limit=1, passed=False))
        self.assertTrue(read(path, roster, max_remote_age_ms=301)['remote_age_check']['passed'])
        (self.frames.parent/'remote-receipts.csv').write_text(extended)
        self.frames.write_text('phase,montages\n' + '5,200\n' * 10)
        self.assertEqual(cohort(self.root)['attack_samples']['p50'], 10)
        self.assertEqual(cohort(self.root, max_remote_age_ms=250)['remote_age_check'],
                         dict(limit_ms=250, jump_peak_ms=300, jump_actors_over_limit=1,
                              attack_peak_ms=270, attack_actors_over_limit=199, passed=False))
        self.frames.write_text('phase,montages\n' + '5,200\n' * 11)
        with self.assertRaisesRegex(ValueError, 'Combat receipts disagree'):
            cohort(self.root)
        self.frames.write_text('phase,montages\n' + '5,200\n' * 10)
        for bad in (',10,10,30,270', ',10,4,30,20', ',10,4,nan,270', ',10,4,30,inf'):
            path.write_text(extended.replace(',10,4,30,270', bad, 1))
            with self.assertRaisesRegex(ValueError, 'combat receipt'):
                read(path, roster)
        path.write_text(title + ''.join(rows))
        witness.write_text(witness.read_text().replace(',11,0', ',10,0', 1))
        with self.assertRaisesRegex(ValueError, 'disagrees'):
            cohort(self.root)
        for bad in (rows[0], rows[-1].replace('300', 'nan'), rows[-1].replace('199,1,1,', '199,1,0,'),
                    rows[-1].replace('10,4,', '10,1,'), rows[-1].replace('300', '210')):
            path.write_text(title + ''.join(rows[:-1]) + bad)
            with self.assertRaises(ValueError):
                read(path, roster)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.frames = self.root / 'Client1/Rendered/frames.csv'
        self.frames.parent.mkdir(parents=True)
        self.manifest = dict(renderedCrowd=True, clientCount=2, renderedPopulation=200,
                             renderedFullRoster=True, renderedGroundCombat=True)
        self.verification = dict(passed=True, serverNetworkMode='DedicatedServer', serverModeVerified=True,
                                 runtimeBinaryUnchanged=True, renderedValidation=dict(
                                     passed=True, actors=200, connections=2, frames=25,
                                     sourceUnchanged=True, assetsUnchanged=True))
        self.rows = []
        for phase in range(2, 7):
            for frame in range(5):
                active = phase == 5 and frame in (0, 1)
                self.rows.append(dict(
                    phase=phase, phase_game_s=frame * .5, elapsed_s=phase * 4 + frame * .5, actors=200, prediction30=0,
                    network_observer=1, autonomous_actors=1, simulated_actors=199, authority_actors=0,
                    local_actors=1, trajectory_metrics_enabled=1, trajectory_gt_calls_interval=200,
                    trajectory_gt_ms_interval=3, trajectory_local_ms_interval=.1, capture_requested=0,
                    montages=200 if active else (57 if phase == 5 and frame == 2 else 0),
                    rendered_actors=200, frame_delta_ms=40 if active else 10, gt_ms=32, gpu_ms=8,
                    render_ms=9, rhi_ms=5, attack_inputs=0, gameplay_pose_requests=1,
                    timing_only_requests=0, remote_visual_pose_requests=199 if active else 0,
                    early_visual_pose_requests=0, non_grounded_attack_montages=0,
                    locomotion_evaluated=200, remote_cloth_variants=199, cloth_qualified_native_frame_parts=0,
                    skinned_cape_motion_actors=0, cloth_execution_parked_parts=0))

    def report(self, **options):
        for name, record in (('manifest', self.manifest), ('verification', self.verification)):
            (self.root / (name + '.json')).write_text(json.dumps(record), encoding='utf-8')
        with self.frames.open('w', newline='', encoding='utf-8') as stream:
            writer = csv.DictWriter(stream, fieldnames=self.rows[0])
            writer.writeheader()
            writer.writerows(self.rows)
        return summarize(self.root, **options)

    def test_headless_view_evidence_distinguishes_unverified_defaults(self):
        check = self.verification['renderedValidation']
        check['headlessViewsRequested'] = False
        self.assertNotIn('observed_headless_views', self.report())
        for requested in (True, False):
            self.manifest['renderedHeadlessViewsRequested'] = requested
            check['headlessViewsRequested'] = requested
            for bad in (None, requested, int(not requested)):
                check['headlessViewsObserved'] = bad
                with self.assertRaisesRegex(ValueError, 'headless view policy'):
                    self.report()
            check['headlessViewsObserved'] = int(requested)
            self.assertEqual(self.report()['observed_headless_views'], int(requested))

    def test_screen_budget_requires_effective_observer_evidence(self):
        check = crowd['screen_policy']
        self.assertIsNone(check(self.root, self.manifest))
        self.manifest.update(renderedScreenBudgetRequested=True, renderedClientCSV=True)
        with self.assertRaisesRegex(ValueError, 'policy request'):
            check(self.root, self.manifest)
        self.manifest.update(renderedScreenBudgetRequested=1)
        log = self.root/'Client1.log'
        applied = '[2026.12.13-01.01.01:001][  0]ProjectJ.AnimationBudget.RemoteScreenBudget = "1"  LastSetBy: Console'
        for bad in ('LogInit: Command Line: '+applied, applied.replace('Console', 'Scalability'),
                    applied+'\n'+applied.replace('"1"', '"0"')):
            log.write_text(bad, encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'policy evidence'):
                check(self.root, self.manifest)
        log.write_text(applied, encoding='utf-8')
        self.assertEqual(check(self.root, self.manifest), 1)
        self.manifest.update(renderedScreenBudgetRequested=0)
        log.write_text(applied.replace('"1"', '"0"'), encoding='utf-8')
        self.assertEqual(check(self.root, self.manifest), 0)

    def test_network_mixed_window_requires_matching_view_and_effect_frame(self):
        mixed = crowd['mixed_network_combat']
        rows = [dict(phase='5', phase_game_s='0.125', trajectory_interval_end_frame='99',
                     capture_requested='0', rendered_actors='200', montages='200',
                     frame_delta_ms='38', gt_ms='30', gpu_ms='12')]
        (self.root/'mixed-view.csv').write_text('frame,phase_game_s,players,npcs\n99,0.125,200,32\n')
        fx = self.root/'fx-resource.csv'
        header = ('phase,frame,observed_frame,view_match,player_montages,npc_montages,leases,'
                  'components,distinct,active\n')
        valid = '5,99,99,1,200,32,132,132,132,128\n'
        fx.write_text(header+valid)
        self.assertEqual(mixed(self.root, rows)['over_30fps'], 1)
        partial = [dict(rows[0], montages='30')]
        with self.assertRaises(ValueError):
            mixed(self.root, partial, 30)
        fx.write_text(header+valid.replace(',200,32', ',30,32'))
        self.assertEqual(mixed(self.root, partial, 30)['frames'], 1)
        with self.assertRaises(ValueError):
            mixed(self.root, partial)
        for invalid in (valid.replace('128', '127'), valid.replace(',32,', ',31,'), valid.replace('99,99', '99,98')):
            fx.write_text(header+invalid)
            with self.assertRaises(ValueError):
                mixed(self.root, rows)
        fx.write_text(header+valid)
        (self.root/'mixed-view.csv').write_text('frame,phase_game_s,players,npcs\n99,0.125,198,32\n')
        with self.assertRaises(ValueError):
            mixed(self.root, rows)

    def test_crowd_work_requires_roles_and_matching_observer_evidence(self):
        self.manifest.update(renderedCrowdWork=7)
        with self.assertRaisesRegex(ValueError, 'observer verification'):
            self.report()
        self.verification['renderedValidation']['crowdWork'] = 7
        with self.assertRaisesRegex(ValueError, 'scheduling evidence'):
            self.report()
        for row in self.rows:
            row.update(priority_cloth=1, combat_overlap=0, invalid_crowd_owner=0)
        age = self.frames.with_name('pose_age.csv')
        with age.open('w', encoding='utf-8') as stream:
            stream.write('phase,actor,frame,observer_distance_tier,pose_age_frames\n')
            for phase in range(2, 7):
                for actor in range(200):
                    stream.write(f'{phase},{actor},{phase},1,0\n')
        report = self.report()
        self.assertIn('pose_freshness_all_samples', report)
        self.assertEqual(report['phases']['attack']['observed_counts']['priority_cloth']['p50'], 1)
        for field, value in (('invalid_crowd_owner', 1), ('priority_cloth', 2), ('combat_overlap', 1)):
            self.rows[0][field] = value
            with self.assertRaisesRegex(ValueError, 'scheduling ownership'):
                self.report()
            self.rows[0][field] = 0

    def test_montage_clock_requires_measured_remote_ownership(self):
        self.manifest.update(renderedMontageClock=True, renderedHoldPose=True, renderedRemotePosePopulation=32)
        for row in self.rows:
            row.update(remote_montage_ticks=0, remote_pose_holds=0)
        with self.assertRaisesRegex(ValueError, 'capture-safe remote clock'):
            self.report()
        self.rows[16].update(remote_montage_ticks=1, remote_pose_holds=1, locomotion_evaluated=199)
        self.report()
        self.rows[16]['remote_montage_ticks'] = 2
        with self.assertRaisesRegex(ValueError, 'remote clock ownership'):
            self.report()
        self.rows[16]['remote_montage_ticks'] = 1
        self.manifest['renderedMontageClock'] = False
        with self.assertRaisesRegex(ValueError, 'remote clock ownership'):
            self.report()

    def test_visible_body_profile_needs_hold_and_full_evaluation_accounting_without_hidden_clock(self):
        self.manifest.update(poseOwnerTrial='Body', poseFromProfile=True, renderedEffectsQuality=1,
                             renderedMontageClock=True, renderedHoldPose=True, renderedRemotePosePopulation=32)
        for row in self.rows:
            row.update(remote_montage_ticks=0, remote_pose_holds=0, remote_interpolation_requests=0,
                       direct_bodies=200, retarget_bodies=0)
        self.rows[16].update(remote_pose_holds=12, locomotion_evaluated=188)
        with self.assertRaisesRegex(ValueError, 'visible Body hold'):
            self.report()
        self.verification['renderedValidation']['remotePoseEvidence'] = dict(
            visibleBodyHold=True, invalidBodyFrames=0, clockFrames=0, simultaneousFrames=2, holdFrames=1)
        self.report()
        for key, invalid in [('direct_bodies', 199), ('retarget_bodies', 1), ('rendered_actors', 199),
                             ('locomotion_evaluated', 187), ('remote_montage_ticks', 1), ('gameplay_pose_requests', 0)]:
            old = self.rows[16][key]
            self.rows[16][key] = invalid
            with self.assertRaisesRegex(ValueError, 'visible Body'):
                self.report()
            self.rows[16][key] = old
        self.rows[16].update(remote_pose_holds=0, locomotion_evaluated=200)
        with self.assertRaisesRegex(ValueError, 'visible Body hold'):
            self.report()

    def test_profile_cannot_claim_an_explicit_clock_at_higher_quality(self):
        self.manifest.update(poseFromProfile=True, renderedEffectsQuality=1, renderedMontageClock=True,
                             renderedHoldPose=True, renderedRemotePosePopulation=32)
        for row in self.rows:
            row.update(remote_montage_ticks=0, remote_pose_holds=0)
        self.rows[16].update(remote_montage_ticks=1, remote_pose_holds=1, locomotion_evaluated=199)
        self.report()
        self.manifest.update(renderedEffectsQuality=3)
        with self.assertRaisesRegex(ValueError, 'Invalid effects profile'):
            self.report()

    def test_outfits_require_compatible_ownership_during_uncaptured_attacks(self):
        self.manifest['renderedGPUOutfit'] = 2
        for r in self.rows:
            r.update(gpu_outfit_parts=42, gpu_outfit_clips=0)
        # A pose uploaded outside the simultaneous interval does not prove playback.
        self.rows[17]['gpu_outfit_clips'] = 14
        with self.assertRaisesRegex(ValueError, 'capture-safe GPU'):
            self.report()
        self.rows[16]['gpu_outfit_clips'] = 42
        self.assertEqual(self.report()['phases']['attack']['gpu_outfit']['direct_clip_frames'], 1)
        self.rows[16]['capture_requested'] = 1
        with self.assertRaisesRegex(ValueError, 'capture-safe GPU'):
            self.report()
        self.rows[16]['capture_requested'] = 0
        self.rows[16]['gpu_outfit_clips'] = 43
        with self.assertRaisesRegex(ValueError, 'ownership'):
            self.report()
        self.manifest['renderedGPUOutfit'] = 1
        self.rows[16]['gpu_outfit_clips'] = 0
        with self.assertRaisesRegex(ValueError, 'ownership'):
            self.report()
        self.rows[17]['gpu_outfit_clips'] = 0
        self.assertEqual(self.report()['phases']['attack']['gpu_outfit']['instanced_frames'], 2)

    def test_current_capture_omits_retired_slot_fields(self):
        self.assertNotIn('shared_attack', self.report()['phases']['attack'])
        self.manifest['renderedCrowdAttackPose'] = 2
        with self.assertRaisesRegex(ValueError, 'Missing shared pose counters'):
            self.report()

    def test_archived_shared_pose_policy_and_observed_work_must_agree(self):
        self.manifest['renderedCrowdAttackPose'] = 1
        for row in self.rows:
            row.update(pose_candidates=0, pose_samples=0, pose_reuses=0, pose_capacity_fallbacks=0,
                       pose_hits=0, pose_diverged=0, pose_compared=0, pose_peak_anchor_mm=0,
                       pose_peak_bone_mm=0, pose_peak_angle_cd=0)
        with self.assertRaisesRegex(ValueError, 'capture-safe shared'):
            self.report()
        attack = self.rows[16]
        attack.update(pose_candidates=3, pose_samples=1, pose_reuses=2, pose_compared=2, pose_peak_anchor_mm=10)
        shadow = self.report()['phases']['attack']['shared_attack']
        self.assertEqual(shadow['peaks']['pose_peak_anchor_mm'], 10)
        self.manifest['renderedCrowdAttackPose'] = 2
        with self.assertRaisesRegex(ValueError, 'Inconsistent shared'):
            self.report()
        attack.update(pose_compared=1, pose_peak_anchor_mm=0, pose_hits=1)
        self.assertEqual(self.report()['phases']['attack']['shared_attack']['totals']['pose_hits'], 1)
        attack['pose_diverged'] = 1
        with self.assertRaisesRegex(ValueError, 'Inconsistent shared'):
            self.report()
        attack.update(pose_diverged=0, pose_samples=65, pose_candidates=70)
        with self.assertRaisesRegex(ValueError, 'Inconsistent shared'):
            self.report()

    def test_body_evidence_is_independent_of_gear_tracks(self):
        self.manifest['renderedGPUOutfit'] = 3
        for row in self.rows:
            row.update(gpu_outfit_parts=42, gpu_outfit_clips=0)
        with self.assertRaisesRegex(ValueError, 'Incomplete GPU'):
            self.report()
        for row in self.rows:
            row.update(gpu_skipped_packs=0, gpu_held_inputs=0, gpu_direct_sources=0, gpu_full_sources=0,
                       gpu_driven_sources=0, gpu_pose_samples=0, gpu_shared_samples=0)
        attack = self.rows[16]
        attack.update(gpu_outfit_clips=2, gpu_direct_sources=1, gpu_shared_samples=3)
        report = self.report()['phases']['attack']['gpu_outfit']
        self.assertEqual(report['body_driven_frames'], 0)
        self.assertEqual(report['simultaneous_totals']['gpu_shared_samples'], 3)
        attack['gpu_driven_sources'] = 1
        with self.assertRaisesRegex(ValueError, 'body handoffs'):
            self.report()
        attack['gpu_full_sources'] = 1
        self.assertEqual(self.report()['phases']['attack']['gpu_outfit']['body_driven_frames'], 1)
        attack['gpu_direct_sources'] = 3
        with self.assertRaisesRegex(ValueError, 'body handoffs'):
            self.report()

    def test_air_wave_requires_unique_fresh_edges_per_remote(self):
        path = self.root / 'pose_age.csv'
        header = ('phase,actor,frame,observer_distance_tier,pose_age_frames,physical_air,'
                  'evaluated_air,physical_mode_edge_age_frames\n')
        rows = ''.join(f'{phase},{actor},{phase},1,0,0,0,2\n'
                       for phase in range(2, 7) for actor in range(3))
        def read(events):
            path.write_text(header + rows + events)
            return crowd['pose_freshness'](path, 3, require_air_edges=True)
        pair = '4,1,10,1,0,1,1,0\n4,1,11,1,0,0,0,0\n'
        other = pair.replace('4,1,', '4,2,')
        self.assertEqual(read(pair + other)['fresh_remote_edges'], dict(takeoff=2, landing=2))
        for bad in ('', pair, other.replace(',0,1,1,0', ',1,1,1,0'),
                    other.replace(',0,1,1,0', ',0,1,0,0'), other + other,
                    ''.join(reversed(other.splitlines(keepends=True)))):
            with self.assertRaises(ValueError):
                read(pair + bad)

    def test_connection_window_is_strictly_before_observation(self):
        group = [dict(gt_ms=i, frame_delta_ms=i+1) for i in range(1, 9)]
        path = self.root / 'connection.csv'
        header = 'EVENTS,GameThreadTime,FrameTime\n'
        block = ''.join(f',{i},{i+1}\n' for i in range(1, 9))
        prefix = (',9900,9000\nProjectJ_SharedPlayerRequest##0.1,16,20\n'
                  'GC##0.3;ProjectJ_SharedPlayerReady##0.4,35,50\n')
        def read(data):
            path.write_text(header + data + header + '[Metadata],foo\n')
            return crowd['connection_window'](path, group)
        actual = read(prefix + block + ',500,700\n')
        self.assertEqual((actual['samples'], actual['max_frame_ms'], actual['max_gt_ms']), (2, 50, 35))
        self.assertEqual((actual['startup_sample_frame_ms'], actual['startup_sample_gt_ms']), (9000, 9900))
        self.assertEqual((actual['requests'], actual['ready'], actual['unavailable']), ([1], [2], []))
        self.assertAlmostEqual(actual['excess_ms'], 50-1000/30)
        self.assertIsNone(read(block))
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            read(prefix + block*2)
        with self.assertRaisesRegex(ValueError, 'Invalid connection'):
            read(prefix.replace(',16,20', ',nan,20') + block)
        with self.assertRaisesRegex(ValueError, 'Invalid connection'):
            read(prefix.replace(',9900,9000', ',9900,inf') + block)

    def test_event_scopes_exclude_readback_and_preserve_missing_counters(self):
        path = self.root / 'cpu.csv'
        wait = 'Exclusive/GameThread/EventWait/EndPhysics'
        group = [dict(gt_ms=i, frame_delta_ms=10+i, phase_game_s=t, locomotion_evaluated=10*i)
                 for i, t in enumerate((0, .1, .55, .75, 1., 1.75), 1)]
        block = ''.join(f',{i},{10+i},{i*2}\n' for i in range(1, 7))
        def report(phase, data=block):
            path.write_text('EVENTS,GameThreadTime,FrameTime\n' + data +
                            f'EVENTS,GameThreadTime,FrameTime,{wait}\n[Metadata],foo\n')
            return crowd['event_scopes'](path, group, {1}, phase)
        jump = report(4)
        self.assertEqual(jump['launch']['metrics'][wait], dict(peak=6, total=8))
        self.assertEqual(jump['landing_window']['metrics']['locomotion_evaluated']['peak'], 50)
        self.assertNotIn('ProjectJAirUpdateOnly', jump['full']['metrics'])
        self.assertEqual(report(5)['entry']['samples'], 1)
        with self.assertRaisesRegex(ValueError, 'Invalid event scope'):
            report(4, block.replace(',11,2', ',11,nan'))
        with self.assertRaisesRegex(ValueError, 'does not match'):
            report(4, block.replace(',12,4', ',22,4'))

    def test_peak_context_excludes_gaps_and_captures_and_marks_window_edges(self):
        path = self.root / 'peaks.csv'
        group = [dict(gt_ms=i, render_ms=3, rhi_ms=2, gpu_ms=1, frame_delta_ms=dt,
                      phase_game_s=t, trajectory_interval_end_frame=frame,
                      locomotion_evaluated=200, montages=active)
                 for i, (frame, t, dt, active) in enumerate([
                     (8, .5, 12, 1), (9, .8, 60, 0), (10, .9, 70, 1),
                     (11, 1., 40, 0), (13, 1.2, 30, 0)], 1)]
        path.write_text('EVENTS,GameThreadTime,FrameTime\n' +
                        ''.join(f",{r['gt_ms']},{r['frame_delta_ms']},{r['gt_ms']*2}\n" for r in group) +
                        'EVENTS,GameThreadTime,FrameTime,Exclusive/GameThread/EventWait\n[Metadata],foo\n')
        report = crowd['event_scopes'](path, group, {2}, 5, include_peaks=True)
        recovery = report['after_last_montage']
        self.assertEqual(recovery['samples'], 2)
        self.assertEqual([r['frame'] for r in recovery['peak_context']], [11])
        self.assertEqual(recovery['peak_context'][0]['scopes']['Exclusive/GameThread/EventWait'], 8)
        jump = crowd['event_scopes'](path, group, {2}, 4, include_peaks=True)
        self.assertEqual([(r['offset'], r['in_window']) for r in jump['launch']['peak_context']],
                         [(0, True), (1, False)])
        group[-1]['montages'] = 1
        self.assertIsNone(crowd['event_scopes'](path, group, {2}, 5, include_peaks=True)['after_last_montage'])

    def test_air_selection_separates_entry_attempt_and_blend(self):
        path = self.root / 'air.csv'
        group = [dict(gt_ms=i, frame_delta_ms=10+i, phase_game_s=t, locomotion_evaluated=10)
                 for i, t in enumerate((0, .2, .9, 1.25), 1)]
        path.write_text('EVENTS,GameThreadTime,FrameTime\n'
                        ',1,11,3,0,0\n,2,12,0,2,1\n,3,13,0,1,0\n,4,14,0,0,0\n'
                        'EVENTS,GameThreadTime,FrameTime,ProjectJAirEntry,ProjectJAirReselectAttempt,'
                        'ProjectJAirReselectBlend\n[Metadata],foo\n')
        result = crowd['event_scopes'](path, group, set(), 4)
        self.assertEqual(result['launch']['metrics']['ProjectJAirEntry']['total'], 3)
        self.assertEqual(result['launch']['metrics']['ProjectJAirReselectAttempt']['total'], 2)
        self.assertEqual(result['full']['metrics']['ProjectJAirReselectAttempt']['total'], 3)
        self.assertEqual(result['full']['metrics']['ProjectJAirReselectBlend']['total'], 1)
        self.assertEqual(result['landing_window']['metrics']['ProjectJAirReselectBlend']['total'], 0)
        self.assertNotIn('ProjectJFallWorker', result['full']['metrics'])

    def test_client_csv_joins_one_contiguous_attack_window(self):
        align = crowd['attack_cpu_scopes']
        path = self.root / 'cpu.csv'
        scope = 'Exclusive/GameThread/Animation'
        group = [dict(gt_ms=i, frame_delta_ms=10 + i) for i in range(1, 5)]
        head = f'EVENTS,GameThreadTime,FrameTime,{scope}\n'
        block = ''.join(f',{i},{10 + i},{i * 2}\n' for i in range(1, 5))
        def read(data):
            path.write_text('EVENTS,GameThreadTime,FrameTime\n' + data + head + '[Metadata],foo\n')
            return align(path, group, [group[1], group[3]])
        self.assertEqual(read(block)[scope]['p50'], 6)
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            read(block * 2)
        with self.assertRaisesRegex(ValueError, 'does not match'):
            read(block.replace(',3,13,', ',3,20,'))

    def test_failed_observer_has_separate_read_only_diagnosis(self):
        self.verification['passed'] = False
        self.rows[16]['non_grounded_attack_montages'] = 1
        log = self.root / 'Client1.log'
        log.write_text('[7]LogNiagara: Compiling System NiagaraSystem /Game/FX.FX took 0.024501 sec (time since issued).\n'
                       '[7]LogTemp: Display: PROJECT_J_FIRST_AIRBORNE_ATTACK actor=0 role=2 phase_s=0.500000 '
                       'mode=Falling frame=777 sim_ms=9000.00 z=195.00 vz=-1.00\n', encoding='utf-8')
        with self.assertRaises(ValueError):
            self.report()
        report = self.report(diagnose_observer=True)
        self.assertTrue(report['diagnostic_only'])
        self.assertFalse(report['original_passed'])
        self.assertNotIn('phases', report)
        self.assertEqual(report['first_airborne']['role'], 2)
        self.assertEqual(report['niagara_compile_log'][0]['since_issued_ms'], 24.501)
        self.rows[15]['non_grounded_attack_montages'] = 1
        with self.assertRaisesRegex(ValueError, 'disagrees'):
            self.report(diagnose_observer=True)
        self.verification['renderedValidation']['sourceUnchanged'] = False
        with self.assertRaisesRegex(ValueError, '2-socket'):
            self.report(diagnose_observer=True)

    def test_diagnostics_preserve_unknown_legacy_airborne_count(self):
        for row in self.rows:
            del row['non_grounded_attack_montages']
        (self.root / 'Client1.log').write_text('', encoding='utf-8')
        self.assertIsNone(self.report(diagnose_observer=True)['airborne_frames'])

    def test_short_ground_window(self):
        attack = self.report()['phases']['attack']
        self.assertEqual(attack['frame_ms']['samples'], 2)
        self.assertEqual(attack['frame_ms']['p50'], 40)
        self.assertEqual(attack['observed_counts']['remote_visual_pose_requests']['p50'], 199)
        self.assertEqual(attack['observed_counts']['early_visual_pose_requests']['p50'], 0)
        self.assertNotIn('attack_inputs', attack['observed_counts'])
        self.assertEqual(attack['active_including_onset']['partial_overlap_frames'], 1)
        self.assertEqual(attack['full_phase']['samples'], 5)
        self.assertNotIn('any_remote', attack['full_phase'])

    def test_first_overlap_does_not_slide_past_capture_or_count_partial_frames(self):
        rows = [r for r in self.rows if r['phase'] == 5]
        rows[0].update(montages=190, frame_delta_ms=120)
        rows[1].update(frame_delta_ms=54)
        rows[2].update(elapsed_s=20.6, montages=200, frame_delta_ms=42)
        rows[3].update(elapsed_s=20.7, montages=200, frame_delta_ms=70)
        entry = self.report()['phases']['attack']['active_including_onset']['first_overlap_200ms']
        self.assertEqual(entry['samples'], 2)
        self.assertEqual(entry['frame_ms']['p50'], 48)
        rows[1]['capture_requested'] = 1
        rows[4].update(montages=200, frame_delta_ms=25)
        self.assertIsNone(self.report()['phases']['attack']['active_including_onset']['first_overlap_200ms'])

    def test_client_phase_includes_onset_partial_and_recovery_without_capture(self):
        for row in self.rows:
            row['receipt_count'] = max(0, row['montages'] - 1)
        last = [row for row in self.rows if row['phase'] == 5][-1]
        last.update(capture_requested=1, frame_delta_ms=500)
        phase = self.report()['phases']['attack']['full_phase']
        self.assertEqual(phase['samples'], 4)
        self.assertEqual(phase['frame_ms']['p95'], 40)
        self.assertEqual(phase['any_remote']['samples'], 3)
        self.assertEqual(phase['any_remote']['gt_ms']['p95'], 32)
        self.assertEqual(phase['any_remote']['gpu_ms']['p95'], 8)

    def test_airborne_on_partial_overlap_is_still_a_ground_failure(self):
        self.rows[17]['non_grounded_attack_montages'] = 1
        with self.assertRaisesRegex(ValueError, 'Non-grounded attack'):
            self.report()
        self.manifest['renderedGroundCombat'] = False
        self.assertEqual(self.report()['phases']['attack']['frame_ms']['samples'], 2)

    def test_invalid_roles_clock_and_missing_overlap(self):
        for key, value in (('authority_actors', 1), ('simulated_actors', 198), ('frame_delta_ms', 'nan'),
                           ('trajectory_metrics_enabled', 0), ('elapsed_s', 0)):
            with self.subTest(key=key):
                old = self.rows[15][key]
                self.rows[15][key] = value
                with self.assertRaises(ValueError):
                    self.report()
                self.rows[15][key] = old
        self.rows[15]['capture_requested'] = 1
        with self.assertRaises(ValueError):
            self.report()

    def test_server_and_provenance_fail_closed(self):
        for section, key in ((self.verification, 'passed'), (self.verification, 'serverModeVerified'),
                             (self.verification['renderedValidation'], 'assetsUnchanged'),
                             (self.verification['renderedValidation'], 'sourceUnchanged')):
            section[key] = False
            with self.assertRaises(ValueError):
                self.report()
            section[key] = True


if __name__ == '__main__':
    unittest.main()
