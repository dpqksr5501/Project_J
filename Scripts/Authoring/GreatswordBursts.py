"""Layered, clock-driven ink cuts. One section per independent beat, two local
slots, one distant slot. The wheel travels as a unit, rock fragments move per seed.
Geometry is authored in metres relative to a ground point on the actor axis.
"""
from math import atan2,sin,cos,radians,pi,hypot
from GreatswordRoutes import BOOST_LAUNCH, BOOST_REAR, BOOST_FINISH
from random import Random
from GreatswordRoutes import ARTS, WAVES, AREAS, RINGS, LINES, PASS, HEAVE_LENGTH, HEAVE_WIDTH, HEAVE_STEPS, HEAVE_LIFETIME

import json
from pathlib import Path
from GreatswordBurstMaterial import FOLDER,MATERIALS,PARTICLES,MESHES,materials,face_v,SHEAR,BLAST,RECALL
from BladeArcGuide import cross,unit,interpolate

PATHS=json.loads(Path(__file__).with_name('GreatswordBladePaths.json').read_text(encoding='utf8'))

def bevel_path(points):
    """Round sharp turns of the main crescent without delaying the blade tip."""
    n=len(points)-1
    yield 0.,points[0]
    for j,(a,b,c) in enumerate(zip(points,points[1:],points[2:]),1):
        incoming=tuple(y-x for x,y in zip(a,b))
        outgoing=tuple(z-y for y,z in zip(b,c))
        dot=sum(u*v for u,v in zip(incoming,outgoing))
        if dot>=.97*hypot(*incoming)*hypot(*outgoing):
            yield j/n,b
            continue
        # Quadratic corner cut inside the adjacent chords. Evaluate the same
        # weights on the original phase, so later knots never shift in time.
        for near,far in ((.27,.03),(.03,.27)):
            yield (j+far-near)/n,tuple(y-near*u+far*v for y,u,v in zip(b,incoming,outgoing))
    yield 1.,points[-1]


# A recipe selects the response at the active beat, not a class-wide slash.
# The independent glow on gathering, airborne and terrain-only beats is
# painted in the material on their own existing UV islands.
def blade_turn(points, fallback):
    """Dominant yaw of the actor-local tip. Reject near-vertical or ambiguous swings."""
    # Integrate projected swept area. A tip close to the grip has little
    # leverage, so a wrap through +/-180 or a short recoil can't flip it.
    cross_sum=energy=0.
    for (x,y,z),(u,v,w) in zip(points,points[1:]):
        cross_sum+=x*v-y*u
        energy+=hypot(u-x,v-y,w-z)*.5*(hypot(x,y)+hypot(u,v))
    if energy<1200. or abs(cross_sum)<.24*energy:return fallback
    return 1 if cross_sum>0 else -1


def downward(points):
    """A dominant descending stroke has no meaningful left/right sweep."""
    if len(points)<4 or blade_turn(points,0):
        return False
    peak=max(range(len(points)),key=lambda i:points[i][2])
    drop=points[peak][2]-points[-1][2]
    width=max(p[1] for p in points)-min(p[1] for p in points)
    return peak<len(points)-2 and drop>110 and width<.8*drop


def response(i,label,clip=None):
    if label.startswith('Gather') or label=='Lift67' or i==64:
        return None
    if i in WAVES:return 'wave'
    if i in RINGS:return 'annulus'
    if label=='Split34' or i in (7,20,24,44,48,50,51,66,67,71):return 'pressure'
    if i==70:return 'passage'
    if i in LINES or i in (8,9,11,23,27,30,35,37,46,55,57,78,80,84,86):return 'cleave'
    if downward(PATHS.get(label,())) or (clip=='V' and label in PATHS):return 'fall'
    return 'sweep'


# Number of folds, longitudinal subdivisions and relative thickness.
# Paired contacts share the budget. Large rotations need more stations
# along the arc, while a thrust is weighted toward the leading edge.
def folds(i,kind,weight):
    if i==90:return (0,0,0.)  # existing open crown already fills the budget
    if i in (46,57):return (2,9,.62)
    if i in (63,69):return (3,23,1.1)
    if i in (4,12,21,36,49):return (3,40,1.24)
    if i in (1,25,26,8):return (7,32,1.)
    if kind=='wave':return (5,32,1.15)
    if kind=='passage':return (3,26,.71)
    if kind=='sweep':return (4+weight,30,.83+.19*weight)
    if i in (6,19,30):return (4,26,1.18)
    return (3+weight,28,.73+.21*weight)


