"""Common moving blade. UV and the rim palette are supplied by each mesh family."""
import random
from BladeArcGuide import cross, unit, rim

# The donor selects a shared brush. Only the equipped motion determines
# its final contact frame (CombatBladeContact); never rotate the mesh asset.
BREADTH = {'edge':1.49, 'cross':1.56, 'orbit':1.62, 'rift':1.58}

def style_for(attack, variant):
    if variant:
        return variant.source, variant.motif
    return attack, {'Light02':'cross','Light03':'orbit','ChargeRelease':'rift','RightAttack':'rift',
                    'Flurry_4':'orbit','Twin1':'cross','SprintAttack':'cross','Bash4':'rift'}.get(attack,'edge')


def stroke(source, motif, second):
    return (f'SM_Eclipse_{source}_{int(second)}_{motif}',
            {'edge':.39, 'cross':.44, 'orbit':.56, 'rift':.51}[motif])


# Each main edge samples this cutaway once. Tangential movement stays
# inside the mesh; no vertex displacement, actor trail or extra cue.
ENERGY_MAPS = (('VeinTex', '/Game/G-spot_Lab/MagicEnergyVFXShaderLitePack/Textures/T_MagicEnergy_Purple_01'),)
FRONT_MAPS = (('BladeTex', '/Game/Knife_light/Texture/daoguang'),)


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
float breakup=saturate(energy.b*.61+energy.r*.39);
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
float3 ink=float3(.006,.0006,.015)+Tint.rgb*grain*grain*.075;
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


def fringe(vertices,indices,sections,bands,height,style,weight=0.):
    # Two tapered accent edges and two ink strokes. Use a fixed transform
    # around the donor path so the silhouette cannot ripple during the flash.
    extent={'edge':1.09,'cross':1.42,'orbit':1.84,'rift':1.43}[style]
    def frame(layer,t):
        p,d,o=rim(vertices,(layer%bands)*3*(sections+1),sections,t)
        n=unit(cross(d,o))
        return p,d,o,([-x for x in n] if n[2]<0 else n)

    def quad(j):
        indices.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))

    # Four original blades already provide the secondary contour.
    for layer in range(2 if bands>=4 else 0,4):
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
            length=(a*48.+side*24.)*extent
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
            roll=side*.87 if weight and not ink else .88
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
        width*=1.+.36*weight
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
