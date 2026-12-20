"""Fast, source-asset-independent checks. PIE reads back actual equipment and coverage."""
import itertools
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Authoring'))
from CalistaOutfit import FaceIndex, ITEMS, REGIONS, STARTING, faces, partition, skin, slot


class CalistaOutfitTests(unittest.TestCase):
    def test_geometric_match_and_ambiguous_authoring(self):
        tri = ((0, 0, 1), (5, 1, 2), (2, 2, 0))
        index = FaceIndex([('one', tri)])
        for order in itertools.permutations(tri):
            self.assertEqual('one', index.match([(x, y, z+1e-5) for x,y,z in order]))
        self.assertIsNone(index.match((tri[0], tri[0], tri[1])))
        self.assertIsNone(index.match([(x, y, z+.01) for x,y,z in tri]))
        with self.assertRaises(ValueError):
            FaceIndex([('one', tri), ('two', tri)]).match(tri)
        with self.assertRaises(ValueError):
            list(faces(([], [], ['test'])))
        with self.assertRaises(ValueError):
            partition(([], [], []), None, None)

    def test_connected_regions(self):
        self.assertEqual([skin(z) for z in (36, 40, 85, 110, 124)],
                         ['SkinFeet', 'CalfJoint', 'SkinLegs', 'WaistJoint', 'SkinChest'])
        self.assertEqual(len(REGIONS), len({slot(k).lower() for k in REGIONS}))
        for key, (_, style, neighbors) in REGIONS.items():
            self.assertTrue(not style or style in STARTING)
            self.assertTrue(set(neighbors) <= set(REGIONS))
            self.assertTrue(all(not REGIONS[n][2] for n in neighbors))
            self.assertNotIn(key, neighbors)
        self.assertEqual(set(STARTING), {ITEMS[k][0] for k in STARTING})
        self.assertEqual(len(STARTING), len({ITEMS[k][0] for k in STARTING}))

    def test_mixed_wardrobe(self):
        for active in itertools.product((0, 1), repeat=4):
            for back in (None, 'Back', 'HalfMantle'):
                chosen = {k for k, enabled in zip(STARTING[:4], active) if enabled}
                if back:
                    chosen.add(back)
                styles = {ITEMS[k][0] for k in chosen}
                covered = {r for k in chosen for r in ITEMS[k][2]}
                self.assertLessEqual(covered, set(REGIONS))
                shown = {region for region, (_, style, shared) in REGIONS.items()
                         if region not in covered and (not style or style in styles)
                         and not (shared and set(shared) <= covered)}
                for items in [('BaseTop', 'Jacket'), ('BaseBottom', 'Trousers'),
                              ('SkinArms', 'Gauntlets'), ('SkinFeet', 'Boots'),
                              ('SkinChest', 'Jacket'), ('SkinLegs', 'Trousers')]:
                    self.assertEqual(1, len(shown.intersection(items)), chosen)
                self.assertEqual('CloakLeft' in shown, back == 'Back')
                self.assertEqual('CloakRight' in shown, back is not None)
                self.assertEqual('WaistJoint' in shown, not {'Legs', 'Chest'} <= chosen)
                self.assertEqual('CalfJoint' in shown, not {'Legs', 'Feet'} <= chosen)
