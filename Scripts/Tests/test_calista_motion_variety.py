"""Check the authored performance choices without loading licensed source data.

These checks cover the route table. The saved kit, socket traces and visible
poses still need the editor checks, including the original montage links.
"""
from itertools import combinations
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Authoring'))
try:
    from CalistaMotionPlan import CLIPS, _SOURCES, _cut
    from SpellbladeRoutes import LINKS, MOTION, MOVES
finally:
    sys.path.pop(0)


def shared_contact(a, b):
    # Changing the entry/exit or nudging a fractional frame does not make a
    # new strike. Compare both directions so a double cut also catches a
    # single cut reusing its first or last beat. Ignore the recovery tails.
    return (a.name == b.name
            and any(a.start < beat < a.settle for beat in b.contacts)
            and any(b.start < beat < b.settle for beat in a.contacts))


class CalistaMotionVarietyTests(unittest.TestCase):
    def test_sources_and_fractional_cuts(self):
        stems = [stem for _, stem, _ in _SOURCES.values()]
        self.assertEqual(len(stems), len(set(stems)))
        self.assertEqual(set(stems), {clip.name for clip in CLIPS.values()})
        with self.assertRaises(ValueError):
            _cut(next(iter(_SOURCES)), 0, float('nan'), 2, 3, True, 'invalid contact')

    def test_route_hits_survive_reassignment(self):
        for move in MOVES:
            with self.subTest(move=move.name):
                self.assertEqual(len(CLIPS[move.name].contacts), len(CLIPS[move.source].contacts))

    def test_continuous_performances_keep_their_seams(self):
        # First pair of cuts hands off at the settle mark, the last strike
        # switches segments at its exact end before returning to guard.
        first, second = CLIPS['Flurry_1'], CLIPS['Flurry_2']
        self.assertEqual((first.name, first.settle), (second.name, second.start))
        self.assertEqual(len(first.contacts), 2)
        self.assertEqual(len(second.contacts), 2)
        self.assertFalse(shared_contact(first, second))
        strike, recovery = CLIPS['Flurry4Travel'], CLIPS['Flurry4ReturnTravel']
        self.assertEqual((strike.name, strike.end), (recovery.name, recovery.start))

    def test_followups_do_not_replay_the_previous_contact(self):
        for current, options in LINKS.items():
            for target in set(options.values()):
                self.assertFalse(shared_contact(CLIPS[current], CLIPS[target]), (current, target))

    def test_choices_with_the_same_combat_role_have_distinct_cuts(self):
        # Reuse across a different contact type, travel axis or attack shape
        # is intentional. Compare only alternatives competing for one role.
        starts = {name for name, move in MOTION.items() if move.keys}
        choices = {'starts': starts, **{k: set(v.values()) for k, v in LINKS.items()}}
        for origin, options in choices.items():
            for a, b in combinations(sorted(options), 2):
                left, right = MOTION[a], MOTION[b]
                if (left.shape, left.axis, left.contact) == (right.shape, right.axis, right.contact):
                    self.assertFalse(shared_contact(CLIPS[a], CLIPS[b]), (origin, a, b))


if __name__ == '__main__':
    unittest.main()
