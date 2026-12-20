"""Ground strike geometry and reach. Only the contact may place a footprint."""
import math
import random
from typing import NamedTuple


class GroundImpact(NamedTuple):
    placement: str
    distance: float
    scale: float
    shape: str


GROUND = {
    'GroundGush': GroundImpact('Forward', 25., 1.24, 'Fault'),
    'Hammer': GroundImpact('Forward', 25., .94, 'Anvil'),
    'AirHeavy': GroundImpact('LockedCameraCenter', 550., .82, 'Fault'),
    'Finisher': GroundImpact('Forward', 500., 1.22, 'Crown'),
    'Nightfall': GroundImpact('Forward', 735., 1.11, 'Ruin'),
}


def geometry(shape):
    """One draw. A split fans up, a hammer slams low, a vortex rises or falls."""
    assert shape in {impact.shape for impact in GROUND.values()}
    crown = shape == 'Crown'
    fall = shape == 'Ruin'
    slam = shape == 'Anvil'
    rng=random.Random({'Fault':87123, 'Anvil':89501, 'Crown':46879, 'Ruin':28933}[shape])
    # Encode downward travel and the colour shift in Y. Keep X below 128
    # and .875 per strip to stay inside a single half-precision UV tile.
    layer = {'Fault':0, 'Anvil':1, 'Crown':2, 'Ruin':3}[shape]
    vertices,indices=[],[]
    def strip(tile,count,frame,*,spine=False):
        # Anchor a bright centre line on real edges. Interpolating the UV
        # across a tapered quad otherwise kinks the line at each diagonal.
        columns=(0.,.5,1.) if spine else (0.,1.)
        stride=len(columns)
        for i in range(count+1):
            t=i/count
            j=len(vertices)
            for s in columns:
                x,y,z=frame(t,2.*s-1.)
                vertices.append((tile+t*.875,s,[x,y,max(z,2.)]))
            if i<count:
                for offset in range(stride-1):
                    indices.extend((j+offset+k,) for k in (0,1,stride,stride,1,stride+1))

    # Negative space between the blades is intentional. These large strokes
    # need to read as a different action even in the absence of sparks.
    for lane in range(4):
        def fissure(t,s):
            if crown:
                # Wrap a broad pool of black ink into a rising, open helix.
                a=lane*1.5708+3.81*t
                r=55.+(158.+lane*29.)*math.sin(t*3.11)+s*(71.-42.*t)
                z=12.+(538.-lane*81.)*t**1.43+s*25.*math.sin(math.pi*t)
                return r*math.cos(a),r*math.sin(a),z
            if fall:
                # Two pairs of inward-falling cuts meet near the impact.
                side=-1. if lane%2 else 1.
                far=lane<2
                # Keep the impact in view at the long casting distance.
                # The far pair frames the flash, the lower pair cuts across it.
                arc=math.sin(math.pi*t)
                width=(1.+74.*arc+47.*t)*s
                fold=(1.-abs(s))*arc*42.
                return ((1 if far else -1)*(242.-293.*t)+.54*width-fold,
                        side*((481. if far else 387.)*(1.-t)-62.*t+.62*width),
                        (303.-43.*lane)*(1.-t)+27.*arc+14.-.61*width+.54*fold)
            if slam:
                # A low, asymmetric fan at the planted foot.
                a=(-.27+.31*lane)*math.pi
                r=36.+t*(271.+24.*lane)
                w=101.*s*(.31+math.sin(math.pi*t))
                return r*math.cos(a)-w*math.sin(a),r*math.sin(a)+w*math.cos(a),22.+(.7+.3*lane)*139.*t-.41*w
            height,dx,dy,width=((419,58,-61,146),(192,66,230,117),
                                (173,-35,-264,123),(221,185,23,130))[lane]
            w=(1.-t**1.28)*width*s
            return dx*t+(w if lane==3 else w*.18),dy*t+(w*.22 if lane==3 else w),height*t
        strip(lane,6 if fall else 15,fissure,spine=fall)

    for i in range(3):
        def slash(t,s):
            bulge=math.sin(t*math.pi)
            if crown:
                # One rising blade, one broad low ring and one reverse edge.
                angle=(2.13*i+(4.14+1.13*i)*t)*(-1. if i==2 else 1.)
                r=(304.+56.*i)*(1.22-.78*t if i==0 else .46+.76*t)+(s*(73.-8.*i)+9.)*bulge
                z=19.+(373. if i==0 else 53. if i==1 else 111.)*t+54.*s*bulge+21.*math.sin(3.*t+i)
            elif fall:
                # Broad swept blades break away from the same impact.
                angle=2.0944*i+(.19+1.01*t)*math.pi
                r=138.+(429.-35.*i)*t+(s*97.+39.)*bulge
                z=17.+(46.+27.*math.cos(4.*t+i))*bulge+17.*s*bulge
            elif slam:
                angle=1.92*(t-.5)*(.89+i*.42)+.24*math.sin(2.*t)
                r=242.+i*81.+(s*51.-11.)*bulge
                z=16.+31.*bulge+26.*s*bulge
            else:
                angle=math.pi*(.71*i+(.08+1.28*t)*(-1. if i%2 else 1.))
                r=142.+(261.+41.*i)*t+(s*53.+23.)*bulge
                z=19.+(27.+i*14.)*bulge+25.*s*bulge+8.*i
            # Give each swept blade two distinct faces with a common spine.
            # Twist the section as it rises. Leave the tips and reach intact.
            ridge=(1.-abs(s))*bulge
            z+=ridge*((78.-8.*i) if fall else 41. if crown else 29.)
            r+=ridge*(16. if fall else 9.)
            x=math.cos(angle)*r
            if fall:
                # Keep the near edge beyond the player even on a low camera.
                x/=1.+max(-x,0.)*.00042
            if crown:
                # Preserve the silhouette on both sides while folding the
                # camera-side branch back into the target. A straight
                # near arc across the player's torso reads as a UI bar.
                x/=1.+max(-x,0.)*.0026
                if i==2:z-=.69*z*max(0.,-math.cos(angle))
            return x,math.sin(angle)*r,z
        strip(4+i,18 if fall else 20,slash,spine=True)
    if fall:
        # Reuse the material's three short-lived core lanes. Each opens
        # from the contact into a different plane, leaving the caster clear.
        for i in range(3):
            def plume(t,s):
                angle=2.0944*i+.82*t
                r=(205.+44.*i)*t
                w=s*(1.-t*t)*131.
                return (r*math.cos(angle)-w*math.sin(angle),
                        r*math.sin(angle)+w*math.cos(angle),
                        12.+(256.-51.*i)*t+66.*math.sin(t*math.pi)+w*.23)
            strip(7+i,7,plume)
        # Separate slivers echo the split. Narrow tips and staggered lengths
        # avoid the flat, clipped ends of a wide translucent plane.
        for i in range(14):
            def spray(t,s):
                a=2.399963*i
                base=37.+(i*37)%126
                r=base+t*(171.+(i*73)%369)
                w=(1.-t)*s*(11.+i%5*5.)
                return (r*math.cos(a)-w*math.sin(a),
                        r*math.sin(a)+w*math.cos(a),
                        20.+t*(92.+(i*109)%253)+w*.58)
            strip(7+i%3,2,spray)
    if crown:
        # The 3 windings leave space down the middle. Light it from the
        # point of impact, then tear the core into tapered streams.
        for i in range(3):
            def vent(t,s):
                a=i*2.0944+2.92*t
                w=(1.-t*t)*87.*s
                b=t*(148.+27.*i)
                return b*math.cos(a)-w*math.sin(a), b*math.sin(a)+w*math.cos(a), t*(254.-44.*i)+5.
            strip(7+i,5,vent)
    for i in range(38 if fall else 56):
        a=1.72*math.sin(2.399963*i) if slam else 2.399963*i
        reach=rng.uniform(235.,620.)
        base=rng.uniform(23.,193.)
        peak=rng.uniform(47.,256.) if i%3 else rng.uniform(152.,420.)
        if slam:peak*=.51
        if crown:peak*=1.21
        if fall:reach*=1.19
        width=rng.uniform(2.,4.6) if i%8>=3 else rng.uniform(4.,10.)
        if fall:width*=1.85
        def lance(t,s):
            r=base+(reach-base)*t
            h=18.+t*(peak+79.)-t*t*119.
            drift=t*(231. if crown else 64. if slam else 118.)+s*width
            return r*math.cos(a)-drift*math.sin(a),r*math.sin(a)+drift*math.cos(a),h
        strip(10+i%8,2 if i%2 and not fall else 1,lance)
    # Broken converging fissures with off-centre roots. Orient each vertex
    # across the local path, so corners stay sealed even from a low camera.
    def crack(i,root,a,reach,w,steps):
        points=[root]
        for k in range(steps):
            bend=a+rng.uniform(-.55,.55)
            r=reach*rng.uniform(.64,1.36)/steps
            points.append((points[-1][0]+r*math.cos(bend),points[-1][1]+r*math.sin(bend)))
        def face(t,s):
            k=round(t*steps)
            a0=points[max(0,k-1)]
            a1=points[min(steps,k+1)]
            tangent=math.atan2(a1[1]-a0[1],a1[0]-a0[0])
            dx=w*(1.-.987*t)*s*(1.+.25*math.sin(2.*k+i))
            return (points[k][0]-dx*math.sin(tangent),points[k][1]+dx*math.cos(tangent),7.+.4*(i%4))
        strip(18+i,steps,face)
        return points
    for i in range(11):
        a=i*2.399963+rng.uniform(-.26,.26)
        reach=rng.uniform(278.,572.)
        root=(rng.uniform(-38.,38.),rng.uniform(-48.,48.))
        path=crack(i,root,a,reach,rng.uniform(6.,15.),8)
        crack(i+11,path[3],a+(-.86 if i%2 else .92),reach*.42,8.,2)
    # A single local mesh carries the moving debris. Read its colour and
    # ground support from the same primitive data as the central fracture.
    for i in range(60):
        tile=40+i
        angle=i*2.399963
        dx,dy=math.cos(angle),math.sin(angle)
        j=len(vertices)
        r=rng.uniform(37.,157.)
        def xyz(x,y,z):
            return [(r+x)*dx-y*dy,(r+x)*dy+y*dx,z+7.]
        if i<36:
            width=rng.uniform(1.8,7.2)
            height=rng.uniform(1.7,7.4)
            # Uneven, flattened flakes. Spend the extra faces only on the
            # larger pieces. Mapped facets catch a very short reflected flash.
            if i%3==0:
                width*=1.72
                corners=[(1.24,.04,.31),(.29,.81,.28),(-.93,.37,.12),
                         (-.46,-.75,.35),(.14,.22,.86),(-.10,.11,-.15)]
                faces=[(a,(a+1)%4,4) for a in range(4)]+[((a+1)%4,a,5) for a in range(4)]
            else:
                corners=[(.9,.1,.06),(-.46,1.,.04),(-.9,-.44,.16),(.16,.29,.77)]
                faces=[(0,1,3),(0,3,2),(1,2,3),(0,2,1)]
            for k,face in enumerate(faces):
                shade=(.91,.49,.75,.27,.12,.23,.11,.24)[k]
                for j in face:
                    x,y,z=corners[j]
                    indices.append((len(vertices),))
                    vertices.append((tile+.12+.16*j,shade,xyz(width*x,width*y,height*z)))
        else:
            width=rng.uniform(62.,125.)
            height=rng.uniform(68.,165.)
            tilt=rng.uniform(-.65,.65)
            for u in (0.,1.):
                for v in (0.,1.):
                    y=width*(2.*v-1.)
                    vertices.append((tile+.875*u,v,xyz(u*42.+y*tilt,y,height*u)))
            indices.extend((j+k,) for k in (0,1,2,2,1,3))
    if fall:
        # 24 small moving patches, each carrying a broken spray of sparks.
        # Their initial radius and launch azimuth agree with the WPO lanes.
        for i in range(24):
            a=(60+i)*2.399963
            dx,dy=math.cos(a),math.sin(a)
            radius=62.+(i*47)%130
            def embers(t,s):
                along=radius+47.*t
                across=s*(34.+(i*29)%36)
                return (along*dx-across*dy,along*dy+across*dx,10.+102.*t)
            strip(100+i,1,embers)
        # A low, ground-projected fan broken into sectors for slope fitting.
        for i in range(16):
            a=i*math.pi/8.
            j=len(vertices)
            for angle,r in ((a,0.),(a,342.),(a+math.pi/8.,342.)):
                x,y=r*math.cos(angle),r*math.sin(angle)
                vertices.append((124.+.875*(.5+x/684.),.5+y/684.,[x,y,4.]))
            indices.extend(((j,),(j+2,),(j+1,)))
    assert len(indices)//3<=1024
    return [(u,v+2.*layer,xyz) for u,v,xyz in vertices],indices


