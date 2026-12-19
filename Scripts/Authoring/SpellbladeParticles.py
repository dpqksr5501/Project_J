"""Bake short world-space travel wakes and strike debris for the existing cue player."""
import hashlib
import json
import runpy
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ForwardSlashAssets as art

wake = runpy.run_path(str(HERE/'Bind-SpellbladeDodgeWake.py'))
sprite = wake['add_dodge_sprite']
folder = '/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse'
owner = 'ProjectJ.Eclipse.Particles.v1'
assets, editor, put = art.assets, art.editor, art.put

# Build the cross section in UV space, leaving the long axis locked to velocity.
NEEDLE = """
float2 p=UV*2.-1.;
float y=abs(p.y);
float life=1.-smoothstep(.29,1.,Age);
float taper=1.-smoothstep(.08+.74*Seed,1.,y);
float w=(1.-y)*(.37+.53*Seed)*(1.-Age*.46);
float i=abs(p.x+.08*p.y);
float core=1.-smoothstep(.025,w*.44+.032,i);
float aura=exp2(-6.*i)*(1.-y);
float3 col=lerp(float3(.65,.07,2.9),float3(5.6,3.4,8.),core*(1.-Age*.68));
float head=exp2(-12.*abs(p.y-.38)*(.4+Seed));
return float4(col*(.47+.87*head+.33*Seed),life*saturate(core+aura*1.5)*taper);
"""
SPLINTER = """
float2 p=UV*2.-1.;
float d=abs(p.x+p.y*(.5-Seed)*.86)+abs(p.y)*.76;
float cut=1.-smoothstep(.63,.75,d+Age*Age*.51);
float face=step(.0,p.x+.12*p.y);
float flash=(1.-smoothstep(.01,.41,Age));
float rim=smoothstep(.38,.68,d);
float3 glass=lerp(float3(.009,.001,.025),float3(.26,.015,.71),face);
glass+=float3(1.45,.28,3.4)*(rim+.65*flash)*(1.-Age);
return float4(glass,cut*(1.-smoothstep(.57,1.,Age)));
"""
# A very short fracture at the point of release. The fine filaments share one
# sprite so their density doesn't require a cloud of individually ticked motes.
FLASH = """
float2 p=UV*2.-1.;
float t=saturate(Age);
float r=max(.001,length(p));
float2 axis=p/r;
float a=atan2(p.y,p.x);
float2 tc=axis*.46+.5+float2(Seed,.25*t);
float n=Texture2DSample(Grain,GrainSampler,frac(tc)).r;
float noise=Texture2DSample(Grain,GrainSampler,frac(p*.74+axis*.28*t+Seed)).r;
float expand=1.-(1.-t)*(1.-t);
float front=.25+.51*expand+.26*(n-.5)+.11*(noise-.5);
float d=r-front;
float rim=exp2(-47.*abs(d));
float inner=exp2(-12.*abs(d+.056));
float spokes=pow(saturate(.5+.5*cos(57.*a+n*19.)),13.);
float lift=abs(p.y+p.x*(Seed-.5)*.44);
float flare=exp2(-52.*lift-3.5*abs(p.x))*(1.-smoothstep(.0,.62,t));
float mask=1.-smoothstep(.77,.975,r);
float cut=1.-smoothstep(-.14,.12,d-.12*spokes);
float spark=spokes*exp2(-9.*abs(d-.048));
float core=exp2(-6.7*r)*(1.-smoothstep(.04,.47,t));
float3 light=float3(.41,.024,1.15)*(inner+cut*noise*.45)+float3(1.14,.12,3.6)*rim;
light+=float3(4.4,2.7,6.8)*(spark+flare*2.7+core);
float alpha=saturate(.68*cut+rim+spark+flare*3.+core);
return float4(light,alpha*mask*(1.-smoothstep(.15,.97,t)));
"""
# A lateral cut for circling attacks. Light is concentrated along the
# moving edge, leaving the inside dark enough to read the character.
SHEAR = """
float2 p=UV*2.-1.;
float t=saturate(Age);
float side=Seed>.5 ? 1. : -1.;
float x=p.x*side;
float2 tc=UV*float2(.92,1.15)+float2(Seed*.52-t*.41,.09*t);
float n=Texture2DSample(Grain,GrainSampler,frac(tc)).r;
float sweep=.19-.68*x*x+x*.19-.38*t;
float d=p.y-sweep;
float gate=smoothstep(-.86,-.31,1.98*t-x*.81-.19);
float pointFade=1.-smoothstep(.46,.99,abs(x));
float head=exp2(-6.*abs(x+1.-3.95*t));
float edge=exp2(-49.*abs(d))*(.81+head);
float bevel=exp2(-13.*abs(d+.04));
float thread=exp2(-71.*abs(d+.31-.18*x));
float split=exp2(-37.*abs(d-.22+.39*x*x));
float fog=smoothstep(-.61,.0,d+n*.21-t*.24)*(1.-smoothstep(.01,.31,d));
float3 violet=float3(.53,.045,2.8)*(bevel+thread)+float3(1.5,.13,3.4)*split;
float3 gleam=float3(5.7,3.8,8.)*edge;
float fade=(1.-smoothstep(.32,.98,t))*pointFade*gate*(1.-smoothstep(.74,1.,abs(p.y)));
return float4(float3(.009,.001,.021)+violet+gleam,fade*saturate(fog+edge+thread+split));
"""
INK = """
float2 p=UV*2.-1.;
float2 q=float2(p.x+.16*p.y*(Seed-.5),p.y);
float2 tc=UV*float2(.86,.52)+float2(Seed*.9,Age*.29+Seed);
float n=Texture2DSample(Grain,GrainSampler,frac(tc)).r;
float grain=Texture2DSample(Grain,GrainSampler,frac(tc*float2(3.3,1.1)-float2(Seed,Age*.48))).r;
float2 v=abs(float2(q.x+q.y*(Seed-.5)*.51,q.y));
float d=v.x+.57*v.y+.45*Age-.52*(n-.5)-.28*(grain-.5);
float edge=1.-smoothstep(.38,.96,max(abs(p.x),abs(p.y)));
float peel=1.-smoothstep(.23,.71,d);
float rim=exp2(-37.*abs(d-.53))*smoothstep(.38,.83,grain);
float3 tint=lerp(float3(.003,.001,.009),float3(.095,.005,.21),n*n);
return float4(tint+float3(.44,.018,1.05)*rim*(1.-Age),.72*edge*peel*(1.-smoothstep(.17,1.,Age)));
"""


