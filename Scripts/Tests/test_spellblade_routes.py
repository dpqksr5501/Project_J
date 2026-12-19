"""Lightweight authoring checks. Run the saved UE asset audit separately with -KitCheck."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Scripts" / "Authoring"))
from SpellbladeRoutes import EXITS, LINKS, MOVES, stride, passage_times, discharge, leg_fold, STRIDES, SEAMS, PASS_THROUGH
from SpellbladeRoutes import input_timing, transition_delay, dodge_unlock


class SpellbladeRoutesTest(unittest.TestCase):
    def test_retreat_wakes(self):
        from SpellbladeRoutes import wants_travel
        by_name={m.name:m for m in MOVES}
        for name in ('Sever','Reflux','HalfMoon','Ebb','Dusk','Backlash','KickMoon','Scatter','Reprise','FinalEdge'):
            m=by_name[name]
            self.assertTrue(wants_travel(m),name)
            self.assertGreater(m.stop,m.start)
            self.assertAlmostEqual(stride(m,m.stop)[0],1.)
        for name in ('Ward','WakeWave','Nightfall','Rift'):
            self.assertFalse(wants_travel(by_name[name]),name)

    def test_lunar_footprints_and_routes(self):
        from LunarGeometry import samples, SAVE, USE, RINGS
        from SpellbladeRoutes import LUNAR, translation
        by_name={m.name:m for m in LUNAR}
        self.assertEqual(sum(bool(m.keys) for m in LUNAR if m.name!='ForkL'),5)
        self.assertEqual(sum(not m.keys for m in LUNAR),10)
        for n,m in by_name.items():
            events=list(samples(m))
            self.assertTrue(0<len(events)<=8)
            self.assertLess(events[-1][0]+.012,m.window,n)
            for t,shapes in events:
                self.assertTrue(0<t and 0<len(shapes)<=16)
                for x,y,ex,ey,r in shapes:
                    self.assertLessEqual(max(x*x+y*y,ex*ex+ey*ey)+144,1800**2)
                    self.assertTrue(0<r<=230)
                    if n in RINGS:
                        mid=(((x+ex)/2)**2+((y+ey)/2)**2)**.5
                        self.assertGreaterEqual(mid-r,RINGS[n][0]-26)
        for name,side in [('Fork',1),('ForkL',-1)]:
            self.assertEqual(translation(by_name[name],.55),(1100.,0.))
            x,y=translation(by_name[name],1.)
            self.assertAlmostEqual(x,1736.)
            self.assertAlmostEqual(y,636.*side)
        self.assertEqual(LINKS['Eclipse']['Secondary'],'Reprise')
        self.assertEqual(LINKS['Eclipse']['Crescent'],'Recall')
        self.assertEqual(USE['Recall'][0],SAVE['Crescent'][0])
        self.assertFalse(USE['Converge'][1]&USE['Traverse'][1])

    def test_anticipation_and_contact_guards(self):
        for name, routes in LINKS.items():
            if routes:
                floor, lead = input_timing(name, .90, 1.)
                self.assertGreaterEqual(floor, .08, name)
                self.assertLess(floor, .90 - lead, name)
        self.assertEqual(input_timing('Kick', .1, 2.)[0], .08)
        self.assertEqual(transition_delay('Finisher', 1., .12, .97), .03)
        self.assertEqual(transition_delay('Flurry_2', 1., .20, 1.04), .052)
        with self.assertRaises(ValueError):
            transition_delay('Light02', 1., .12, 1.03)

    def test_dodge_commitment(self):
        for name in ('Finisher', 'Nightfall'):
            self.assertEqual(dodge_unlock(name, .72), -1.)
        for name in ('ChargeRelease', 'Flurry_4', 'Bash4', 'Twin2', 'GroundGush', 'Rift'):
            self.assertEqual(dodge_unlock(name, .72), .77, name)
        for name in ('Light01', 'Flurry_1', 'Kick', 'QuickSkill'):
            self.assertEqual(dodge_unlock(name, .72), 0., name)

    def test_support_and_flight(self):
        for move in MOVES:
            for side in ('l','r'):
                for start,stop,_,_ in STRIDES.get(move.source,()):
                    self.assertEqual(leg_fold(move,start,side),0.,move.name)
                    self.assertEqual(leg_fold(move,stop,side),0.,move.name)
                samples=[leg_fold(move,i/120.,side) for i in range(240)]
                if move.forward**2+move.right**2<300**2 or move.source=='SprintAttack':
                    self.assertEqual(max(samples),0.,move.name)
                else:
                    self.assertTrue(19.<max(samples)<=26.,move.name)

    def test_release_families(self):
        effects={m.name:discharge(m) for m in MOVES}
        self.assertEqual(set(effects.values()),{'Break','Shear','Surge'})
        self.assertEqual({m for m,fx in effects.items() if fx=='Break'},
                         {'Eclipse','Afterstep','Horizon','Overtake','StarRun','SkyDivide','Fork','ForkL','Traverse'})
        self.assertEqual(effects['Orbit'],'Shear')
        for name in ('Nightfall','Pierce','Reflux'):
            self.assertEqual(effects[name],'Surge')

    def test_step_contacts(self):
        for move in MOVES:
            self.assertEqual(stride(move,move.start),(0.,0.,0.),move.name)
            self.assertEqual(stride(move,move.stop),(1.,0.,0.),move.name)
            poses=[stride(move,i/120.) for i in range(241)]
            self.assertTrue(all(a[0]<=b[0] for a,b in zip(poses,poses[1:])),move.name)
            self.assertTrue(all(0<=p[1]<=14.01 for p in poses))
            if move.source=='SprintAttack':
                self.assertGreater(stride(move,.6)[0]-stride(move,.27)[0],.95)
                samples=list(passage_times(move))
                for i,t in enumerate(samples):
                    self.assertAlmostEqual(stride(move,t)[0],(i+.5)/len(samples),places=4)
                if move.name in PASS_THROUGH:
                    self.assertLessEqual(len(samples),7)
                    self.assertLessEqual(move.forward/len(samples),215.)
            elif move.source=='QuickSkill' and move.forward**2+move.right**2>=300**2:
                self.assertGreater(stride(move,.25)[1],10.)

    def test_bindings_and_tags(self):
        tags = re.findall(r'GameplayTagList=\(Tag="([^"]+)"',
                          (ROOT / "Config" / "DefaultGameplayTags.ini").read_text(encoding="utf-8-sig"))
        self.assertEqual(len({m.name for m in MOVES}), len(MOVES))
        chords = [m.keys for m in MOVES if m.keys]
        self.assertEqual(len(set(chords)), len(chords))
        for m in MOVES:
            required = ["Combo.Spellblade." + m.name, "Attack.Spellblade." + m.name]
            if m.keys:
                required.extend(["Command.Spellblade." + m.name, "InputTag.Skill." + m.keys])
            for tag in required:
                self.assertEqual(tags.count(tag), 1, tag)
        for role in ("Travel", "Discharge"):
            self.assertEqual(tags.count("PresentationCue.Combat." + role), 1)

    def test_reachable_followups_and_motion(self):
        active = {m.name for m in MOVES if m.keys}
        active.update(set(LINKS)-{m.name for m in MOVES})
        for _ in MOVES:
            active.update({dest for source, row in LINKS.items() if source in active for dest in row.values()})
        for m in MOVES:
            self.assertIn(m.name, active)
            self.assertGreater(m.rate, 0)
            self.assertTrue(0 <= m.start < m.stop, m.name)
            if m.window:
                self.assertGreaterEqual(m.window, m.stop, m.name)
            donor = ROOT / "Content/DataAssetSets/AttackDefinition/Spellblade/Longblade"
            self.assertTrue((donor / ("DA_Attack_Spellblade_Longblade_" + m.source + ".uasset")).is_file(), m.source)
        self.assertNotIn("Nightfall", LINKS)
        self.assertNotIn("Afterstep", LINKS["Afterstep"].values())
        self.assertEqual(LINKS["Eclipse"]["Eclipse"], "Afterstep")

    def test_seam_actions(self):
        unique=set()
        for names in SEAMS.values():
            self.assertFalse(unique & names)
            unique.update(names)
        self.assertTrue(PASS_THROUGH <= SEAMS['PASSAGE'])
        for move in MOVES:
            if move.name in SEAMS['PASSAGE']:
                self.assertGreaterEqual(move.forward**2+move.right**2,300**2)
                self.assertLessEqual(move.forward**2+move.right**2,3000**2)
        self.assertNotIn('Nightfall',unique)
        self.assertNotIn('Finisher',unique)
        self.assertEqual(len(MOVES),61)
        self.assertEqual(sum(bool(m.keys) for m in MOVES),30)

    def test_known_nodes_and_late_exits(self):
        # A typo on an original can silently drop its mark even when all
        # generated variants are reachable and have valid donor clips.
        folder = ROOT / "Content/DataAssetSets/AttackDefinition/Spellblade/Longblade"
        prefix = "DA_Attack_Spellblade_Longblade_"
        originals = {p.stem[len(prefix):] for p in folder.glob(prefix+"*.uasset")}
        known = originals | {m.name for m in MOVES}
        for names in SEAMS.values():
            self.assertFalse(names - known)
        self.assertFalse(set(LINKS) - known)
        for row in LINKS.values():
            self.assertFalse(set(row.values()) - known)
        for name,(start,duration) in EXITS.items():
            self.assertIn(name,originals)
            self.assertTrue(LINKS[name] and start>0 and duration>0)

    def test_mark_and_spend_choices(self):
        for start,key,end in [('StarRun','Flurry','StarFall'),('Kick','Secondary','KickMoon'),
                              ('Eclipse','Primary','Sweep'),('HaloR','Secondary','Corona'),
                              ('HaloL','Secondary','Corona'),('SkyDivide','Secondary','RightAttack')]:
            self.assertIn(start,SEAMS['PASSAGE'] | SEAMS['CROSSCUT'])
            self.assertEqual(LINKS[start][key],end)
            self.assertIn(end,SEAMS['DETONATE'])
        self.assertTrue({'Horizon','SkyDivide'}.isdisjoint(PASS_THROUGH))

    def test_chain_aliases(self):
        for name, row in LINKS.items():
            if "Primary" in row:
                self.assertEqual(row["Primary"], row["Flash"], name)
            if "Quick" in row:
                for chord in ("Pursuit", "VeilL", "VeilR"):
                    self.assertIn(chord, row, name)


if __name__ == "__main__":
    unittest.main()
