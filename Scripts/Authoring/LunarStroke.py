"""World-space sword fans. The spine is geometry, the torn ink is a shader.
Positions are centimetres from the actor at the authored release notify.
"""
import math
import random
from LunarGeometry import WIDTH, RADIAL
from SpellbladeMobility import MOTION

def geometry(m,lod):
    name=m.name
    form=MOTION[name].shape
    side=-1 if m.right<0 or name in ('Recall','Refract','ThirdFlash','CrossBack','Fade') else 1
    impact=name in ('GroundGush','Hammer')
    orbit=form=='회전' or name in ('ThirdFlash','LongNight','Rupture','Zenith')
    plunge=form=='낙참' or impact
    split=form=='분열'
    thrust=form=='관통'
    crack=form=='균열'
    pair=form=='교차'
    draw=form=='발도'
    back=form=='역참'
    lateral=form=='횡단' and abs(m.right)>600
    span=RADIAL.get(name,min(457,max(268,WIDTH.get(name,264)*1.22)))
    if name in ('FootL','FootR','Quiet','Sheath','Ward'):span=219 if name!='Ward' else 162
    if name=='ThirdFlash':span=427
    if name=='LongNight':span=535
    if name in ('Converge','Crossing'):span=407
    if lateral:span*=1.14
    if pair or orbit:span*=.95
    # Rotation is cosmetic. The body and its swept path stay on a single axis.
    yaw=side*(1.05 if lateral else .68 if m.right else 0.)
    a,b=math.cos(yaw),math.sin(yaw)
    def local(x,y,z):
        return x*a-y*b,x*b+y*a,z
    v,indices=[],[]
    def strip(lane,steps,fn,divided=False):
        # Split across the width near the cutting edge. A single pair of very
        # long triangles produces zigzags where a broad fan tapers to a point.
        if divided:across=(0.,.55,.795,1.)
        elif 2<=lane<=4 and lod==0:across=(0.,.65,1.)
        elif lane<2 and lod==1:across=(0.,.795,1.)
        else:across=(0.,1.)
        stride=len(across)
        for i in range(steps+1):
            u=i/steps
            j=len(v)
            for y in across:
                v.append((lane+.875*u,y,fn(u,2*y-1.)))
            if i:
                for p in range(j,j+stride-1):
                    indices.extend((q,) for q in (p-stride,p-stride+1,p,p,p-stride+1,p+1))
    # A second bright edge is reserved for crossing blades and broad finishes.
    twin=pair or orbit or thrust or crack
    lanes=([0,1] if twin else [0])+([2,3,4] if not lod else [2] if lod==1 else [])
    if impact:lanes=[0,2] if lod<2 else [0]
    if split and lod!=0:lanes=[0,2,3]
    if name=='Ward':lanes=[0,2] if not lod else [0]
    for lane in lanes:
        family=lane%2
        width=span*(.291 if lane==0 else .214 if lane==1 else .085)
        offset=(0.,-.138,.094,-.217,.156)[lane]
        delay=(0.,.28,-.18,.32,.11)[lane]
        def blade(t,edge):
            k=side*(2.*t-1.)
            bow=math.sin(math.pi*t)
            w=width*(edge-.39)*(.021+.979*bow)
            if plunge:
                # Vertical draw into the ground. Let the separate impact own
                # the footprint, leaving part of the silhouette unobstructed.
                theta=2.41*t-.26+delay
                r=(193.+lane*10.)+w*.43
                return local(46.+r*math.sin(theta),side*(121.-152.*t+w*.31+39.*lane),r*math.cos(theta)+12.)
            if orbit:
                theta=(2.64 if lane==0 else 2.29)*k+family*math.pi+delay
                r=span*(.71+.24*k+.049*math.sin(theta*1.6+family)+offset)+w
                z=-18.+family*39.+lane*7.+math.sin(theta+.5*lane)*(.186*span)
                return local(r*math.cos(theta),r*math.sin(theta),z+.16*w)
            if thrust or crack:
                sign=1. if family else -1.
                x=-142.+(684. if thrust else 616.)*t
                if crack:
                    return local(x,sign*(30.+218.*t+29.*lane+w*.68),-71.+48.*bow+w*.37)
                y=sign*(1.-t)*(126.+43.*lane)+w*.57
                return local(x,y,sign*(49.-69.*t)+w*.43)
            if lateral:
                theta=k*(2.03+.14*family)-side*.49+delay
                r=span*(.79+offset+.21*(1.-t))+w
                return local(r*math.cos(theta)-span*.22,r*math.sin(theta),-21.+94.*k-24.*bow+w*.34+lane*6.)
            # A low, nearly circular first iai, a tilted reversal and then a
            # spiral. Both the approach and the exit stay visible to the player.
            angle=2.26 if name=='Crescent' else 1.82 if draw else 1.97 if back else 1.72
            theta=k*angle+delay+.18*side
            roll=.11 if draw else -.29 if back else .21
            if name=='Refract':roll=-.56
            elif name=='Dawn':roll=.34
            elif split:roll=(.00,.00,.45,-.45,.09)[lane]
            elif pair:roll=.58*(-1 if family else 1)
            roll+= (0.,-.04,.071,-.13,.105)[lane]
            r=span*(.81+offset+.15*k*(-1 if family else 1))+w
            x=r*math.cos(theta)-span*(.16 if draw or back else .29)
            y=r*math.sin(theta)
            z=-28.+lane*8+max(-47.,span*k*roll)+bow*(57. if back else 32.)+w*.29
            return local(x,y,z)
        steps=(44,24,13)[lod] if lane<2 else (21,16,10)[lod]
        strip(lane,steps,blade,lane<2 and lod==0)
    # Frayed shadows follow the blade. Small highlights are short lived and
    # stripped from the distant LOD, without changing the main silhouette.
    for j in range((6,3,0)[lod] if not impact else (2,0,0)[lod]):
        def vapor(t,s):
            theta=side*((t-.5)*1.25+(j-2.5)*.88)
            r=min(402.,span)*(.52+.12*math.sin(theta*1.72)+.31*t+.16*s)
            return local(r*math.cos(theta)-(.0 if orbit else .20)*span,r*math.sin(theta),-36.+44.*t+58.*s)
        strip(8+j,(9,6,4)[lod],vapor)
    for j in range((49,14,0)[lod] if not impact else (18,8,0)[lod]):
        rng=random.Random(814+j)
        theta=j*2.39996 if orbit else rng.uniform(-1.74,1.74)
        origin=min(span,448.)*rng.uniform(.32,.99)
        # One broad spray near the leading side with occasional dark
        # flakes and falling tips. Vary depth as well as elevation so the
        # camera never sees a row of upright needles around the actor.
        size=min(1.,span/354.)
        length=rng.uniform(43.,213.)*size
        z0=rng.uniform(-68.,54.)*size
        h=rng.uniform(9.,192.)*size
        if j%4==1:h=-(z0+63.)*.91
        align=theta+side*rng.uniform(.19,2.18)
        y0=rng.uniform(-115.,115.)
        width=rng.uniform(.9,3.7)*size
        across=align+math.pi*.5
        def fleck(t,s):
            z=z0+h*t+s*width
            if thrust:return local(-100+625*t,y0*(1.-.45*t)+s*width,z)
            return local(origin*math.cos(theta)+length*t*math.cos(align)+s*width*math.cos(across),
                         origin*math.sin(theta)+length*t*math.sin(align)+s*width*math.sin(across),z)
        strip(32+j,1,fleck)
    return v,indices

