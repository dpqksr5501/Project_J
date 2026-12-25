"""Common moving blade. UV and the rim palette are supplied by each mesh family."""
import random
from BladeArcGuide import cross, unit, rim
import SpellbladeBasics as basics

# The donor selects a shared brush. Only the equipped motion determines
# its final contact frame (CombatBladeContact); never rotate the mesh asset.
BREADTH = {'edge':1.49, 'cross':1.56, 'orbit':1.62, 'rift':1.58}

BREADTH.update({key:BREADTH[base] for key,base in basics.DONOR.items()})

def style_for(attack, variant):
    if variant:
        motif = basics.OVERRIDES.get(attack, variant.motif)
        assert basics.DONOR.get(motif,motif)==variant.motif
        return variant.source, motif
    if attack in basics.PRIMARY:
        return attack, basics.PRIMARY[attack]
    return attack, {'ChargeRelease':'rift','RightAttack':'rift',
                    'Flurry_4':'orbit','Twin1':'cross','SprintAttack':'cross','Bash4':'rift'}.get(attack,'edge')


def stroke(source, motif, second):
    return (f'SM_Eclipse_{source}_{int(second)}_{motif}',
            {'edge':.39, 'cross':.44, 'orbit':.56, 'rift':.51}[basics.DONOR.get(motif,motif)])


# Each main edge samples this cutaway once. Tangential movement stays
# inside the mesh; no vertex displacement, actor trail or extra cue.
ENERGY_MAPS = (('VeinTex', '/Game/G-spot_Lab/MagicEnergyVFXShaderLitePack/Textures/T_MagicEnergy_Purple_01'),
               ('PrismTex','/Game/SlashTrail_SoftTofu/Resource/Texture/T_Ice_01'))
FRONT_MAPS = (('BladeTex', '/Game/Knife_light/Texture/daoguang'),
              ('FeatherTex','/Game/SlashTrail_SoftTofu/Resource/Texture/T_slash_Ribbon'))


def blade_material(name, folder, code):
    """Melee and detached lunar strokes share a blade surface contract."""
    import unreal as u
    import ForwardSlashAssets as art
    mat = art.existing(name, folder)
    if not mat:
        mat = art.tools.create_asset(name,folder,u.Material,u.MaterialFactoryNew())
        return art.author_material(mat,code,surface_maps=ENERGY_MAPS)
    node, = [n for n in art.editor.get_material_expressions(mat) if isinstance(n,u.MaterialExpressionCustom)]
    changed = art.connect_surface_maps(mat,node,ENERGY_MAPS)
    if art.get(node,'code').strip()!=code.strip() or changed:
        mat.modify()
        node.modify()
        art.put(node,'code',code)
        errors=list(art.editor.recompile_material(mat))
        assert not errors,errors
        art.save(mat)
    return mat


