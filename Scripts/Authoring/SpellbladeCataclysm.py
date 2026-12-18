"""Ground finisher. Add one local mesh particle to a private Area2 derivative.
The shared pulse and the authoritative radial wave retain their original recipe.
"""
import math
import random
import re
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0,str(Path(__file__).resolve().parent))
import SkillGlintAssets as glint
import SpellbladeParticles as particles
import ForwardSlashAssets as art

NAME='NS_EclipseCataclysm'
SYSTEM=particles.folder+'/'+NAME
EMITTER='EclipseCrown'
LIFE=.88
SCALE=(1.22,1.22,2.68)

# The local frame follows the resolved floor normal. Lanes 0-3 open a split
# above the contact, 4-9 cross the ground, 10-17 throw splinters outward.
# The last eight lanes open into dark, faceted shards at the wave front.
SHADER="""
float lane=floor(UV.x);
float u=frac(UV.x)/.875;
float v=UV.y*2.-1.;
float t=Age;
float2 coord=float2(u*2.8-t*.84,v*.43+lane*.136);
float n=Texture2DSample(Grain,GrainSampler,frac(coord)).r;
float grit=Texture2DSample(Grain,GrainSampler,frac(float2(u*11.+t*.6,v*1.3+lane*.17))).r;
float3 black=float3(.009,.001,.028);
float3 tint=float3(.8,.05,2.7);
float3 white=float3(6.2,3.2,8.);
[branch] if(lane<4.){
    float dt=t-u*.135-.022*lane;
    float edge=abs(v+.17*sin(u*11.+lane*2.)+.16*(n-.5));
    float ridge=1.-smoothstep(.01,.055,abs(edge-.40-.12*n));
    float flame=exp2(-edge*9.)*(1.-smoothstep(.04,.32,dt));
    float mask=1.-smoothstep(.33,.84,edge+.18*u-.25*n+dt*.9);
    float life=smoothstep(-.04,.045,dt)*(1.-smoothstep(.24,.64,dt));
    float flash=exp2(-abs(dt-.08)*9.);
    float spine=exp2(-abs(v)*55.)*(1.-smoothstep(.0,.5,dt));
    return float4(black+tint*(n*n*.56+ridge*.86+flame)+white*(spine+flash*flame),
        saturate(mask+flame+spine)*life*(1.-smoothstep(.78,1.,u)));
}
[branch] if(lane<10.){
    float s=lane-4.;
    float dt=t-.144*u-.021*s;
    float bevel=abs(v-.48-.11*n);
    float cut=exp2(-bevel*30.);
    float pulse=exp2(-abs(u-3.5*dt)*5.);
    float score=sin(u*83.+v*41.+n*9.+grit*4.);
    float wash=saturate(.06+.67*n+.23*score+.38*grit);
    float taper=smoothstep(0.,.084,u)*(1.-smoothstep(.79,1.,u));
    float life=smoothstep(-.03,.039,dt)*(1.-smoothstep(.13,.47,dt));
    float seam=exp2(-abs(v+.34)*28.);
    float scratch=pow(saturate(wash*1.12),7.);
    float3 rgb=black+tint*(.095*wash*wash+cut+seam*wash+.62*scratch)+white*(.34+pulse*1.85)*cut;
    float opacity=saturate(.19+.88*wash+cut+seam-.83*dt);
    return float4(rgb,taper*life*opacity*(1.-smoothstep(.43,.99,abs(v))));
}
[branch] if(lane>=18.){
    float dt=t-.043*(lane-18.)-.14*u;
    float rise=smoothstep(-.034,.07,dt);
    float face=step(.0,v+u*.5-.34);
    float edge=exp2(-28.*abs(v+u*.5-.34))+exp2(-45.*abs(v-.95));
    float fissure=pow(saturate(grit*.66+n*.68),6.);
    float decay=1.-smoothstep(.32,.69,dt+.28*u+.22*grit);
    float3 rock=black+tint*(.083*face+.19*fissure+.072*n);
    float3 burn=(tint+white*exp2(-19.*abs(dt-.06)))*(edge+.68*fissure);
    return float4(rock+burn,rise*decay*smoothstep(.0,.094,u));
}
float progress=saturate((t-.029*(lane-10.))*1.86);
float p=1.-(1.-progress)*(1.-progress);
float cut=abs(v)+abs(u-p)*3.7;
float rim=1.-smoothstep(.0,.27,abs(v-.05));
float mask=1.-smoothstep(.65,.99,cut);
float life=smoothstep(.0,.11,progress)*(1.-smoothstep(.38,.98,progress));
float3 glass=lerp(black,tint*.46,step(.0,v));
float3 color=lane<13.?glass+rim*tint:lerp(tint,white,rim*(1.-progress));
return float4(color,mask*life);
"""

