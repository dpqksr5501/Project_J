"""One resolved ground fracture, with short sparks rising out of a split floor.
Uses an independent system, leaving shared magic packs and other classes alone.
"""
import re
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0,str(Path(__file__).resolve().parent))
import SkillGlintAssets as glint
import SpellbladeParticles as particles
import ForwardSlashAssets as art

from EclipseImpact import GROUND,geometry,charge_geometry
EMITTER='FractureFront'
LIFETIME={'Fault':.68, 'Crown':.93, 'Ruin':.83, 'Anvil':.52}

# The local frame follows the resolved floor normal. Lanes 0-3 open a split
# above the contact, 4-9 cross the ground, 10-17 throw splinters outward.
# Lanes 18-39 reveal the fracture. 40-75 are stone chips, 76-99 are dust.
MOTION_HEADER="""
// The renderer already owns the release clock. Ballistic splinters and
// wind-blown dust each keep a rigid local launch vector, even on a slope.
float lane=floor(UV.x);
if (lane<40.) return float3(0.,0.,0.);
float seed=frac(lane*.61803399);
"""
MOTION_CHIPS="""float mist=step(76.,lane);
float angle=(lane-40.)*2.399963;
float progress=saturate((Age-.013-.115*frac(lane*.47873))*(1.18+.71*seed-.16*mist));
float r=progress*(2.-progress)*(116.+seed*207.);
float z=lerp(progress*(1.-progress)*(143.+472.*seed),progress*(31.+69.*seed),mist);
return TransformLocalVectorToWorld(Parameters,float3(r*cos(angle),r*sin(angle),z));
"""
ARC_MAPS=(('ArcCells','/Game/SlashTrail_SoftTofu/Resource/Texture/T_Electric_4x4_M'),)
IMPACT_INPUTS="""
float lane=floor(UV.x);
float u=frac(UV.x)/.875;
float family=floor(UV.y*.5);
float v=(UV.y-family*2.)*2.-1.;
float t=Age;
float2 coord=float2(u*2.8-t*.84,v*.43+lane*.136);
float n=Texture2DSample(Grain,GrainSampler,frac(coord)).r;
float grit=Texture2DSample(Grain,GrainSampler,frac(float2(u*11.+t*.6,v*1.3+lane*.17))).r;
// Heat fractures on the front only. Leave displaced terrain fragments and
// their sampled local pigment alone. Inset each animated cell to avoid bleed.
float arc=0.;
[branch] if(lane<4.) {
    float frameIndex=min(15.,floor(16.*saturate(t*1.62-.22*u)));
    float2 cell=float2(fmod(frameIndex,4.),floor(frameIndex*.25));
    float2 fuv=cell+.056+.888*float2(u,.5+.5*v);
    float4 film=Texture2DSampleLevel(ArcCells,ArcCellsSampler,fuv*.25,1.);
    arc=saturate(max(film.r,max(film.g,film.b))*.83+.17*film.a);
}
float3 black=float3(.009,.001,.028);
float3 tint=family>2.5?float3(.33,.12,2.54):family>1.5?float3(1.23,.09,2.86):float3(.76,.05,2.7);
float3 white=float3(6.2,3.2,8.);
"""
SPLIT="""[branch] if(lane<4.){
    float dt=t-u*(family>2.5?.118:family>1.5?.238:.135)-.017*lane;
    float intensity=family>2.5?.73:family>.5&&family<1.5?.48:1.;
    float edge=abs(v+.36*(n-.5)+.37*(grit-.5));
    float ridge=pow(saturate((grit+n)*.65-edge),4.);
    float flame=exp2(-edge*9.)*(1.-smoothstep(.04,.32,dt));
    float mask=1.-smoothstep(.13,.86,edge+.12*u-.36*n+dt*.81-.17*grit);
    float life=smoothstep(-.04,.055,dt)*(1.-smoothstep(.18,.57,dt));
    float flash=exp2(-abs(dt-.08)*9.);
    float spine=exp2(-edge*37.)*(1.-smoothstep(.0,.23,dt));
    return float4(black+float3(.37,1.61,3.7)*arc*flash+tint*(n*n*.26+ridge*.80+flame)+white*(spine*.58+.75*flash*flame)*intensity,
        saturate(mask+flame+spine)*life*(1.-smoothstep(.78,1.,u)));
}
"""
IMPACT_TAIL="""[branch] if(lane<10.){
    [branch] if(lane>=7.){
        float dt=t-u*.19-(lane-7.)*.026;
        float life=smoothstep(-.035,.052,dt)*(1.-smoothstep(.12,.59,dt));
        float flame=abs(v+.18*(n-.5)+.15*(grit-.5));
        float mask=1.-smoothstep(.17,.93,flame+dt*.85+.39*u-.26*n-.19*grit);
        float pulse=exp2(-abs(dt-.086)*7.8);
        float spine=exp2(-flame*6.);
        float light=spine*(.17+pulse*.89);
        float3 c=black+tint*(.04+.37*grit*n+light*1.8)+white*spine*light;
        return float4(c,life*mask*(1.-smoothstep(.46,.99,u)));
    }
    float s=lane-4.;
    float dt=t-.143*u-.021*s-(family>2.5?.114:.009);
    // UV zero is the physical crest. Vary coverage and colour on each
    // side, never the location of the edge or its silhouette.
    float pulse=exp2(-abs(u-3.5*dt)*5.);
    float ridge=exp2(-abs(v)*48.);
    float shoulder=exp2(-abs(v)*9.);
    float fleck=.61*grit+.39*n;
    float grain=smoothstep(.28,.69,fleck+.18*shoulder-.91*dt);
    float tip=smoothstep(.02,.14,u)*(1.-smoothstep(.70,.96,u));
    float life=smoothstep(-.03,.046,dt)*(1.-smoothstep(.105,.42,dt));
    float silhouette=1.-smoothstep(.34,.96,abs(v));
    // Hairline reflections run into the tip. Break up the trailing face
    // in the surface texture, keeping the profile clear at grazing angles.
    float fillet=exp2(-abs(v-.36+.29*u)*68.);
    float glint=exp2(-abs(v+.37-.17*u)*57.);
    float gleam=(fillet+.81*glint)*(.08+.49*grain+.21*pulse);
    float planeTone=lerp(.14,.72,smoothstep(-.08,.08,v));
    float3 shade=black+tint*(planeTone*(.024+.41*grain)+shoulder*(.14+.69*pulse));
    float3 edge=white*(ridge*(.32+1.11*pulse)+gleam);
    float coverage=saturate(.14+.69*grain+.9*shoulder+gleam-.63*dt);
    return float4(shade+edge,tip*life*silhouette*coverage);
}
[branch] if(lane>=40.){
    float seed=frac(lane*.61803399);
    float dt=t-.013-.115*frac(lane*.47873);
    float progress=saturate(dt*(1.18+.71*seed-.16*step(76.,lane)));
    float life=smoothstep(.0,.048,dt)*(1.-smoothstep(.5,1.,progress))*(1.-smoothstep(.72,.99,t));
    float3 earth=lerp(float3(.195,.164,.128),Pigment,step(.001,dot(Pigment,Pigment)));
    earth=lerp(earth,dot(earth,float3(.22,.68,.1))*float3(1.,.90,.78),.51);
    float light=exp2(-abs(dt-.053)*17.);
    [branch] if(lane<76.){
        float rim=smoothstep(.76,.94,u)*smoothstep(.15,.89,v);
        float shade=.18+.84*saturate(.48+v*.54+u*.12);
        float3 chip=earth*shade*shade+black;
        return float4(chip+tint*(.053*light+rim*(light+.095)*.54),life);
    }
    float d=length(float2(u*2.-1.,v*.98));
    float curl=smoothstep(.8,1.8,grit*.49+n+.96-d*.62-progress*.71);
    float wash=(1.-smoothstep(.27,1.,d))*curl;
    float3 smoke=lerp(earth*.65,earth*1.37+.021,n)+tint*light*.18;
    return float4(smoke,life*wash*(.62+.35*seed));
}
[branch] if(lane>=18.){
    float seed=frac(lane*.618);
    float dt=t-.075*seed-.184*u;
    float e=abs(v+.11*(n-.5));
    float inner=exp2(-e*7.)*saturate(1.23-dt*5.);
    float bevel=exp2(-abs(e-.26)*26.)*saturate(.6+.37*grit-2.9*dt);
    float gritMask=smoothstep(.21,.86,grit+n*.39);
    inner*=.13+.52*gritMask;
    float mask=saturate(.86-e*1.42+.54*gritMask-dt*1.27)*smoothstep(.06,.57,n+.22*grit+.16*(1.-u));
    float life=smoothstep(-.04,.02,dt)*(1.-smoothstep(.34,.78,dt+.31*gritMask));
    float pulse=exp2(-abs(dt-.02)*11.);
    float3 seam=lerp(tint,float3(.18,.76,2.85),pulse)*(inner+.32*bevel)+white*(.46*pulse*inner+.26*pulse*bevel);
    return float4(black+seam,(1.-smoothstep(.84,.99,e))*life*mask);
}
float progress=saturate((t-.016*(lane-10.))*1.99);
float p=1.-(1.-progress)*(1.-progress);
float cut=abs(v)+abs(u-p)*(5.2+frac(lane*.618)*6.);
float rim=1.-smoothstep(.0,.27,abs(v-.05));
float mask=1.-smoothstep(.65,.99,cut);
float life=smoothstep(.0,.11,progress)*(1.-smoothstep(.38,.98,progress));
float3 glass=lerp(black,tint*.46,step(.0,v));
float3 color=lane<14.?glass+rim*tint*.66:lerp(tint,white,rim*(1.-progress));
return float4(color,mask*life);
"""