BODY="""
float x=UV.x;
float y=UV.y;
float t=age-x*.132;
float2 uvInk=float2(x*1.62-age*.78,y*1.86);
float4 smoke=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(uvInk),sparkDx*float2(1.42,1.86),sparkDy*float2(1.42,1.86));
float grain=saturate(max(smoke.r,max(smoke.g,smoke.b))*smoke.a);
// The blue channel holds the violet filaments, green selects hot glints.
// Replaces the second cloud lookup on blade faces only.
float2 brushUV=float2(x*1.83-age*.89,y*1.46+.096*grain);
float2 frequency=float2(1.83,1.46);
float3 energy=Texture2DSampleGrad(VeinTex,VeinTexSampler,frac(brushUV),sparkDx*frequency,sparkDy*frequency).rgb;
float2 prismUV=float2(x*2.54-age*.43+.085*grain,y*.83+.07*energy.g);
float4 prism=Texture2DSampleGrad(PrismTex,PrismTexSampler,frac(prismUV),
                                  sparkDx*float2(2.54,.83),sparkDy*float2(2.54,.83));
float crystal=saturate(dot(prism.rgb,float3(.27,.38,.51))+.16*prism.a);
float breakup=saturate(energy.b*.47+energy.r*.34+crystal*.27);
float rim=abs(y-.795);
float aa=clamp(.42*(abs(sparkDx.y)+abs(sparkDy.y)),.004,.055);
float core=1.-smoothstep(.010,.030+aa,rim);
float halo=exp2(-rim*17.);
float pulse=exp2(-abs(x-age*3.16+.18)*4.6);
float taper=smoothstep(.0,.052,y)*(1.-smoothstep(.925,.999,y));
float brush=smoothstep(.03,.44,y+.22*grain-.62*max(0.,t-.14));
float threads=1.-smoothstep(.0,.012+aa,min(abs(y-.914),abs(y-.23-.38*x)));
float flare=1.-smoothstep(.135,.60,t);
float life=smoothstep(-.077,.01,t)*(1.-smoothstep(.235,.874,t));
// Cut short strands out of the interior, leaving the blade silhouette stable.
float fibre=sin(91.*y+13.*x+4.*grain+2.*sin(8.*x-7.*age));
float rake=sin(57.*x-18.*age+21.*y+grain*14.);
float breaks=saturate(.31+.32*fibre+.31*rake+.34*grain+.21*breakup);
float splinters=pow(breaks,6.)*smoothstep(.12,.51,y);
float rakeInk=abs(frac(y*8.4+x*(1.7+1.3*y)+.50*grain+.23*breakup)-.5);
float tooth=1.-smoothstep(.018,.13+aa,rakeInk);
float scratch=tooth*smoothstep(.08,.62,grain+breakup*.51)*smoothstep(.18,.61,y);
brush*=lerp(.09+.84*breaks+.43*scratch,1.,saturate(halo*1.92));
// The dark bed makes the silhouette legible at midday. Bright filaments
// split as the reflection races along the cut; the leading rim never warps.
float bed=smoothstep(.11,.44,y)*(1.-smoothstep(.61,.79,y));
float vein=smoothstep(.11,.61,breakup)*bed;
float glint=smoothstep(.043,.55,energy.g)*bed*(.22+.78*pulse);
float3 ink=float3(.009,.002,.023)+Tint.rgb*grain*grain*.075;
float sheen=exp2(-18.*abs(x-2.6*age+.25))*(.3+.7*crystal);
float cuts=exp2(-32.*abs(y-.52+.048*grain-.09*crystal))*bed;
ink+=float3(.34,1.42,3.65)*(cuts*(.34+sheen)+sheen*glint+scratch*crystal*.34);
brush=max(brush,bed*(.56+.35*vein));
float3 violet=Tint.rgb*((.56+breaks)*halo+threads*(.18+.64*grain)+.86*splinters+.52*scratch);
float3 shine=float3(4.2,2.45,6.5)*(core*(.68+pulse*1.86)+splinters*(.21+.48*pulse)+scratch*breaks*.44);
float3 pulseColor=Tint.rgb*vein*(.29+.81*pulse)+float3(4.3,1.8,5.2)*glint;
return float4(ink+(violet+shine+pulseColor)*(.09+flare),opacity*life*taper*max(brush,core));
"""


def ink_weight(source, style, second):
    # Paint the negative space around foreshortened sweeps. Only decorative
    # UV islands change. Keep the original face, grip pivot and floor probes.
    if source=='Flurry_1':
        return .54 if second else {'cross':.83, 'orbit':.68}.get(style,1.24)
    if source=='Flurry_2':
        return .45 if second else .60
    if source=='QuickSkill':
        return {'edge':1.04, 'rift':.49}.get(style,0.)
    if source=='RightAttack':
        return {'rift':.66, 'cross':.51}.get(style,0.)
    if source=='Light01':
        return {'edge':.48, 'cross':.73, 'rift':.65}.get(style,0.)
    if source=='Light02':
        return {'cross':.52, 'orbit':.86, 'rift':.52}.get(style,0.)
    if source=='SprintAttack':
        return {'edge':.74, 'rift':.44, 'cross':.40}.get(style,0.)
    return {'Flurry_3':.79, 'Flurry_4':.66, 'Bash2':.74, 'Bash3':.66}.get(source,0.)


