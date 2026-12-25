"""Offline checks for decorative geometry on the live combat meshes."""
import json
import math
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1] / "Authoring"
sys.path.insert(0, str(HERE))
from BladeArcGuide import cross, crescent_vertices, detail_cards, smoke_strip
from CombatEffectLOD import strips
from SpellbladeBasics import PRIMARY, DONOR, SHARED, OVERRIDES, painting
from SpellbladeRoutes import MOVES
from EclipseBrush import style_for, stroke, BREADTH, FANS, fan_for, fan_stations, fringe, ink_weight
from GreatswordBursts import SURFACES, draw, recipes, PATHS, blade_turn, RINGS


class CombatSurfaceTests(unittest.TestCase):
    def test_grazing_faces_keep_the_strike_and_taper(self):
        from SpellbladeBasics import sweep
        # Compare the actual pairs to their unbanked donors. Moving the
        # midpoint would move the scattering origins too.
        def strands():
            points = []
            sweep(points, [], 36, "lead")
            return [p for _, _, p in points]

        with patch("SpellbladeBasics.strand_roll", lambda roll, *_: roll):
            donor = strands()
        live = strands()
        changes = []
        for j in range(0, len(live), 2):
            for k in range(3):
                self.assertAlmostEqual(live[j][k]+live[j+1][k], donor[j][k]+donor[j+1][k])
            delta = math.dist(live[j], donor[j])
            if j//2 % 37 in (0, 36):
                self.assertAlmostEqual(delta, 0.)
            changes.append(delta)
        self.assertTrue(1 < max(changes) < 7)

        # Both flanks of a heavy fold used to be collinear with the spine.
        for level in range(3):
            mesh = draw(recipes()['Arc120'], 'Arc120', level)
            pts = [p for u, v, p in mesh.v if 0 <= u < 1 and 2 <= v <= 3]
            j = len(pts)//6*3
            left, center, right = pts[j:j+3]
            mid = [(a+b)*.5 for a,b in zip(left,right)]
            self.assertAlmostEqual(math.dist(mid,center)/math.dist(left,right), .05, places=4)

    def test_direction_comes_from_the_swing(self):
        # Opposing openers, a wrap through 180 degrees, and a plunge.
        self.assertEqual(blade_turn(PATHS['Arc120'], 1), -1)
        self.assertEqual(blade_turn(PATHS['Arc150'], -1), 1)
        self.assertEqual(blade_turn([(-180,40,0),(-180,-40,0)], 0), 1)
        self.assertEqual(blade_turn([(145,0,240),(145,1,20)], -1), -1)
        self.assertEqual(blade_turn([], 1), 1)

    def test_overhead_travels_down_without_a_second_sweep(self):
        fronts = recipes()
        falls = {name for name,kind in SURFACES.items() if kind=='fall'}
        self.assertTrue({'Slash5','Slash18','Slash47','Arc180','Arc90'} <= falls)
        for key in falls:
            for lod in (0,1,2):
                with self.subTest(key=key,lod=lod):
                    geo=draw(fronts[key],key,lod)
                    stroke=[(u,p) for u,v,p in geo.v if 0<=u<1 and v in (0.,1.)]
                    start,end=min(stroke)[1],max(stroke)[1]
                    self.assertGreater(start[2]-end[2],200.)
                    self.assertLess(end[2],35.)
                    width=max(p[1] for _,p in stroke)-min(p[1] for _,p in stroke)
                    self.assertLess(width,start[2]-end[2])
        for key in ('Cliff','Wave43','Exit34','Arc120'):
            self.assertFalse(draw(fronts[key],key).vertical)

    def test_greatsword_keeps_core_path_and_contacts(self):
        fronts = recipes()
        for label, kind in SURFACES.items():
            counts = []
            for level in range(3):
                with self.subTest(label=label, level=level):
                    live = draw(fronts[label], label, level)
                    counts.append(len(live.f)//3)
                    self.assertLessEqual(counts[-1], 2500)
                    with patch.dict(SURFACES, {}, clear=True):
                        donor = draw(fronts[label], label, level)
                    # Same blade, embers, stones, ground contact and random stream.
                    def primary(mesh):
                        return [(u,v,p) for u,v,p in mesh.v if u < 32 and v <= 1]
                    self.assertEqual(primary(live), primary(donor))
                    self.assertEqual([v-64 for u,v,p in live.v if u>=32],
                                     [v for u,v,p in donor.v if u>=32])
                    accents = {int(v//2) for u,v,p in live.v if u<1 and v>=2}
                    if kind in ("pressure","annulus"):
                        self.assertTrue({9,10,11} <= accents <= {9,10,11,12})
                        if kind=="annulus":
                            inner=100*RINGS[fronts[label].i][0]
                            for u,v,(x,y,z) in live.v:
                                if u<1 and v>=18:
                                    self.assertGreaterEqual(math.hypot(x,y),inner)
                    elif label=="Arc300":
                        self.assertFalse(accents)
                    else:
                        self.assertTrue(1 in accents and accents<=set(range(1,8)))
                    if kind=="sweep":
                        # Measure the local direction from the progression of
                        # actual vertices rather than the order of array rows.
                        path=[(u,p) for u,v,p in live.v if 0<=u<1 and v in (0.,1.)]
                        expected=blade_turn(PATHS.get(label,()),0)
                        if expected:
                            self.assertEqual(blade_turn([p for u,p in sorted(path)],0),expected)
                    for i in range(0,len(live.f),3):
                        tags = {(int(live.v[j][0]),int(live.v[j][1]//2)) for j, in live.f[i:i+3]}
                        self.assertEqual(len(tags),1)
            self.assertTrue(counts[0]>counts[1]>counts[2]>0)

    def test_spellblade_decorations_at_release(self):
        # Local release quaternions and translations from the authored cues.
        # The same mesh is also mounted on opposing, tilted attacks.
        placements = [
            ('Flurry_1', 'Flurry_1', 1, 'edge', 0.137451, -0.586081, 0.241473, 0.761123, -53.10354, 14.559967, 97.583166),
            ('Flurry_2', 'Flurry_2', 1, 'edge', -0.096386, -0.005077, -0.215389, 0.971747, -72.079595, 7.693623, 123.791187),
            ('Flurry_3', 'Flurry_3', 0, 'edge', 0.081841, -0.963508, -0.194474, -0.164725, 178.976604, 53.442159, 116.728422),
            ('Flurry_4', 'Flurry_4', 0, 'orbit', -0.116375, 0.775094, -0.284356, 0.552112, -16.716199, 81.167239, 150.868276),
            ('Twin1', 'Twin1', 0, 'cross', -0.163143, -0.973449, 0.146322, -0.066122, -4.228379, 74.925909, 129.591452),
            ('Phantom', 'Flurry_1', 1, 'cross', 0.204706, 0.783963, -0.125247, 0.572548, 57.542667, 25.982619, 84.186578),
            ('WeaveL', 'Flurry_1', 1, 'cross', 0.087889, -0.686078, 0.172727, 0.70124, -69.533313, -8.291478, 114.803369),
            ('WeaveR', 'Flurry_1', 1, 'cross', -0.137996, -0.945506, 0.048476, -0.290905, -73.888639, 112.869587, 158.697874),
            ('Undertow', 'Flurry_1', 1, 'orbit', 0.071529, -0.5216, 0.232193, 0.817865, -58.895027, 22.977453, 127.972829),
        ]
        guides = json.loads((HERE/'BladeArcGuides.json').read_text(encoding='utf8'))
        for name, source, sub, motif, x, y, z, w, *translation in placements:
            with self.subTest(attack=name):
                guide = guides[source][sub]
                breadth = BREADTH[motif]
                width = {'Flurry_1':11, 'Twin1':11, 'Flurry_4':18}.get(source, 14)
                core = list(crescent_vertices(guide, width*2.42*breadth, 2.42, 32., breadth=breadth))
                height = guide["points"][len(guide["points"])//2][5]

                def brush(offsets):
                    vertices = list(core)
                    fringe(vertices, [], 36, 1, height, motif, ink_weight(source, motif, sub),
                           fan=fan_for(source, sub), offsets=offsets)
                    return vertices

                def release(point):
                    a = cross((x,y,z), point)
                    b = cross((x,y,z), a)
                    return tuple(q+2*(w*i+j)+t for q,i,j,t in zip(point,a,b,translation))

                before = brush(None)
                after = brush(fan_stations(source, sub, motif))
                self.assertEqual([(u,v) for u,v,p in before], [(u,v) for u,v,p in after])
                self.assertEqual([v for v in before if v[0]<72], [v for v in after if v[0]<72])
                ornaments = [release(p) for u,v,p in after if 72<=u<80]
                self.assertGreater(min(p[1] for p in ornaments), 25)
                self.assertGreater(min(p[2] for p in ornaments), 3)
                # Compare the main two streaks in perspective, excluding their faded tips.
                body = [release(p) for u,v,p in after if 72<=u<74 and .04<=u%1<=.835]
                horizontal = [px/(420+py) for px,py,pz in body]
                left, right = -min(horizontal), max(horizontal)
                ratio = .68 if name.startswith('Flurry_') else .35
                self.assertGreater(min(left,right), ratio*max(left,right))

    def test_shared_cuts_keep_their_motion_contract(self):
        for move in MOVES:
            if move.source in PRIMARY:
                source, style = style_for(move.name, move)
                self.assertEqual((source, DONOR.get(style,style)), (move.source, move.motif))
                self.assertEqual(style, OVERRIDES.get(move.name,move.motif))
                self.assertEqual(BREADTH[style], BREADTH[move.motif])
                self.assertEqual(stroke(source,style,0)[1],stroke(source,move.motif,0)[1])

    def test_primary_release_envelopes(self):
        # The original meshes are also used by steps, counters and dashes.
        # Measure the painted strokes after applying each real LMB transform.
        mounts = {
            'Light01': (0.,0.,0.,1., -36.45,15.62,118.96),
            'Light02': (-.029056,.711131,-.121195,.691925, -48.97862,87.132288,160.457041),
            'Light03': (.207636,-.347838,.012298,.914191, 78.412272,52.83437,166.909247),
        }
        for source, (x,y,z,w,*translation) in mounts.items():
            with self.subTest(source=source):
                _, motif = style_for(source,None)
                old = DONOR[motif]
                self.assertEqual(BREADTH[motif], BREADTH[old])
                self.assertEqual(stroke(source,motif,0)[1], stroke(source,old,0)[1])
                self.assertNotEqual(stroke(source,motif,0)[0], stroke(source,old,0)[0])
                vertices = []
                fringe(vertices,[],36,1,0.,motif)
                def release(point):
                    a = cross((x,y,z), point)
                    b = cross((x,y,z), a)
                    return tuple(q+2*(w*i+j)+t for q,i,j,t in zip(point,a,b,translation))
                body = [release(p) for u,v,p in vertices if 72<=u<75 and .06<u%1<.815]
                left,right = -min(p[0] for p in body), max(p[0] for p in body)
                self.assertGreater(min(left,right), .74*max(left,right))
                self.assertGreater(min(left,right), 215.)
                self.assertGreater(min(p[1] for p in body), 50.)
                self.assertLess(max(p[2] for p in body), 355.)
                self.assertGreater(min(p[2] for p in body), 0.)

    def check_fragments(self, vertices):
        def centre(a,b):
            return tuple(round((x+y)*.5, 5) for x,y in zip(a[2],b[2]))

        ribbons = [item for item in vertices if 72<=item[0]<80]
        stations = {centre(a,b) for a,b in zip(ribbons[::2],ribbons[1::2])}
        cards = [item for item in vertices if item[0]>=80]
        self.assertEqual(len(cards)%4, 0)
        self.assertEqual({int((u-80)//12) for u,v,p in cards}, {0,1,2,3})
        for j in range(0,len(cards),4):
            a,b,c,d = cards[j:j+4]
            self.assertIn(centre(a,b), stations)
            self.assertGreater(math.dist(centre(a,b),centre(c,d)), 40.)
            self.assertEqual(c[0]-a[0], .875)
            self.assertLess(d[0], 128.)

    def test_spellblade_keeps_floor_band_and_lod_endpoints(self):
        guides = json.loads((HERE/'BladeArcGuides.json').read_text(encoding='utf8'))
        donors = {'Light02':'cross','RightAttack':'rift','Light03':'orbit'}
        cases = [(src, donors.get(src,'edge')) for src in FANS] + list(PRIMARY.items()) + [('Light03','retreat')]
        for source,motif in cases:
            fan = FANS[source]
            with self.subTest(source=source, motif=motif):
                guide=guides[source][0]
                height=guide["points"][len(guide["points"])//2][5]
                # Exercise the ornament on a known scale without importing the editor.
                core=list(crescent_vertices(guide, 50., 2.42, 32., breadth=BREADTH[motif]))
                vertices=list(core)
                faces=[]
                def stitch(start,stride):
                    for i in range(36):
                        for j in range(start+stride*i,start+stride*i+stride-1):
                            faces.extend((k,) for k in (j,j+1,j+stride,j+stride,j+1,j+stride+1))
                stitch(0,3)
                for card in detail_cards(vertices,height,36,1,True):
                    j=len(vertices)
                    vertices.extend(card)
                    faces.extend((j+k,) for k in (0,1,2,2,1,3))
                stitch(len(vertices),2)
                vertices.extend(smoke_strip(vertices,height,36,1))
                fringe(vertices,faces,36,1,height,motif,ink_weight(source,DONOR.get(motif,motif),0),fan=fan,
                       offsets=fan_stations(source,0,motif),painting=painting(source,motif))
                self.assertEqual(vertices[:len(core)],core)
                self.assertTrue(all(math.isfinite(c) for _,_,p in vertices for c in p))
                self.assertLessEqual(len(faces)//3,1024)
                self.assertFalse(any(64<=u<72 for u,v,p in vertices))
                self.check_fragments(vertices)
                self.assertFalse(any(51<=u<62 for u,v,p in vertices))
                # Check the projected visual span along the real chord. A
                # wider card alone cannot pass this test on a diagonal.
                chord=[b-a for a,b in zip(core[2][2],core[-1][2])]
                def extent(points):
                    along=[sum(x*y for x,y in zip(p,chord)) for p in points]
                    return max(along)-min(along)
                rim_span=extent([p for u,v,p in core if v==1])
                if (source,motif) not in SHARED and motif not in DONOR and source in ('Light01','Light02','Light03','QuickSkill','RightAttack'):
                    self.assertGreater(extent([p for u,v,p in vertices if 72<=u<80]),1.28*rim_span)
                prev=len(faces)
                for level in (1,2):
                    v,f=strips(vertices,faces,level)
                    self.assertLess(len(f),prev)
                    self.assertEqual({int((u-80)//12) for u,y,p in v if u>=80}, {0,1,2,3})
                    prev=len(f)
                    lanes = 8 if painting(source,motif) in ('turn','finish') else (7 if motif in DONOR or (source,motif) in SHARED else fan[0])
                    for lane in range(72,72+lanes):
                        ends=[pt for u,y,pt in vertices if u in (lane,lane+.875)]
                        self.assertEqual(len(ends),4)
                        self.assertEqual([pt for u,y,pt in v if u in (lane,lane+.875)],ends)