MOTION = MOTION_HEADER + MOTION_CHIPS
RUIN_MOTION = MOTION_HEADER + """
if(lane>=124.) return float3(0.,0.,0.);
if(lane>=100.){
    float phase=saturate((Age-.075-.16*frac(lane*.47873))*(1.46+.44*seed));
    float angle=(lane-40.)*2.399963;
    float radius=(315.+142.*seed)*phase*(2.-phase);
    float h=(206.+730.*frac(lane*.8191))*phase*(1.-phase);
    return TransformLocalVectorToWorld(Parameters,float3(radius*cos(angle),radius*sin(angle),h));
}
""" + MOTION_CHIPS

SHADER = IMPACT_INPUTS + SPLIT + IMPACT_TAIL

# Only Ruin carries late spark lanes. Keep a straight cutting edge
# while dark material fragments and peels away from it.
RUIN_SHADER = IMPACT_INPUTS + """
[branch] if(lane<4.) {
    float dt=t-.105*u-.012*lane;
    float crest=exp2(-abs(dt-.103)*10.);
    float life=smoothstep(-.036,.038,dt)*(1.-smoothstep(.17,.53,dt));
    float axis=v-.07*(n-.5);
    float edge=exp2(-37.*abs(axis));
    float halo=exp2(-5.*abs(axis));
    float filament=exp2(-49.*abs(v+.32+.065*grit));
    float grain=.56*grit+.44*n;
    float chip=smoothstep(.23,.65,grain+.32*halo-.77*saturate(dt));
    float silhouette=(1.-smoothstep(.38,.99,abs(v)))*smoothstep(.0,.116,u);
    float3 ink=black+tint*(.024+grain*.12+halo*crest*.91)+float3(.36,1.94,4.61)*arc*(.29+crest);
    float3 light=white*(edge*(.62+1.45*crest)+filament*chip*.64);
    return float4(ink+light,life*silhouette*saturate(chip+.86*halo+filament));
}
[branch] if(lane>=124.) {
    float2 p=float2(2.*u-1.,v);
    float r=length(p);
    float front=1.-exp2(-12.*t);
    float edge=r+.17*(grit-.5)+.25*(n-.5);
    float soot=(1.-smoothstep(.21,.94,edge+.36*t))*(1.-smoothstep(.65,.94,r));
    float rim=exp2(-22.*abs(edge-.69*front));
    float fade=smoothstep(.008,.13,t)*(1.-smoothstep(.39,.9,t));
    float3 bloom=tint*rim*exp2(-3.*t)+white*exp2(-8.*r-15.*t);
    return float4(black+bloom,fade*soot*.94);
}
[branch] if(lane>=100.) {
    float seed=frac(.61803399*lane);
    float phase=saturate((t-.075-.16*frac(lane*.47873))*(1.46+.44*seed));
    float2 grid=float2(u,(v+1.)*.5)*float2(2.,3.);
    float hash=frac(dot(floor(grid),float2(.38197,.71828))+seed);
    float2 q=frac(grid)-.5;
    q+=float2(hash-.5,frac(hash*5.29)-.5)*.42;
    float d=abs(q.x+.32*q.y*(seed-.5))+.61*abs(q.y);
    float hot=1.-smoothstep(.006,.048+.069*hash,d);
    float glow=exp2(-19.*d);
    float fade=smoothstep(.015,.11+.14*hash,phase)*(1.-smoothstep(.22+.43*hash,.92,phase));
    float3 spark=lerp(float3(1.7,.22,5.6),white,hot)*(.53+.84*hash-.46*phase);
    return float4(spark,saturate(hot+glow)*fade);
}
""" + IMPACT_TAIL

