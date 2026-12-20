"""Offline stance and wind-up invariants. No game assets or engine required."""
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
    from scipy.spatial.transform import Rotation
except ModuleNotFoundError:
    np = None

if np is not None:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Authoring'))
    try:
        from CalistaFootwork import CONTACTS, SEQUENCE_TRAVEL, fit_footwork, sample_contacts
        from CalistaMotionPlan import CLIPS
        from CalistaMotionTiming import approach_phases
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, 'The motion baker needs NumPy and SciPy')
class CalistaFootworkTests(unittest.TestCase):
    def test_pivots_and_landings(self):
        for role, legs in CONTACTS.items():
            self.assertIn(role, CLIPS)
            for steps, side in zip(legs, (-1, 1), strict=True):
                if not steps:
                    continue
                with self.subTest(role=role, side=side):
                    point, *swings = steps
                    for begin, end, dest, height, *_ in swings:
                        contact, lift = sample_contacts(np.linspace(begin, end, 61), steps, side)
                        np.testing.assert_allclose(contact[[0, -1]], [point, dest], atol=1.e-6)
                        np.testing.assert_allclose(lift[[0, 30, -1]], [0, height, 0], atol=1.e-6)
                        if height == 0:
                            np.testing.assert_allclose(contact[:, :2], np.tile(point[:2], (61, 1)))
                        point = dest
        for invalid in ((0., .2, (1, 0, 0, 0), 0), (.2, .2, (0, 0, 0, 0), 7)):
            with self.assertRaises(ValueError):
                sample_contacts(np.arange(4.), ((0, 0, 0, 0), invalid), 1)

    def test_combo_boundary_in_world_space(self):
        for chain in (('Direct_BasicCut01', 'Direct_BasicCut02', 'Direct_BasicCut03Ground'),
                      ('Direct_Light01', 'Direct_Light02', 'Direct_Light03', 'Flurry4Travel',
                       'Flurry4ReturnTravel')):
            for first, second in zip(chain, chain[1:]):
                travel = SEQUENCE_TRAVEL[first][-1][1] if first in SEQUENCE_TRAVEL else 0.
                for before, after in zip(CONTACTS[first], CONTACTS[second], strict=True):
                    with self.subTest(first=first, second=second):
                        next_start = np.array(after[0], dtype=float)
                        next_start[0] += travel
                        np.testing.assert_allclose(before[-1][2], next_start)

    def test_solve_keeps_contact_against_a_moving_hip_and_does_not_own_the_kick(self):
        # A synthetic rig with no donor data, animated in component space.
        ix = {name: i for i, name in enumerate(('thigh_l', 'calf_l', 'foot_l', 'ball_l'))}
        bind = np.zeros((len(ix), 7))
        bind[:, 6] = 1.
        bind[1:3, 0] = 48.
        bind[3, 1] = 16.
        times = np.linspace(.085, .67, 64)
        hip = np.column_stack((np.full_like(times, 17.), 50.*times-24., np.full_like(times, 86.)))
        def pose(name):
            self.assertEqual(name, 'thigh_l')
            return hip, Rotation.identity(len(times))
        solved = {}
        fit_footwork('Kick', times, pose, solved.__setitem__, bind, ix)
        self.assertEqual(set(solved), set(ix))
        end = hip.copy()
        for i, part in enumerate(('thigh_l', 'calf_l', 'foot_l'), 1):
            end += solved[part].apply(bind[i, :3])
        np.testing.assert_allclose(end, np.tile([21., -21., 3.1], (len(times), 1)), atol=1.e-6)

    def test_entrance_rejoins_before_contact_even_on_trimmed_and_retimed_segments(self):
        for role in ('Nightfall', 'Direct_Light03'):
            clip = CLIPS[role]
            times = np.linspace(0., 1., 61)
            phases = np.linspace(clip.start, clip.impact, len(times))
            items = {'owner': {'segments': [('DefaultSlot', 'seq', .25, .1, 1., 1.5, 1)],
                               'nt': [('None', .65, .2, 'AnimNotifyState_MeleeHit')]}}
            result = approach_phases('seq', items, clip, times, phases)
            self.assertAlmostEqual(result[6], clip.lead_from + phases[6] - clip.start)
            self.assertTrue(np.all(np.diff(result) >= 0))
            np.testing.assert_array_equal(result[41:], phases[41:])
            items['owner']['nt'].clear()
            with self.assertRaises(ValueError):
                approach_phases('seq', items, clip, times, phases)


if __name__ == '__main__':
    unittest.main()