def crown(mat):
    rng=random.Random(87123)
    vertices,indices=[],[]
    def strip(tile,count,frame):
        for i in range(count+1):
            t=i/count
            j=len(vertices)
            for s in (0.,1.):
                x,y,z=frame(t,2.*s-1.)
                vertices.append((tile+t*.875,s,[x/SCALE[0],y/SCALE[1],max(z,2.)/SCALE[2]]))
            if i<count:
                indices.extend((j+k,) for k in (0,1,2,2,1,3))
    # A tall broken point framed by diagonal blades. Endpoints are in cm.
    for lane,(height,dx,dy,width) in enumerate(((397,58,-61,123),(245,66,230,128),
                                               (212,-35,-264,92),(292,185,23,91))):
        def shard(t,s):
            w=(1.-t**1.28)*width*s
            return dx*t+(w if lane==3 else w*.18),dy*t+(w*.22 if lane==3 else w),height*t
        strip(lane,12,shard)
    # Open, inclined strokes with different planes and opposing sweep.
    for i in range(6):
        def slash(t,s):
            angle=math.pi*(.84*i+(.08+1.21*t)*(-1. if i%2 else 1.))
            bulge=math.sin(t*math.pi)
            r=172.+(192.+27.*i)*t+(s*44.+26.)*bulge
            z=19.+(27.+i*14.)*bulge+25.*s*bulge+8.*i
            return math.cos(angle)*r,math.sin(angle)*r,z
        strip(4+i,36,slash)
    for i in range(124):
        a=2.399963*i
        reach=rng.uniform(235.,620.)
        base=rng.uniform(23.,193.)
        peak=rng.uniform(47.,256.) if i%3 else rng.uniform(152.,420.)
        width=rng.uniform(1.9,5.7) if i%8>=3 else rng.uniform(7.,19.)
        def lance(t,s):
            r=base+(reach-base)*t
            h=18.+t*peak
            drift=t*118.+s*width
            return r*math.cos(a)-drift*math.sin(a),r*math.sin(a)+drift*math.cos(a),h
        strip(10+i%8,1,lance)
    for i in range(35):
        a=i*2.399963
        base=rng.uniform(41.,216.)
        length=rng.uniform(46.,158.)
        height=rng.uniform(55.,228.)*(1.15-base/486.)
        width=rng.uniform(11.,33.)
        for j in range(3):
            def facet(t,s):
                angle=(j+.5*(1.+s))*math.tau/3.
                w=width*(1.-.991*t)
                r=base+length*t+w*math.cos(angle)
                drift=-t*48.+w*math.sin(angle)
                return r*math.cos(a)-drift*math.sin(a),r*math.sin(a)+drift*math.cos(a),2.+height*t
            strip(18+i%8,1,facet)
    assert len(indices)//3<=1024
    return art.save_mesh('SM_EclipseCrown',vertices,indices,mat,particles.folder)

def bind(cues,*,verify=False):
    """One release on the existing sword notify and one resolved ground strike."""
    release='PresentationCue.Combat.Release'
    def key(c):
        return str(u.GameplayTagLibrary.get_tag_name(art.get(c,'cue_tag')))
    wind=[c for c in cues if key(c)==release]
    launch=art.assets.load_asset(particles.folder+'/NS_EclipseSurge')
    assert launch
    changed=False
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
    accent,=[c for c in cues if key(c)=='PresentationCue.Combat.Accent']
    assert abs(art.get(accent,'ground_range_cm')-500.)<.01
    ns=art.assets.load_asset(SYSTEM)
    assert ns and glint.count_emitters(ns,EMITTER)==1
    prior=art.get(accent,'niagara_system')
    assert prior in (ns,art.assets.load_asset(glint.system_path('Area2')))
    frame=art.get(accent,'relative_transform')
    scale=u.Vector(*SCALE)
    radius=395.
    if (prior!=ns or (scale-frame.scale3d).length()>.001 or
            abs(art.get(accent,'energy_radius_cm')-radius)>.01):
        assert not verify
        before=frame.export_text()
        frame.scale3d=scale
        text=accent.export_text().replace(prior.get_path_name(),ns.get_path_name())
        text=text.replace(before,frame.export_text(),1)
        text=re.sub(r',EnergyRadiusCm=[0-9.]+','',text)
        accent.import_text(text[:-1]+f',EnergyRadiusCm={radius})')
        assert art.get(accent,'niagara_system')==ns and art.get(accent,'energy_radius_cm')==radius
        assert (art.get(accent,'relative_transform').scale3d-scale).length()<.001
        changed=True
    return changed

def build():
    mat=particles.material('M_EclipseCrown',SHADER,True,mesh=True)
    mesh=crown(mat)
    base=glint.system_path('Area2')
    source=art.assets.load_asset(base)
    assert glint.count_emitters(source)==1
    if art.assets.does_asset_exist(SYSTEM):
        ns=art.assets.load_asset(SYSTEM)
        assert art.assets.get_metadata_tag(ns,'ProjectJ.EclipseSource')==source.get_path_name()
    else:
        ns=art.assets.duplicate_asset(base,SYSTEM)
        assert ns
        art.assets.set_metadata_tag(ns,'ProjectJ.EclipseSource',source.get_path_name())
    if not glint.count_emitters(ns,EMITTER):
        glint.add_detail(ns,mesh,LIFE,EMITTER)
    assert glint.count_emitters(ns,EMITTER)==glint.count_emitters(ns)==1
    assert glint.count_emitters(source,EMITTER)==0
    u.log('ART_RESULT '+ns.get_path_name()+' crown '+mesh.get_path_name())

if __name__=='__main__':
    build()
    profile=art.assets.load_asset('/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_Finisher')
    cues=[c.copy() for c in art.get(profile,'cues')]
    if bind(cues):
        profile.modify()
        art.put(profile,'cues',cues)
        assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile)
        art.save(profile)
    bind(art.get(profile,'cues'),verify=True)
    u.log('ART_RESULT Finisher bound')