# Contacts with several native bands keep the gaps between them. Single
# blades borrow only the local frame. Follow-throughs cross in reverse.
# (number of threads, fan slope, thickness, tangent extension)
FANS = {
    'Light01':(8,1.,1.,21.), 'Light02':(8,1.,1.,21.), 'Light03':(8,1.,1.,21.),
    'RightAttack':(8,1.,1.,21.), 'QuickSkill':(6,.65,.74,36.),
    'SprintAttack':(6,.46,.83,46.), 'DownCut':(5,.43,1.38,13.),
    'Bash1':(5,.48,1.17,18.), 'Twin1':(6,.74,.86,32.),
    'Flurry_1':(6,.79,.93,46.), 'Flurry_2':(6,.88,.85,40.),
    'Flurry_3':(6,.92,.99,43.), 'Flurry_4':(7,1.08,1.13,52.),
}


# Art direction in brush-local centimetres. Three stations (entry, crossing,
# exit) describe the offset of the decorative silk from the locked strike.
# A floor-trimmed donor can be rotated into a horizontal second stroke.
# Its old local Z floor is then a lateral wall, not the ground at release.
# None is the default for every motif sharing this pass, including reversals.
FAN_OFFSETS = {
    ('Flurry_1', 1, None): ((40,-221,-149), (62,-44,-98), (91,158,-175)),
    # The crossed follow-through is shared by the two opposing Weaves
    # and Phantom. Leave height and a shorter shoulder for the rising one.
    ('Flurry_1', 1, 'cross'): ((-35,-173,-99), (25,-24,-63), (66,158,-185)),
    ('Flurry_2', 1, None): ((172,-40,54), (107,55,26), (-26,108,-33)),
    ('Flurry_3', 0, None): ((118,-30,0), (62,10,-22), (17,44,-118)),
    ('Flurry_4', 0, None): ((2,1,-95), (-26,-52,-73), (86,-114,-216)),
    ('Twin1', 0, None): ((95,51,13), (54,-30,-29), (-21,-87,-31)),
}


def fan_stations(source, sub, motif):
    return FAN_OFFSETS.get((source,sub,motif), FAN_OFFSETS.get((source,sub,None)))


def fan_offset(stations, q):
    # Quadratic through q=-1, 0 and 1. One smooth translation per row
    # preserves the original ribbon width, taper, crossing and UV order.
    return tuple(m + .5*q*((b-a) + q*(a+b-2*m)) for a,m,b in zip(*stations))


def fan_for(source, sub):
    fan=FANS.get(source)
    if fan and sub:
        count,bank,width,reach=fan
        return count-1,-bank,width*.89,reach*.92
    return fan


def weave(vertices, indices, sections, height, frame, style, fan, offsets):
    """Decorative islands on the existing contact rim. No changes to the first band."""
    from math import sin, cos, pi
    # Start, end, bank, offset, half width and depth (cm). Allow the
    # blue and violet fronts to pass one another near the middle only.
    folds = (
        (.01, .97,  49,  5, 22, -16),
        (.04, .99, -55, -3, 18,  -8),
        (.12, .92,  32, -8, 12,   4),
        (.00, .82, -28, 10, 11, -22),
        (.17, .98, -44,  9,  6,   8),
        (.06, .73,  76,  0,  5, -11),
        (.29, .94,  64, 17,  4,  -4),
        (.02, .89, -70,-14,  3,  -2),
    )
    gain = {'edge':1., 'cross':.81, 'orbit':1.12, 'rift':.94}[style]
    lanes,slope,gauge,extend=fan
    # Grow only the secondary envelope along the contact chord. Control
    # lateral spread and overhead depth independently of visual reach.
    left,right=vertices[2][2],vertices[3*sections+2][2]
    chord=[y-x for x,y in zip(left,right)]
    reach_scale={'edge':.21,'cross':.24,'orbit':.225,'rift':.25}[style]
    for lane,(start,end,bank,lift,width,depth) in enumerate(folds[:lanes]):
        bank*=slope
        width*=gauge*(1.48 if lane<4 else 1.18)
        for i in range(sections+1):
            u=i/sections
            # Continuous interpolation prevents a duplicate row on short strands.
            f=(start+u*(end-start))*sections
            a=min(sections-1,int(f))
            p,d,o,n=frame(0,a/sections)
            nxt=vertices[3*(a+1)+2][2]
            center=[x+(y-x)*(f-a) for x,y in zip(p,nxt)]
            phase=lane*1.81
            q=2.*f/sections-1.
            correction=fan_offset(offsets,q) if offsets else None
            arch=sin(pi*u)
            shift=gain*(lift+1.17*bank*q+arch*22*sin(5*u+phase))
            reach=depth+arch*(17+13*cos(6*u+phase))-q*q*14
            lean=basics.strand_roll(.62*.72*sin(4*u+phase),lane,arch)
            half=width*(.017+.983*arch**.55)*(.94+.16*cos(5*u+phase))
            j=len(vertices)
            for v in (0.,1.):
                h=(2*v-1)*half
                point=[x+y*(reach+h*lean)+z*(shift+h)+t*(q*extend+9*sin(phase))
                       +axis*q*reach_scale*(1.-.027*lane)
                       for x,y,z,t,axis in zip(center,o,n,d,chord)]
                point[2]=max(point[2],4.-height)
                if correction:
                    point=[a+b for a,b in zip(point,correction)]
                vertices.append((72+lane+.875*u,v,point))
            if i:
                indices.extend((k,) for k in (j-2,j-1,j,j,j-1,j+1))