# One attached mesh fixed to a socket, automatically retired if the
# montage is interrupted. Shader time is Niagara particle age.
GATHER="PresentationCue.Combat.Charge"
GATHER_SHADER="""
float lane=floor(UV.x);
float s=frac(UV.x)/.875;
float v=UV.y*2.-1.;
float seed=frac(.618033*lane+.084);
float t=Age;
float surge=smoothstep(.03,.94,t);
float3 purple=float3(.68,.058,2.19);
float3 light=lerp(float3(.72,2.8,6.1),float3(6.,3.8,8.),surge);
float2 tc=float2(s*1.71-t*1.62+lane*.24,.41*v+t*.27+seed);
float n=Texture2DSample(Grain,GrainSampler,frac(tc)).r;
[branch] if(lane>=56.){
    float2 p=float2(2.*s-1.,v);
    float radius=length(p);
    float core=exp2(-radius*15.);
    float beam=exp2(-abs(p.y)*54.)*(1.-smoothstep(.06,.99,abs(p.x)));
    float fog=exp2(-radius*4.)*(n+.39);
    float life=smoothstep(.02,.42,t)*(1.-smoothstep(.94,1.,t));
    float gleam=surge*smoothstep(.5,.92,t);
    return float4(light*(core+beam*gleam)+purple*(.18+fog*1.11),
        life*saturate((.37+gleam)*(core+beam+fog)));
}
float wake=smoothstep(.03,.22,t)*(1.-smoothstep(.79,.97,t));
float tip=smoothstep(.0,.13,s)*(1.-smoothstep(.91,1.,s));
[branch] if (lane<6.) {
    float head=(t-.014*lane)*1.39;
    float dist=abs(v+.22*(n-.43));
    float trailing=smoothstep(-.27,.02,s-head+.31)*(1.-smoothstep(-.01,.06,s-head));
    float sheen=exp2(-dist*9.);
    float glow=exp2(-dist*2.)*smoothstep(.13,.73,n+.26);
    float knife=exp2(-abs(v-.34)*22.)*exp2(-abs(s-head)*6.);
    float3 c=purple*(sheen+glow*.85)+light*(knife+.39*sheen);
    return float4(c,wake*tip*trailing*saturate(glow+.27+knife));
}
float progress=frac(t*(1.48+.32*seed)+seed);
float pos=1.-(1.-progress)*(1.-progress);
float d=abs(s-pos)*lerp(7.,2.8,seed)+abs(v);
float hot=exp2(-d*5.);
return float4(lerp(purple,light,hot+.27*surge),
    wake*tip*(1.-smoothstep(.64,1.,d))*smoothstep(.0,.41,progress));
"""


