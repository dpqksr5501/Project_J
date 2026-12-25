"""Greatsword authoring data. Distances in metres, attack timeline in seconds.
Kept independent of unreal so the graph, contact bounds and timings can be tested offline.
"""
from pathlib import Path
from math import sin, cos, radians, pi, hypot, atan2, degrees, sqrt
import json

BOOK = {row['id']: row for row in json.loads(Path(__file__).with_name('GreatswordArts.json').read_text(encoding='utf8'))}
AIR = {24:2.3, 66:4.2, 67:6.6, 71:3.6, 82:1.65}
CD = {6:3,7:9,17:4,19:4,20:9,21:15,43:6,58:11,61:3,64:6,67:10,68:5,69:15,70:5,75:10,80:9,85:12,90:18}
# Start / contact / recovery in the original sequence, before playback rate.
CLIPS = {
    'A1':('Atk_2Times_A_Seq1',.12,.74,1.32),
    'A2':('Atk_2Times_A_Seq2',.02,.46,1.23),
    'B1':('ATK_2Times_B_Seq1',.11,.74,1.16),
    'B2':('ATK_2Times_B_Seq2',.04,.78,1.54),
    'C1':('Attack__3_Times_C_Seq1',.04,.49,.83),
    'C2':('Attack__3_Times_C_Seq2',.18,.87,1.65),
    'Q1':('ComboAttack_Seq1',.12,1.1,1.49),
    'Q2':('ComboAttack_Seq2',.05,1.28,2.12),
    'D':('Defend_Seq',0,.48,1.13),
    'R':('SpinAttackVertical_Seq',.96,2.03,2.78),
    'T':('TornadoAttack_Seq',.32,1.48,2.46),
    'H':('SpinAttackHorizontal_Seq',.36,1.51,2.49),
    'V':('VerticalSlash_Seq',.33,1.34,2.14),
}

def variants(i):
    return [('G%02d'%i, -1),('G%02dRight'%i,1)] if 'A/D' in BOOK[i]['key'] else [('G%02d'%i,0)]

def raw(keys):
    return ('InputTag.Weapon.' if keys in ('LMB','RMB') else 'InputTag.Skill.')+keys.replace('+','.')

def routes(ids):
    result={}
    for i in ids:
        for name,side in variants(i):
            keys=BOOK[i]['key'].replace('A/D','A' if side<0 else 'D')
            assert keys not in result, (ids,keys)
            result[keys]=name
    return result

STARTS=routes(i for i,x in BOOK.items() if x['opener'])
ALL_KEYS=routes([1,2,3,4,5,6,7])
ALL_KEYS.update(STARTS)

