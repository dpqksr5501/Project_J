"""Local secondary contours for primary attacks and their derived cuts.

The original sampled blade, its reveal window and its floor sockets remain
authoritative. All distances below are centimetres in the released mesh.
"""
from math import pi, sin, cos
from BladeArcGuide import cross, unit

# Primary release frames stay independent of the motion templates. Only
# variants explicitly paired below may reuse one of these contours.
PRIMARY = {'Light01':'lead', 'Light02':'returning', 'Light03':'finish'}
DONOR = {'lead':'edge', 'returning':'cross', 'finish':'orbit', 'retreat':'orbit'}

# These three packages now belong to movement variants only. Keep their
# asset identities, but replace the old basic fan with a purpose-built arc.
SHARED = {('Light01','edge'):'vault', ('Light02','cross'):'flank', ('Light03','orbit'):'turn'}
# Different release frames need a different mesh. Preserve the original
# route motif for discharge, movement, contact breadth and lifetime.
OVERRIDES = {'Split':'returning', 'Dusk':'retreat'}


def painting(source, motif):
    return SHARED.get((source,motif), motif)


# Entry / contact / exit stations, forward vector, bank sign, arc spread.
# The return is mounted almost a quarter turn from the original donor.
# Sculpt in its own frame instead of clipping at the donor's old ground.
ARCS = {
    'vault': (((406.,77.,-18.),(30.,222.,11.),(-367.,92.,-7.)),
              (0.,1.,0.), 1., .94),
    'flank': (((-269.2,28.,-272.),(-99.7,183.8,5.),(175.3,132.2,173.7)),
              (-.5031,.8172,.2814), 1., .77),
    'turn': (((464.,119.,34.),(24.,254.,26.),(-362.,98.,31.)),
             (0.,1.,0.), 1., .89),
    'retreat': (((178.,59.9,171.8),(-112.3,190.3,-22.5),(-356.5,39.3,-245.)),
                (-.0596,.9948,.0825), -1., .87),
    'lead': (((451.4,81.4,-29.),(36.5,237.4,-7.),(-377.6,87.4,-4.)),
             (0.,1.,0.), 1., 1.04),
    'returning': (((-96.1,3.6,-259.7),(-6.6,176.5,26.6),(88.1,70.6,333.6)),
                  (-.20904,.96894,-.13216), -1., 1.),
    'finish': (((282.6,72.5,-132.4),(-114.1,185.1,-64.8),(-385.,85.7,190.6)),
               (-.12196,.91347,-.38819), 1., 1.18),
}

# Along the sweep: start/end, offset, bank, arch, half-width, depth, roll.
# The broadest island is a low-value wash. It never draws a solid edge.
STRANDS = (
    (.00,.99,  0.,  39.,  13., 34.,   0.,  .32),
    (.02,.99, -6., -60., -18., 19.,  10., -.48),
    (.09,.98,  5.,  21., -18., 11., -13.,  .74),
    (.04,.79, 22.,  -8.,  14.,  6.,  15., -.68),
    (.02,.95, -8.,  -5.,   0., 63., -14.,  .12),
    (.24,.99,-18.,  37.,   5.,  7.,   4.,  .58),
    (.09,.70,  4., -35., -29.,  8., -19., -.56),
    (.12,.95, 21., -54.,  10., 10.,  12., -.34),
)


def strand_roll(lean, lane, envelope):
    """Stagger paired surfaces in depth, fading to the original tips."""
    return lean + (.10 if lane % 2 == 0 else -.10) * envelope


