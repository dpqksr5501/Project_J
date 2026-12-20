"""Offline slot fit against synthetic, redistributable local tracks."""
import importlib
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
    from scipy.spatial.transform import Rotation
except ModuleNotFoundError:
    np = None


@unittest.skipIf(np is None, 'The offline baker needs NumPy and SciPy')
class CalistaComboFitTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Authoring'))
        try:
            cls.fit = importlib.import_module('CalistaComboFit')
            cls.baker = importlib.import_module('Bake-CalistaMotions')
        finally:
            sys.path.pop(0)

    def setUp(self):
        self.size = len(self.fit.CHAIN)
        self.items = {}
        self.graph = {}
        self.tracks = {}
        for name, speed, pitch in (('out', 1.2, 78.), ('in', 1., -65.)):
            track = np.zeros((101, self.size, 7))
            track[..., -1] = 1.
            track[:, 0, 2] = 101.
            track[:, -1, 3:] = Rotation.from_euler('X', pitch, degrees=True).as_quat()
            self.tracks[name] = track
            self.items[name] = dict(length=1.)
            self.items[name+'_action'] = {
                'nt': [['Hit', .32, .12, 'State_MeleeHit'], ['Hit', .5, .09, 'State_MeleeHit']],
                'segments': [('DefaultSlot', name, 0., 0., .7, 1., 1),
                             ('DefaultSlot', name, .7, .7, 1., 1.5, 1)],
                'blend_in': {'seconds':.15, 'curve':'HERMITE_CUBIC'}}
            self.graph[name+'_action'] = {'rate':speed, 'edges':[], 'starter':False}
        self.graph['out_action']['edges'] = [('in_action', .69, .71)]
        self.tip = np.array([33., 0., -130.])

    def build(self):
        return self.fit.ComboFit(self.graph, self.items, self.tracks.__getitem__,
                                 self.tip, self.baker.interpolate, self.tracks['out'][0])

    def test_switch_uses_target_seconds_and_both_play_rates(self):
        self.tracks['out'][:, 0, 0] = np.arange(101)
        self.tracks['in'][:, 0, 0] = np.arange(101)
        sample = self.build().samples(2, 5)
        # First switch starts at 0.69. After .075 s the outgoing montage
        # reaches .78, which maps to .82 on the accelerated return.
        self.assertAlmostEqual(sample.translation[2, 0, 0], (82.+7.5)/2.)
        self.assertAlmostEqual(sample.translation[7, 0, 0], (85.+7.5)/2.)
        np.testing.assert_allclose(sample.amount[:5, 0, 0], [0., .15625, .5, .84375, 1.])

    def test_fit_uses_an_immutable_guard_and_shares_aliased_routes(self):
        edges = self.graph['out_action']['edges']
        edges += edges
        self.graph['in_action']['starter'] = True
        g = self.build()
        self.assertEqual((len(g.links), len(g.cases)), (1, 2))
        sample = g.samples(1, 9)
        last = g.samples(1, 9, cases=g.cases[-1:])
        self.assertEqual(len(last.amount), 9)
        np.testing.assert_allclose(last.translation, sample.translation[-9:])
        self.assertFalse(sample.out_weight[-9:].any())
        np.testing.assert_allclose(sample.a[-1], self.tracks['out'][0, :, 3:])

    def test_corrects_the_blend_without_touching_strikes(self):
        g = self.build()
        zero = np.zeros((4, self.size, 3))

        def minimum():
            return g.samples(4, 31).pose(zero, g.tip)[0][:, 2].min()

        with self.assertRaisesRegex(ValueError, "blade height"):
            g.verify()
        self.assertLess(minimum(), -20.)
        solved = g.solve()
        self.assertGreater(minimum(), 0.)
        self.assertGreater(g.verify(), 0.)
        for name, q in solved.items():
            np.testing.assert_allclose(q[31:61], self.tracks[name][31:61, :, 3:])
            np.testing.assert_allclose(np.linalg.norm(q, axis=-1), 1., atol=1.e-7)
            np.testing.assert_array_equal(g.tracks[name][..., :3], self.tracks[name][..., :3])

    def test_nearly_opposed_poses_and_negated_quaternions(self):
        self.tracks['out'][:, -1, 3:] = [0., 0., 0., 1.]
        self.tracks['in'][:, -1, 3:] = Rotation.from_euler('Z', np.linspace(170., 287., 101)[:, None], degrees=True).as_quat()
        self.tracks['in'][::2, -1, 3:] *= -1.
        g = self.build()
        g.tip = np.array([100., 0., 0.])

        def inner_dot():
            s = g.samples(1, 21)
            return (s.a*s.b).sum(axis=-1)[4:-4, -1]

        with self.assertRaisesRegex(ValueError, "Rotation flip"):
            g.verify()
        self.assertLess(inner_dot().min()*inner_dot().max(), 0.)
        g.solve()
        self.assertGreater(inner_dot().min()*inner_dot().max(), 0.)
        self.assertGreater(g.verify(), 0.)

    def test_rejects_unknown_slots_and_blend_types(self):
        item = self.items['in_action']
        item['blend_in']['curve'] = 'LINEAR'
        with self.assertRaises(ValueError):
            self.build()
        item['blend_in']['curve'] = 'HERMITE_CUBIC'
        item['segments'][0] = ('UpperBody', *item['segments'][0][1:])
        with self.assertRaises(ValueError):
            self.build()

    def test_fit_derivatives(self):
        rng = np.random.default_rng(93)
        s = self.build().samples(2, 7)
        # Exercise both normalization signs, yaw-only pelvis, twist penalty
        # and off-centre point Jacobians in the same evaluation.
        s.a[:] = Rotation.random(len(s.a)*self.size, random_state=rng).as_quat().reshape(s.a.shape)
        s.b[:] = Rotation.random(len(s.b)*self.size, random_state=rng).as_quat().reshape(s.b.shape)
        s.translation[:] = rng.normal(0., 11., s.translation.shape)
        x = rng.normal(0., .24, (4*self.size*3,))
        _, grad = s.loss(x, self.tip)
        for _ in range(4):
            axis = rng.normal(size=len(x))
            delta = 1.e-6
            plus, _ = s.loss(x+delta*axis, self.tip)
            minus, _ = s.loss(x-delta*axis, self.tip)
            np.testing.assert_allclose((plus-minus)/(2.*delta), grad@axis, rtol=1.e-6, atol=1.e-3)