def owned(name, kind, factory):
    obj = art.existing(name,folder)
    if obj:
        assert isinstance(obj,kind) and assets.get_metadata_tag(obj,'ProjectJ.Authoring')==owner,name
        return obj,False
    obj = art.tools.create_asset(name,folder,kind,factory())
    assert obj,name
    assets.set_metadata_tag(obj,'ProjectJ.Authoring',owner)
    return obj,True


def material(name, code, grain=False, *, mesh=False):
    m, fresh = owned(name,u.Material,u.MaterialFactoryNew)
    if fresh:
        put(m,'blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
        put(m,'shading_model',u.MaterialShadingModel.MSM_UNLIT)
        put(m,'two_sided',True)
        if mesh:
            put(m,'used_with_niagara_mesh_particles',True)
        else:
            editor.set_material_usage(m,u.MaterialUsage.MATUSAGE_NIAGARA_SPRITES)
        def node(cls,y):
            return editor.create_material_expression(m,cls,-990,y)
        sources = dict(UV=node(u.MaterialExpressionTextureCoordinate,-190),
                       Age=node(u.MaterialExpressionParticleRelativeTime,60),
                       Seed=node(u.MaterialExpressionParticleRandom,210))
        if grain:
            tex=node(u.MaterialExpressionTextureObject,360)
            put(tex,'texture',u.load_asset(wake['WAKE_MASK']))
            put(tex,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
            sources['Grain']=tex
        shader=editor.create_material_expression(m,u.MaterialExpressionCustom,-650,0)
        put(shader,'output_type',u.CustomMaterialOutputType.CMOT_FLOAT4)
        args=[]
        for key in sources:
            arg=u.CustomInput()
            put(arg,'input_name',key)
            args.append(arg)
        put(shader,'inputs',args)
        for key,src in sources.items():
            assert editor.connect_material_expressions(src,'',shader,key)
        art.connect_material_output(m,shader)
    else:
        shader,=[n for n in editor.get_material_expressions(m) if isinstance(n,u.MaterialExpressionCustom)]
        if art.get(shader,'code').strip()==code.strip():
            return m
        m.modify()
        shader.modify()
    put(shader,'code',code)
    errors=list(editor.recompile_material(m))
    assert not errors,errors
    art.save(m)
    return m


def system(name, layers):
    ns,fresh=owned(name,u.NiagaraSystem,u.NiagaraSystemFactoryNew)
    spec=[(emitter,mat.get_path_name(),life,size,opts) for emitter,mat,life,size,opts in layers]
    stamp=hashlib.sha256(json.dumps(spec,sort_keys=True).encode()).hexdigest()
    def layout():
        return {str(i.emitter_name):tuple(i.used_renderer_materials) if i.is_enabled else ()
                for i in u.NiagaraFunctionLibrary.get_all_emitters(ns)}
    def emit(context):
        for emitter,mat,life,size,opts in layers:
            sprite(context,emitter,mat,life,size,**opts)
    expected={layer[0]:(layer[1],) for layer in layers}
    if not fresh:
        actual=layout()
        # Accept the original three-layer discharge when adding the flash.
        original={k:v for k,v in expected.items() if k!='ImpactFlash'}
        assert actual in (expected,original),(name,actual)
        if assets.get_metadata_tag(ns,'ProjectJ.ParticleRecipe')==stamp:
            return
        tools=u.load_class(None,'/Script/NiagaraToolsets.NiagaraToolset_System')
        assert tools,'Run with -EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets'
        ns.modify()
        for emitter in actual:
            ref=u.NiagaraExt_StackItemReference()
            put(ref,'system',ns)
            put(ref,'emitter_name',emitter)
            u.get_default_object(tools).call_method('RemoveEmitter',(ref,))
        assert not layout(),name
    wake['edit_particle_system'](ns,emit)
    assert layout()==expected,(name,layout())
    assets.set_metadata_tag(ns,'ProjectJ.ParticleRecipe',stamp)
    art.save(ns)


def seam_break():
    # One pooled system for the nearest valid contact. Three layers with
    # different velocities and cutoffs keep the slash silhouette readable.
    ink,needle,glass=[art.existing('M_Eclipse'+n,folder) for n in ('Ink','Needle','Splinter')]
    assert all((ink,needle,glass))
    system('NS_SeamBreak',[
        ('LowAsh',ink,.46,(142,81),dict(duration=.1,count=6,lifetime_min=.26,
            velocity=(0,0,1),cone=(127.,152.),size_min=(57,38),align_velocity=False,
            spread=((-78,-34,1),(78,34,15)))),
        ('Embers',needle,.27,(4.5,46),dict(duration=.1,count=24,lifetime_min=.11,
            velocity=(0,0,1),cone=(137.,588.),size_min=(1.3,9),
            spread=((-71,-29,0),(71,29,11)))),
        ('Shards',glass,.35,(10,24),dict(duration=.1,count=14,lifetime_min=.15,
            velocity=(0,0,1),cone=(114.,364.),size_min=(3,7),
            spread=((-53,-31,0),(53,31,7)))),
    ])
    u.log('ART_RESULT SeamBreak 3 emitters, 44 particles')


def build():
    assert hasattr(u,'FXConverterUtilitiesLibrary'),'Enable CascadeToNiagaraConverter for authoring'
    ink=material('M_EclipseInk',INK,True)
    needle=material('M_EclipseNeedle',NEEDLE)
    flash=material('M_EclipseFlash',FLASH,True)
    shear=material('M_EclipseShear',SHEAR,True)
    glass=material('M_EclipseSplinter',SPLINTER)
    # SpawnPerUnit gates on owner velocity in this Niagara module. The 24 m
    # travel peaks near 10,900 cm/s. Keep headroom for the sampled root curve.
    travel=dict(duration=1., max_step=14000.)
    system('NS_EclipseWake',[
        ('InkEcho',ink,.25,(146,206),dict(**travel,spacing=58.,lifetime_min=.17,
            velocity=(0,-115,34),size_min=(112,154),align_velocity=False,
            spread=((-18,-25,-17),(18,0,12)))),
        ('BladeRays',needle,.255,(9,197),dict(**travel,spacing=31.,lifetime_min=.12,
            velocity=(0,-1,.035),cone=(23.,690.),size_min=(2,46),
            spread=((-75,-24,-68),(75,8,80)))),
        ('Kickup',glass,.33,(12,42),dict(**travel,spacing=48.,lifetime_min=.17,
            velocity=(0,-.6,.8),cone=(52.,360.),size_min=(4,17),
            spread=((-46,-18,-75),(46,5,-50)))),
    ])
    system('NS_EclipseBreak',[
        ('Fracture',glass,.41,(15,48),dict(duration=.1,count=23,lifetime_min=.21,
            velocity=(0,0,1),cone=(156.,851.),size_min=(4,12),
            spread=((-41,-50,-34),(71,50,35)))),
        ('Snap',needle,.29,(8,116),dict(duration=.1,count=42,lifetime_min=.12,
            velocity=(0,0,1),cone=(166.,1350.),size_min=(2,18),
            spread=((-42,-74,-39),(80,74,24)))),
        ('ImpactFlash',flash,.23,(512,215),dict(duration=.1,count=1,
            velocity=(0,0,5),align_velocity=False)),
        ('Ash',ink,.43,(173,130),dict(duration=.1,count=9,lifetime_min=.25,
            velocity=(0,0,1),cone=(162.,352.),size_min=(66,59),align_velocity=False,
            spread=((-46,-68,-56),(98,68,-24)))),
    ])
    # The two lighter releases replace, never stack with, the full dash burst.
    system('NS_EclipseShear',[
        ('Crescent',shear,.27,(686,222),dict(duration=.1,count=1,
            velocity=(0,0,7),align_velocity=False)),
        ('CrossCut',glass,.31,(15,72),dict(duration=.1,count=16,lifetime_min=.16,
            velocity=(0,0,1),cone=(164.,855.),size_min=(5,19),
            spread=((-16,-128,-55),(64,128,45)))),
        ('Mist',ink,.32,(132,140),dict(duration=.1,count=9,lifetime_min=.18,
            velocity=(0,0,1),cone=(139.,313.),size_min=(74,85),align_velocity=False,
            spread=((-15,-103,-49),(55,103,32)))),
    ])
    system('NS_EclipseSurge',[
        ('Jets',needle,.25,(7,139),dict(duration=.1,count=26,lifetime_min=.11,
            velocity=(1,0,.21),cone=(71.,975.),size_min=(2,44),
            spread=((-30,-75,-45),(29,75,36)))),
        ('Cinders',glass,.35,(12,42),dict(duration=.1,count=17,lifetime_min=.18,
            velocity=(.84,0,.55),cone=(110.,586.),size_min=(3,14),
            spread=((-8,-56,-45),(29,56,32)))),
    ])
    seam_break()
    u.log('ART_RESULT Eclipse particles 5 systems, 15 emitters, 5 materials')


if __name__=='__main__':
    if '-SeamParticles' in u.SystemLibrary.get_command_line().split():
        seam_break()
    else:
        build()
