"""Verify compatible-skeleton playback using synthetic poses only."""

import runpy
import unittest
from pathlib import Path

try:
    import numpy as np
    from scipy.spatial.transform import Rotation as R
except ModuleNotFoundError:
    np = None


@unittest.skipIf(np is None, 'The motion baker needs NumPy and SciPy')
class CompatibleTracksTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        module = Path(__file__).resolve().parents[1] / 'Authoring' / 'CalistaCompatibleTracks.py'
        cls.encoder = runpy.run_path(str(module))['CompatibleTracks']

    def setUp(self):
        self.parents = {'root': None, 'pelvis': 'root', 'spine': 'pelvis', 'upperarm_r': 'spine',
                        'hand_r': 'upperarm_r', 'ik_hand_gun': 'root', 'ik_hand_l': 'ik_hand_gun'}
        self.rng = np.random.default_rng(53)
        self.poses = {}
        for rig, hip in [('source', [0., 0., 110.]), ('target', [3., 4., 80.])]:
            self.poses[rig] = {}
            for name, parent in self.parents.items():
                offset = hip if name == 'pelvis' else self.rng.normal(size=3).tolist()
                quat = R.from_rotvec(self.rng.normal(size=3)).as_quat().tolist()
                self.poses[rig][name] = (parent, offset + quat)

    def make_encoder(self):
        return self.encoder(self.parents, self.poses, 'source', 'target')

    def components(self, keys):
        rotations = {None: R.identity()}
        for i, (name, parent) in enumerate(self.parents.items()):
            rotations[name] = rotations[parent] * R.from_quat(keys[:, i, 3:])
        return rotations

    def reference(self, rig):
        return np.array([[self.poses[rig][name][1] for name in self.parents]])

    def test_reference_pose_encodes_as_the_source_bind(self):
        encoded = self.reference('target')
        # Animated markers and hip preserve their target offsets, while
        # ordinary bones must carry their source skeleton's rest lengths.
        self.make_encoder().encode(encoded)
        expected = self.reference('source')
        np.testing.assert_allclose(encoded[:, :, 3:], expected[:, :, 3:], atol=1.e-12)
        np.testing.assert_array_equal(encoded[:, 2:5, :3], expected[:, 2:5, :3])

    def test_runtime_round_trip_preserves_component_motion_and_marker_offsets(self):
        desired = self.rng.normal(size=(5, len(self.parents), 7))
        desired[:, :, 3:] /= np.linalg.norm(desired[:, :, 3:], axis=2, keepdims=True)
        stored = desired.copy()
        self.make_encoder().encode(stored)
        source = self.components(self.reference('source'))
        target = self.components(self.reference('target'))
        actual, expected = self.components(stored), self.components(desired)
        for i, (name, parent) in enumerate(self.parents.items()):
            with self.subTest(bone=name):
                # Compare component-space motion relative to each rest pose,
                # independently of how the encoder derives the local mapping.
                lhs = actual[name] * source[name].inv()
                rhs = expected[name] * target[name].inv()
                np.testing.assert_allclose((lhs.inv() * rhs).magnitude(), 0., atol=1.e-12)
                if name in ('root', 'pelvis') or name.startswith('ik_'):
                    restored = (target[parent].inv() * source[parent]).apply(stored[:, i, :3])
                    if name == 'pelvis':
                        restored *= np.sqrt(80.**2 + 5.**2) / 110.
                    np.testing.assert_allclose(restored, desired[:, i, :3], atol=1.e-12)

    def test_incomplete_capture_or_incompatible_hierarchy_stops_the_bake(self):
        self.poses['source']['hand_r'] = ('spine', self.poses['source']['hand_r'][1])
        with self.assertRaisesRegex(ValueError, 'hand_r'):
            self.make_encoder()
        del self.poses['source']
        with self.assertRaisesRegex(ValueError, 'Capture-CalistaContract'):
            self.make_encoder()

    def test_zero_length_hip_does_not_create_invalid_tracks(self):
        self.poses['target']['pelvis'][1][:3] = [0., 0., 0.]
        with self.assertRaisesRegex(ValueError, 'pelvis'):
            self.make_encoder()


if __name__ == '__main__':
    unittest.main()
