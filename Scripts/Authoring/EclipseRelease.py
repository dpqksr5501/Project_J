"""Directional strike envelopes. Sized in cm around the actual release transform.

Style chooses an existing cue, never an extra contact or world-space emitter.
One mesh per release carries the broken brush front, its rim and thrown shards.
"""
import math
import random
from typing import NamedTuple
from BladeArcGuide import cross, delta, unit


class Release(NamedTuple):
    radius: float  # for the existing local terrain detail budget
    seconds: float
    sparks: int
    cone: float
    speed: float
    width: float
    height: float


PROFILES = {
    'Rush': Release(329., .409, 68, 152., 1572., 412., 171.),
    'Pierce': Release(218., .318, 47, 46., 1481., 171., 163.),
    'Dive': Release(315., .447, 64, 143., 1220., 332., 243.),
    'SweepLeft': Release(282., .335, 55, 92., 1380., 224., 137.),
    'SweepRight': Release(282., .335, 55, 92., 1380., 224., 137.),
    'Backcut': Release(238., .333, 48, 97., 1206., 231., 121.),
    'Rend': Release(271., .384, 58, 114., 1040., 338., 112.),
}


def directional(motion):
    # A retreat opens towards the old threat. A lateral cut catches
    # up with the moving hand. Never add a hit flash to non-damaging steps.
    if motion.contact=='이동':return None
    if motion.shape in ('횡단','발도') and abs(motion.offset[1])>=1200:
        return 'SweepLeft' if motion.offset[1]<0 else 'SweepRight'
    if motion.shape=='역참' and motion.offset[0]<=-900:
        return 'Backcut'
    if motion.shape=='소실' and motion.offset[0]>=2600:
        return 'Rush'
    return {'관통':'Pierce','낙참':'Dive','균열':'Rend'}.get(motion.shape)