def system_path(shape):
    return particles.folder+'/NS_Eclipse'+shape

def ground_cue(fx,name,tag):
    placement,distance,power,shape=GROUND[name]
    c=fx['cue'](tag,system_path(shape),'WORLD',placement=placement,ground_range=distance,scale=power)
    text=re.sub(r',EnergyRadiusCm=[0-9.]+','',c.export_text())
    text=re.sub(r',SurfaceRadiance=\([^)]+\)','',text)
    c.import_text(text[:-1]+',EnergyRadiusCm=0,SurfaceRadiance=(R=.34,G=.048,B=.91,A=.94))')
    assert art.get(c,'energy_radius_cm')==0
    return c

def bind(name,cues,*,verify=False):
    """One release on the existing sword notify and one resolved ground strike."""
    release='PresentationCue.Combat.Release'
    def key(c):
        return str(u.GameplayTagLibrary.get_tag_name(art.get(c,'cue_tag')))
    changed=bind_ground(name,cues,verify)
    if name not in ('Finisher','Nightfall'): return changed
    glow=[c for c in cues if key(c)==GATHER]
    system=art.assets.load_asset(system_path('Gather'))
    assert system
    if not glow:
        assert not verify,name
        cue=u.Project_JCombatVFXCueDefinition()
        cue.import_text(f'(CueTag=(TagName="{GATHER}"),NiagaraSystem="{system.get_path_name()}",'
                        f'AttachmentTarget=Weapon,AttachSocketName="WeaponGroundProbe_Tip",'
                        f'bLooping=True,bDestroyImmediatelyOnStop=True)')
        cues.append(cue)
        glow=[cue]
        changed=True
    assert len(glow)==1 and art.get(glow[0],'niagara_system')==system
    assert art.get(glow[0],'looping') and art.get(glow[0],'destroy_immediately_on_stop')
    if name!='Finisher':return changed
    wind=[c for c in cues if key(c)==release]
    launch=art.assets.load_asset(particles.folder+'/NS_EclipseSurge')
    assert launch
    if not wind:
        assert not verify
        cue=u.Project_JCombatVFXCueDefinition()
        offset=u.Transform(location=u.Vector(76,0,48),rotation=u.Rotator(pitch=-21))
        cue.import_text(f'(CueTag=(TagName="{release}"),NiagaraSystem="{launch.get_path_name()}",'
                        f'AttachmentTarget=World,RelativeTransform={offset.export_text()})')
        cues.append(cue)
        wind=[cue]
        changed=True
    assert len(wind)==1 and art.get(wind[0],'niagara_system')==launch
    return changed

