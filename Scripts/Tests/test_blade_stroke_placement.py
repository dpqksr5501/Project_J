"""Offline trajectory-to-brush regression. Does not require UE or the licensed poses."""
import json
import math
import sys
import unittest
from pathlib import Path

AUTHORING = Path(__file__).resolve().parents[1] / 'Authoring'
sys.path.insert(0, str(AUTHORING))
try:
    from BladeArcGuide import contact_guide, crescent_vertices, frame, delta, unit, cross
    from BladeStrokePlacement import fit_core, placement, same_rotation, stroke_capsules
    from CombatEffectLOD import strips
    from EclipseBrush import BREADTH, fringe, ink_weight
finally:
    sys.path.pop(0)


def arc(direction):
    x,z = direction
    rows = []
    for i in range(21):
        a = (i-10)*.094
        normal = (x*math.sin(a), math.cos(a), z*math.sin(a))
        tip = [v+155*f for v,f in zip((12.,40.,141.),normal)]
        rows.append((.2+i*.01,tip,normal))
    return rows


def rotate(axes,p):
    return [sum(a*b for a,b in zip(row,p)) for row in zip(*axes)]


def tangent(guide):
    return unit(delta(frame(guide,.65)[0],frame(guide,.35)[0]))


class PlacementTests(unittest.TestCase):
    def test_ascending_descending_and_reversed_cuts_preserve_art(self):
        brushes=json.loads((AUTHORING/'BladeArcGuides.json').read_text(encoding='utf-8'))
        for name,bands in [('Light01',1),('Light02',1),('ChargeRelease',3),('Bash4',4)]:
            brush=brushes[name][0]
            vertices=list(crescent_vertices(brush,48.,2.42,32.,36,bands,breadth=1.5))
            initial=repr(vertices)
            for axis in ((1,0),(-1,0),(0,1),(0,-1),(.8,-.6)):
                target=contact_guide(arc(axis),155.,.2,.4)
                offset,basis,angle=placement(brush,target,vertices,bands)
                # Proper rigid frame, ordered UV travel, no resizing or mirroring.
                for a in basis:
                    self.assertAlmostEqual(math.hypot(*a),1.)
                self.assertLess(math.dist(cross(*basis[:2]),basis[2]),1.e-6)
                actual=rotate(basis,tangent(brush))
                self.assertGreaterEqual(sum(x*y for x,y in zip(actual,tangent(target))),
                                        math.cos(math.radians(12.001)))
                self.assertGreaterEqual(min(rotate(basis,p)[2]+offset[2] for _,_,p in vertices),11.99)
                self.assertEqual(repr(vertices),initial)
                self.assertEqual((offset,basis,angle),placement(brush,target,vertices,bands))

    def test_oversize_paint_preserves_damage_budget_and_rim_registration(self):
        brush=json.loads((AUTHORING/'BladeArcGuides.json').read_text())['ChargeRelease'][0]
        def strips(breadth):
            return list(crescent_vertices(brush,16*2.42*breadth,2.42,32.,36,3,breadth=breadth))
        plain,paint=strips(1.),strips(1.58)
        core=[row for i in range(3) for row in stroke_capsules(plain[i*111:(i+1)*111],36)]
        for tip in (paint[0][2],paint[165][2],paint[-1][2]):
            fitted=list(fit_core(plain,paint,3,36,tip))
            self.assertEqual(len(fitted),12)
            for i,((a,b,r),(c,d,s)) in enumerate(zip(core,fitted)):
                self.assertEqual(r,s)
                self.assertLessEqual(math.dist(c,d),math.dist(a,b)+1.e-5)
                if i%4:
                    self.assertLess(math.dist(fitted[i-1][1],c),1.e-5)
                row=paint[(i//4)*111+1:(i//4+1)*111:3]
                for point in (c,d):
                    # Segment endpoints lie on the rendered strip, even if
                    # the hit is near one of its trimmed tips.
                    error=min(math.dist(x[2],point)+math.dist(point,y[2])-math.dist(x[2],y[2])
                              for x,y in zip(row,row[1:]))
                    self.assertLess(abs(error),1.e-5)
        for bad in ([],paint[:-1],paint[:1]*len(paint)):
            with self.assertRaises(ValueError):
                list(fit_core(plain,bad,3,36,paint[0][2]))

    def test_highlights_preserve_sweeps_and_reduced_detail(self):
        guides=json.loads((AUTHORING/'BladeArcGuides.json').read_text())
        for name,style in [('Light01','cross'), ('Flurry_1','edge'), ('Flurry_4','orbit'),
                           ('SprintAttack','edge'), ('RightAttack','rift')]:
            with self.subTest(source=name,style=style):
                width=BREADTH[style]
                core=list(crescent_vertices(guides[name][0],16*width,1.,32.,36,1,breadth=width))
                vertices=core.copy()
                faces=[(i+j,) for t in range(36) for i in (3*t,3*t+1) for j in (0,1,3,3,1,4)]
                indices=faces.copy()
                fringe(vertices,indices,36,1,32.,style,ink_weight(name,style,False))
                self.assertEqual(vertices[:len(core)],core)
                self.assertEqual(indices[:len(faces)],faces)
                previous=1025
                for lod in range(3):
                    v,f=strips(vertices,indices,lod) if lod else (vertices,indices)
                    self.assertTrue(0<len(f)//3<previous)
                    previous=len(f)//3
                    self.assertEqual({i for i, in f},set(range(len(v))))
                    self.assertTrue({54,55}.issubset({int(u) for u,_,_ in v}))
                    for pt in (core[0],core[-1]):
                        self.assertIn(pt,v)

    def test_multi_band_face_stays_open_without_a_live_camera(self):
        brush=json.loads((AUTHORING/'BladeArcGuides.json').read_text())['ChargeRelease'][0]
        strips=list(crescent_vertices(brush,16*2.42*1.58,2.42,32.,36,3,breadth=1.58))
        target=contact_guide(arc((-1,0)),155.,.2,.4)
        _,axes,_=placement(brush,target,strips,3)
        for pitch in (18.,34.,58.):
            a=math.radians(pitch)
            side=unit(cross(tangent(target),(0.,-math.cos(a),math.sin(a))))
            def projected(i):
                return sum(x*y for x,y in zip(side,rotate(axes,strips[i][2])))
            spans=sorted(sorted((projected(i+54),projected(i+56))) for i in (0,111,222))
            self.assertTrue(all(b[0]-a[1]>5 for a,b in zip(spans,spans[1:])),spans)

    def test_unchanged_stroke_does_not_drift(self):
        brush=contact_guide(arc((1,0)),155.,.2,.4)
        vertices=list(crescent_vertices(brush,38.,2.,32.))
        offset,basis,_=placement(brush,brush,vertices,1)
        self.assertEqual(offset,brush['points'][5][3:])
        self.assertEqual(rotate(basis,[1,2,3]),[1,2,3])

    def test_bad_samples_are_never_substituted_with_a_donor(self):
        keys=arc((1,0))
        for bad in ([],keys[:-1],keys[::-1],keys[:6]+keys[5:],
                    [(t,p,[0,0,0]) for t,p,_ in keys],
                    [(t,p,[math.nan,0,0]) for t,p,_ in keys],
                    [(t,[1.,2.,3.],d) for t,_,d in keys]):
            with self.assertRaises(ValueError):
                contact_guide(bad,155.,.2,.4)
        with self.assertRaises(ValueError):
            contact_guide(keys,0.,.2,.4)

    def test_serialized_quaternion_roundoff_and_antipodes(self):
        values=(.5,.5,.5,.5)
        self.assertTrue(same_rotation(values,[-.4999996]*4))
        self.assertFalse(same_rotation(values,[.5,.5,.51,.49]))
        self.assertFalse(same_rotation(values,[0.,0.,0.,0.]))


if __name__=='__main__':
    unittest.main()
