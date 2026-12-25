"""Render-only combat details. Generate once in a rendering UE editor process.
All geometry is authored in cm. A primitive carries the clock, palette and
surface response, so a whole effect uses one section and no per-frame MIDs.
"""
import math
import random
import re
import sys
from pathlib import Path
import unreal as u

sys.path.insert(0,str(Path(__file__).resolve().parent))
import ForwardSlashAssets as art
import CombatSurfaceResponse as surface

ROOT=surface.ROOT
put=art.put
editor=art.editor

CLOCK="""
float t=saturate((Clock-Start.x)/max(.035,Start.y));
float life=Start.z*(1.-smoothstep(.36,1.,t));
"""
TRAVEL="""
// One moving silhouette across cloth, armour and weapon. Keep the bright
// streaks in world space so they peel off as the real pawn crosses them.
float2 uv=float2((Pos.x+Pos.y)*.0036, Pos.z*.014+Pos.y*.0018);
float grain=Texture2DSample(NoiseTex,NoiseTexSampler,frac(uv+float2(-Clock*.32,Clock*.08))).r;
float tear=Texture2DSample(NoiseTex,NoiseTexSampler,frac(uv*float2(1.13,2.56)+float2(Clock*.63,0.))).r;
float rim=pow(saturate(Facing),.66);
float vein=exp2(-21.*abs(.48-grain+.17*tear));
float streak=pow(saturate(.5+.5*sin(Pos.z*.39+grain*6.+Clock*9.)),10.);
float ink=smoothstep(.23,.74,.73*grain+.57*tear);
float3 shell=Color*(.038+ink*.37+streak*.42)+float3(.011,.001,.024);
// Retain the cool treatment at zero. Warm cues drive both the shell and its rim.
float warmth=saturate((Color.r-Color.b)*4.);
float3 crest=lerp(float3(2.15,.59,4.45),float3(3.8,.46,.06),warmth)*(rim*(.21+.51*tear)+.50*vein);
float w=saturate(Weight)*smoothstep(58.,145.,DepthCm);
return float4(shell+crest,w*(.81+.19*saturate(ink+rim+vein)));
"""
ECHO=CLOCK+"""
float2 st=float2(Pos.z*.008, (Pos.x+Pos.y)*.003)+float2(-t*.45,t*.22);
float n=Texture2DSample(NoiseTex,NoiseTexSampler,frac(st)).r;
float cut=smoothstep(t*.95-.49,t*.95+.03,n+.14);
float bands=pow(saturate(.5+.5*cos(Pos.z*.38+n*3.5-t*8.)),8.);
float rim=pow(saturate(Facing),.74);
float intensity=.19+.32*n+.88*rim+bands*.30;
float3 ink=float3(.012,.002,.038)+Color*intensity;
float3 light=lerp(float3(2.7,1.1,4.6),float3(3.2,.51,.096),saturate((Color.r-Color.b)*4.))*rim*rim*(.42+bands);
float fade=smoothstep(88.,256.,DepthCm);
return float4((ink+light)*(.88-.6*t),life*cut*fade*(.27+.33*rim));
"""
VORTEX=CLOCK+"""
float band=floor(UV.x);
float s=saturate(frac(UV.x)/.875);
float v=UV.y;
float phase=frac(band*.618);
float2 st=float2(s*1.6-t*.82+phase, v*.72+t*.16+phase);
float n=Texture2DSample(NoiseTex,NoiseTexSampler,frac(st)).r;
float grain=Texture2DSample(NoiseTex,NoiseTexSampler,frac(st*float2(1.3,2.4)-.23)).r;
// Needle-like fragments peel tangentially off the advancing crest.
if (band>=12.) {
    float f=saturate((t-.04-.29*phase)*(1.62+.65*frac(band*.32)));
    float x=s-(1.-(1.-f)*(1.-f));
    float sharp=abs(v*2.-1.)+abs(x)/(.11+.32*phase);
    float glow=1.-smoothstep(.16,.97,sharp);
    float lifeLeft=1.-smoothstep(.36,1.,f);
    float3 c=lerp(Color*.39,float3(6.,3.7,9.),saturate(.47+phase-f));
    return float4(c,glow*lifeLeft*smoothstep(.0,.08,f)*life);
}
float local=t-.105*phase;
float front=saturate(local*3.5+.08);
float back=saturate((local-.14)*1.43);
float window=smoothstep(back-.08,back+.09,s)*(1.-smoothstep(front-.15,front+.08,s));
float tip=saturate(s*(1.-s)*9.);
float d=abs(v-.78);
float rough=abs(v-.50+.23*(n-.5));
float fill=(1.-smoothstep(.11,.48,rough))*smoothstep(.12,.72,n+.44*grain-.31*t);
float blade=exp2(-33.*d);
float aura=exp2(-9.*d);
float head=exp2(-11.*abs(s-front+.12));
float flecks=exp2(-49.*abs(v-.26-.25*s-.11*n));
float comb=sin(v*54.+s*8.+n*4.+phase*9.);
float shear=sin(47.*s-9.*t+v*12.+n*15.);
float bristle=saturate(.43+.37*comb+.31*shear+.25*grain);
float shards=pow(bristle,5.)*smoothstep(.2,.68,n+.32*grain);
float3 ink=float3(.008,.001,.02)+Color*(.10+.32*n*n);
float3 hot=Color*(aura*(.56+bristle)+.85*flecks)+float3(4.5,2.3,6.2)*(blade*(.42+head+shards)+shards*fill*.56);
float opacity=window*tip*life;
if (band>=8.) {
    float wisp=fill*(1.-smoothstep(.61,.94,t));
    return float4(ink+Color*(flecks*.75+head*.23+shards*.52),opacity*wisp*(.58+.36*bristle));
}
if (band>=5.) {
    float thread=1.-smoothstep(.12,.47,abs(v-.50));
    return float4(Color*1.7+head*float3(4.,2.,5.),opacity*thread*(.16+grain)*smoothstep(-.62,.54,shear));
}
return float4(ink+hot*(1.-t*.73),opacity*saturate(fill*(.38+bristle)+.44*aura+blade)*.92);
"""
SCATTER=CLOCK+"""
float lane=floor(UV.x);
float2 p=float2(frac(UV.x)/.875,UV.y)*2.-1.;
float seed=frac(lane*.61803);
float hard=Strength;
float phase=saturate(t*(1.+seed*.5));
float fade=life*(1.-smoothstep(.67,.99,phase));
if (lane<64.) {
    // Soft ground throws soil even under saturated foliage. UV.y stores
    // the facet, so tiny chips turn from dark clods to a lit stone face.
    float3 soil=dot(Tint,float3(.32,.49,.19))*float3(.74,.52,.29);
    float3 albedo=lerp(soil,Tint,smoothstep(.13,.78,hard));
    float gate=smoothstep(.35,.51,seed+hard*.51);
    float3 rock=albedo*(.31+.71*seed)*(.36+1.06*UV.y);
    float spark=pow(saturate(1.-phase*2.),3.)*(.08+hard)*UV.y;
    return float4(rock+spark*(Color+.36),fade*gate*(.49+.48*hard));
}
float2 st=p*float2(.32,.42)+seed+float2(.0,t*.26);
float n=Texture2DSample(NoiseTex,NoiseTexSampler,frac(st)).r;
float grit=Texture2DSample(NoiseTex,NoiseTexSampler,frac(st*2.8-t*.36)).r;
float r=length(p);
float wash=(1.-smoothstep(.06,.97,r+.32*(grit-.48))) * smoothstep(.13,.79,n+grit*.7-phase*.49);
// Vegetation lifts the soil underneath. Muted albedo keeps loose
// particles earthy even when the surface pigment is very saturated.
float3 neutral=dot(Tint,float3(.22,.68,.10))*float3(1.,.88,.71);
float3 earth=lerp(Tint,neutral,.57-.33*hard);
float3 dust=earth*(.39+1.15*grit)+Color*.061*(1.-t);
return float4(dust,wash*fade*(1.18-.76*hard));
"""
FLIGHT="""
float lane=floor(UV.x);
float seed=frac(lane*.61803);
float t=saturate((Clock-Start.x)/max(.035,Start.y)*(1.+seed*.5));
float hop=4.*t*(1.-t);
float loose=step(64.,lane);
// Share one launch vector per rigid chip and per dust card. Computing
// it from each corner stretched near-centre chips into long triangles.
float angle=(lane-64.*loose)*2.39996;
float3 radial=normalize(TransformLocalVectorToWorld(Parameters,float3(cos(angle),sin(angle),0.)));
float z=lerp(hop*(17.+66.*seed)*(.36+Strength),t*(19.+seed*37.),loose);
float launch=t*(2.-t);
return radial*(launch*(78.+seed*84.)*(1.-.13*loose))+Up*z;
"""