class Art:
    def __init__(self,i,name,side):
        x=BOOK[i]
        self.i,self.name,self.side=i,name,side
        self.keys=x['key'].replace('A/D','A' if side<0 else 'D')
        self.links=routes(x['links'])
        # Holding forward through a cast should not swallow its follow-up. Explicit
        # directional edges win, and repeating the opening chord is never inferred.
        if self.keys.startswith('W+') or i in (71,72):
            for key,target in list(self.links.items()):
                held='W+'+key
                if held!=self.keys and held in STARTS:self.links.setdefault(held,target)
        # Holding the side modifier through the first cut still allows the new LMB edge.
        if side and 'LMB' in self.links:
            for key in ('A+LMB','D+LMB'):
                self.links.setdefault(key,self.links['LMB'])
        # Shift+RMB used to resolve to ordinary RMB (or W+RMB). Keep
        # existing continuations where no explicit heave entry is authored.
        if 'RMB' in self.links:self.links.setdefault('Shift+RMB',self.links['RMB'])
        if i==64:
            # The held modifier must not mask the next deliberate button.
            for k in ('LMB','E','T'):
                self.links['Shift+'+k]=self.links[k]
            for direction in ('A','D','W'):
                self.links[direction+'+LMB']=self.links['LMB']
            self.links['W+RMB']=self.links['RMB']
        self.weight=w=x['weight']
        self.family=x['fx']
        self.height=AIR.get(i,0.)
        self.distance=d=x['meters']
        angle={14:90*side,15:48*side,41:42,54:-43,62:90*side,73:90,88:-90}.get(i,0)
        self.bend={15:side*2.9,40:1.6,83:-2.8}.get(i,0.)
        self.forward,self.right=d*cos(radians(angle)),d*sin(radians(angle))
        self.yaw=degrees(atan2(self.right,self.forward))
        self.cd,self.group=CD.get(i,0),'Cooldown.Greatsword.G%02d'%i
        if i in (8,9,24,66,71):
            self.cd,self.group=6,'Cooldown.Combat.Traverse'
        clip=x['motion'].split('+')[-1]
        clip={5:'C2',11:'C2',41:'C2',78:'C2',8:'C2',22:'A2',31:'A1',47:'C2',61:'B2',72:'A2',90:'H'}.get(i,clip)
        # Retain the authored sequence's Q2 skeleton, length and asset path.
        # drive() replaces its tracks from both donors before publishing.
        if i==34:clip='V'
        if i==64:clip='Q2'
        if self.height and i!=67:clip='R'
        self.clip=clip
        src,self.start,hit,end=CLIPS[clip]
        self.src='Sword_'+src
        self.rate={3:1.,8:.83,9:1.18,17:1.18,20:1.,21:.79,24:1.37,30:.86,
                   43:.96,50:.77,51:.69,61:1.10,64:1.,66:1.20,67:1.06,69:.75,71:1.28,
                   72:.84,75:.87,80:.8,82:1.52,85:.88,90:1.03}.get(i,(1.34,1.12,.96)[w])
        if i in (61,72,85):
            self.start={61:.40,72:.19,85:.01}[i]
            end={61:1.86,72:1.35,85:2.22}[i]
        if i==64:self.start,hit,end=.10,.95,1.77
        if i==66:self.start=.57
        if i==71:self.start=1.15
        if i==67:self.start=.14
        if i in (22,43): end+=.23
        if clip=='C1' and abs(d)>6:
            self.rate=.87
        self.end=end
        self.length=end-self.start
        self.hit=hit-self.start
        self.begin=.12*self.rate
        self.stop=max(self.hit+.095*self.rate,self.length*.63)
        # Finish the long entry as the blade bites. Don't translate the held downswing.
        if i==8:self.begin,self.stop=.16,.715
        if i==34:self.begin,self.stop,self.hit=.395,.905,1.06
        if i==49:self.stop=.78
        if i==64:self.begin,self.stop=.185,.49
        if self.height:
            self.begin=max(1.233-self.start,.13*self.rate)
            self.stop=2.-self.start
        if i==67:self.begin,self.stop=.12*self.rate,1.04*self.rate
        if i in (13,16,23,56,60,63,81,89):self.stop=self.length*.68
        self.stop=min(self.length-.21,self.stop)
        self.delay={20:.35,30:.45,50:.60,51:.70,75:.65,80:.4}.get(i,0)*self.rate
        if i in (50,51,75):self.hit=.12*self.rate
        self.impact=self.hit+self.delay
        # Root displacement is consumed by Mover after the mesh notify phase. Leave a
        # planted stance before the floor-gated shockwave, even at 15 Hz.
        if self.height:self.impact=self.stop+.155*self.rate
        if i==67:
            self.hit=self.impact
        self.contacts=contacts(self)
        self.last=max([self.impact]+[t for t,_,_,_ in self.contacts])
        self.open=max(self.last+.078*self.rate,self.stop+.048*self.rate if d else 0)
        if i==3:self.open=.15
        if i==71:self.open=self.stop+.265*self.rate
        self.unlock=min(self.length-.045,self.open+.035*self.rate) if w!=2 else -1.
        self.damage=-(9,16,27)[w] if i!=3 else 0
        if i in (8,9,61,72):self.damage=-12
        if i in (67,71):self.damage=-22

    @staticmethod
    def dive_path(f):
        # Keep a readable break between the launch and plunge. Drive both
        # axes with the same progress so even interpolated keys stay on line.
        crest,release,reach=.53,.70,.25
        if f<crest:
            step=f/crest
            rise=max(0.,(f-.09)/(crest-.09))
            return (reach-.01)*step*step*(3.-2.*step),rise*(2.-rise)
        if f<release:
            return reach-.01*(release-f)/(release-crest),1.
        s=(f-release)/(1.-release)
        thrust=s*s*(2.-s)
        return reach+(1.-reach)*thrust,1.-thrust

    def fraction(self,t):
        x=max(0.,min(1.,(t-self.begin)/(self.stop-self.begin)))
        if self.i==67:
            return self.dive_path(x)[0]
        if self.height:
            # Accelerate out of the coil, then keep the horizontal commitment through descent.
            return x*x*(2.75-1.75*x)
        return x*x*(3-2*x)

    def root(self,t):
        flight=max(0.,min(1.,(t-self.begin)/(self.stop-self.begin)))
        if self.i==67:
            x,lift=self.dive_path(flight)
        else:
            x=self.fraction(t)
            lift=4*flight*(1-flight)
        y=self.bend*sin((2 if self.i==40 else 1)*pi*x)
        return (-100*(self.right*x+y),100*self.forward*x,100*self.height*lift)

def line(a,b,r,offset=0):
    return [(a,offset,b,offset,r)]

