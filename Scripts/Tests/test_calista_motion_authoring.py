"""Offline clip provenance and montage timing contracts. No UE or decoded assets."""
import json
import sys
import unittest
from dataclasses import replace
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'Scripts/Authoring'))
try:
    from CalistaMotionPlan import CLIPS, IDLE_POSES, path as source_path
    from CalistaMotionTiming import clip_for, phase_map
finally:
    sys.path.pop(0)

CATALOG = ROOT / 'Docs/Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json'


class CalistaMotionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.records = json.loads(CATALOG.read_text(encoding='utf-8'))
        cls.packages = {entry['role']: package for package, entry in cls.records.items()}

    def test_sequence_sources_and_carry_overlays(self):
        # Only enumerate filenames so this works even with Git LFS pointers.
        content = ROOT / 'Content'
        sequences = (content / 'Anim_Assets/Spellblade').rglob('AS_*.uasset')
        self.assertEqual(set(self.records), {
            '/Game/' + p.relative_to(content).with_suffix('').as_posix() for p in sequences})
        for package, entry in self.records.items():
            with self.subTest(package=package):
                role = entry['role']
                stem = package.rsplit('/', 1)[-1]
                self.assertIn(stem, ('AS_SB_' + role, 'AS_Spellblade_Longblade_' + role))
                clip = clip_for(package)
                self.assertEqual(clip, CLIPS[role])
                self.assertEqual(entry['source'], source_path(clip))
                beats = (clip.start, *clip.contacts, clip.settle, clip.end)
                self.assertTrue(0 <= clip.start < clip.end <= 1)
                self.assertTrue(all(a < b for a, b in zip(beats, beats[1:])))
                self.assertEqual(clip.impact, clip.contacts[0])
                if (role.startswith(('Ready', 'Guard', 'Stance_', 'ArmedIdle')) or
                        role.removeprefix('Direct_') in ('Draw', 'Sheathe')):
                    donor, moment = IDLE_POSES['Guard' if role.startswith('Guard') else 'Ready']
                    self.assertTrue(donor.start <= moment <= donor.end)
                    self.assertEqual(entry['overlay'], source_path(donor))
                else:
                    self.assertNotIn('overlay', entry)

    def test_lmb_and_e_use_distinct_performances(self):
        for stage in range(1, 4):
            with self.subTest(stage=stage):
                prefix = f'Direct_BasicCut{stage:02}'
                basic, = [r for r in self.packages if r.startswith(prefix)]
                lmb = clip_for(self.packages[basic])
                flurry = clip_for(self.packages[f'Direct_Light{stage:02}'])
                self.assertEqual(lmb, CLIPS[f'Light{stage:02}'])
                self.assertEqual(flurry, CLIPS[f'Flurry_{stage}'])
                self.assertNotEqual((lmb.name, lmb.contacts), (flurry.name, flurry.contacts))

    def timeline(self, role, events=(), spans=((0, 0, 1, 1, 1),), duration=1):
        # Capture-CalistaContract records montage start, sequence in/out, rate, loops.
        package = self.packages[role]
        segments = [('Slot', package, *span) for span in spans]
        items = {package: {'length': duration}, 'owner': {'segments': segments, 'nt': events}}
        return package, items, clip_for(package)

    def test_segment_rates_trims_and_paired_blade_contact(self):
        # A sweep sample nearer the hit midpoint must not displace the revealed cut.
        args = self.timeline('Direct_BasicCut01', [
            ('WeaponPresentation', .1, 0, ''),  # belongs to a preceding segment
            ('None', 1, .3, 'AnimNotifyState_MeleeHit'),
            ('EffectContact', 1.15, 0, ''),
            ('CombatPresentationCue', 1.125, .1, ''),
            ('EffectContact', 1.125, 0, ''),
        ], spans=((.25, .125, .5, .5, 1), (1, .5, 1.5, 2, 1)), duration=2)
        clip = args[2]
        seconds, phases = phase_map(*args)
        self.assertTrue(all(a < b for a, b in zip(seconds, seconds[1:])))
        self.assertEqual(phases, sorted(phases))
        knots = dict(zip(seconds, phases))
        self.assertEqual((knots[0], knots[.125]), (clip.start, clip.start))
        self.assertAlmostEqual(knots[.5], clip.start + (clip.impact - clip.start) * .75 / .875)
        self.assertEqual(knots[.75], clip.impact)  # .5 + (1.125 - 1) * 2
        self.assertEqual((knots[1.5], knots[2]), (clip.end, clip.end))

    def test_one_impact_per_damage_interval(self):
        args = self.timeline('Direct_Light01', [
            ('MeleeHit', .5, .3, ''), ('StrikePulse', .51, 0, ''), ('StrikePulse', .64, 0, ''),
            ('MeleeHit', .1, .2, ''), ('GroundStrike', .24, 0, ''),
            ('EffectContact', .2, 0, ''), ('CombatPresentationCue', .2, .1, ''),
        ])
        knots = dict(zip(*phase_map(*args)))
        self.assertEqual((knots[.24], knots[.64]), args[2].contacts)

    def test_trimmed_hold_uses_the_exact_donor_endpoint(self):
        # Re-interpolating the endpoint can overshoot by one ULP. Appending
        # the held phase after the trim would then look like reverse playback.
        package, items, clip = self.timeline('Direct_Light01', duration=2)
        seconds, phases = phase_map(package, items, clip)
        self.assertEqual(seconds[-2:], [1, 2])
        self.assertEqual(phases[-2:], [clip.end, clip.end])

    def test_draw_and_sheathe_sync_to_transfer_not_effects(self):
        for role in ('Direct_Draw', 'Direct_Sheathe'):
            with self.subTest(role=role):
                args = self.timeline(role, [
                    ('EffectContact', .5, 0, ''), ('None', .625, 0, 'AnimNotify_WeaponPresentation')
                ], spans=((.25, 0, 1, 2, 1),))
                self.assertEqual(dict(zip(*phase_map(*args)))[.75], args[2].impact)

    def test_combo_settle_requires_an_ordered_window(self):
        role = next(r for r in self.packages if CLIPS[r].settle_on_combo)
        events = [('MeleeHit', .25, .25, ''), ('ComboWindow', .625, .1, '')]
        package, items, clip = self.timeline(role, events)
        knots = dict(zip(*phase_map(package, items, clip)))
        self.assertEqual((knots[.375], knots[.625]), (clip.impact, clip.settle))
        with self.assertRaises(ValueError):  # monotone clock, reversed donor phase
            phase_map(package, items, replace(clip, settle=clip.start))
        events[-1] = ('ComboWindow', .2, .1, '')
        with self.assertRaises(ValueError):
            phase_map(package, items, clip)

    def test_reject_ambiguous_owners_and_invalid_segments(self):
        package, items, clip = self.timeline('Direct_Light01', [('MeleeHit', .2, .1, '')])
        with self.assertRaises(ValueError):  # second contact missing
            phase_map(package, items, clip)
        items['owner']['nt'].append(('MeleeHit', .6, .1, ''))
        phase_map(package, items, clip)  # valid with just one owner
        items['other'] = items['owner'].copy()
        with self.assertRaises(ValueError):
            phase_map(package, items, clip)
        for span in ((.6, .5, 1, 1, 1), (.5, .4, 1, 1, 1), (.5, .5, 1, 0, 1),
                     (.5, .5, 1, 1, 2), (.5, .5, 1.1, 1, 1)):
            with self.subTest(span=span), self.assertRaises(ValueError):
                phase_map(*self.timeline('Light01', spans=((0, 0, .5, 1, 1), span)))


if __name__ == '__main__':
    unittest.main()
