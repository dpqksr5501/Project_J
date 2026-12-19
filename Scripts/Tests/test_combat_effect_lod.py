"""Topology and range invariants without an editor or generated cache."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Authoring'))
from CombatEffectLOD import strips, screens


class CombatEffectLODTest(unittest.TestCase):
    def test_arc_and_smoke_seams(self):
        vertices,faces=[],[]
        for layer,stride in ((1,3),(2,3),(26,2)):
            for row in range(37):
                first=len(vertices)
                vertices.extend((layer,row,(row,k,0)) for k in range(stride))
                if row:
                    for a in range(first-stride,first-1):
                        faces.extend((i,) for i in (a,a+1,a+stride,a+stride,a+1,a+stride+1))
        for j in range(9):
            start=len(vertices)
            vertices.extend((9,j,(x,y,0)) for x in range(2) for y in range(2))
            faces.extend((start+i,) for i in (0,1,2,2,1,3))
        for level in (1,2):
            v,f=strips(vertices,faces,level)
            self.assertEqual(sum(layer==9 for layer,_,_ in v),12 if level==1 else 4)
            self.assertEqual(any(layer==26 for layer,_,_ in v),level==1)
            for layer in (1,2):
                self.assertEqual([row for k,row,_ in v if k==layer][::3],list(range(0,37,2*level)))
            for j in range(0,len(f),3):
                self.assertEqual(len({v[i][0] for i, in f[j:j+3]}),1)
                self.assertEqual(len(set(f[j:j+3])),3)

    def test_unknown_topology(self):
        with self.assertRaises(ValueError):
            strips([(0,0,(0,0,0))]*3,[(0,),(1,),(2,)],1)

    def test_screen_order(self):
        for radius in (50,560,1690,3860):
            for padding in (0,292,1850):
                a,b,c=screens(radius,padding)
                self.assertTrue(a>b>c>0)