def material(name,code,echo=False,scatter=False,travel=False):
    m=art.existing(name,ROOT)
    if not m:
        m=art.tools.create_asset(name,ROOT,u.Material,u.MaterialFactoryNew())
        art.assets.set_metadata_tag(m,'ProjectJ.Authoring','CombatDetail')
    else:
        assert art.assets.get_metadata_tag(m,'ProjectJ.Authoring')=='CombatDetail'
        m.modify()
        editor.delete_all_material_expressions(m)
    put(m,'shading_model',u.MaterialShadingModel.MSM_UNLIT)
    put(m,'blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
    put(m,'two_sided',not (echo or travel))
    if echo or travel:
        for usage in (u.MaterialUsage.MATUSAGE_SKELETAL_MESH,u.MaterialUsage.MATUSAGE_CLOTHING,
                      u.MaterialUsage.MATUSAGE_NANITE):
            editor.set_material_usage(m,usage)
    def node(cls,y):
        return editor.create_material_expression(m,cls,-1240,y)
    def param(index,label):
        cls=u.MaterialExpressionScalarParameter if index==11 else u.MaterialExpressionVectorParameter
        item=node(cls,index*48)
        put(item,'parameter_name',label)
        put(item,'use_custom_primitive_data',True)
        put(item,'primitive_data_index',index)
        return item
    def custom(src,pins,offset=False):
        n=editor.create_material_expression(m,u.MaterialExpressionCustom,-810,820 if offset else 0)
        typ=u.CustomMaterialOutputType
        put(n,'output_type',typ.CMOT_FLOAT3 if offset else typ.CMOT_FLOAT4)
        args=[]
        for label in pins:
            arg=u.CustomInput()
            put(arg,'input_name',label)
            args.append(arg)
        put(n,'inputs',args)
        put(n,'code',src)
        for k,v in pins.items():
            assert editor.connect_material_expressions(v,'',n,k),k
        return n
    inputs=dict(Clock=node(u.MaterialExpressionTime,-310))
    if travel:
        inputs.update(Weight=node(u.MaterialExpressionScalarParameter,120),
                      Color=node(u.MaterialExpressionVectorParameter,300))
        put(inputs['Weight'],'parameter_name','TravelWeight')
        put(inputs['Color'],'parameter_name','TravelColor')
    else:
        inputs.update(Start=param(0,'Birth'),Color=param(4,'Light'))
    tex=node(u.MaterialExpressionTextureObject,-615)
    put(tex,'texture',u.load_asset('/Game/Effects/ProjectJ/Combat/Shared/Textures/T_SpellbladeDodgeWakeBreakup'))
    put(tex,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
    inputs['NoiseTex']=tex
    if echo or travel:
        fresnel=node(u.MaterialExpressionFresnel,-490)
        put(fresnel,'exponent',2.15)
        inputs.update(Pos=node(u.MaterialExpressionWorldPosition,-210),Facing=fresnel,
                      DepthCm=node(u.MaterialExpressionPixelDepth,530))
    else:
        inputs.update(UV=node(u.MaterialExpressionTextureCoordinate,-160))
    if scatter:
        inputs.update(Tint=param(8,'Pigment'),Strength=param(11,'Hardness'))
        motion={k:inputs[k] for k in ('UV','Start','Strength','Clock')}
        motion.update(Up=node(u.MaterialExpressionObjectOrientation,1120))
        wpo=custom(FLIGHT,motion,True)
        assert editor.connect_material_property(wpo,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        put(m,'max_world_position_offset_displacement',209.)
    art.connect_material_output(m,custom(code,inputs))
    errors=list(editor.recompile_material(m))
    assert not errors,(name,errors)
    art.save(m)
    return m

WAKE=CLOCK+"""
float lane=floor(UV.x);
float u=frac(UV.x)/.875;
float v=2.*UV.y-1.;
float seed=frac(lane*.618+Start.x*.274);
float age=saturate(t+.21*(1.-u));
float2 tc=float2(u*1.53+t*.40+seed,v*.55+seed*3.+t*.17);
float grain=Texture2DSample(NoiseTex,NoiseTexSampler,frac(tc)).r;
float tear=Texture2DSample(NoiseTex,NoiseTexSampler,frac(tc*float2(2.4,5.2)+float2(-t*.68,0.))).r;
float tip=smoothstep(.0,.28,u)*(1.-smoothstep(.74,.999,u));
float lifeSpan=life*(1.-smoothstep(.19,.97,age));
float3 ivory=lerp(float3(3.1,1.53,4.8),float3(3.7,.9,.19),saturate((Color.r-Color.b)*4.));
[branch] if(lane>=6.){
    float f=saturate(1.-abs(u-.38-t*.34)*3.7-abs(v));
    return float4(lerp(Color*1.4,ivory,seed),life*f*(.38+.70*seed));
}
float d=abs(v+.43*(grain-.5)+.11*(tear-.5));
float fade=1.-smoothstep(.67,1.,abs(v));
float n=.62*grain+.38*tear;
float rough=.13*sin(28.*v-2.*u+3.*grain);
float plume=smoothstep(.01,.42,n+.38-.74*d-.73*age+rough);
float3 ink=float3(.004,.0006,.013)+Color*(.014+.14*n*n);
float bristle=pow(saturate(n*.79+.24+.25*sin(v*54.+grain*8.+u*4.)),7.);
float blaze=exp2(-d*8.)*smoothstep(.31,.84,n)*(1.-smoothstep(.12,.88,t));
float3 glow=Color*(bristle*.73+blaze)+ivory*blaze*.44;
return float4(ink+glow,fade*tip*lifeSpan*(.65*plume+.30*bristle));
"""

def wake():
    # Broken tapered brush strokes. Each begins and ends within its actual
    # travelled segment, with fine backward spatter along both shoulders.
    mat=material('M_CombatWake',WAKE)
    rng=random.Random(61274)
    v,idx=[],[]
    for i in range(46):
        angle=i*2.39996
        plume=i<6
        length=rng.uniform(182.,334.) if plume else rng.uniform(34.,117.)
        base=rng.uniform(length,360.)
        width=rng.uniform(21.,49.) if plume else rng.uniform(1.6,4.9)
        spread=rng.uniform(29.,93.) if plume else rng.uniform(26.,118.)
        height=rng.uniform(-57.,51.)
        steps=10 if plume else 2
        for k in range(steps+1):
            u0=k/steps
            theta=angle+.25*u0
            x=base-length*(1.-u0)
            r=spread*(1.-.76*u0) if plume else spread+.19*length*(1.-u0)
            j=len(v)
            for side in (-1.,1.):
                stretch=side*width*(.19+.81*(1.-u0)) if plume else side*width
                y=r*math.cos(theta)+stretch*math.sin(theta)
                z=height*(1.-.34*u0)+r*.27*math.sin(theta)-stretch*math.cos(theta)-10.
                v.append((i+.875*u0,(side+1.)*.5,[x,y,z]))
            if k:idx.extend((h,) for h in (j-2,j-1,j,j,j-1,j+1))
    return art.save_mesh('SM_CombatWake',v,idx,mat,ROOT)


def vortex(mat):
    verts,idx=[],[]
    # True helices in actor space. Alternate pitch, starting angle and radius
    # so a side view can look between them. Leave a gap through the centre.
    for lane in range(12):
        haze=lane>=8
        narrow=5<=lane<8
        steps=32
        start=len(verts)
        phase=lane*2.399963
        for i in range(steps+1):
            s=i/steps
            a=phase+s*(3.64 if not narrow else 4.91)
            envelope=max(.012,math.sin(math.pi*s))**.74
            radius=66.+(lane%4)*21.+s*(88. if lane%2 else 52.)+17.*math.sin(a+phase)
            height=(12.+s**1.47*(42.+(lane%3)*49.)+9.*math.sin(2.*a+phase))
            if lane in (0,2,6): height=12.+s*40.+math.sin(a)*8.
            if haze:height+=12.
            for v in (0.,1.):
                offset=(v-.5)*envelope*(74. if haze else 4.8 if narrow else 35.)
                r=radius+offset*math.cos(a*.65)
                z=max(2.,height+offset*.96)
                verts.append((lane+.875*s,v,[r*math.cos(a),r*math.sin(a),z]))
            if i<steps:
                j=start+i*2
                idx.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))
    rng=random.Random(17013)
    for lane in range(12,124):
        a=lane*2.39996
        radius=rng.uniform(79.,168.)
        z=rng.uniform(8.,62.)
        length=rng.uniform(84.,177.)
        pitch=rng.uniform(-.16,.86)
        width=rng.uniform(2.1,6.8)
        tangent=rng.uniform(.4,1.12)
        j=len(verts)
        for s in (0.,1.):
            for v in (0.,1.):
                r=radius+s*length*.43+(v-.5)*width
                h=max(2.,z+pitch*s*length)+(v-.5)*width
                x=r*math.cos(a)-s*length*tangent*math.sin(a)
                y=r*math.sin(a)+s*length*tangent*math.cos(a)
                verts.append((lane+.875*s,v,[x,y,h]))
        idx.extend((j+k,) for k in (0,1,2,2,1,3))
    assert len(idx)//3<=1024
    return art.save_mesh('SM_CombatVortex',verts,idx,mat,ROOT)


def fragments(mat):
    rng=random.Random(44172)
    verts,idx=[],[]
    for i in range(42):
        angle=i*2.39996
        dx,dy=math.cos(angle),math.sin(angle)
        r=rng.uniform(8.,59.)
        size=rng.uniform(1.1,4.9)
        stretch=.64+.80*((i*.313)%1.)
        corners=[[(r+x*size)*dx-y*size*dy,(r+x*size)*dy+y*size*dx,2.+z*size*stretch]
                 for x,y,z in ((1.2,0.,.3),(-.64,.85,0.),(-.47,-.8,.09),(.12,0.,1.44))]
        for shade,face in ((.07,(0,1,2)),(.97,(0,2,3)),(.45,(0,3,1)),(.25,(1,3,2))):
            for j in face:
                idx.append((len(verts),))
                verts.append((i+.25,shade,corners[j]))
    for i in range(21):
        a=i*2.39996
        r=rng.uniform(14.,73.)
        w=rng.uniform(43.,94.)
        h=rng.uniform(29.,77.)
        j=len(verts)
        for s in (0.,1.):
            for v in (0.,1.):
                x,y=r+(s-.5)*18.,w*(v-.5)
                verts.append((64.+i+.875*s,v,[x*math.cos(a)-y*math.sin(a),x*math.sin(a)+y*math.cos(a),s*h+1.]))
        idx.extend((j+k,) for k in (0,1,2,2,1,3))
    return art.save_mesh('SM_CombatScatter',verts,idx,mat,ROOT)


def bind(name,cues,*,verify=False):
    from SpellbladeRoutes import MOVES,discharge
    from SpellbladeRoutes import STEPS
    import SpellbladeCataclysm as quake
    move=next((v for v in MOVES if v.name==name),None)
    changed=name in quake.GROUND and quake.bind(name,cues,verify=verify)
    for c in cues:
        if move and art.get(c,'sampled_blade_length_cm')>0:
            # A donor profile can already have been rebuilt for another
            # variant. Never import the donor's cosmetic style by accident.
            from EclipseBrush import stroke, style_for
            second=str(u.GameplayTagLibrary.get_tag_name(art.get(c,'cue_tag')))=='PresentationCue.Combat.FollowThrough'
            desired,seconds=stroke(*style_for(name,move),second)
            old=art.get(c,'world_burst_mesh')
            assert old,(name,desired)
            if old.get_name()!=desired or abs(art.get(c,'burst_seconds')-seconds)>.001:
                assert not verify,(name,old.get_name(),desired)
                mesh=art.existing(desired,'/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse/Meshes')
                assert mesh,(name,desired,'Refresh SpellbladeEclipse first')
                text=c.export_text().replace(old.get_path_name(),mesh.get_path_name())
                c.import_text(re.sub(r'BurstSeconds=[0-9.]+',f'BurstSeconds={seconds}',text))
                assert art.get(c,'world_burst_mesh')==mesh
                changed=True
        system=art.get(c,'niagara_system')
        if not system:continue
        key=system.get_name()
        # Local X sets the line's reach. Preserve it, the destination and
        # radial footprints. Recompute from X so repeated bakes cannot grow.
        if key in ('NS_Free_Magic_Attack_Line','NS_Free_Magic_Area1','NS_Free_Magic_Area2'):
            frame=art.get(c,'relative_transform')
            x=frame.scale3d.x
            line=key=='NS_Free_Magic_Attack_Line'
            target=u.Vector(x,x*(1.53 if line else 1.),x*(1.39 if line else 1.24))
            if (target-frame.scale3d).length()>.001:
                assert not verify,(name,key,frame.scale3d,target)
                raw=c.export_text()
                previous=frame.export_text()
                frame.scale3d=target
                assert previous in raw,(name,previous,raw[:670])
                c.import_text(raw.replace(previous,frame.export_text(),1))
                assert (target-art.get(c,'relative_transform').scale3d).length()<.001,name
                changed=True
        if name in quake.GROUND and key=='NS_Eclipse'+quake.GROUND[name].shape:continue
        spacing=radius=phase=0.
        contact_only=directional=False
        if move and key=='NS_EclipseWake':
            length=math.hypot(move.forward,move.right)
            spacing=min(280.,max(87.,length*.132))
            directional=length>=700.
            # Pure footwork phases earlier than a cutting dash. The cue player
            # requires local high-detail echoes and restores visibility on stop.
            if name in STEPS:phase=2450.
            elif length>=1200.:phase=min(5900.,max(3650.,length*2.14))
        elif move and key=='NS_Eclipse'+discharge(move):
            from EclipseRelease import PROFILES
            shape=discharge(move)
            radius=PROFILES[shape].radius if shape in PROFILES else {
                'Break':337.,'Shear':264.,'Surge':0.,'Cut':220.
            }[shape]
            contact_only=shape=='Cut' or shape in PROFILES
        elif (art.get(c,'ground_range_cm')>0.
                and not art.get(c,'ground_path_length_cm') and key.startswith('NS_Free_Magic_Area')):
            radius=318. if name=='Nightfall' else 233.
        else:
            continue
        matches=(abs(art.get(c,'echo_spacing_cm')-spacing)<.01
                 and abs(art.get(c,'energy_radius_cm')-radius)<.01
                 and abs(art.get(c,'vanish_speed_cm_per_sec')-phase)<.01
                 and art.get(c,'surface_only_release')==contact_only
                 and art.get(c,'directional_wake')==directional)
        if verify:
            assert matches,(name,key,spacing,radius)
            continue
        if matches:continue
        text=c.export_text()
        for field,val in [('EchoSpacingCm',spacing),('EnergyRadiusCm',radius),
                          ('VanishSpeedCmPerSec',phase),('bSurfaceOnlyRelease',contact_only),('bDirectionalWake',directional)]:
            text=re.sub(r','+field+r'=[^,)]+','',text)
            text=text[:-1]+f',{field}={val})'
        c.import_text(text)
        assert abs(art.get(c,'echo_spacing_cm')-spacing)<.01 and abs(art.get(c,'energy_radius_cm')-radius)<.01,name
        changed=True
    return changed


def ground_response():
    surface.build()
    return fragments(material('M_CombatScatter',SCATTER,scatter=True))


def build():
    material('M_CombatTravel',TRAVEL,travel=True)
    echo=material('M_CombatEcho',ECHO,echo=True)
    energy=vortex(material('M_CombatVortex',VORTEX))
    spray=ground_response()
    wake()
    u.log('ART_RESULT '+str([obj.get_path_name() for obj in (echo,energy,spray)]))


if __name__=='__main__':
    build()
