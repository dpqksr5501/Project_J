"""Directional blade geometry before the UE mesh import and material checks."""
import itertools
import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Authoring'))
from BladeArcGuide import delta, unit
from EclipseRelease import PROFILES, geometry


class SpellbladeSurfacesTest(unittest.TestCase):
    def test_directional_bevels_follow_the_local_frame(self):
        for shape in PROFILES:
            for lod in (0,1):
                with self.subTest(shape=shape,lod=lod):
                    vertices,_=geometry(shape,lod)
                    normals={}
                    for x,group in itertools.groupby(vertices,key=lambda vertex:vertex[0]):
                        lane=int(x)
                        if lane>=6:
                            break
                        row=list(group)
                        _,v,crest=row[-2]
                        # M_EclipseFront places the highlight at 2*v-1 = .54.
                        self.assertAlmostEqual(v*2.-1.,.54)
                        start,end=row[0][2],row[-1][2]
                        planar=[a+v*(b-a) for a,b in zip(start,end)]
                        offset=delta(crest,planar)
                        span=delta(end,start)
                        depth=math.hypot(*offset)/math.hypot(*span)
                        self.assertTrue(.08<depth<.23)
                        normal=unit(offset)
                        self.assertAlmostEqual(sum(a*b for a,b in zip(normal,unit(span))),0.)
                        if lane in normals:
                            prev=normals[lane]
                            self.assertGreater(sum(a*b for a,b in zip(normal,prev)),.90)
                        normals[lane]=normal
                    self.assertEqual(set(normals),set(range((6,4)[lod])))

    def test_directional_budgets_and_edge_anchors(self):
        for shape in PROFILES:
            # The far LOD drops the bevel but must retain the same outer
            # edge and taper at each shared endpoint of the main strokes.
            baseline=None
            for lod,budget in enumerate((1000,428,88)):
                vertices,indices=geometry(shape,lod)
                self.assertLessEqual(len(indices)//3,budget)
                anchors={(u,v):p for u,v,p in vertices
                         if u in (0.,.875,1.,1.875) and v in (0.,1.)}
                self.assertEqual(len(anchors),8)
                if baseline is None:
                    baseline=anchors
                self.assertEqual(anchors,baseline)


if __name__=='__main__':
    unittest.main()