def sweep(vertices, indices, sections, motif):
    stations,forward,bank,spread = ARCS[motif]
    a,m,b = stations
    bank_scale = 1. if motif=='lead' else .72
    lanes = 8 if motif in ('finish','turn') else 7
    for lane,(begin,end,offset,slope,arch,width,depth,roll) in enumerate(STRANDS[:lanes]):
        for i in range(sections+1):
            u = i/sections
            q = 2.*(begin+u*(end-begin))-1.
            center = [y+.5*q*((z-x)+q*(x+z-2*y)) for x,y,z in zip(a,m,b)]
            tangent = unit([.5*(z-x)+q*(x+z-2*y) for x,y,z in zip(a,m,b)])
            up = [bank*k for k in unit(cross(forward,tangent))]
            bell = sin(pi*u)
            phase = 1.76*lane + bank*.8
            lift = spread*(offset+q*slope*bank_scale+bell*(arch+8.*sin(5.*u+phase)))
            bow = depth+bell*13.*cos(4.*u+phase)
            half = width*(.012+.988*bell**.63)*(.92+.14*sin(7.*u+phase))
            # Both edges share the centerline. Never displace an individual
            # vertex at runtime or attach these strands to the hand.
            j = len(vertices)
            for v in (0.,1.):
                h = half*(2.*v-1.)
                p = [x+y*(lift+h)+z*(bow+strand_roll(roll,lane,bell)*h) for x,y,z in zip(center,up,forward)]
                vertices.append((72.+lane+.875*u,v,p))
            if i:
                indices.extend((k,) for k in (j-2,j-1,j,j,j-1,j+1))
    return lanes


# Primary, counterstroke, broken glints and a brushed translucent underlayer.
# Stable silhouette. Only the material inside that silhouette moves.
PAINT = """
[branch] if (UV.x >= 72.) {
    float lane=floor(UV.x)-72.;
    float u=saturate(frac(UV.x)/.875);
    float v=UV.y*2.-1.;
    float seed=frac(lane*.618034+.08);
    float local=age-u*.244-seed*.075;
    float pulse=exp2(-13.*abs(local-.087));
    float travel=smoothstep(-.055,.027,local)*(1.-smoothstep(.20,.685,local));
    float taper=smoothstep(.0,.105+.07*seed,min(u,1.-u));
    float2 tc=float2(1.92*u-age*.73,UV.y*1.43+seed);
    float3 ink=Texture2DSampleGrad(VeinTex,VeinTexSampler,frac(tc),sparkDx*float2(1.68,1.43),sparkDy*float2(1.68,1.43)).rgb;
    float4 haze=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(tc*1.45),sparkDx*float2(2.44,2.07),sparkDy*float2(2.44,2.07));
    float grain=saturate(.59*ink.b+.38*ink.r+.56*haze.r*haze.a);
    float cut=sin(32.*u-13.*age+6.*grain+seed*9.);
    float groove=sin(36.*v+11.*u+5.*grain-7.*age);
    float chips=smoothstep(.06,.79,.39*cut+.33*groove+.76*grain);
    float fog=saturate(1.-abs(v));
    float3 iris=float3(.66,.17,1.93);
    float3 azure=float3(.195,1.08,2.17);
    float3 hue=lerp(azure,iris,step(.5,frac(.5*lane+.03)));
    float3 fire=lerp(float3(2.82,4.93,6.),float3(4.6,2.85,6.2),step(.5,frac(.5*lane+.03)));
    if (lane==4.) {
        float plume=fog*fog*(.29+.79*grain+.24*chips);
        float wisps=smoothstep(.36,.88,.48*groove+.36*grain+.24*cut);
        float3 bed=float3(.035,.008,.096)+iris*(.145*grain+.24*wisps);
        return float4(bed,opacity*taper*travel*plume*.63);
    }
    float cord=abs(v-.18*sin(5.*u+seed*7.)-.06*(grain-.5));
    float aa=clamp(abs(sparkDx.y)+abs(sparkDy.y),.015,.16);
    float core=1.-smoothstep(.015,.084+aa,cord);
    float aura=exp2(-4.8*cord);
    float tooth=pow(saturate(.5+.5*groove),6.)*chips;
    float broken=saturate(.57+.38*cut+.44*grain);
    float weight=lane==0. ? 1. : (lane<3. ? .81 : .42+.38*broken);
    float rim=lane<3. ? core : fog*fog*broken;
    float thread=exp2(-23.*abs(cord-.41+.08*cut))*chips;
    float reflection=exp2(-27.*abs(local-.074))*(.29+.71*broken);
    float3 light=hue*(.36+.65*grain+.55*aura)+fire*(rim*(.24+.64*reflection)+tooth*.29+thread*.57);
    float cover=saturate(.41*aura+.49*rim+.34*thread+fog*(.17+.53*tooth+.31*chips));
    return float4(light,opacity*taper*travel*cover*weight*(.68+.31*pulse));
}
"""
