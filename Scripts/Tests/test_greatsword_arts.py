"""Run from any checkout without starting Unreal."""
import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Authoring'))
from GreatswordRoutes import ARTS, BOOK, STARTS, AIR, RINGS, WAVES, AREAS, MAX_ENDPOINT_CM, MAX_RADIUS_CM

from GreatswordBursts import SURFACES, beats, recipes, draw, release

class GreatswordTests(unittest.TestCase):
    def test_contact_is_opt_in_and_uses_montage_time(self):
        from GreatswordRoutes import blade_windows
        enabled={m.i for m in ARTS if blade_windows(m)}
        self.assertTrue({8,24,26,64,67} <= enabled)
        self.assertTrue(enabled.isdisjoint({1,3,17,25,61,72,85}))
        for m in ARTS:
            last=0
            for intent,start,touch,release,end,depth,off_hand in blade_windows(m):
                self.assertTrue(last<=start<touch<=release<end<=m.length,m.name)
                self.assertTrue(0<=off_hand<=1)
                self.assertEqual(depth>0,intent=='Pierce')
                last=end

    def test_blade_support_preserves_width_and_length(self):
        from WeaponContactHull import support_hull
        for width in (3.,32.):
            vertices=[(0.,0.,0.),(0.,190.,0.),(width,120.,0.),(-width,120.,0.),(0.,110.,4.)]
            samples=support_hull(vertices,(0.,0.,0.))
            self.assertEqual(samples[0],vertices[1])
            self.assertEqual(samples,support_hull(vertices[::-1],(0.,0.,0.)))
            self.assertEqual(max(x for x,y,z in samples),width)
            self.assertEqual(max(z for x,y,z in samples),4.)
        with self.assertRaises(ValueError):
            support_hull([(0.,0.,0.),(float('nan'),0.,0.)],(0.,0.,0.))

    def test_screens_use_only_imported_base_geometry(self):
        from CombatEffectLOD import source_radius
        # Compare to imported LOD0. The reloaded mesh includes other LODs
        # in its bounds and previously changed the stamp on a second build.
        for label, radius in (('Arc360',698.0363202574183), ('Slash54',664.204670862048)):
            vertices=draw(recipes()[label],label).v
            self.assertAlmostEqual(source_radius(vertices),radius,places=8)
            self.assertEqual(source_radius(vertices),source_radius(vertices[::-1]))

    def test_render_plan(self):
        fronts=recipes()
        for m in ARTS:
            planned=list(release(m,fronts))
            self.assertEqual(len(planned),{3:0,12:2,20:2,23:3,30:2,34:2,50:2,51:2,67:2,70:2,75:2,80:2}.get(m.i,1))
            for _,duration,t,_,_,_ in planned:
                self.assertTrue(.05<=duration<=(1.25 if m.i==64 else 1) and 0<t<m.length-.038,m.name)
            if m.i in WAVES:
                self.assertGreaterEqual(planned[0][1]+1.e-5,(m.last-m.hit)/m.rate)
            if m.i in (12,23,80):
                self.assertEqual([p[2] for p in planned],[c[0] for c in m.contacts])
            if m.i==8:self.assertLessEqual(m.stop-m.hit,.04)
        for label,m in fronts.items():
            geo=draw(m,label)
            self.assertLessEqual(len(geo.f)//3,2500,label)
            self.assertLess(max(x[0] for x in geo.f),len(geo.v))
            self.assertTrue(all(math.isfinite(v) for _,_,vec in geo.v for v in vec))

    def test_boost(self):
        m=next(m for m in ARTS if m.i==34)
        self.assertEqual(m.keys,'E')
        self.assertEqual(set(m.links.values()),{'G36','G41','G13','G68'})
        seed,blast,*travel,finish=m.contacts
        self.assertTrue(seed[2] and seed[0]<blast[0]<m.begin)
        self.assertEqual(m.root(blast[0]),(0,0,0))
        self.assertTrue(all(x<0 for _,_,x,_,_ in blast[1]))
        self.assertTrue(all(t>m.begin and sweep for t,_,sweep,_ in travel))
        self.assertTrue(m.stop<travel[-1][0]<finish[0]<m.open)
        self.assertEqual(m.root(finish[0]),(0,2000,0))
        self.assertTrue(all(x>0 for _,_,x,_,_ in finish[1]))
        self.assertEqual([t for _,t,_ in beats(m)],[blast[0],finish[0]])

    def test_dive(self):
        m=next(m for m in ARTS if m.i==67)
        self.assertEqual(m.keys,'Caps+Q')
        self.assertEqual(set(m.links.values()),{'G78','G83','G84','G86'})
        self.assertNotIn(67,WAVES)
        self.assertEqual([b[0] for b in beats(m)],['Lift67','Impact67'])
        (at,strokes,swept,anchored),=m.contacts
        self.assertFalse(swept or anchored)
        self.assertEqual(at,beats(m)[1][1])
        self.assertGreater((at-m.stop)/m.rate,.14)
        self.assertTrue(at<m.open<=m.unlock)
        self.assertEqual(len(strokes),16)
        self.assertEqual(m.cd,10)
        self.assertTrue(all(abs(math.hypot(a,b)+r-15.5)<.001 and x==-a and y==-b
                            for x,y,a,b,r in strokes))
        trajectory=[m.root(m.begin+(m.stop-m.begin)*j/100) for j in range(101)]
        self.assertAlmostEqual(trajectory[-1][1],2100)
        self.assertTrue(all(b[1]>a[1] for a,b in zip(trajectory,trajectory[1:])))
        self.assertTrue(trajectory[50][2]>640)
        self.assertLess(trajectory[70][1]-trajectory[53][1],22)
        self.assertAlmostEqual(trajectory[70][1],525)
        self.assertAlmostEqual(trajectory[70][2],660)
        self.assertLess((m.stop-m.begin)*.30/m.rate,.28)
        for lateral,forward,height in trajectory[70:]:
            self.assertAlmostEqual(lateral,0)
            self.assertAlmostEqual((2100-forward)/1575,height/660)
        self.assertGreater(trajectory[90][1]-trajectory[80][1],trajectory[80][1]-trajectory[70][1])
        self.assertLess(max(math.dist(a,b) for a,b in zip(trajectory,trajectory[1:]))*
                        (100*m.rate/(m.stop-m.begin)),12000)

    def test_sweep_reach(self):
        fronts=recipes()
        for m in ARTS:
            if m.i not in AREAS:continue
            for label,_,_ in beats(m):
                if label.startswith(('Gather','Lift')):continue
                owner=fronts[label]
                self.assertEqual(owner.i,m.i,label)
                # The ground footprint must reach the sector edge. Compare
                # radii in local space, before the authored offset and yaw.
                ground=[math.hypot(x,y) for u,v,(x,y,z) in draw(owner,label).v if 6<=u<7]
                self.assertAlmostEqual(max(ground),100*AREAS[m.i][0],delta=.1,msg=label)

    def test_flying_crests(self):
        fronts=recipes()
        for m in ARTS:
            if m.i not in WAVES:continue
            with self.subTest(m.name):
                (owner,seconds,t,origin,yaw,scale),=release(m,fronts)
                length,width,duration=WAVES[m.i]
                self.assertAlmostEqual(t,m.contacts[0][0])
                self.assertAlmostEqual(seconds,duration)
                self.assertAlmostEqual(t+seconds*m.rate,m.last)
                self.assertAlmostEqual(WAVES[owner.i][1]*scale[1],width)
                geo=draw(owner,beats(m)[0][0])
                self.assertTrue(any(32<=u<416 for u,_,_ in geo.v))
                self.assertTrue(any(18<=u<26 for u,_,_ in geo.v))
                # Each contact sweeps one interval. The moving crest should
                # remain inside it, including during the return stroke.
                for at,shapes,_,_ in m.contacts:
                    fraction=(at-t)/(seconds*m.rate)
                    x=origin[0]*.01+math.cos(math.radians(yaw))*32*scale[0]*fraction
                    for a,_,b,_,_ in shapes:
                        self.assertTrue(min(a,b)-.01<=x<=max(a,b)+.01,(at,x,a,b))

    def test_moving_strikes(self):
        # Each pass follows the actual start and end of its damage sweep.
        for label,m in recipes().items():
            if m.i not in (41,55,70,73):continue
            geo=draw(m,label)
            anchors=[pt for u,v,pt in geo.v if 0<=u<1 and v==0]
            if m.i==70:
                k=int(label[-1])*3
                first=m.root(m.contacts[k][0])
                last=m.root(m.contacts[k+2][0])
                self.assertAlmostEqual(anchors[0][0],0)
                self.assertAlmostEqual(anchors[-1][0],last[1]-first[1])
            if m.i==55:
                self.assertGreaterEqual(anchors[-1][0],m.root(m.last)[1]-m.root(m.hit)[1])
            if m.i in (41,73):
                a,b,_=m.root(m.hit)
                u,v,_=m.root(m.last)
                self.assertTrue(any(math.hypot(x-(v-b),y-(a-u))<200 for x,y,z in anchors))

    def test_ink_and_sparks(self):
        # U tile 0 owns the main blade. Detached sparks must remain narrow,
        # and a full set of auxiliary fins must never become more contours.
        for label,m in recipes().items():
            geo=draw(m,label)
            with self.subTest(label):
                stage_max=9 if label=='Heave64' else 1
                copper=64 if label in SURFACES else 0
                for u,v,_ in geo.v:
                    if u>=32:
                        self.assertTrue(u<416 and 0<=v-copper<=49 and int(v)==v)
                    elif v>stage_max:
                        self.assertIn(label,SURFACES)
                        first,last=(18,25) if SURFACES[label] in ('pressure','annulus') else (2,15)
                        self.assertTrue(0<=u<1 and first<=v<=last and v*2==int(v*2))
                    else:
                        self.assertTrue(0<=u<(31 if label=='Heave64' else 27) and v>=0)
                if label.startswith(('Arc','Impact','Ring','Break','Wheel','Cliff')):
                    self.assertEqual(sum(u==0 and v==0 for u,v,_ in geo.v),1)
                if label.startswith(('Arc','Impact','Ring','Break')):
                    self.assertTrue(any(18<=u<26 for u,_,_ in geo.v))
                    self.assertTrue(any(u<1 and v==.5 for u,v,_ in geo.v))
                    self.assertTrue(any(26<=u<27 for u,_,_ in geo.v))
                    self.assertTrue(any(32<=u<416 for u,_,_ in geo.v))
                for f in range(0,len(geo.f),3):
                    self.assertEqual(len({int(geo.v[idx][0]) for idx, in geo.f[f:f+3]}),1)

    def test_volume_and_blade_topology(self):
        import struct
        from collections import Counter
        from GreatswordBursts import PATHS
        for label,m in recipes().items():
            geo=draw(m,label)
            edges=Counter()
            faces=Counter()
            for i in range(0,len(geo.f),3):
                a,b,c=[idx for idx, in geo.f[i:i+3]]
                tile=int(geo.v[a][0])
                if tile<6 and not (label in SURFACES and geo.v[a][1]>=2):
                    for pair in ((a,b),(b,c),(c,a)):edges[tuple(sorted(pair))]+=1
                if tile>=32:
                    faces[tile]+=1
                    for idx in (a,b,c):
                        x=geo.v[idx][0]
                        self.assertEqual(struct.unpack('<e',struct.pack('<e',x))[0],x,label)
            self.assertTrue(all(count==2 for count in edges.values()),label)
            for tile in faces:
                base=tile-(tile-32)%6
                for k in range(base,base+6):self.assertEqual(faces[k],faces[tile],label)
            if label in PATHS:
                self.assertEqual(len(PATHS[label]),11,label)
                self.assertTrue(any(int(u)==4 for u,_,_ in geo.v),label)

    def test_crescent_section_and_phase(self):
        from GreatswordBursts import Cut,bevel_path
        points=[(0,0,0),(1,0,0),(2,0,0),(2,1,0),(2,2,0)]
        path=list(bevel_path(points))
        # One bent station splits. Straight parts and the two tips keep
        # their original phase, even though their vertex indices changed.
        self.assertEqual(len(path),len(points)+1)
        self.assertEqual(path[:2],[(0.,points[0]),(.25,points[1])])
        self.assertEqual(path[-2:],[(.75,points[-2]),(1.,points[-1])])
        self.assertTrue(path[2][0]<.5<path[3][0])
        self.assertTrue(all(1<x<=2 and 0<=y<1 and z==0 for _,(x,y,z) in path[2:4]))
        for lod in range(3):
            shape=Cut(0)
            shape.lod=lod
            shape.tube(0,points,.1,crescent=True)
            self.assertEqual(len(shape.v),2+5*(3 if lod else 4))
            self.assertEqual(shape.v[-1][0],.875)
            # Both short and wide axes retain volume in distant LODs.
            for _,_,p in shape.v[1:6]:
                self.assertTrue(10.<math.dist(p,(100,0,0))<22.)

    def test_stroke_texture_contract(self):
        from GreatswordBurstMaterial import SURFACE_MAPS, ink_source
        pins,paths=zip(*SURFACE_MAPS)
        self.assertEqual(len(set(pins)),len(pins))
        self.assertEqual(len(set(paths)),len(paths))
        self.assertFalse(set(pins)&{'HazeTex','SparkTex','PlumeTex','Clock','UV','Tint','Timing'})
        for travelling,heave in ((False,False),(True,False),(False,True)):
            code=ink_source(travelling,heave)
            self.assertNotIn('$',code)
            for pin in pins:
                self.assertIn(f'{pin},{pin}Sampler',code)
            # Budget the existing three stations at two volume samples each.
            volume=code.split('[unroll] for',1)[1].split('return float4',1)[0]
            self.assertEqual(volume.count('Texture2DSample'),2)

    def test_volume_order_and_motion(self):
        from GreatswordBurstMaterial import SHEAR, BLAST, RECALL, face_v, ink_source, PHASE, SCATTER
        # All corners of a volume must resolve the same WPO and timing. The
        # height field is interpolated over the face, including its end points.
        for motion in (SHEAR,BLAST,RECALL):
            for n in range(8):
                for v in (0,.5,1):
                    tag=face_v(motion,n/7,v)//2
                    self.assertEqual(math.ceil(tag/8),motion)
                    self.assertEqual((tag-1)%8,n)
        self.assertIn(PHASE,SCATTER)
        self.assertIn(PHASE,ink_source(False))
        for label,m in recipes().items():
            mesh=draw(m,label)
            faces=[v-(64 if label in SURFACES else 0) for u,v,pt in mesh.v if u>=32]
            self.assertEqual(len(faces)%24,0,label)
            orders=[]
            kinds=set()
            for j in range(0,len(faces),24):
                part=faces[j:j+24]
                tag=part[0]//2
                self.assertEqual(set(part),{tag*2,tag*2+1},label)
                kinds.add(math.ceil(tag/8))
                orders.append((tag-1)%8)
            if m.i in WAVES:self.assertEqual(kinds,{0},label)
            elif faces:self.assertNotIn(0,kinds,label)
            if m.i in (1,14):
                self.assertEqual(kinds,{SHEAR},label)
                self.assertEqual(orders,sorted(orders,reverse=m.i==1))
                self.assertGreaterEqual(len(set(orders)),6)
            if m.i==24:self.assertEqual(kinds,{BLAST})
            if m.i in (48,56,81,90):self.assertIn(RECALL,kinds,label)
            if label=='Break20':self.assertEqual(kinds,{BLAST,RECALL})

    def test_solid_debris(self):
        # Each face must move with its neighbours, with no open edges.
        from collections import Counter
        for label,m in recipes().items():
            vertices=[(u,pt) for u,_,pt in draw(m,label).v if 26<=u<27]
            # Only the heave ejects two large slabs per bank and station.
            sizes=([36,36]+[24]*3)*10 if label=='Heave64' else [24]*(len(vertices)//24)
            self.assertEqual(len(vertices),sum(sizes),label)
            i=0
            for size in sizes:
                piece=vertices[i:i+size]
                i+=size
                self.assertEqual(len({u for u,_ in piece}),1,label)
                edges=Counter()
                for j in range(0,size,3):
                    a,b,c=[v for _,v in piece[j:j+3]]
                    for pair in [(a,b),(b,c),(c,a)]:edges[tuple(sorted(pair))]+=1
                self.assertEqual(len(edges),size//2,label)
                self.assertEqual(set(edges.values()),{2},label)

    def test_reachable_and_unambiguous(self):
        nodes={m.name:m for m in ARTS}
        self.assertEqual(len(nodes),93)
        self.assertEqual(len(BOOK),90)
        self.assertEqual(len(STARTS),37)
        self.assertEqual(sum(len(x['links']) for x in BOOK.values()),353)
        self.assertEqual(STARTS['A+LMB'],'G14')
        self.assertEqual(STARTS['D+LMB'],'G14Right')
        self.assertNotIn('A+F',STARTS)
        self.assertNotIn('D+F',STARTS)
        self.assertEqual(nodes['G14'].links['A+LMB'],'G25')
        self.assertEqual(nodes['G14Right'].links['D+LMB'],'G25')
        reached=set(STARTS.values())
        todo=list(reached)
        while todo:
            m=nodes[todo.pop()]
            for button,n in m.links.items():
                allowed={nodes[n].keys,'W+'+nodes[n].keys}
                if (m.side or m.i==64) and nodes[n].keys=='LMB':allowed.update(('A+LMB','D+LMB'))
                if m.i==64 or nodes[n].keys=='RMB':allowed.add('Shift+'+nodes[n].keys)
                self.assertIn(button,allowed)
                if n not in reached:
                    todo.append(n)
                    reached.add(n)
        self.assertEqual(reached,set(nodes))
        self.assertEqual(nodes['G61'].links['W+F'],'G71')
        self.assertEqual(nodes['G61'].links['W+R'],'G72')
        self.assertEqual(nodes['G71'].links['W+R'],'G82')
        for m in ARTS:
            if m.i==3:self.assertEqual(set(m.links.values()),{'G52','G53','G54','G55'})
            else:self.assertFalse(any(nodes[k].i in range(52,56) for k in m.links.values()))

    def test_heave_input(self):
        nodes={m.name:m for m in ARTS}
        self.assertNotIn('G64Right',nodes)
        self.assertFalse({'A+R','D+R'} & STARTS.keys())
        self.assertEqual(STARTS['Shift+RMB'],'G64')
        self.assertEqual(STARTS['W+RMB'],'G61')
        self.assertEqual(STARTS['RMB'],'G02')
        incoming={m.i for m in ARTS if m.links.get('Shift+RMB')=='G64'}
        self.assertEqual(incoming,{2,17,19,46})
        for m in ARTS:
            if 'RMB' in m.links and m.i not in incoming:
                self.assertEqual(m.links['RMB'],m.links['Shift+RMB'])
        for k,i in [('LMB',74),('RMB',81),('E',83),('T',85)]:
            for mod in ('','Shift+'):
                self.assertEqual(nodes['G64'].links[mod+k],'G'+str(i))
        self.assertEqual(set(nodes['G64'].links.values()),{'G74','G81','G83','G85'})

    def test_heave_ridge(self):
        from GreatswordBurstMaterial import HEAVE_CLOCK, HEAVE_SCATTER, ink_source
        from GreatswordRoutes import HEAVE_INTERVAL,HEAVE_LIFETIME
        m=next(m for m in ARTS if m.i==64)
        self.assertEqual((m.cd,m.group,m.height,m.side),(6,'Cooldown.Greatsword.G64',0,0))
        self.assertLess(m.stop,m.hit)
        self.assertAlmostEqual(m.hit/m.rate,.85)
        self.assertLess(m.last,m.open)
        self.assertLess(m.open,m.unlock)
        self.assertEqual(beats(m),[('Heave64',m.hit,HEAVE_LIFETIME)])
        self.assertIn(HEAVE_CLOCK,HEAVE_SCATTER)
        self.assertIn(HEAVE_CLOCK,ink_source(False,True))
        self.assertNotIn(HEAVE_CLOCK,ink_source(False))
        self.assertEqual(len(m.contacts),5)
        q=draw(m,'Heave64')
        stages=set()
        for i,(t,lines,sweep,anchor) in enumerate(m.contacts):
            self.assertFalse(sweep)
            self.assertTrue(anchor)
            self.assertAlmostEqual((t-m.hit)/m.rate,HEAVE_INTERVAL*i)
            self.assertAlmostEqual(m.root(t)[1],240.)
            self.assertEqual(len(lines),3 if i<2 else 5)
            self.assertAlmostEqual(max(b+r for _,_,b,_,r in lines),(i+1)*5.6)
        self.assertAlmostEqual(max(abs(y)+r for _,y,_,_,r in lines),8.5)
        for j in range(0,len(q.f),3):
            vtx=[q.v[a] for a, in q.f[j:j+3]]
            station={int(v//2)-(9 if u>=32 else 0) for u,v,_ in vtx}
            self.assertEqual(len(station),1)
            stages.update(station)
        self.assertEqual(stages,set(range(5)))

    def test_heave_width_continuity(self):
        art=recipes()['Heave64']
        # The caps taper at the extremities. Across the main body of each
        # station both the lane spacing and the gap to the next bank matter.
        end=None
        for _,lanes,_,_ in art.contacts:
            for left,right in zip(lanes,lanes[1:]):
                self.assertLess(right[1]-left[1],left[-1]+right[-1])
            lo,_,hi,_,r=lanes[0]
            self.assertLess(lo,hi)
            if end is not None:
                for _,y,_,_,_ in prior:
                    self.assertLess(min(math.hypot(lo-end,y-b) for _,b,_,_,_ in lanes),2*r)
            end,prior=hi,lanes
        for x in range(281):
            self.assertTrue(any(lo-r<=x*.1<=hi+r+1.e-6 and y==0.
                for _,lanes,_,_ in art.contacts for lo,y,hi,_,r in lanes),x)

    def test_reduced_bursts(self):
        for label,art in recipes().items():
            count=len(draw(art,label).f)
            if count<900:continue
            for level in (1,2):
                geo=draw(art,label,level)
                self.assertTrue(0<len(geo.f)<count,label)
                self.assertEqual(len(geo.f)%3,0)
                self.assertTrue(all(0<=i<len(geo.v) for i, in geo.f),label)
                self.assertTrue(all(math.isfinite(x) for u,v,pos in geo.v for x in (u,v,*pos)),label)
                count=len(geo.f)

    def test_heave_detail_levels(self):
        from GreatswordBursts import HEAVE_SCREENS
        self.assertEqual(len(HEAVE_SCREENS),3)
        self.assertTrue(all(a>b>0 for a,b in zip(HEAVE_SCREENS,HEAVE_SCREENS[1:])))
        art=recipes()['Heave64']
        previous=None
        for lod,limit in enumerate((2500,1250,420)):
            q=draw(art,'Heave64',lod)
            self.assertLessEqual(len(q.f),limit*3)
            self.assertEqual(len([u for u,v,p in q.v if u>=32]),(30,20,0)[lod]*24)
            visible={(u,v,p) for u,v,p in q.v if u>=26}
            if previous is not None:self.assertLess(visible,previous)
            previous=visible
            # No station may disappear or interpolate into another station.
            stages=set()
            for j in range(0,len(q.f),3):
                points=[q.v[n] for n, in q.f[j:j+3]]
                self.assertEqual(len({int(v//2)-(9 if u>=32 else 0) for u,v,p in points}),1)
                stages.update(int(v//2) for u,v,p in points if 6<=u<7)
            self.assertEqual(stages,{0,1,2,3,4})
            floor=[p[0] for u,v,p in q.v if 6<=u<7]
            self.assertEqual((min(floor),max(floor)),(0,2800))

    def test_mirrored_reach(self):
        fronts=recipes()
        for i in (14,15,62):
            left,right=sorted((m for m in ARTS if m.i==i),key=lambda m:m.side)
            self.assertEqual(len(left.contacts),len(right.contacts))
            for a,b in zip(left.contacts,right.contacts):
                self.assertEqual((a[0],a[2:]),(b[0],b[2:]))
                x,y,z=left.root(a[0])
                self.assertEqual((-x,y,z),right.root(b[0]))
                self.assertEqual(len(a[1]),len(b[1]))
                for (u,v,w,h,r),other in zip(a[1],reversed(b[1])):
                    for actual,expected in zip((u,-v,w,-h,r),other):
                        self.assertAlmostEqual(actual,expected)
            for a,b in zip(release(left,fronts),release(right,fronts)):
                self.assertEqual(a[1:4],b[1:4])
                self.assertEqual(a[4],-b[4])
                self.assertEqual(a[5][1],-b[5][1])

    def test_contact_boundaries(self):
        def inside(i,x,y):
            # Zero-radius target in the local plane of the first contact.
            strokes=next(m for m in ARTS if m.i==i).contacts[0][1]
            for a,b,c,d,r in strokes:
                u,v=c-a,d-b
                t=max(0.,min(1.,((x-a)*u+(y-b)*v)/(u*u+v*v)))
                if math.hypot(x-a-t*u,y-b-t*v)<=r:return True
            return False
        for i,hit,miss in ((1,(5.8,0),(-2,0)),(24,(9.1,0),(10.9,0)),
                           (57,(15,4.9),(15,0)),(67,(13.8,0),(16,0)),
                           (69,(42,4),(42,5.5)),(33,(-11,0),(5,0))):
            self.assertTrue(inside(i,*hit),i)
            self.assertFalse(inside(i,*miss),i)
        for i,(radius,angle,_,offset) in AREAS.items():
            if angle!=360:continue
            for k in range(64):
                a=math.pi*k/32
                for ratio,expected in ((.97,True),(1.001,False)):
                    self.assertEqual(inside(i,offset+radius*ratio*math.cos(a),radius*ratio*math.sin(a)),expected,(i,k,ratio))
        for i,(inner,outer) in RINGS.items():
            for k in range(32):
                a=math.pi*k/16
                for r,expected in ((inner-.35,False),(outer-.35,True),(outer+.05,False)):
                    self.assertEqual(inside(i,r*math.cos(a),r*math.sin(a)),expected,(i,k,r))

    def test_geometry(self):
        for m in ARTS:
            with self.subTest(m.name):
                self.assertEqual(bool(m.contacts),m.i!=3)
                self.assertLessEqual(len(m.contacts),8)
                last=0
                for t,shapes,sweep,anchor in m.contacts:
                    self.assertGreater(t,last)
                    last=t
                    self.assertLess(t,m.length-.06)
                    self.assertFalse(sweep and anchor)
                    self.assertTrue(1<=len(shapes)<=16)
                    for x,y,a,b,r in shapes:
                        self.assertLessEqual(math.hypot(100*max(math.hypot(x,y),math.hypot(a,b)),6),MAX_ENDPOINT_CM)
                        self.assertTrue(0<r*100<=MAX_RADIUS_CM)
                        if m.i in RINGS:
                            self.assertGreater(math.hypot((x+a)*.5,(y+b)*.5)-r,RINGS[m.i][0]-.3)
                if m.links:self.assertTrue(last<m.open<m.length-.14)
                if m.i in AIR:
                    self.assertGreater(m.contacts[0][0],m.stop)
                    self.assertAlmostEqual(max(m.root(m.length*j/500)[2] for j in range(501)),m.height*100,delta=1)
                if m.i in WAVES:self.assertTrue(all(r[3] for r in m.contacts))
                self.assertAlmostEqual(math.hypot(*m.root(m.length)[:2]),abs(m.distance)*100,delta=.01)
                self.assertAlmostEqual(m.root(m.length)[2],0)
                self.assertTrue(m.unlock<0 or m.unlock>=last)
        self.assertEqual([m.i for m in ARTS if m.group=='Cooldown.Combat.Traverse'],[8,9,24,66,71])
        self.assertEqual(sum(m.weight==2 for m in ARTS),11)

if __name__=='__main__':unittest.main()