def shed_fragments(vertices, indices, sections, start, style, lane_count, slope, weight):
    """Launch a glint from a finished strand, including its release correction."""
    from math import sin, cos, tau
    count = {'edge':116, 'cross':135, 'rift':138, 'orbit':154}[style]
    count = min(count + round(16*weight), (1024-len(indices)//3)//2)
    lanes = min(4, lane_count)
    rng = random.Random(3929 + 17*lane_count + round(100*slope))
    # The card spans the whole flight. Only the moving head and a short
    # trailing fragment are visible. Stagger sizes and phases across LODs.
    for k in range(count):
        lane = rng.randrange(lanes)
        row = rng.randrange(3, sections-2)
        j = start + 2*(lane*(sections+1)+row)
        a,b = vertices[j][2],vertices[j+1][2]
        point = [(x+y)*.5 for x,y in zip(a,b)]
        tangent = unit([x-y for x,y in zip(vertices[j+2][2],vertices[j-2][2])])
        normal = unit(cross(tangent, [x-y for x,y in zip(b,a)]))
        side = cross(normal, tangent)
        # Some spray travels back against the cut. Avoid a radial starburst.
        angle = rng.random()*tau
        along = rng.uniform(.45,1.55)*(-1. if rng.random()<.29 else 1.)
        direction = unit([x*along+y*sin(angle)+z*cos(angle)
                          for x,y,z in zip(tangent,normal,side)])
        angle = rng.random()*tau
        across = unit(cross(direction, [sin(angle), cos(angle), .56]))
        family = (0,1,2,1,0,2,3,1,2,0,1)[k%11]
        length = rng.uniform(.55,1.24)*(147.,97.,84.,116.)[family]
        width = rng.uniform(.56,1.27)*(8.,17.,19.,42.)[family]
        phase = max(0,min(11,round(9*row/sections + rng.uniform(-1.5,2.5))))
        tile = 80+12*family+phase
        j = len(vertices)
        for s in (0.,1.):
            for v in (0.,1.):
                pos = [p + d*s*length + n*(v-.5)*width for p,d,n in zip(point,direction,across)]
                vertices.append((tile+.875*s,v,pos))
        indices.extend((j+i,) for i in (0,1,2,2,1,3))


def fringe(vertices,indices,sections,bands,height,style,weight=0.,*,fan=None,offsets=None,painting=None):
    painting = painting or style
    if painting in basics.ARCS:
        assert bands==1
        start=len(vertices)
        lanes=basics.sweep(vertices,indices,sections,painting)
        shed_fragments(vertices,indices,sections,start,basics.DONOR.get(style,style),lanes,1.,weight)
        return
    # Two tapered accent edges and two ink strokes. Use a fixed transform
    # around the donor path so the silhouette cannot ripple during the flash.
    extent={'edge':1.09,'cross':1.42,'orbit':1.84,'rift':1.43}[style]
    def frame(layer,t):
        p,d,o=rim(vertices,(layer%bands)*3*(sections+1),sections,t)
        n=unit(cross(d,o))
        return p,d,o,([-x for x in n] if n[2]<0 else n)

    def quad(j):
        indices.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))

    if fan:
        assert bands==1
        start = len(vertices)
        weave(vertices,indices,sections,height,frame,style,fan,offsets)
        shed_fragments(vertices,indices,sections,start,style,fan[0],fan[1],weight)
        return
    # Multiple simultaneous contacts already provide their own secondary contour.
    accents=range(2 if bands>=4 else 0,4)
    for layer in accents:
        ink=layer>=2
        tile=(60 if ink else 54 if weight else 51)+layer%2
        # A vertex row at the hot edge prevents the tapered triangles
        # from visibly kinking it when a broad ribbon faces the camera.
        columns=(0., .73, 1.) if weight and not ink else (0., 1.)
        side=-1. if layer%2 else 1.
        start=len(vertices)
        for i in range(sections+1):
            t=i/sections
            p,d,o,n=frame(layer,t)
            a=t*2.-1.
            w=max(.001,1.-a*a)**.76
            reach=(13.+side*10.-(68. if ink else 0.)-a*a*39.)*extent
            lift=side*(17.+w*13.)*extent
            if style=='cross':
                lift+=side*a*78.
            if style=='orbit':
                reach-=132.*a*a
            if style=='rift':
                lift+=side*32.*w
            length=(a*(114. if bands>1 else 48.)+side*24.)*extent
            if weight:
                # Pull the ear of the arc out along the tangent, tuck both
                # ends back in and stagger their roll. No oscillating rim.
                length+=weight*(63.*a+side*19.)
                reach+=weight*((-9. if ink else 11.)*w-49.*a*a)
                lift+=weight*side*(7.*w+18.*a)
            breadth=(67. if ink else 5.4)*extent
            if weight:
                breadth+=weight*(51. if ink else 122.)*(.89 if side<0 else 1.)
            # The two faces must not disappear together edge-on.
            roll=basics.strand_roll(side*.87 if weight and not ink else .88,layer,1.-a*a)
            for v in columns:
                width=(v-(.64 if weight and not ink else .5))*w*breadth
                pos=[x+y*length+r*(reach+width)+z*(lift+width*roll)
                     for x,y,r,z in zip(p,d,o,n)]
                pos[2]=max(pos[2],4.-height)
                vertices.append((tile+.875*t,v,pos))
            if i<sections:
                stride=len(columns)
                for column in range(stride-1):
                    j=start+stride*i+column
                    indices.extend((k,) for k in (j,j+1,j+stride,j+stride,j+1,j+stride+1))

    # Scatter glints along the blade tangent, leaving its centre unobscured.
    # The cards stay in mesh space, including when the camera changes sides.
    rng=random.Random(229811+bands)
    count={'edge':53,'cross':78,'orbit':88,'rift':84}[style]
    count+=round(weight*48)
    for k in range(min(count,(1024-len(indices)//3)//2)):
        t=rng.uniform(.045,.958)
        p,d,o,n=frame(k,t)
        sideways=rng.uniform(-.84,1.21)
        upward=rng.uniform(-.61,1.37)
        along=1. if k%6 else -.56
        direction=unit([x*along+y*sideways+z*upward for x,y,z in zip(d,o,n)])
        across=unit(cross(direction,(.18,-.78,.60)))
        length=rng.uniform(53.,193.)*extent
        width=rng.uniform(1.9,5.5)*(1.66 if k%8<3 else 1.)
        length*=1.+.36*weight
        width*=1.+.31*weight
        offset=rng.uniform(-36.,16.)*(1.+weight)
        if weight:
            t_shift=weight*rng.uniform(-39.,39.)
            p=[x+y*t_shift+z*weight*(23. if k%2 else -23.) for x,y,z in zip(p,d,n)]
        origin=[a+b*offset for a,b in zip(p,o)]
        j=len(vertices)
        for s in (0.,1.):
            for v in (0.,1.):
                pos=[a+b*s*length+c*(v-.5)*width for a,b,c in zip(origin,direction,across)]
                pos[2]=max(pos[2],4.-height)
                vertices.append((64.+k%8+.875*s,v,pos))
        quad(j)
    assert len(indices)//3<=1024
