"""Check combat content paths even in a pointer-only Git LFS checkout."""
from pathlib import Path
import re
import unittest


PROJECT = Path(__file__).resolve().parents[2]
PREFIX = "/Game/Effects/ProjectJ/Combat/"
COMBAT = PROJECT / "Content" / PREFIX.removeprefix("/Game/")


class CombatEffectPathsTest(unittest.TestCase):
    def test_owned_folders_and_flat_mesh_imports(self):
        paths = [p.relative_to(COMBAT) for p in COMBAT.rglob("*.uasset")]
        owners = {p.parts[0] for p in paths}
        self.assertTrue({"Shared", "Greatsword", "Spellblade"} <= owners)
        for p in paths:
            with self.subTest(path=p):
                self.assertGreaterEqual(len(p.parts), 3)
                if p.stem.startswith("SM_"):
                    self.assertEqual(p.parent.name, "Meshes")
                if p.stem.startswith(("SM_Eclipse", "SM_Lunar_", "NS_Eclipse", "NS_Spellblade")):
                    self.assertEqual(p.parts[0], "Spellblade")
                if p.stem.startswith(("SM_GS_", "NS_GS_")):
                    self.assertEqual(p.parts[0], "Greatsword")

    def test_configured_resources_are_present_and_cooked(self):
        game = (PROJECT / "Config/DefaultGame.ini").read_text(encoding="utf-8-sig")
        cook = re.findall(r'^\+DirectoriesToAlwaysCook=\(Path="([^"]+)"\)', game, re.M)
        objects = re.findall(r'^(\w+)=(' + re.escape(PREFIX) + r'[^.\s]+)\.(\w+)', game, re.M)
        required = {"Imprint", "SeamImprint", "SeamBurst", "TravelMaterial", "EchoMaterial", "Energy", "Fragments", "Wake"}
        self.assertFalse(required.difference(key for key, _, _ in objects))
        for _, package, name in objects:
            with self.subTest(package=package):
                path = COMBAT / package.removeprefix(PREFIX)
                self.assertEqual(path.name, name)
                self.assertTrue(path.with_suffix(".uasset").is_file())
                self.assertTrue(any(package.startswith(d + "/") for d in cook))

    def test_shared_trails_and_budget(self):
        for path in ("Trails/NS_CombatTrail", "Trails/NET_CombatTrail",
                     "Scalability/NET_CombatSupport", "Textures/T_SpellbladeDodgeWakeBreakup"):
            with self.subTest(path=path):
                self.assertTrue((COMBAT / "Shared" / path).with_suffix(".uasset").is_file())