def bind_ground(name,cues,verify):
    placement,distance,power,shape=GROUND[name]
    surface=[(i,c) for i,c in enumerate(cues) if art.get(c,'ground_range_cm')>0]
    (index,cue),=surface
    tag=str(u.GameplayTagLibrary.get_tag_name(art.get(cue,'cue_tag')))
    ns=art.assets.load_asset(system_path(shape))
    assert ns and glint.count_emitters(ns,EMITTER)==1
    if art.get(cue,'niagara_system')==ns and abs(art.get(cue,'energy_radius_cm'))<.01:
        assert abs(art.get(cue,'ground_range_cm')-distance)<.01
        assert (art.get(cue,'relative_transform').scale3d-u.Vector(power,power,power)).length()<.001
        assert 'GroundPlacement='+placement in cue.export_text()
        return False
    assert not verify,name
    assert art.get(cue,'niagara_system').get_name() in ('NS_EclipseFault','NS_EclipseCataclysm','NS_Free_Magic_Area1','NS_Free_Magic_Area2')
    import runpy
    fx=runpy.run_path(str(Path(__file__).with_name('Bind-SkillEffects.py')))
    cues[index]=ground_cue(fx,name,tag)
    return True

def impact_mesh(shape, *, verify=False):
    if shape=='Ruin':
        mat=particles.material('M_EclipseRuin',RUIN_SHADER,True,mesh=True,ground_motion=RUIN_MOTION,surface_maps=ARC_MAPS)
    else:
        mat=particles.material('M_EclipseFault',SHADER,True,mesh=True,ground_motion=MOTION,surface_maps=ARC_MAPS)
    return art.save_mesh('SM_Eclipse'+shape,*geometry(shape),mat,particles.folder,verify=verify)

