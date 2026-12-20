"""Authoring paths and editor report relationships, including pointer-only checkouts."""
import json
from pathlib import Path
import runpy
import unittest

ROOT = Path(__file__).resolve().parents[2]
audit = runpy.run_path(str(ROOT / 'Scripts/Audit/Check-SpellbladePackages.py'))
pkg = audit['pkg']


class SpellbladePackagesTests(unittest.TestCase):
    def test_deployed_package_paths(self):
        catalog = json.loads(audit['CATALOG'].read_text(encoding='utf-8-sig'))
        audit['check'](catalog)
        self.assertIn(pkg.STANCE_READY, catalog)

    def test_same_role_different_packages_are_preserved(self):
        variant = pkg.ART_SEQUENCE + 'Bash1'
        base = pkg.SEQUENCES + '/DirectBody/Expansion/' + pkg.LONG_NAME + 'Bash1'
        paths = [variant, base]
        pkg.check_track_targets(paths)
        catalog = {p: {'role': pkg.sequence_role(p), 'sha256': p} for p in paths}
        self.assertEqual(audit['repeated'](catalog, 'role'), {'Bash1': sorted(paths)})
        self.assertFalse(audit['repeated'](catalog, 'sha256'))
        catalog[base]['sha256'] = catalog[variant]['sha256']
        self.assertEqual(list(audit['repeated'](catalog, 'sha256').values()), [sorted(paths)])
        self.assertEqual(pkg.sequence_role(variant + '.AS_SB_Bash1'), 'Bash1')

    def test_flat_bake_collision_is_case_insensitive(self):
        with self.assertRaisesRegex(ValueError, 'Conflicting track'):
            pkg.check_track_targets([pkg.SEQUENCES + '/Melee/' + pkg.LONG_NAME + 'Base',
                                     pkg.SEQUENCES + '/DirectBody/Melee/' + pkg.LONG_NAME + 'BASE'])

    def test_reject_outside_or_unexpected_write_targets(self):
        for target in ('/Game/Characters/Mannequins/Animations/' + pkg.LONG_NAME + 'Idle',
                       pkg.SEQUENCES + 'Old/' + pkg.LONG_NAME + 'Idle',
                       pkg.SEQUENCES + '/../Shared/' + pkg.LONG_NAME + 'Idle',
                       pkg.SEQUENCES + '/Study/AS_SB_Bash1',
                       pkg.ART_SEQUENCE + 'Bash1.AS_SB_Bash1'):
            with self.subTest(target=target), self.assertRaises(ValueError):
                pkg.check_track_targets([target])

    def test_every_arts_segment_must_use_its_own_baked_clip(self):
        expected = audit['expected_paths']('Bash1', True)
        montage = expected['montage']
        clip, = expected['sequences']
        other = pkg.SEQUENCES + '/DirectBody/Expansion/' + pkg.LONG_NAME + 'Bash1'
        report = {clip: {'frames': 60}, other: {'frames': 60},
                  montage: {'frames': None, 'segments': [['Slot', clip], ['Slot', clip]]}}
        self.assertEqual(pkg.check_contract(report), {clip, other})
        report[montage]['segments'][1][1] = other
        with self.assertRaisesRegex(ValueError, 'expected'):
            pkg.check_contract(report)
        with self.assertRaisesRegex(ValueError, 'attack'):
            audit['check_bindings']('Bash1', expected, dict(expected, attack=pkg.LONG_ATTACK + 'Bash1'),
                                    {clip: {}}, None)

    def test_report_keeps_separate_recovery_in_playback_order(self):
        expected = audit['expected_paths']('Finish', False)
        paths = [pkg.SEQUENCES + '/Melee/' + pkg.LONG_NAME + name for name in ('Attack', 'Recovery')]
        clips = {p: {'frames': 30} for p in paths}
        montage = pkg.MONTAGES + '/Authored/AM_Finish'
        segments = [['Slot', paths[i]] for i in (0, 0, 1)]
        contract = {**clips, montage: {'frames': None, 'segments': segments}}
        self.assertEqual(pkg.check_contract(contract), set(clips))
        for observed in (paths, paths[:1], paths[::-1]):
            row = dict(expected, montage=montage, sequences=observed)
            if observed == paths:
                audit['check_bindings']('Finish', expected, row, clips, contract)
            else:
                with self.assertRaisesRegex(ValueError, 'captured'):
                    audit['check_bindings']('Finish', expected, row, clips, contract)


if __name__ == '__main__':
    unittest.main()