class Cut:
    swing=0
    vertical=False
    surface=None
    lod=0

    def __init__(self,seed):
        self.v=[]
        self.f=[]
        self.rng=Random(seed*1009+317)

    def tube(self,layer,points,radius,*,start=0.,end=1.,crescent=False):
        # Parallel-transport a closed section around a curved path. One vertex
        # at each tip keeps the taper closed even at grazing camera angles.
        phases=None
        if crescent and not self.lod:
            phases,points=zip(*bevel_path(points))
        steps=len(points)-1
        count=5 if layer==0 else 4
        first=len(self.v)
        prior=None
        for j,pt in enumerate(points):
            s=phases[j] if phases else j/steps
            axis=[b-a for a,b in zip(points[max(0,j-1)],points[min(steps,j+1)])]
            if hypot(*axis)<.0001:axis=[1.,0.,0.]
            axis=unit(axis)
            if prior is None or hypot(*cross(axis,prior))<.01:
                prior=(0,0,1) if abs(axis[2])<.83 else (0,1,0)
            up=unit(cross(axis,prior))
            prior=cross(up,axis)
            scale=radius*sin(pi*s)**.57*(.86+.14*cos(s*17.))
            index=len(self.v)
            tip=j in (0,steps)
            for k in range(1 if tip else count):
                a=k*2*pi/count+s*2.28
                # Widen both axes of the closed section at every LOD. Only
                # the near level needs the extra samples on the turning tips.
                width,height=sin(a),cos(a)
                if crescent:width,height=2.2*width,1.6*height
                vertex=tuple(100*(p+scale*(u*width+n*height)) for p,u,n in zip(pt,up,prior))
                self.v.append((layer+.875*(start+(end-start)*s),k/(count-1),vertex))
            if j:
                for k in range(count):
                    a=index+k
                    b=index+(k+1)%count
                    if j==1:tri=(first,b,a)
                    elif tip:tri=(a-count,b-count,index)
                    else:tri=(a-count,b-count,b,a-count,b,a)
                    self.f.extend((idx,) for idx in tri)

    def band(self,layer,steps,fn):
        # Only a surface stain or a few centimetres of flying sparks use an
        # open strip. Never stretch a coloured face between two blade paths.
        if layer<6:
            line=[]
            for j in range(steps+1):
                s=j/steps
                a,b=fn(s)
                mix=.67+.17*sin(5.*s+layer)
                line.append(tuple(x+mix*(y-x) for x,y in zip(a,b)))
            self.tube(layer,line,.066 if layer==0 else .026)
            return
        for j in range(steps+1):
            s=j/steps
            n=len(self.v)
            self.v.extend((layer+.875*s,v,tuple(x*100 for x in xyz)) for v,xyz in enumerate(fn(s)))
            if j:self.f.extend((k,) for k in (n-2,n-1,n,n,n-1,n+1))

    def blade(self,points,center,yaw):
        # The actual hand and tip have already been sampled in actor space.
        # Undo the authored world-burst offset before baking the moving edge.
        c,s=cos(radians(yaw)),sin(radians(yaw))
        path=[]
        for n in range(17):
            x,y,z=interpolate(points,range(len(points)),(len(points)-1)*n/16)
            x=x*.01-center
            y*=.01
            path.append((c*x+s*y,c*y-s*x,max(.09,z*.01+.90)))
        self.tube(4,path,.021)
        for j in (4,8,12):
            a,b=path[j-2],path[j+2]
            self.sparks(path[j],atan2(b[1]-a[1],b[0]-a[0]),3,.61,.74)

    def plume(self,point,angle,radius,*,swept=False,motion=0,progress=0.):
        # A closed proxy for a spherical volume. Face IDs reconstruct its
        # local coordinates in the material, avoiding a second UV channel.
        if self.surface:radius*=.78 if swept else .89
        sector=round(angle*16/pi)%32
        arc=sector*pi/16
        dx,dy=cos(arc),sin(arc)
        # Keep the local-space ray transform in GreatswordBurstMaterial in sync.
        stretch=(1.72,.73,.56) if swept else (1.37,.72,.77)
        for face in range(6):
            start=len(self.v)
            axis=face//2
            side=1 if face%2 else -1
            for s,v in ((0,0),(1,0),(1,1),(0,1)):
                p=[s*2-1,v*2-1]
                p.insert(axis,side)
                x,y,z=(u*w*radius for u,w in zip(p,stretch))
                coords=tuple(100*(a+b) for a,b in zip(point,(dx*x-dy*y,dy*x+dx*y,z)))
                self.v.append((32+6*(sector+32*int(swept))+face+.75*s,face_v(motion,progress,v)+(64 if self.surface else 0),coords))
            tri=(0,1,2,0,2,3) if (side>0)!=(axis==1) else (0,2,1,0,3,2)
            self.f.extend((start+i,) for i in tri)

    def stone(self,point,angle,size):
        # Closed irregular octahedron. Stable UV on each facet encodes both
        # the launch angle (half-float safe) and a static face value.
        r=self.rng.uniform
        size*=.62
        x,y,z=point
        key=26+(round(angle*32/pi)%64)/64
        belt=[]
        for i in range(4):
            a=angle+pi*.5*i+r(-.29,.29)
            d=size*r(.64,1.23)
            belt.append((x+cos(a)*d,y+sin(a)*d,z+size*r(-.24,.22)))
        for side in (-1,1):
            tip=(x+size*r(-.36,.36),y+size*r(-.38,.37),z+side*size*r(.49,1.21))
            for i in range(4):
                start=len(self.v)
                light=r(.12,.51) if side<0 else r(.43,1.)
                for pos in (tip,belt[i],belt[(i+side)%4]):
                    self.v.append((key,light,tuple(v*100 for v in pos)))
                self.f.extend((v,) for v in range(start,start+3))

    def flake(self,origin,delta,width,hot=False):
        dx,dy,dz=delta
        x,y,z=origin
        size=max(.001,hypot(dx,dy))
        lift=self.rng.uniform(.24,1.43)
        def along(s):
            h=min(.027,width*.46)*(1.-s*.69)
            return tuple((x+s*dx-m*dy/size*h,y+s*dy+m*dx/size*h,
                          z+s*dz+4*lift*s*(1-s)+m*h*.72) for m in (-1,1))
        self.band(self.rng.randrange(12,18) if hot else self.rng.randrange(7,12),4,along)

    def sparks(self,at,angle,n,power,up=1.):
        r=self.rng.uniform
        for j in range(n):
            phi=angle+r(-1.25,1.25)
            d=r(.4,3.6)*power
            self.flake(at,(cos(phi)*d,sin(phi)*d,r(-.15,2.4)*power*up),
                       r(.014,.05) if j%3 else r(.052,.185),j%3!=0)

    def embers(self,at,angle,length,lift,width):
        # Thin, curved paths peel from the contact, away from the actor.
        r=self.rng.uniform
        dx,dy=cos(angle),sin(angle)
        x,y,z=at
        drift=r(-.32,.32)*length
        def along(s):
            f=length*s
            h=min(.026,width*.62)*(1.1-.65*s)
            yoke=drift*s*s
            return tuple((x+dx*f-dy*(yoke+w*h),y+dy*f+dx*(yoke+w*h),
                          z+lift*s*(1.7-1.35*s)+w*h*.82) for w in (-1,1))
        self.band(self.rng.randrange(18,26),4,along)

    def crest(self, points, strength=1.):
        """Ember folds in a transported local frame on the authored guide (metres)."""
        # Counter-phased flanks leave gaps at the leading edge. The clock runs
        # along the original point order, including a mirrored return strike.
        count,runs,scale=folds(self.skill,self.surface,self.weight)
        if not count:return
        count=(count,min(4,(count+1)//2),min(2,(count+2)//3))[self.lod]
        runs=(runs,max(6,runs//2),max(4,runs//4))[self.lod]
        strength*=scale
        for lane in range(count):
            phase=lane*2.39+self.bank
            width=(.52,.36,.31,.24,.14,.095,.078)[lane]*strength
            start=(0.,.04,.17,.12,.015,.34,.08)[lane]
            end=(1.,.89,.98,.78,.69,.93,.98)[lane]
            for i in range(runs+1):
                s=i/runs
                u=start+s*(end-start)
                f=u*(len(points)-1)
                k=min(len(points)-2,int(f))
                p,q=points[k:k+2]
                x,y,h=(a+(b-a)*(f-k) for a,b in zip(p,q))
                dx,dy=q[0]-p[0],q[1]-p[1]
                length=max(.001,hypot(dx,dy))
                roll=phase+u*(.48 if self.vertical else 2.94 if self.surface in ("wave","passage") else 5.1)
                arch=sin(pi*s)**.74
                radius=(.16+.076*lane)*strength
                offset=radius*(.74+.26*arch)
                idx=len(self.v)
                for v in (0.,.5,1.):
                    w=(2*v-1)*width*(.012+.988*arch)
                    # Bend the flanks out of the plane around the unchanged hot
                    # spine. At grazing angles this leaves a sliver of body.
                    bevel=abs(w)*(.10 if lane%2==0 else -.10)
                    dist=offset*cos(roll)+w*sin(roll+.7)+bevel*cos(roll+.7)
                    z=h+offset*sin(roll)+w*cos(roll+.7)-bevel*sin(roll+.7)
                    xyz=(x-dy/length*dist,y+dx/length*dist,max(.038,z))
                    self.v.append((.875*s,2.+2.*lane+v,tuple(c*100 for c in xyz)))
                if i:
                    for m in (idx-3,idx-2):
                        self.f.extend((b,) for b in (m,m+1,m+3,m+3,m+1,m+4))

    def pressure(self, radius, inner=0., angle=360.):
        """Outward and upward expanding lobes; no sweep or shared swing axis."""
        # Keep rings hollow and a partial ground fan inside its sector.
        small=self.skill in (58,67,75)
        n,segments=(((5,3),(4,2),(3,2)) if small else
                    ((7,3),(5,3),(4,2)) if self.skill in (7,66) else
                    ((9,4),(6,3),(4,2)))[self.lod]
        for j in range(n):
            a=radians(angle)*((j+.5+.11*sin(5.7*j))/n-.5) if angle<360 else j*2*pi/n+.11*sin(5.7*j)
            height=(1.6+2.25*(.5+.5*sin(j*2.41)))*(.82+.18*cos(a))
            height*=.66 if inner else (1. if self.skill==24 else .77+.28*self.weight)
            reach=(radius-inner)*(.17+.23*(.5+.5*cos(j*3.79)))
            for i in range(segments+1):
                t=i/segments
                w=.12+(.58+.42*sin(j+1.))*sin(pi*t)**.68
                d=inner+.16+reach*t**1.56
                h=.04+height*t*(1.36-.36*t)
                idx=len(self.v)
                for v in (0.,.5,1.):
                    y=w*(v*2-1)
                    self.v.append((.875*t,18.+2*(j%4)+v,
                                   (100*(d*cos(a)-y*sin(a)),100*(d*sin(a)+y*cos(a)),100*(h+.21*y))))
                if i:
                    for k in (idx-3,idx-2):
                        self.f.extend((b,) for b in (k,k+1,k+3,k+3,k+1,k+4))

    def sweep(self,radius,angle,heading=0,center=0,*,inner=0,sign=1,bank=.2,ground=False,inward=False,recall=False,rooted=False):
        r=self.rng.uniform
        segments=max(17,round(angle/9.35))
        def point(s,d,h):
            a=radians(heading+sign*angle*(s-.5))
            return (center+d*cos(a),d*sin(a),h)
        span=radius-inner
        # Let the middle of a crescent carry the reach, then release its
        # tips. A ring keeps its hole and a slam stays close to the ground.
        curve=angle<240 and not ground
        lift=min(1.32,1.+.036*max(0.,span-4.))
        flow=sign if ground or not self.swing else self.swing
        reverse=flow!=sign
        if not ground:
            # A sweeping front with a short, offset returning thread. It never
            # closes a flat disc, including when the damage covers 360 degrees.
            for k in range(3):
                n=segments if not k else max(11,segments//2)
                path=[]
                for j in range(n+1):
                    s=j/n
                    f=s if k==0 else (.07 if k==1 else .44)+s*.46
                    d=inner+span*((.46+.47*sin(pi*f)**.58+.033*f if curve else .48+.36*sin(pi*f)**.72+.093*f)-.09*k)
                    if rooted:
                        # The near shoulder starts at the last passage station.
                        d=min(d,1.35+(radius-1.35)*sin(pi*f)**.72)
                    h=.91+bank*(f-.5)*3+.53*sin(6*f+.61*k)+.19*k
                    path.append(point(f,d,max(.16,.18+(h-.18)*lift)))
                first=len(self.v)
                if not k and self.surface=='sweep':
                    self.crest(path,min(1.25,span/6.))
                self.tube(k,path,(.065,.019,.013)[k],crescent=curve and k==0)
                if reverse:
                    # Reverse only the paint clock. The original point order,
                    # transported section, position and triangle winding stay intact.
                    for idx in range(first,len(self.v)):
                        u,v,p=self.v[idx]
                        self.v[idx]=(2*k+.875-u,v,p)
        self.band(6,segments,lambda s:(point(s,inner+span*.07,.052),point(s,radius,.08)))
        n=round(angle/(14 if ground else 19))+4
        for j in range(n):
            s=(j+r(.14,.86))/n
            a=radians(heading+sign*angle*(s-.5))
            d=inner+span*(r(.37,.86) if ground else .42+.34*sin(pi*s)**.72+r(-.13,.12))
            h=r(.41,1.38) if ground else max(.25,.87+bank*(s-.5)*3+.47*sin(s*6.)+r(-.25,.44))
            radius3=min(2.72 if ground else 2.5,.36+span*r(.145,.265))*(.88 if ground else .73)
            self.plume(point(s,d,h),a if ground else a+1.34*flow,radius3,swept=not ground,
                       motion=RECALL if (inward or (recall and j%3==1)) else BLAST if ground else SHEAR,
                       progress=(d-inner)/span if ground else 1.-s if reverse else s)
            self.stone(point(s,d,.08),a+sign*r(.16,1.),r(.026,.107 if ground else .073))
            if ground and j%3==0:
                # Separated lashes of energy rip away from the impact in
                # different directions, leaving gaps between broken sectors.
                path=[]
                for l in range(7):
                    u=l/6
                    k=inner+(d-inner)*(.5+.81*u)
                    z=.08+sin(pi*u)*h*.71+u*u*h*.91
                    path.append(point(s+sign*(u-.5)*.043,k,z))
                self.tube(0 if not j else 2,path,r(.013,.033))
        for j in range(min(48,round(angle/8)+11)):
            s=r(.045,.955)
            a=radians(heading+sign*angle*(s-.5))
            d=inner+span*r(.34,.87)
            theta=a+flow*r(.14,1.46)+(pi if inward else 0.)
            self.embers(point(s,d,r(.14,.63)),theta,min(4.6,span*r(.16,.54)),
                        r(.61,3.25 if ground else 2.4)*lift,r(.012,.038))
        # Grit flicks tangentially from the outer tip. Keep long arcs within
        # the same triangle budget as the radial impacts.
        if not ground and angle<200:
            for j in range(12):
                f=.49+j*.04
                a=radians(heading+sign*angle*(f-.5))
                h=.76+bank*(f-.5)*2.4+.31*sin(6*f)
                self.embers(point(f,inner+span*(.51+.29*sin(pi*f)),max(.16,h)),a+flow*(1.05+.08*(j%5)),
                             min(3.1,span*.41)*(.59+.18*(j%4)),.14+.25*(j%5),.019+.005*(j%3))

    def fall(self,points,radius,angle,heading):
        # Sample the descending half in actor space. The silhouette follows
        # the blade plane. The original sector still describes ground reach.
        peak=max(range(len(points)),key=lambda j:points[j][2])
        samples=points[max(0,peak-1):]
        size=min(1.45,.88+.086*radius)
        width=.01*(samples[-1][1]-samples[0][1])
        side=1 if width>=0 else -1
        entry=max(.16,min(1.42+.24*self.weight,1.79-abs(width)))
        lift=max(0.,1.51-.01*samples[0][2])
        line=[]
        for j in range(25):
            t=j/24
            x,y,z=interpolate(samples,range(len(samples)),t*(len(samples)-1))
            # Project the shoulder-to-tip tilt, then settle at the measured
            # tip. Extra width is released at the entry, not at contact.
            bend=sin(pi*t)
            line.append((x*.01*size+.48*t+.52*bend,
                         y*.01-side*(1.-t)*entry+side*.56*bend,
                         .12+(.72+.01*z+lift*(1.-t))*(1.-t**2.5)+.29*bend))
        if self.surface:
            self.crest(line,.85+.11*self.weight)
        self.tube(0,line,.043)
        for side in (-1,1):
            edge=[(x+side*.21*sin(i*pi/24),y+side*(.13+.23*sin(i*pi/24)),z)
                  for i,(x,y,z) in enumerate(line)]
            self.tube(1 if side<0 else 2,edge,.022)
        # Short jets break out from the low end toward the sides. Never
        # trace the edge of the sector as a second, horizontal sword.
        self.band(6,24,lambda s:tuple((d*cos(radians(heading+angle*(s-.5))),
                                      d*sin(radians(heading+angle*(s-.5))),z)
                                     for d,z in ((radius*.07,.052),(radius,.08))))
        hit=line[-1]
        for j in range(14):
            t=(j+.5)/14
            theta=radians(heading+angle*(t-.5))
            d=radius*(.34+.42*abs(sin(j*2.19)))
            # Let the broken fronts fan out from one low flash. Alternating
            # short/long fractures keep the terrain visible between them.
            dx,dy=d*cos(theta)-hit[0],d*sin(theta)-hit[1]
            a=atan2(dy,dx)
            reach=hypot(dx,dy)
            at=(hit[0]+dx*.26,hit[1]+dy*.26,.16+.11*sin(pi*t))
            self.plume(at,a,min(1.1,.49+.12*reach),motion=BLAST,progress=.09+.29*t)
            self.stone(at,a,.045)
            self.embers(hit,a,reach,.52+.34*sin(j*1.82),.019)
            if j%(5 if radius>18. else 2)==1:
                lash=[(hit[0]+dx*u,hit[1]+dy*u,.09+(.29+.18*sin(j))*sin(pi*u))
                      for u in (0.,.22,.47,.72,1.)]
                self.tube(2,lash,.017)
        self.sparks(hit,0.,16,1.04+.15*self.weight)

    def cleave(self,shape,power=1.,rise=False,grade=0.,reverse=False,paired=False):
        x,y,b,c,half=shape
        dx,dy=b-x,c-y
        length=max(.01,hypot(dx,dy))
        nx,ny=-dy/length,dx/length
        aim=atan2(dy,dx)
        r=self.rng.uniform
        def lane(s,side,z):
            return (x+dx*s+nx*side,y+dy*s+ny*side,z)
        steps=max(12,min(36,int(length*1.12)))
        self.band(6,steps,lambda s:(lane(s,-half,.079),lane(s,half,.091)))
        for j in range(3):
            path=[]
            for l in range(steps+1):
                s=l/steps
                k=1.-s if reverse else s
                side=(.58 if j==1 else -.53 if j==2 else .0)+.24*sin(5*s+j*.92)
                h=power*(1.62 if rise else .91)*(1.43 if j==0 else .82)
                z=.19+h*(sin(s*pi)**.73)*(.7+.64*(s if rise else 1-s))+max(0.,grade*(s-.5))
                if self.vertical and not reverse:
                    # Strike downward near the player, then carry only
                    # a ground fracture to the end of the line.
                    side=.59*side-min(.64,1.28/max(.15,half))*(1.-s)**3
                    z=.13+max(0.,grade*(s-.5))+min(h,1.87)*(1.-s)**2*(1.14+.53*sin(s*2*pi))
                path.append(lane(k,side*half,z))
            if not j and self.surface=='cleave':
                self.crest(path,min(1.28,half*.36))
            self.tube(j,path,(.046,.019,.016)[j])
        count=min(13 if paired else 19,8+int(length*.78))
        for j in range(count):
            s=(j+r(.12,.89))/count
            side=1 if j%2 else -1
            offset=side*half*r(.16,.68)
            h=r(.25,1.06)*power*min(1.3,.9+.09*half)
            self.plume(lane(s,offset,h),aim+side*r(.26,.91),r(.79,1.36)*min(1.6,power)*min(1.16,.94+.05*half),swept=True,
                       motion=RECALL if reverse else BLAST if rise and j%3==1 else SHEAR,progress=1.-s if reverse else s)
            self.stone(lane(s,offset,.06),aim+side*r(.41,1.57),r(.026,.091))
            self.embers(lane(s,offset,.04),aim+side*r(.25,1.39),r(.5,2.1),h*2.36,r(.014,.031))
        self.sparks(lane(.41,0,.15),aim,9 if paired else 12,power,1.38 if rise else .67)
        for j in range(14):
            side=1 if j%2 else -1
            self.embers(lane(r(.21,.8),side*r(.21,.64)*half,.2),aim+side*r(.16,.81),
                        r(1.,3.5)*power,r(1.,3.65)*power,r(.015,.037))

    def passage(self,m,first,last,power):
        # Sweep a single edge between contact stations in the release frame.
        # Montage translations use mesh axes (-right,forward,up) in cm.
        a,shapes,_,_=m.contacts[first]
        b=m.contacts[last][0]
        x,y,dx,dy,half=shapes[0]
        r=self.rng.uniform
        u0,v0,_=m.root(a)
        def anchor(s):
            u,v,_=m.root(a+(b-a)*s)
            return (v-v0)*.01,(u0-u)*.01
        def path(s):
            X,Y=anchor(s)
            arc=sin(s*pi)
            return ((X+x,Y+y,.18+.14*arc),(X+dx+.34*arc,Y+dy*(.81+.19*arc),.45+1.4*arc))
        def dust(s):
            X,Y=anchor(s)
            return (X+x,Y+y,.075),(X+dx,Y+dy,.094)
        spine=[tuple(x+.63*sin(pi*j/24)*(y-x) for x,y in zip(*path(j/24))) for j in range(25)]
        if self.surface=='passage':self.crest(spine)
        self.tube(0,spine,.057)
        self.band(6,24,dust)
        # Let the two crossing passes shed a short broken wake. Sample the
        # displacement curve instead of stretching smoke across the whole gap.
        for j in range(7):
            f=(j+.5)/7
            X,Y=anchor(f)
            U,V=anchor(f+.025)
            self.plume((X+dx*.58,Y+dy*.44,.42+.54*sin(f*pi)),
                       atan2(V-Y,U-X),.59+.31*sin(f*pi),swept=True,motion=SHEAR,progress=f)
        for j in range(26):
            s=r(.05,.95)
            X,Y=anchor(s)
            f=r(.42,.96)
            self.embers((X+dx*f,Y+dy*f,.22+.36*sin(pi*s)),
                        r(-.14,.78)*(1 if dy>0 else -1),r(.74,3.15)*power,
                        r(.5,2.3)*power,r(.02,.048))

    def slab(self,point,angle,size):
        # A sheared layer with a bright broken edge and a tapered underside.
        # All twelve facets share the same velocity key so they stay closed.
        r=self.rng.uniform
        x,y,z=point
        c,s=cos(angle),sin(angle)
        key=26+(round(angle*32/pi)%64)/64
        tilt,thickness=r(-.72,.72),r(.24,.54)
        corners=[]
        for a,b in ((-1,-1),(1,-1),(1,1),(-1,1)):
            u=a*r(.25,.62)
            v=b*r(.43,1.03)
            h=r(-.12,.12)
            corners.append((u,v,h))
        pts=[]
        for lower in (False,True):
            for u,v,h in corners:
                if lower:u,v=u*.72+.19,v*.67-.12
                w=h+tilt*v-.35*u+(.18 if not lower else -thickness)
                pts.append(tuple(100*(p+size*d) for p,d in zip((x,y,z),(u*c-v*s,u*s+v*c,w))))
        for j,(a,b,c,d) in enumerate(((0,1,2,3),(7,6,5,4),(4,5,1,0),(5,6,2,1),(6,7,3,2),(7,4,0,3))):
            for face in ((a,b,c),(a,c,d)):
                light=r(.66,.99) if j==0 else r(.08,.32) if j==1 else r(.28,.69)
                for idx in face:
                    self.f.append((len(self.v),))
                    self.v.append((key,light,pts[idx]))

    def bedrock(self,origin,side,height,depth,width,seed):
        # A crooked five-sided plate hinged into the floor. UV.y is the height
        # weight, so a whole bank can rise while its roots stay put.
        r=Random(seed).uniform
        x,y=origin
        ring=[]
        for i in range(5):
            a=2*pi*(i+r(-.2,.2))/5
            ring.append((depth*cos(a),width*sin(a),r(.28,1.05)))
        lean=r(.24,.67)
        pts=[]
        for top in (0,1):
            for dx,dy,h in ring:
                w=h*height if top else 0.
                pts.append((100*(x+dx*(1.-.48*top)+w*.38),
                            100*(y+dy*(1.-.39*top)+side*w*lean),100*(w-.19)))
        key=r(.04,.8)
        def face(a,b,c,mode):
            for j in (a,b,c):
                self.f.append((len(self.v),))
                self.v.append((mode+(.04+.78*((key+j%5*.413)%1.)),
                               (pts[j][2]+19.)/900. if j>=5 else 0.,pts[j]))
        for j in range(5):
            n=(j+1)%5
            face(j,n,j+5,27+j%3)
            face(j+5,n,n+5,27+j%3)
        for j in range(1,4):face(5,5+j,6+j,30)

    def heave(self,lod):
        # Drop whole fragments, never simplify across UV timing or volume
        # faces. Consume the same random stream for retained landmarks.
        assert 0<=lod<=2
        omitted=Cut(64)
        omitted.rng=self.rng
        steps=((0,.35,.62,1.),(0,.35,.62,1.),(0,.62,1.))[lod]
        # One draw for the travelling rupture. Staggered low smoke keeps the
        # centre readable. Each ejected stone is a closed ballistic fragment.
        r=self.rng.uniform
        step=HEAVE_LENGTH/HEAVE_STEPS
        for k in range(HEAVE_STEPS):
            start=len(self.v)
            x0=k*step
            u=k/(HEAVE_STEPS-1)
            width=HEAVE_WIDTH*.5*(.55+.45*u)
            def floor(s):
                x=x0+step*s
                w=width*(.84+.12*sin(s*8.+k))
                return ((x,-w,.055),(x,w,.055))
            self.band(6,(9,5,3)[lod],floor)
            for side in (-1,1):
                a=side*(.85+r(-.25,.33))
                y=side*width*r(.25,.51)
                points=[]
                for j in range(7):
                    s=j/6
                    points.append((x0+step*s,y*(.32+.89*s)+r(-.44,.44),r(.05,.27)))
                self.tube(5,points[::(2 if lod<2 else 3)],.118)
                # Keep a clear central lane and step the outer plate heights
                # up towards the terminal fan instead of cloning a wall.
                for j in range((3,2,1)[lod]):
                    seed=919+k*26+j*7+side
                    jitter=Random(seed+32).uniform
                    h=(.91+u*1.28+u*u*3.41)*(1.,.64,.51)[j]*jitter(.75,1.2)
                    dx=(.46,.74,.26)[j]+jitter(-.1,.10)
                    span=(.39,.20,.61)[j]+jitter(-.09,.09)
                    self.bedrock((x0+dx*step,side*width*span),side,h,
                                 (1.26-.22*j)*jitter(.73,1.23),(.18-.027*j)*width,seed)
                if k==HEAVE_STEPS-1 and lod<2:
                    self.bedrock((x0+step*.62,side*1.24),side,7.75 if side>0 else 6.58,1.36,1.35,44+side)
                root=points[3]
                height=r(1.3,2.8)+2.35*u
                self.tube(1,[(root[0]+3.35*s*s,root[1]+side*(2.5*s-1.73*s*s),
                              .08+height*s*(1.65-.65*s)) for s in steps],.071)
                for j in range(3):
                    d=r(.3,.92)
                    spread=side*(.09 if j==0 else .48 if j==1 else .65)*width
                    plumes=self if j<(3,2,0)[lod] else omitted
                    plumes.plume((x0+step*d,spread,.36+r(.03,.85)*(1.+j*.74+u)),
                               a+r(-.53,.53),r(1.15,1.78)+.42*u,swept=j==1,
                               motion=BLAST,progress=k/7)  # face_v stores the station as a 3-bit index
                for j in range(5):
                    xyz=(x0+r(.45,step-.2),r(.08,.79)*side*width,r(.07,.33))
                    angle=a+r(-.97,.98)
                    if j<2:
                        (self if j<2-lod else omitted).slab(xyz,angle,r(.15,.42))
                        continue
                    if lod:
                        omitted.stone(xyz,angle,r(.034,.12))
                        continue
                    self.stone(xyz,angle,r(.034,.12))
                    skew=(.29+.17*(j%3))*side
                    for n in range(len(self.v)-24,len(self.v)):
                        tile,v,(x1,y1,z1)=self.v[n]
                        z=z1-100*xyz[2]
                        self.v[n]=(tile,v,(x1+skew*z,y1-.36*z,z1*(.7 if j%2 else 1.2)))
                for j in range(5):
                    sparks=self if j<(5,2,1)[lod] else omitted
                    sparks.embers((x0+r(.4,step),y,.15),a+r(-.65,.64),r(1.8,5.1),
                                r(2.1,6.4) if j else 10.+7.*u,r(.018,.044))
                (omitted if lod else self).sparks(root,a,3,1.76,1.82)
            for j in range(start,len(self.v)):
                tile,v,p=self.v[j]
                if tile<32:self.v[j]=(tile,v+2*k,p)

    def crown(self,radius,center,inner=0.,height=4.,count=22):
        r=self.rng.uniform
        for j in range(count):
            a=j*2*pi/count+r(-.08,.08)
            d=r(max(.65,inner),radius*.92)
            h=height*r(.27,1.08)
            pt=(center+d*cos(a),d*sin(a),.12)
            self.stone(pt,a,r(.041,.13))
            if j%2==0:
                self.plume((pt[0],pt[1],h*.33),a,min(1.78,.56+h*.33),motion=BLAST,progress=d/radius)
            self.embers(pt,a+r(-.16,.16),r(.45,1.22)*h,h*1.71,r(.015,.034))

    def flying(self,width,skill):
        # The shader translates the entire crest. Sweep low across the ground,
        # or lift an oblique edge out of the floor.
        r=self.rng.uniform
        rising=skill in (43,85)
        def edge(s,j):
            arc=1.-s*s
            x=16.-(1.51 if rising else 2.52)*s*s-.54*j+.14*sin(4.*s+j)
            y=s*width*.49
            if rising:
                # Separate the rising outer slash from its receding wake.
                sign=1 if skill==43 else -1
                y=sign*(y*(.46 if not j else .72)+.35*sin(3.*s+.9*j)-.3*j)
                z=.20+(4.85 if skill==85 else 3.93)*(s+1)*.51+.25*sin(s*3.+j)
            elif skill==22:
                z=1.1-.97*s+.39*arc+.23*sin(s*4.+j)
            else:
                z=1.01+.58*s+.34*arc+.24*sin(s*3.+j)
            return (x,y,max(.1,z-.25*j))
        for j in range(3):
            path=[edge(k/12-1.,j) for k in range(25)]
            if not j and self.surface=='wave':self.crest(path)
            self.tube(j,path,(.065,.027,.017)[j])
        count=19
        for j in range(count):
            s=((j+r(.07,.95))*2/count-1.)
            x,y,z=edge(s*.88,0)
            radius=r(.7,1.)*(1.49 if rising else 1.16)
            self.plume((x-r(.36,2.14),y,max(.21,z*r(.45,1.05))),r(-.49,.49),radius,swept=True)
        for j in range(35):
            x,y,z=edge(r(-.76,.76),0)
            start=(x,y,max(.09,z*r(.24,1.)))
            self.embers(start,pi+r(-.18,.18),r(.67,3.4),r(.21,1.31),r(.012,.031))
            self.flake(start,(-r(.74,3.5),r(-.38,.38),r(-.35,1.24)),r(.018,.064),j%3==1)


def beats(m):
    """Return geometry key, notify time and duration in real seconds."""
    i=m.i
    if i==3:return []
    t=m.contacts[0][0]
    if i in WAVES:
        return [('Cliff' if i==85 else 'Wheel' if i in (61,72) else 'Wave'+str(i),t,WAVES[i][2])]
    if i==67:return [('Lift67',m.begin+.052*m.rate,.43),('Impact67',t,.72)]
    if i==34:return [('Split34',BOOST_LAUNCH,.39),('Exit34',m.impact,.46)]
    if i==12:return [('Turn'+str(k),p[0],.38) for k,p in enumerate(m.contacts)]
    if i==23:return [('Fan'+str(k),p[0],.31) for k,p in enumerate(m.contacts)]
    if i==70:return [('Pass'+str(k),m.contacts[k*3][0],.30) for k in (0,1)]
    if i==80:return [('Nail',t,.45),('Hinge',m.impact,.59)]
    if i in (20,30,50,51,75):
        return [('Gather'+str(i),m.hit,m.delay/m.rate+.05),('Break'+str(i),t,.65)]
    if i==64:return [('Heave64',t,HEAVE_LIFETIME)]
    if i in RINGS:return [('Ring'+str(i),t,.48+.073*m.weight)]
    if i in AREAS:
        # Keep existing asset names stable when an angle is retuned. Two cuts
        # with the same angle can have different reach, bank and blade samples.
        original={1:120,4:360,17:240,21:90,25:150,29:180,32:165,33:160,81:220,89:36,90:300}
        return [('Arc'+str(original[i]) if i in original else 'Impact'+str(i),t,.38+.117*m.weight)]
    if i in LINES:return [('Fault' if i==6 else 'Split'+str(i),t,.39+.106*m.weight)]
    if i in PASS:
        # Trail and ink wake move with the actor. Release the independent strike
        # at the actual cutting pose rather than the seed of a passage sweep.
        return [('Slash'+str(i),min(m.stop,m.hit),.32+.075*m.weight)]
    return [('Stroke'+str(i),t,.49+.07*m.weight)]


class ReducedCut(Cut):
    # Thin complete elements, preserving the random stream, cap vertices,
    # phase codes and both ends of every primary blade.
    def __init__(self,seed,lod):
        super().__init__(seed)
        self.lod=lod
        self.counts={}
        self.omitted=Cut(seed)
        self.omitted.rng=self.rng

    def keep(self,kind,mid,far):
        n=self.counts.get(kind,0)
        self.counts[kind]=n+1
        return n%(mid if self.lod==1 else far)==0

    def tube(self,layer,points,radius,**kw):
        if self.lod==2 and layer in (2,3,4):return
        step=2 if self.lod==1 else 4
        n=max(2,(len(points)-2)//step+1)
        rows=[points[round(j*(len(points)-1)/n)] for j in range(n+1)]
        super().tube(layer,rows,radius,**kw)

    def band(self,layer,steps,fn):
        if layer<6:return super().band(layer,steps,fn)
        if layer>6 and not self.keep('sparks',2,5):return
        super().band(layer,max(2,steps//(2 if self.lod==1 else 4)),fn)

    def plume(self,*args,**kw):
        if self.lod==1 and self.keep('volumes',2,4):
            super().plume(*args,**kw)

    def stone(self,*args):
        if self.lod==1 and self.keep('grit',3,6):super().stone(*args)
        else:self.omitted.stone(*args)


def draw(m,label,lod=0):
    i=m.i
    q=Cut(i) if not lod or i==64 else ReducedCut(i,lod)
    q.skill,q.weight=i,m.weight
    q.swing=blade_turn(PATHS.get(label,()),0)
    q.surface=SURFACES.get(label)
    # A vertical cast can still launch a travelling wave or a return sweep.
    # Apply the cut plane only to the actual blade, never to that payload.
    strike=response(i,label,m.clip)
    q.vertical=strike in ('fall','cleave') and (m.clip=='V' or downward(PATHS.get(label,())))
    q.bank=0. if i in (1,25,26,8) else .32*sin(i*.86)+.15*m.weight
    boost=(.88,1.26,1.91)[m.weight]
    if i in WAVES:
        q.flying(WAVES[i][1],i)
    elif i==34:
        launch=label=='Split34'
        radius,angle,heading=BOOST_REAR if launch else BOOST_FINISH
        q.sweep(radius,angle,heading,ground=launch,bank=.11 if launch else -.34,sign=-1 if launch else 1)
        if launch and q.surface:q.pressure(radius,angle=angle)
        if launch:
            q.crown(2.4,-1.45,height=2.65,count=12)
            for a in (-.61,-.33,.04,.28,.56):
                q.sparks((-.64,0,.23),pi+a,5,1.38)
        else:
            q.sparks((1.8,0,.41),.14,14,1.27)
    elif label=='Lift67':
        # A broken pressure skirt is left at take-off. No floor dirt in the air.
        for side in (-1,1):
            for j in range(4):
                a=side*(.74+j*.49)
                line=[]
                for k in range(10):
                    s=k/9
                    rad=.38+2.72*s
                    line.append((rad*cos(a+.28*s),rad*sin(a+.28*s),.06+(1.-s)**3*(1.52+.31*j)))
                q.tube(2,line,.024)
                q.embers(line[-3],a,2.3,1.56,.021)
                q.sparks(line[-6],a,4,.67,.88)
    elif label.startswith('Gather'):
        # Dark compression before the break, not a false hit flash.
        x=AREAS[i][3] if i in AREAS else 3.
        for j in range(20):
            a=j*pi/10
            q.flake((x+cos(a)*3.6,sin(a)*3.6,.12),(-cos(a)*3.35,-sin(a)*3.35,-.06),.16,j%5==0)
        q.band(6,32,lambda s:((x,0.,.08),(x+3.7*cos(s*2*pi),3.7*sin(s*2*pi),.12)))
    elif i in RINGS:
        a,b=RINGS[i]
        q.sweep(b,360,inner=a,ground=True,sign=-1 if i==68 else 1)
        if q.surface:q.pressure(b,a)
        if i in (58,75):q.crown(b,0,a,6.2 if i==75 else 4.25,35)
    elif i==64:
        q.heave(lod)
    elif i in AREAS:
        radius,angle,yaw,center=AREAS[i]
        ground=i in (7,20,24,44,48,50,51,66,67,71)
        sign=-1 if i in (4,25,32,33,48,81,88) or label=='Turn1' else 1
        if strike=='fall':
            q.fall(PATHS[label],radius,angle,0)
        else:
            q.sweep(radius,angle,0,0,sign=sign,ground=ground,inward=i in (48,81),
                    recall=i in (20,50,51,90),bank=-.62 if i==88 else .39 if i in (1,17,49,90) else -.17)
        if q.surface=='pressure':q.pressure(radius,angle=angle)
        if i==67:
            # Flash at the blade, then asymmetric jets and broken radial
            # fissures. Keep the rear sector low so the landing remains visible.
            for j in range(9):
                a=(j-4)*.61+q.rng.uniform(-.18,.18)
                rise=q.rng.uniform(2.3,6.4)*max(.15,cos(.6*a))
                reach=radius*q.rng.uniform(.42,.83)
                root=q.rng.uniform(.65,2.6)
                points=[]
                for k in range(7):
                    s=k/6
                    d=root+s*reach
                    arc=a+.048*sin(j*41+k*2.3)+.13*s
                    points.append((d*cos(arc),d*sin(arc),.084+.25*sin(s*pi)))
                # Short moving fronts follow the ground. Separate arcs climb
                # from the broken rim instead of converging above the player.
                q.tube(5,points,.033)
                q.embers(points[1],a,reach*.68,rise,.026)
                q.stone(points[3],a,.09)
            q.crown(6.7,0.,height=5.6,count=8)
        if i in (7,20,24,44,50,51,66,71,90):
            if i==90:
                # The finisher lifts a broken crown ahead of the wielder. The open
                # centre leaves the last shoulder turn readable from behind.
                for side in (-1,1):
                    for j in range(6):
                        a=radians(8+j*15)*side
                        d=8.3+.58*j
                        h=(11.2-1.04*j)*(1. if j%2==0 else .68)
                        def crest(s):
                            r=d+s*(1.9+.57*j)
                            theta=a+side*s*s*.45
                            w=(1.-s)*1.81
                            return tuple((r*cos(theta)-f*w*sin(theta),r*sin(theta)+f*w*cos(theta),
                                          .04+h*s*(1.25-.25*s)) for f in (-1,1))
                        q.band(4,5,crest)
                        q.plume((d*cos(a),d*sin(a),h*.32),a,2.7,motion=RECALL,progress=j/5)
                        q.embers((d*cos(a),d*sin(a),.14),a+.44*side,4.1,h*1.75,.1)
            else:
                q.crown(min(10.,radius*.8),0.,height={7:7.,20:8.,24:3.7,44:3.,50:5.4,51:4.5,66:8.5,71:4.8}[i])
        if i==21:
            for y in (-8,0,8):q.sparks((13.,y,.24),0,13,2.,2.)
        q.sparks((1.,.15,.32),0,12 if i==67 else 17+8*m.weight,boost)
    elif i in LINES:
        length,width=LINES[i]
        q.cleave((0,0,length,0,width*.5),boost,rise=i in (2,6,19,30,69,82),grade=1.3 if i==79 else 0.,reverse=i==56)
        if i in (6,19,69,30):
            q.crown(2.6,min(6,length*.53),height=7.5 if i==69 else 3.,count=12)
    elif i==70:
        start=3*int(label[-1])
        q.passage(m,start,start+2,boost)
    elif i in (23,37,46,57,80,84):
        index=int(label[-1]) if i==23 else int(label=='Hinge')
        for j,shape in enumerate(m.contacts[index][1]):
            q.cleave(shape,boost,rise=i in (37,57,84),paired=i in (46,57),grade=(1 if j==0 else -1)*2.2 if i==46 else 0.)
        if i==46:q.sparks((6.5,0.,1.3),0,19,1.7)
    else:
        width=PASS[i][2]
        if i in (8,9,11,27,35,55,78,86):
            # Close a long remaining contact sweep with one forward blade.
            remaining=max(0.,PASS[i][1]-abs(m.distance)*m.fraction(min(m.stop,m.hit)))
            q.cleave((-.65,0,max(4.45,width*.94,remaining+.55,m.contacts[0][1][0][2]),0,width*.44),boost,rise=i in (9,35))
        else:
            yaw={41:-68,54:68,73:-68,65:-62,14:0,15:0}.get(i,0)
            x,y,ex,ey,cap=m.contacts[0][1][0]
            reach=max(4.1,width*.86,hypot(ex-x,ey-y)+cap*.61)
            angle={10:110,14:139,15:196,40:245,59:145,65:184,83:190}.get(i,134)
            if strike=='fall':
                q.fall(PATHS[label],reach,angle,yaw)
            else:
                q.sweep(reach,angle,yaw,rooted=i in (41,73),sign=-1 if i in (14,15,41,42,45,62,73,87) else 1,bank=.76 if i in (10,18,45,47) else .23)
            q.sparks((1.31,0,.25),radians(yaw),7,boost)
            if i in (41,73):
                # The side blade points back into the path we just traversed.
                # Keep it at the final cutting station as the camera sweeps past.
                a,b,_=m.root(min(m.hit,m.stop))
                u,v,_=m.root(m.last)
                q.v=[(k,h,(x+v-b,y+a-u,z)) for k,h,(x,y,z) in q.v]
    if label in PATHS and not lod:
        center=yaw=0.
        if i in AREAS:_,_,yaw,center=AREAS[i]
        q.blade(PATHS[label],center,yaw)
    return q


def recipes():
    out={}
    for m in ARTS:
        for label,_,_ in beats(m):
            owner=out.setdefault(label,m)
            # Mirrored versions share a local shape. The wheel is reversed
            # and scaled at release. All other beats need their own geometry.
            if owner.i!=m.i and not (label=='Wheel' and {owner.i,m.i}=={61,72}):
                raise ValueError(f'{label} assigned to both {owner.name} and {m.name}')
    return out


SURFACES={label:kind for label,m in recipes().items() if (kind:=response(m.i,label,m.clip))}


# Projected mesh size, not caster distance. Wide ground attacks can still
# reach the camera when their caster is in the remote one-shot budget.
# The material's 964 cm displacement bound pads the renderer's sphere.
# Calibrate against the rendered size including that margin.
HEAVE_SCREENS=(3.,2.38,1.82)

def bake_levels(mesh,art,label,vertices,*,verify=False):
    from CombatEffectLOD import bake,screens,source_radius
    if art.i!=64 and mesh.get_num_triangles(0)<300:return False
    levels=[draw(art,label,i) for i in (1,2)]
    radius=source_radius(vertices)
    padding=1850. if art.i in WAVES else 292.
    sizes=HEAVE_SCREENS if art.i==64 else screens(radius,padding)
    return bake(mesh,[(q.v,q.f) for q in levels],sizes,verify=verify)


def build():
    import ForwardSlashAssets as arc
    rim,wheel,heave=materials()
    for label,m in recipes().items():
        q=draw(m,label)
        assert len(q.v)<65535 and len(q.f)%3==0
        mesh=arc.save_mesh('SM_GS_'+label,q.v,q.f,wheel if m.i in WAVES else heave if m.i==64 else rim,MESHES)
        bake_levels(mesh,m,label,q.v)


def load_fronts():
    import ForwardSlashAssets as arc
    def lookup(label):
        name='SM_GS_'+label
        return arc.existing(name,MESHES)
    table={k:lookup(k) for k in recipes()}
    assert all(table.values()),[k for k,v in table.items() if not v]
    return table


def release(m,table):
    for label,t,seconds in beats(m):
        i=m.i
        scale=(1.,1.,1.)
        yaw=0.
        origin=(0.,0.,-90.)
        if i in WAVES:
            start,end=0.,WAVES[i][0]
            scale=((end-start)/32,WAVES[i][1]/WAVES[61][1] if i==72 else 1.,1.)
            origin=(100.*(end if i==72 else start),0.,-90.)
            yaw=180. if i==72 else 0.
        elif i in AREAS and not label.startswith(('Gather','Lift')):
            _,_,yaw,x=AREAS[i]
            origin=(100.*x,0.,-90.)
        elif i in (14,15,62):scale=(1.,float(-m.side),1.)
        yield table[label],seconds,t,origin,yaw,scale
