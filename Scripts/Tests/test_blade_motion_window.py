"""Weapon visibility timing. Only the final integration test needs local bake inputs."""
import importlib.util
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
AUTHORING = str(ROOT / 'Scripts/Authoring')
sys.path.insert(0, AUTHORING)
try:
    from BladeMotionWindow import HZ, _phase, _window, arriving_stroke, authored_window, build_windows
    from LunarGeometry import SEED_ONLY, release
    from SpellbladeMobility import MOTION
    from SpellbladeRoutes import LUNAR_NAMES, MOVES, Move, stride
finally:
    sys.path.pop(0)


def visible(times):
    return [180.] * len(times)


class BladeWindowTests(unittest.TestCase):
    cut = Move('Void', 'Twin1', '', .05, .5, 1.2)
    thrust = Move('Pierce', 'QuickFollow', '', .05, .5, 1.2)

    def test_release_is_a_floor_and_thrust_stops_early(self):
        self.assertEqual(_window(self.cut, .15, 1., visible), (.4, .59))
        self.assertEqual(_window(self.thrust, .15, 1., visible), (.38, .55))
        self.assertEqual(_window(self.thrust, .4466666667, .54, visible), (.446667, .54))

    def test_visible_pass_does_not_bridge_a_turn_behind_the_body(self):
        def turns(times):
            return [-10. if .04 < abs(t - .5) < .06 else 120. for t in times]

        start, end = _window(self.cut, .3, 1., turns)
        self.assertAlmostEqual(start, .5 - 4 / HZ, delta=1.e-6)
        self.assertAlmostEqual(end, .5 + 4 / HZ, delta=1.e-6)

    def test_bad_data_or_subframe_flash_must_not_widen_into_preparation(self):
        for forward in (lambda t: [-1.] * len(t), lambda t: [float('nan')] * len(t),
                        lambda t: [1. if abs(x - .5) < .018 else -1. for x in t]):
            with self.subTest(forward=forward), self.assertRaises(ValueError):
                _window(self.cut, .3, 1., forward)

    def test_cropped_and_retimed_segments_keep_montage_clock(self):
        parts = [('DefaultSlot', 'clip', 0., .05, .45, 1., 1),
                 ('DefaultSlot', 'clip', .4, .45, .85, 2., 1)]
        self.assertAlmostEqual(_phase(parts, 'clip', 2., .3), .175)
        self.assertAlmostEqual(_phase(parts, 'clip', 2., .5), .325)
        for path, at in [('clip', .71), ('other', .45)]:
            with self.assertRaises(ValueError):
                _phase(parts, path, 2., at)

    def test_actual_lunar_targets_exclude_body_strikes_and_pure_steps(self):
        for name in ('Kick', 'ShortDash', 'Sheath', 'Ward'):
            self.assertFalse(MOTION[name].uses_blade, name)
        self.assertTrue(MOTION['KickMoon'].uses_blade)
        self.assertTrue(MOTION['Pierce'].uses_blade)
        self.assertTrue({'Ward', 'Glide', 'MistIn', 'MistOut'} <= SEED_ONLY)

    def test_single_arrival_has_a_stable_first_sample_without_changing_the_hit(self):
        moves = {move.name: move for move in MOVES}
        for name,begin,end,contact in (('Ebb', .45, .70, .52238), ('Sever', .45, .70, .52238),
                                       ('Horizon', .57, .86, .73223), ('Reprise', .47, .91, .74189)):
            with self.subTest(move=name):
                move = moves[name]
                start = arriving_stroke(move,begin,end)
                self.assertTrue(begin < start <= contact < end)
                self.assertGreaterEqual((end-start)/move.rate,1/30)
                pos = lambda t: MOTION[name].cm * stride(move,t)[0]
                self.assertLessEqual(pos(end)-pos(start),78.)
                self.assertLessEqual(pos(start)-pos(start-move.rate/30),90.)
        self.assertIsNone(arriving_stroke(moves['ShortDash'], .15, .48))
        self.assertIsNone(arriving_stroke(moves['Ebb'], .55, .70))

    def test_published_windows_are_keyed_by_sequence_and_limited_to_sword_contacts(self):
        for move in MOVES:
            if move.name in LUNAR_NAMES:
                with self.subTest(move=move.name):
                    self.assertEqual(bool(authored_window(move)), MOTION[move.name].uses_blade)

    @unittest.skipUnless((ROOT / 'Saved/CalistaTracks/index.json').exists()
                         and (ROOT / 'Saved/CalistaStudy.json').exists()
                         and importlib.util.find_spec('numpy') and importlib.util.find_spec('scipy'),
                         'Requires local Calista capture and the motion bake environment')
    def test_baked_windows_cover_each_moving_or_planted_strike(self):
        sys.path.insert(0, AUTHORING)
        try:
            windows = build_windows(ROOT)
        finally:
            sys.path.pop(0)
        expected = {n for n in LUNAR_NAMES - SEED_ONLY if MOTION[n].uses_blade}
        self.assertEqual(set(windows), expected)
        moves = {m.name: m for m in MOVES}
        for name, (start, end) in windows.items():
            with self.subTest(name=name):
                move = moves[name]
                self.assertEqual(authored_window(move), (start, end))
                self.assertGreaterEqual(start, release(move))
                self.assertLess(start, move.stop)
                self.assertGreater(end, move.stop)
                self.assertGreaterEqual((end - start) / move.rate, 1 / 30)


if __name__ == '__main__':
    unittest.main()
