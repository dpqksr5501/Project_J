"""Readback criteria use the actual prediction, not a looser angular limit."""
import math
import runpy
import unittest
from pathlib import Path

AUDIT = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'Validation/Audit-SpellbladeSources.py'))
chord = AUDIT['rotation_chord']
explain = AUDIT['round_trip_reason']


class SpellbladeReadbackTests(unittest.TestCase):
    def test_reference_requires_both_component_equality_and_a_real_bind_pose(self):
        c = math.sqrt(.5)
        q = (0., 0., math.sin(math.pi/4 + .00012), math.cos(math.pi/4 + .00012))
        ref = (0., 0., c, c)
        reversed_ref = tuple(-v for v in ref)
        self.assertGreater(chord(q, ref), .0001)
        self.assertEqual(explain(q, reversed_ref, ref, None), 'reference')
        self.assertIsNone(explain(q, (0., 0., c+.00001, c), ref, None))
        self.assertIsNone(explain((0., 0., c+.00011, c), ref, ref, None))

    def test_euler_requires_singularity_and_predicted_key(self):
        ref = (0., 0., 0., 1.)
        q = (0., -math.sin(math.pi/4-.00045), 0., math.cos(math.pi/4-.00045))
        c = math.sqrt(.5)
        pred = (0., -c, 0., c)
        self.assertEqual(explain(q, pred, ref, lambda _: pred), 'euler')
        self.assertIsNone(explain(q, ref, ref, lambda _: pred))
        self.assertIsNone(explain(ref, pred, ref, lambda _: pred))
        self.assertEqual(chord(q, tuple(-v for v in q)), 0.)