def ring(inner,outer,center=0):
    # Closed chords, not a disk: the safety pocket remains empty.
    r=(outer-inner)*.5
    d=outer-r
    return [(center+d*cos(k*pi/8),d*sin(k*pi/8),center+d*cos((k+1)*pi/8),d*sin((k+1)*pi/8),r) for k in range(16)]

def arc(radius,angle=360,heading=0,center=0):
    # Sweep from a shared inner core. Cap width keeps the outside edge on the design radius.
    n=16
    r=radius*sin(radians(angle/(2*n)))/(1+sin(radians(angle/(2*n))))
    if angle==360:
        # Use both ends of each sweep at the rim. At 16 queries the largest
        # inward notch drops from ~18% to <3%, at unchanged vertical reach.
        ends=[((radius-r)*cos(k*pi/n),(radius-r)*sin(k*pi/n)) for k in range(n)]
        return [(center-x,-y,center+x,y,r) for x,y in ends]
    return [(center,0,center+(radius-r)*cos(a),(radius-r)*sin(a),r)
            for a in (radians(heading-angle/2+angle*(k+.5)/n) for k in range(n))]

# radius, coverage, yaw, centre offset
# Individual edges stay inside the Greatsword loadout bounds, including the
# vertical bias on replicated strokes. Travel distance and reach are independent.
MAX_ENDPOINT_CM,MAX_RADIUS_CM=4400,500
AREAS={1:(6.4,138,0,0),4:(5.6,360,0,0),7:(11.8,360,0,0),12:(6.4,360,0,0),17:(14.2,258,0,0),
       20:(13,360,0,6),21:(27,102,0,0),24:(10.5,360,0,0),25:(6.5,164,0,0),29:(7.7,192,0,0),
       32:(6.4,180,-38,0),33:(12.2,184,180,0),36:(6.8,360,0,0),44:(10.6,360,0,0),
       48:(10.4,360,0,0),49:(12.8,360,0,0),50:(7,360,0,4.6),51:(8,360,0,8),66:(15,360,0,0),
       67:(15.5,360,0,0),71:(12.8,360,0,2.4),76:(9.5,192,180,0),81:(8,236,0,0),88:(13.6,134,65,0),
       89:(15.5,44,0,0),90:(22.5,312,0,0)}
# Keep the interior of annular skills open. Use vertical breakup at the wide rims.
RINGS={38:(3,6.8),58:(6,16),68:(4,11.8),75:(7,17)}
WAVES={22:(33,6.6,.49),43:(37,5.6,.55),61:(39,5.4,.60),72:(39,6.4,.6),85:(42,6.8,.75)}
# Distance interval for live contact. Seed from a real position before sweeping.
PASS={5:(1.6,5,4),8:(3.5,37,7.8),9:(2.6,28.5,9.8),10:(9,16,6.7),11:(2.5,11,2.8),14:(1.6,8.4,4),
      15:(3.6,13,5.4),18:(3.5,8,6.6),27:(1.7,5,5.3),31:(3.5,10.5,7.6),35:(2.6,14.5,8.8),40:(2.4,11.5,7.6),
      41:(3.5,9.5,4),42:(.8,5.5,5.2),45:(2.6,6,7.6),47:(3.5,8.5,5.4),52:(1.6,4,6.4),54:(1.6,7.4,5.3),
      55:(5,17,6.8),59:(2.5,9.5,5.4),62:(2.6,10.4,5.2),65:(3.5,24,9),73:(1.8,7.4,5.4),74:(1.6,5.3,5.4),
      78:(3.5,18,4.2),83:(2.6,9.5,7.6),86:(5,21,5.6),87:(1.6,4.4,5)}
LINES={2:(8,4),6:(12.5,5.2),13:(7.6,5.4),16:(18,9.8),19:(13.8,4.1),26:(9,5.2),28:(6.6,4.2),
       30:(11.6,3),39:(10.6,5.1),53:(10.6,4),56:(7,4.2),60:(25.5,6.6),63:(29,4.2),
       69:(43.8,10),77:(9.4,5.2),79:(23.6,5.6),82:(14.8,6.4)}
# Unfold the ridge from the planted stance in four world-anchored sections.
# Extents include the round ends. Duration is shared with the material clock.
HEAVE_LENGTH,HEAVE_WIDTH,HEAVE_STEPS=28.,17.,5
HEAVE_INTERVAL,HEAVE_LIFETIME=.085,1.22
BOOST_LAUNCH=.35
BOOST_REAR=(7.6,112,180)
BOOST_FINISH=(9.2,154,0)

def station(m,meters):
    lo,hi=m.begin,m.stop
    for _ in range(16):
        t=(lo+hi)/2
        if m.fraction(t)*abs(m.distance)<meters:lo=t
        else:hi=t
    return (lo+hi)*.5

