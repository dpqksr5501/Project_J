"""Exercise equipment staging without a game process or licensed pose files."""
import runpy
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
    from scipy.spatial.transform import Rotation as R
except ModuleNotFoundError:
    np = None


@unittest.skipIf(np is None, 'The motion baker needs NumPy and SciPy')
class WeaponTransitionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        authoring = Path(__file__).resolve().parents[1] / 'Authoring'
        sys.path.insert(0, str(authoring))
        try:
            cls.bake = runpy.run_path(str(authoring / 'Bake-CalistaMotions.py'))
        finally:
            sys.path.pop(0)

    def setUp(self):
        names = ('root', 'pelvis', 'spine_05', 'head', 'foot_r', 'ik_hand_r',
                 'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r', 'hand_l', 'index_01_l', 'index_01_r')
        self.ix = {b: i for i, b in enumerate(names)}
        self.times = np.linspace(0., 2., 121)
        self.tracks = np.zeros((len(self.times), len(names), 7))
        self.tracks[:, :, -1] = 1.
        self.guard = self.tracks[0].copy()
        self.guard[:, 3:] = -R.from_euler('x', 90., degrees=True).as_quat()

    def stage(self, drawing, contact):
        return self.bake['fit_weapon_arms'](
            self.tracks, self.ix, self.times, contact, drawing, self.guard,
            ramp=self.bake['ramp'], nlerp=self.bake['nlerp'])

    def test_guards_match_in_both_directions_without_moving_the_body(self):
        before = self.tracks.copy()
        for drawing, contact in ((True, .7), (False, 1.06667)):
            with self.subTest(drawing=drawing):
                self.tracks = before.copy()
                weight = self.stage(drawing, contact)
                np.testing.assert_array_equal(self.tracks[:, :6], before[:, :6])
                np.testing.assert_array_equal(self.tracks[:, :, :3], before[:, :, :3])
                i = np.argmin(abs(self.times - contact))
                hand = self.ix['hand_r']
                np.testing.assert_allclose(self.tracks[i, :hand+1], before[i, :hand+1], atol=1e-10)
                end = -1 if drawing else 0
                # Quaternion antipodes describe the same guard orientation.
                dots = (self.tracks[end, 6:, 3:] * self.guard[6:, 3:]).sum(axis=1)
                np.testing.assert_allclose(abs(dots), 1.)
                self.assertEqual(weight[end], 1.)
                self.assertEqual(weight[i], 0.)

    def test_off_hand_waits_while_the_sword_clears_the_shoulder(self):
        # Even a closed fist in the donor should not close on an absent grip.
        self.tracks[1:, self.ix['index_01_l'], 3:] = self.guard[self.ix['index_01_l'], 3:]
        grip = self.stage(True, .7)
        half = np.argmin(abs(self.times - 1.35))
        self.assertEqual(grip[:half+1].max(), 0.)
        self.assertTrue((np.diff(grip) >= 0.).all())
        self.assertEqual(self.tracks[half, self.ix['index_01_l'], 3], 0.)
        wrist = R.from_quat(self.tracks[:, self.ix['hand_r'], 3:]).magnitude()
        self.assertTrue((np.diff(wrist[(self.times >= 1.) & (self.times < 1.95)]) > 0.).all())

    def test_sheathe_releases_the_spare_arm_before_the_primary_hand(self):
        hand = self.ix['hand_l']
        self.tracks[:-1, hand, 3:] = self.guard[hand, 3:]
        self.stage(False, 1.)
        at = np.argmin(abs(self.times - 1.))
        self.assertLess(R.from_quat(self.tracks[at, hand, 3:]).magnitude(), np.radians(20.))
        left, right = self.ix['index_01_l'], self.ix['index_01_r']
        self.assertEqual(self.tracks[at, left, 3], 0.)
        self.assertAlmostEqual(abs(self.tracks[at, right, 3:] @ self.guard[right, 3:]), 1.)
        self.assertEqual(self.tracks[-1, right, 3], 0.)

    def test_no_room_for_the_transfer(self):
        for contact in (0., 1.99):
            with self.assertRaises(ValueError):
                self.stage(True, contact)


if __name__ == '__main__':
    unittest.main()
