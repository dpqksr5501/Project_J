"""Lightweight authoring checks. Run the saved UE asset audit separately with -KitCheck."""
import math
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Scripts" / "Authoring"))
from SpellbladeRoutes import EXITS, LINKS, MOVES, stride, passage_times, discharge, leg_fold, STRIDES, SEAMS, PASS_THROUGH
from SpellbladeMobility import MOTION, CARDINAL_DASH, table
from SpellbladeRoutes import RECAST_NAMES, CARDINAL, input_timing, transition_delay, dodge_unlock


class SpellbladeRoutesTest(unittest.TestCase):
    def test_retreat_wakes(self):
        from SpellbladeRoutes import wants_travel
        by_name={m.name:m for m in MOVES}
        for name in ('Sever','Reflux','HalfMoon','Ebb','Dusk','Backlash','KickMoon','Scatter','Reprise','FinalEdge'):
            m=by_name[name]
            self.assertTrue(wants_travel(m),name)
            self.assertGreater(m.stop,m.start)
            self.assertAlmostEqual(stride(m,m.stop)[0],1.)
        for name in ('Ward','Nightfall','Rift'):
            self.assertFalse(wants_travel(by_name[name]),name)

    def test_lunar_footprints_and_routes(self):
        from LunarGeometry import samples, SAVE, USE, SEED_ONLY, DASH
        from SpellbladeRoutes import LUNAR, EXTENDED, translation, STEPS, LUNAR_NAMES
        by_name={m.name:m for m in LUNAR}
        self.assertEqual(sum(bool(m.keys) for m in LUNAR),5)
        self.assertEqual(sum(not m.keys for m in LUNAR),10)
        self.assertEqual(len(EXTENDED),16)
        self.assertEqual(SEED_ONLY,STEPS | {'Ward'})
        self.assertEqual(len(STEPS),7)
        for m in MOVES:
            n=m.name
            if n not in LUNAR_NAMES:continue
            events=list(samples(m))
            self.assertTrue(0<len(events)<=8)
            if m.window:self.assertLess(events[-1][0]+.012,m.window,n)
            for t,shapes in events:
                self.assertTrue(0<t and 0<len(shapes)<=16)
                for x,y,ex,ey,r in shapes:
                    self.assertLessEqual(max(x*x+y*y,ex*ex+ey*ey)+144,1800**2)
                    self.assertTrue(0<r<=230)
            if n in SEED_ONLY:self.assertEqual(len(events),1)
            if n in DASH-SEED_ONLY:
                self.assertEqual(len(events)>1,MOTION[n].passage)
                self.assertEqual(events[-1][0],m.stop)
        self.assertNotIn('ForkL',by_name)
        self.assertEqual(translation(by_name['Fork'],1.),(2600.,0.))
        self.assertEqual(SAVE['Fork'][1],1400.)
        self.assertEqual(translation(by_name['Reverse'],1.),(-1200.,0.))
        self.assertEqual(LINKS['Eclipse']['Secondary'],'Reprise')
        self.assertEqual(LINKS['Eclipse']['Crescent'],'Recall')
        self.assertEqual(USE['Recall'][0],SAVE['Crescent'][0])
        self.assertFalse(USE['Converge'][1]&USE['Traverse'][1])

    def test_passage_policy_and_player_choices(self):
        from SpellbladeRoutes import CROSSINGS, STEPS, translation, LUNAR_NAMES
        from LunarGeometry import release, DASH, SEED_ONLY
        by_name={m.name:m for m in MOVES}
        self.assertEqual({by_name[n].keys for n in STEPS},{'A.Q','D.Q','W.G','S.V','Shift.A.Q','Shift.D.Q',''})
        self.assertTrue({'QuickFollow','ChordLunge','GroundGush'} <= CROSSINGS)
        self.assertTrue(CROSSINGS.isdisjoint(STEPS|{'Pursuit','Pierce','Riposte'}))
        self.assertTrue(SEED_ONLY.isdisjoint(set.union(*SEAMS.values())))
        for n in CROSSINGS:
            end=translation(by_name[n],1.)
            self.assertGreaterEqual(math.hypot(*end),300)
            self.assertLessEqual(math.hypot(*end),3400)
        for n in LUNAR_NAMES:
            m=by_name[n]
            if m.window:self.assertLess(release(m),m.window)
            if n in DASH and n not in STEPS:
                self.assertGreaterEqual(stride(m,release(m))[0],.69)
        self.assertEqual(LINKS['Crescent']['Quick'],'Refract')
        self.assertEqual(LINKS['Refract']['Quick'],'ThirdFlash')
        self.assertEqual(LINKS['Ward']['Primary'],'Riposte')
        self.assertNotIn('Riposte',{m.name for m in MOVES if m.keys})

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

    def _check_effect_lods(self, build):
        previous=1025
        for lod in range(3):
            vertices,faces=build(lod)
            self.assertTrue(0<len(faces)//3<previous)
            previous=len(faces)//3
            self.assertEqual(len(faces)%3,0)
            self.assertEqual({i for (i,) in faces},set(range(len(vertices))))
            for i in range(0,len(faces),3):
                # A triangle must never interpolate between shader families.
                self.assertEqual(len({int(vertices[k][0]) for (k,) in faces[i:i+3]}),1)
            for u,v,point in vertices:
                self.assertTrue(0<=v<=1 and all(math.isfinite(x) for x in point))

    def test_contact_accents_and_lance_coverage(self):
        from LunarStroke import CONTACT_SIZE, LANCES, impact_geometry
        from SpellbladeRoutes import LUNAR_NAMES
        # The other thrusts are painted directly along sampled blade tracks.
        self.assertEqual(set(LANCES), {n for n in LUNAR_NAMES if MOTION[n].shape=='관통'})
        self.assertEqual(len(set(LANCES.values())),len(LANCES))
        self._check_effect_lods(lambda lod: impact_geometry('whorl',229.5,lod))
        for shape,radius in CONTACT_SIZE.items():
            with self.subTest(shape=shape):
                self._check_effect_lods(lambda lod: impact_geometry(shape,radius,lod))
                for lod in range(3):
                    vertices,_ = impact_geometry(shape,radius,lod)
                    # Only independent chips and ink. Never a connected blade lane.
                    self.assertTrue(all(u>=8. for u,v,p in vertices))
                    self.assertTrue(any(u>=32. for u,v,p in vertices))
        with self.assertRaises(ValueError):
            impact_geometry('unknown',200,0)

    def test_presentation_geometry(self):
        from LunarStroke import geometry
        from LunarGeometry import release, DASH
        from SpellbladeRoutes import LUNAR_NAMES, STEPS
        for move in MOVES:
            if move.name not in LUNAR_NAMES or move.name in STEPS:continue
            with self.subTest(move=move.name):
                if move.name in DASH:
                    remaining=math.hypot(move.forward,move.right)*(1-stride(move,release(move))[0])
                    self.assertLessEqual(remaining,78.01)
                self._check_effect_lods(lambda lod: geometry(move,lod))
                for lod in range(3):
                    vertices,_ = geometry(move,lod)
                    self.assertEqual(any(u<8. for u,v,p in vertices),MOTION[move.name].uses_blade)

    def test_ground_variants_share_one_projection(self):
        from EclipseImpact import GROUND, geometry, charge_geometry
        shapes={row.shape for row in GROUND.values()}
        self.assertEqual(len(shapes),4)
        self.assertEqual({GROUND[n].distance for n in ('GroundGush','Hammer')},{25.})
        for name in sorted(shapes | {'Gather'}):
            vertices,faces=charge_geometry() if name=='Gather' else geometry(name)
            self.assertEqual(len(faces)%3,0)
            self.assertTrue(0<len(faces)//3<=1024)
            self.assertEqual({i for (i,) in faces},set(range(len(vertices))))
            self.assertEqual(len({int(v/2.) for u,v,p in vertices}),1)
            for i in range(0,len(faces),3):
                self.assertEqual(len({int(vertices[k][0]) for (k,) in faces[i:i+3]}),1)
            for u,v,p in vertices:
                self.assertTrue(0<=u<128. and 0<=v%2.<=1. and all(math.isfinite(x) for x in p))
                if name!='Gather':self.assertGreaterEqual(p[-1],2.)

    def test_ground_sweeps_have_raised_crests(self):
        from EclipseImpact import GROUND, geometry
        for shape in {row.shape for row in GROUND.values()}:
            vertices, _ = geometry(shape)
            for lane in range(4, 7):
                with self.subTest(shape=shape, lane=lane):
                    sections = {}
                    for u, v, (_, _, z) in vertices:
                        if int(u) == lane:
                            sections.setdefault(u, {})[v % 2.] = z
                    self.assertGreater(len(sections), 2)
                    self.assertTrue(all(set(s) == {0., .5, 1.} for s in sections.values()))
                    # A wide flat quad with a painted stripe has zero relief.
                    relief = [s[.5] - (s[0.] + s[1.]) * .5 for s in sections.values()]
                    self.assertGreater(max(relief), 8.)

    def test_nightfall_impact_keeps_caster_clear(self):
        from EclipseImpact import GROUND, geometry
        strike = GROUND['Nightfall']
        self.assertEqual([key for key, row in GROUND.items() if row.shape == strike.shape], ['Nightfall'])
        vertices, _ = geometry(strike.shape)
        # The bright planes must stay forward of the final 1.15 m step.
        front = [strike.distance + p[0]*strike.scale for u, _, p in vertices if 4 <= u < 10]
        self.assertGreater(min(front), 115.)
        self.assertEqual({int(u) for u, _, _ in vertices if 7 <= u < 10}, {7, 8, 9})
        # Only the Ruin material decodes these delayed spark patches.
        for shape in {row.shape for row in GROUND.values()}:
            points, _ = geometry(shape)
            patches = [int(u) for u, _, _ in points if 100. <= u < 124.]
            self.assertEqual(patches, [i for i in range(100, 124) for _ in range(4)]
                             if shape == strike.shape else [])
            imprint = [p for u, _, p in points if 124. <= u < 125.]
            self.assertEqual(len(imprint), 48 if shape == strike.shape else 0)
            self.assertTrue(all(z == 4. for x, y, z in imprint))

    def test_release_families(self):
        from EclipseRelease import PROFILES
        effects={m.name:discharge(m) for m in MOVES}
        self.assertEqual(set(effects.values()),{'Break','Shear','Surge','Cut','Fault','Anvil'} | set(PROFILES))
        self.assertEqual({m for m,fx in effects.items() if fx in ('Fault','Anvil')},{'GroundGush','Hammer'})
        self.assertEqual({m for m,fx in effects.items() if fx=='Break'},
                         {'Eclipse','Overtake','BlackSun','Rupture'})
        self.assertEqual(effects['Orbit'],'Shear')
        self.assertEqual(effects['Nightfall'],'Surge')
        self.assertEqual(effects['Reflux'],'Backcut')
        self.assertEqual(effects['FootL'],'Cut')
        self.assertEqual(effects['RakeL'],'SweepLeft')
        self.assertEqual(effects['RailR'],'SweepRight')
        self.assertEqual(effects['Fade'],'Backcut')
        self.assertTrue(all(effects[n] not in PROFILES for n in MOTION if MOTION[n].contact=='이동'))
        self.assertEqual(effects['Pierce'],'Pierce')
        self.assertEqual(effects['SkyDivide'],'Dive')
        self.assertEqual(effects['Horizon'],'Rush')
        self.assertEqual(effects['StarFall'],'Rend')

    def test_directional_fronts(self):
        from EclipseRelease import PROFILES, geometry
        for move in MOVES:
            shape=discharge(move)
            if shape in ('SweepLeft','SweepRight'):
                self.assertEqual(move.forward,0)
                self.assertGreaterEqual(abs(move.right),1200)
                self.assertEqual(move.right<0,shape=='SweepLeft')
            elif shape=='Backcut':
                self.assertLessEqual(move.forward,-900)
                self.assertEqual(move.right,0)
            elif shape in PROFILES:
                self.assertGreater(move.forward,0)
                self.assertEqual(move.right,0)
        for lod in range(3):
            left,lfaces=geometry('SweepLeft',lod)
            right,rfaces=geometry('SweepRight',lod)
            self.assertEqual(lfaces,rfaces)
            self.assertEqual([(u,v,[x,-y,z]) for u,v,(x,y,z) in left],right)
        for shape,profile in PROFILES.items():
            self.assertTrue(0.<profile.radius<=400.)
            self.assertLessEqual(profile.sparks+36,105)
            previous=1025
            for level in range(3):
                vertices,faces=geometry(shape,level)
                self.assertTrue(0<len(faces)//3<previous)
                previous=len(faces)//3
                self.assertEqual(len(faces)%3,0)
                self.assertEqual({i for (i,) in faces},set(range(len(vertices))))
                for i in range(0,len(faces),3):
                    self.assertEqual(len({int(vertices[k][0]) for (k,) in faces[i:i+3]}),1)
                for u,v,point in vertices:
                    self.assertTrue(0<=v<=1 and 0<=u<128)
                    self.assertTrue(all(math.isfinite(x) for x in point))
        from EclipseImpact import GROUND,geometry
        crown=GROUND['Finisher']
        near_x=min(p[0] for u,v,p in geometry(crown.shape)[0] if 4.<=u<7.)
        # Camera-side lip must not span the caster at full scale.
        self.assertGreater(crown.distance+near_x*crown.scale,155.)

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
                    self.assertEqual(len(samples),min(7,math.ceil(move.forward/215.)))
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
        active = {n for n,row in MOTION.items() if row.keys}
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
        self.assertTrue(all(MOTION[n].passage for n in PASS_THROUGH))
        for move in MOVES:
            if move.name in SEAMS['PASSAGE']:
                self.assertGreaterEqual(move.forward**2+move.right**2,300**2)
                self.assertLessEqual(move.forward**2+move.right**2,3400**2)
        self.assertNotIn('Nightfall',unique)
        self.assertNotIn('Finisher',unique)
        self.assertEqual(len(MOVES),115)
        self.assertEqual(sum(bool(m.keys) for m in MOVES),43)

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

    def test_cardinal_motion_contract(self):
        from SpellbladeRoutes import translation, LUNAR_NAMES, STEPS
        from LunarGeometry import samples, sweeps
        self.assertEqual(len(MOTION),137)
        self.assertEqual(sum(bool(r.keys) for r in MOTION.values()),62)
        self.assertEqual(len(list(table('SpellbladeMobilityLinks'))),296)
        self.assertEqual(len(CARDINAL),32)
        for node in CARDINAL_DASH:
            self.assertEqual(CARDINAL_DASH.intersection(LINKS[node]),CARDINAL_DASH-{node})
        self.assertEqual(sum(r.cm for n,r in MOTION.items() if n in CARDINAL_DASH),8500)
        self.assertEqual(sum(r.offset[0] for n,r in MOTION.items() if n in CARDINAL_DASH),700)
        self.assertEqual(sum(r.offset[1] for n,r in MOTION.items() if n in CARDINAL_DASH),0)
        self.assertEqual(sum(r.get('HookL')=='FootL' for r in LINKS.values()),15)
        self.assertEqual(sum(r.get('HookR')=='FootR' for r in LINKS.values()),15)
        self.assertNotIn('ForkL',LINKS)
        for name in ('Light02','WakeWave','Dusk'):
            self.assertEqual((LINKS[name]['DrawL'],LINKS[name]['DrawR']),('DrawL','DrawR'))
        for move in MOVES:
            n=move.name
            path=[translation(move,t/60) for t in range(61)]
            self.assertTrue(all(x*y==0 for x,y in path),n)
            self.assertEqual(path[-1],MOTION[n].offset,n)
            if n in LUNAR_NAMES:
                contacts=list(samples(move))
                self.assertEqual(sweeps(move,0),n in STEPS or n=='Ward')
                if MOTION[n].passage:
                    self.assertTrue(sweeps(move,1))
                    self.assertLess(contacts[-2][0],contacts[-1][0])
        attacks=[r for n,r in MOTION.items() if n not in STEPS and r.cm>=300]
        self.assertEqual((len(attacks),sum(r.passage for r in attacks)),(99,91))
        self.assertEqual([sum(r.cm>=cm for r in attacks) for cm in (1000,1500,2000,3000)],[78,45,19,3])

    def test_mark_and_spend_choices(self):
        for start,key,end in [('StarRun','Flurry','StarFall'),('Kick','Secondary','KickMoon'),
                              ('Eclipse','Primary','Sweep'),('HaloR','Secondary','Corona'),
                              ('HaloL','Secondary','Corona'),('SkyDivide','Secondary','RightAttack')]:
            self.assertIn(start,SEAMS['PASSAGE'] | SEAMS['CROSSCUT'])
            self.assertEqual(LINKS[start][key],end)
            self.assertIn(end,SEAMS['DETONATE'])
        self.assertIn('Horizon',PASS_THROUGH)
        self.assertNotIn('SkyDivide',PASS_THROUGH)

    def test_chain_aliases(self):
        # Original Shift aliases coexist with new, explicit directional edges.
        for name, row in LINKS.items():
            if name in {m.name for m in CARDINAL} or name=='GroundGush': continue
            if "Primary" in row:
                self.assertEqual(row["Primary"], row["Flash"], name)
            if "Quick" in row:
                for chord in ("Pursuit", "VeilL", "VeilR"):
                    self.assertIn(chord, row, name)


if __name__ == "__main__":
    unittest.main()