def build_impact(shape):
    impact_system(shape,impact_mesh(shape))

def build():
    gather=particles.material('M_EclipseGather',GATHER_SHADER,True,mesh=True)
    mesh=art.save_mesh('SM_EclipseGather',*charge_geometry(),gather,particles.folder)
    particles.system('NS_EclipseGather',[],detail=('Gather',mesh,1.79))
    for shape in dict.fromkeys(i.shape for i in GROUND.values()):
        build_impact(shape)

def impact_system(shape,mesh):
    ink,needle,glass,flash=[art.existing('M_Eclipse'+n,particles.folder) for n in ('Ink','Needle','Splinter','Flash')]
    assert all((ink,needle,glass,flash))
    name='NS_Eclipse'+shape
    flash_size,span,lift,speed,sparks={
        'Fault':((615,295),150.,913.,1455.,71),
        'Crown':((805,447),103.,1313.,1635.,100),
        'Ruin':((1210,492),152.,1275.,2100.,160),
        'Anvil':((681,186),165.,607.,1320.,57),
    }[shape]
    ruin=shape=='Ruin'
    shards=56 if ruin else 39
    dust=23 if ruin else 19
    particles.system(name,[
        ('Flash',flash,.21,flash_size,dict(duration=.1,count=1,velocity=(0,0,13),
            align_velocity=False,spread=((-8,-13,35),(8,13,57)))),
        ('Shatter',glass,.69 if ruin else .58,(29,63) if ruin else (17,41),dict(duration=.1,count=shards,lifetime_min=.22,
            velocity=(0,0,1),cone=(span,lift),size_min=(4,11),spread=((-125,-112,0),(77,112,18)))),
        ('Spatter',needle,.36,(8,139) if ruin else (6,104),dict(duration=.1,count=sparks,lifetime_min=.11,
            velocity=(0,0,1),cone=(span,speed),size_min=(1,13),spread=((-139,-164,1),(125,164,27)))),
        ('Fallout',ink,.71 if ruin else .6,(319,217) if ruin else (224,133),dict(duration=.1,count=dust,lifetime_min=.28,
            velocity=(0,0,1),cone=(162.,409.),size_min=(81,53),align_velocity=False,
            spread=((-197,-221,7),(165,221,38)))),
    ],detail=(EMITTER,mesh,LIFETIME[shape]))
    u.log(f'ART_RESULT {name} {1+sparks+shards+dust} sprites and a ground-fitted mesh')

if __name__=='__main__':
    build()
    profile=art.assets.load_asset('/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_Finisher')
    cues=[c.copy() for c in art.get(profile,'cues')]
    if bind('Finisher',cues):
        profile.modify()
        art.put(profile,'cues',cues)
        assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile)
        art.save(profile)
    bind('Finisher',art.get(profile,'cues'),verify=True)
    u.log('ART_RESULT Finisher bound')