def charge_geometry():
    """A moving envelope converges on the blade, with a clear central grip."""
    v,indices=[],[]
    rng=random.Random(9751)
    for lane in range(56):
        a=lane*2.39996
        r=112.+(lane%4)*13. if lane<6 else rng.uniform(67.,172.)
        tilt=rng.uniform(-1.,1.)
        width=(12. if lane<3 else 3.5) if lane<6 else rng.uniform(1.1,3.7)
        count=28 if lane<6 else 4
        for i in range(count+1):
            u=i/count
            spin=a+(3.91 if lane<6 else .71)*u
            center=r*(1.-u)**1.42
            j=len(v)
            for side in (-1.,1.):
                spread=width*side*(.11+math.sin(math.pi*u)**.71)
                radial=center+spread*(.88 if lane%2 else -.31)
                z=tilt*.74*center+spread
                v.append((lane+.875*u,.5*side+.5,[radial*math.cos(spin),radial*math.sin(spin),z]))
            if i<count:indices.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))
    # Three intersecting glints stay fixed on the tip once the mote
    # envelope has converged. No second attached emitter or point light.
    for i in range(3):
        j=len(v)
        for a,b in ((0.,0.),(0.,1.),(1.,0.),(1.,1.)):
            x,y=(a-.5)*167.,(b-.5)*118.
            v.append((56+i+.875*a,b,((x,y,0.),(0.,x,y),(y,0.,x))[i]))
        indices.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))
    return v,indices