def geometry(shape,lod=0):
    """Each flight path starts at the actual cut. No ground-plane ribbons."""
    assert shape in PROFILES and 0<=lod<=2
    vertices,indices=[],[]
    wing={'SweepLeft':-1.,'SweepRight':1.}.get(shape,0.)
    rng=random.Random(853 if wing else {'Rush':341,'Pierce':557,'Dive':618,'Rend':1077,'Backcut':221}[shape])
    def strip(lane,count,point):
        # Split the broad lip at the highlight. Long tapered triangles
        # otherwise turn a straight bevel into a serrated band on screen.
        if lane<2 and not lod:across=(0.,.51,.77,1.)
        elif lane<6 and lod<2:across=(0.,.77,1.)
        else:across=(0.,1.)
        width=len(across)
        for i in range(count+1):
            u=i/count
            j=len(vertices)
            if width>2:
                # Fold the existing vertices along the bright bevel. Use
                # the local frame so a vertical cut gets the same relief as
                # a low sweep. Mirrored trajectories reverse the handedness.
                tangent=delta(point(min(1.,u+.01),0.),point(max(0.,u-.01),0.))
                span=delta(point(u,1.),point(u,-1.))
                normal=unit(cross(span,tangent))
                lift=math.hypot(*span)*(-.15 if wing<0 else .15)
            for v in across:
                p=list(point(u,v*2.-1.))
                if 0.<v<1.:
                    fold=lift*(1. if v==.77 else .43)
                    p=[x+fold*n for x,n in zip(p,normal)]
                vertices.append((lane+.875*u,v,p))
            if i<count:
                for p in range(j,j+width-1):
                    indices.extend((p+k,) for k in (0,1,width,width,1,width+1))

    def frame(k,t,s):
        side=-1. if k%2 else 1.
        pair=k//2
        swell=math.sin(math.pi*t)**.73
        w=s*(.05+.95*swell)
        if wing:
            # A low sliding hook opens forward and curls up on the leading
            # side. A short second lip kicks back into the wake behind it.
            if k%2==0:
                a=-1.26+2.76*t+.11*pair
                r=334.-46.*pair+68.*w
                x=-117.+r*math.cos(a)+42.*t
                y=-42.+r*math.sin(a)
                z=-33.+24.*swell+169.*t**3+53.*w+22.*pair
            else:
                # Let the loose return fall into the soil behind the lead
                # arc. A linear rise here projected to a hovering bar at
                # typical combat camera pitches.
                a=-1.64+1.18*t+.14*pair
                r=184.+36.*pair+45.*w
                x=15.+r*math.cos(a)
                y=-74.+r*math.sin(a)
                z=-67.+93.*t**2+31.*w-6.*pair
            return x,y*wing,z
        if shape=='Backcut':
            # Leave the space behind the caster clear. The blade peels
            # away in two unequal sheets as the player disengages.
            if k%2==0:
                a=-1.49+2.59*t-.088*pair
                r=296.-37.*pair+53.*w
                return (-46.+r*math.cos(a),51.+r*math.sin(a),
                        -41.+142.*(1.-t)**2+37.*t+42.*w+17.*pair)
            a=1.03-1.61*t+.12*pair
            r=381.-39.*pair+46.*w
            return (-77.+r*math.cos(a),14.+r*math.sin(a),
                    -55.+110.*(1.-t)**3+55.*w+13.*pair)
        if shape=='Rush':
            # One long off-centre arc draws across the end of the rush.
            # Loose ribbons lift off the ground behind the dominant hand.
            if k in (0,2,4):
                a=-2.31+3.69*t+.13*pair
                reach=443.-pair*64.+w*92.
                x=-229.+reach*math.cos(a)+44.*t
                y=102.+reach*math.sin(a)
                z=54.-56.*swell+157.*(1.-t)**2+72.*w+33.*pair
                return x,y,z
            # The return is shorter and opens towards the blade, not
            # across the player's back. Let the air escape asymmetrically.
            a=3.07-2.26*t+.18*pair
            reach=418.-pair*47.+w*57.
            return (37.+reach*math.cos(a),-96.+reach*math.sin(a),13.+113.*t*t+45.*w+16.*pair)
        if shape=='Pierce':
            # A tightly pitched vortex collapses ahead, with a deliberately
            # uneven pitch to keep negative space below the sword hand.
            a=1.0472*k+t*(2.51-.28*pair)
            taper=(1.-t)**1.59
            r=(163.-pair*24.)*taper+11.+w*(19.-3.*pair)
            return (-160.+476.*t+15.*swell*pair,
                    r*math.cos(a)+w*23.*math.sin(a),
                    23.+.48*(r*math.sin(a)-w*42.*math.cos(a)))
        if shape=='Dive':
            # Tip goes in first. The upper body of the cut follows, tilted
            # from the left. A short skid deflects forward at contact.
            if k in (0,2,4):
                a=2.17*t-.31+.078*pair
                r=197.-pair*15.+w*69.
                return (-59.+r*math.sin(a),
                        -178.*(1.-t)**1.36+53.*t+pair*34.+w*86.,
                        26.+r*math.cos(a)+59.*w-55.*t**1.57)
            a=.41+2.61*t+.31*pair
            r=116.+pair*84.+47.*w
            return (-41.+r*math.sin(a),50.+r*math.cos(a),
                    -29.+81.*t**3+33.*w+pair*12.)
        # Three strokes scoop forward from one moving contact. Stagger
        # the taper and rake rather than pairing mirror-image arcs.
        a=-.58+.77*t+.113*k
        r=43.+t*(421.-23.*k)
        y=(k-2.5)*(22.+61.*t)+56.*t*t
        return (r*math.cos(a)-58.,y+r*math.sin(a)+44.*w,
                -37.+t**1.91*(91.+82.*math.cos(k*1.36))+53.*w+18.*swell)

    for i in range((6,4,2)[lod]):
        count=(26,18,11)[lod] if i<2 else (23,16,9)[lod]
        strip(i,count,lambda u,s:frame(i,u,s))
    # Narrow detached foil carries the echo, with separate breakup and
    # timing. These strips peel from the leading edge, never a full ring.
    for i in range((5,4,2)[lod]):
        drift=rng.uniform(.025,.53)
        offset=rng.uniform(.47,1.1)
        length=rng.uniform(.48,.94)
        width=rng.uniform(.07,.28)
        def foil(t,s):
            u=t*length
            x,y,z=frame(i%6,u,offset+drift*t+width*s)
            return x+15.*offset,y*(1.+drift*t),z+37.*drift
        strip(6+i,(12,8,5)[lod],foil)
    # Milky flakes cross the blade and trail into a dark, short-lived tip.
    # LOD should only remove fragments, never scramble their trajectories.
    rng.seed(773)
    for i in range((50,23,6)[lod]):
        side=1. if i%2 else -1.
        near=rng.uniform(25.,147.)
        far=rng.uniform(216.,538.)
        width=rng.uniform(.85,3.5)
        lift=rng.uniform(27.,225.)
        turn=rng.uniform(-.86,.72)
        skew=rng.uniform(-.89,1.)
        drift=rng.uniform(.13,.72)
        def trace(t,s):
            f=near+(far-near)*t
            if wing:
                return (16.+f*(.37+turn*.49),wing*((drift+.24)*f-83.+s*width),-42.+lift*t+width*s)
            if shape=='Backcut':
                return (49.+f*.67,side*(f*drift+width*s),-44.+lift*t*.56+s*width)
            if shape=='Pierce':
                return -132.+f,side*(near+f*drift+width*s),33.+near*turn*.6+t*lift*skew+width*s
            if shape=='Dive':
                return 21.+turn*f,s*width+side*f*drift,-37.+lift*t+s*width
            return (turn*f-109.*t,s*width+side*f*(drift+.43),
                    (26.+lift*t-66.*t*t+s*width) * (.71 if shape=='Rend' else 1.))
        strip(20+i,2,trace)
    assert len(indices)//3<=1024
    return vertices,indices