def contacts(m):
    i=m.i
    def single(shapes,t=None):return [(m.impact if t is None else t,shapes,False,False)]
    if i==3:return []
    if i==34:
        # Only sample zero can seed a live passage. The planted rear blast
        # doesn't advance the sweep origin. Sample from actual movement so a
        # blocked dash never projects damage to an unvisited endpoint.
        lane=line(0,.6,2.15)
        seed=[(BOOST_LAUNCH-.062,lane,True,False)]
        passage=[(station(m,m.distance*k/5) if k<5 else m.stop+.066,lane,True,False)
                 for k in range(1,6)]
        return seed+single(arc(*BOOST_REAR),BOOST_LAUNCH)+passage+single(arc(*BOOST_FINISH))
    if i in WAVES:
        length,width,duration=WAVES[i]
        out=[]
        for k in range(8):
            a,b=[(length*(1-j/8 if i==72 else j/8)) for j in (k,k+1)]
            shapes=line(a,b,width/2)
            out.append((m.hit+m.rate*duration*k/7,shapes,False,True))
        return out
    if i in PASS:
        start,end,width=PASS[i]
        shapes=line(0,.35,width*.5)
        if i in (14,15,42,62,74,87):shapes=line(0,5.3 if i==14 else 5.1,width*.38)
        if i==65:shapes=line(0,.85,width*.5,-width*.5)
        if i in (41,54,73):shapes=[(0,0,1.35,5.4 if i==54 else -5.4,1.95)]
        if i in (11,27):shapes=line(0,4.25 if i==11 else 7.8,width/2)
        count=7 if end-start>9 else 4
        return [(station(m,start+(end-start)*k/count),shapes,True,False) for k in range(count+1)]
    if i==12:return single(arc(*AREAS[i]),station(m,5))+single(arc(*AREAS[i]),station(m,16))
    if i==70:return [ (station(m,j),[(0,0,1.3,s*5.35,2.15)],True,False) for j,s in ((.1,-1),(4,-1),(7,-1),(14,1),(18,1),(21,1))]
    if i==23:return sum((single([(0,0,12.8,side*8.5,1.7)],station(m,d)) for side,d in ((-1,2),(0,6),(1,11))),[])
    if i==64:
        step=HEAVE_LENGTH/HEAVE_STEPS
        r=2.15
        out=[]
        for k in range(HEAVE_STEPS):
            half=(HEAVE_WIDTH*.5-r)*(.4+.6*k/(HEAVE_STEPS-1))
            lo=1.4 if k==0 else k*step+.28
            hi=(k+1)*step-r
            # Expand from three to five lanes before gaps can open between capsules.
            lanes=(-1.,0.,1.) if half<=1.65*r else (-1.,-.5,0.,.5,1.)
            strips=[(lo,half*y,hi,half*y,r) for y in lanes]
            out.append((m.hit+k*HEAVE_INTERVAL*m.rate,strips,False,True))
        return out
    if i==37:return single([(7,-7,7,7,3.25)])
    if i==84:return single([(6,-8.4,6,8.4,1.4)])
    if i==46:return single([(0,-4,13,4,1.4),(0,4,13,-4,1.4)])
    if i==57:return single(line(0,16,3.4,-4.9)+line(0,16,3.4,4.9))
    if i==80:return single(line(0,8,3.2),m.hit)+single([(8,-13,8,13,2.6)])
    if i in RINGS:return single(ring(*RINGS[i]))
    if i in AREAS:return single(arc(*AREAS[i]))
    length,width=LINES[i]
    t={13:2,16:3,56:2,60:6,63:6}.get(i)
    return single(line(0,length,width*.5),station(m,t) if t else None)


def blade_windows(m):
    """Explicit visual intent. Use the blade clock, not delayed damage or root travel."""
    intent = BOOK[m.i].get('blade')
    if not intent:
        return []
    if intent == 'heave':
        return [('Pierce', m.stop-.12, m.stop, m.stop+.26, m.hit, 6., 1.)]
    if intent == 'landing':
        return [('Strike', m.stop-.04, m.impact-.03, m.impact+.18, min(m.length, m.impact+.36), 0., 1.)]
    if intent == 'rush':
        return [('Strike', m.hit-.10, m.hit, m.hit+.37, m.hit+.55, 0., 1.)]
    assert m.clip == 'V' and intent in ('chop','plant')
    touch = CLIPS['V'][2]-m.start
    return [('Plant' if intent == 'plant' else 'Strike', touch-.105, touch-.035,
             touch+(.38 if intent == 'plant' else .25), touch+.48, 0., 1.)]

ARTS=[Art(i,name,side) for i in BOOK for name,side in variants(i)]
