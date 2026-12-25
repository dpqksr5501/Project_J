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
// Leave a slim bright leading point. Long sprites carry a much
// quieter secondary glint instead of a solid taper over the whole life.
float w=(1.-y)*(.25+.46*Seed)*(1.-Age*.56);
float i=abs(p.x+.08*p.y);
float core=1.-smoothstep(.025,w*.44+.032,i);
float aura=exp2(-6.*i)*(1.-y);
float3 tint=lerp(float3(.75,.089,2.84),float3(.084,.82,2.63),smoothstep(.43,.8,Seed));
float3 col=lerp(tint,float3(4.16,4.7,8.),core*(1.-Age*.68));
col+=float3(.56,1.27,2.8)*core*exp2(-14.*abs(Age-.54*Seed));
float head=exp2(-12.*abs(p.y-.38)*(.4+Seed));
float fleck=exp2(-28.*abs(p.y+.13+.38*Age)-20.*abs(p.x-.27+.48*Seed));
float shimmer=exp2(-16.*abs(Age-.14-.41*Seed));
float alpha=saturate(core+aura*1.16+fleck*(.32+.56*shimmer));
return float4(col*(.41+.86*head+.26*Seed+.22*fleck),life*alpha*taper);
"""
SPLINTER = """
float2 p=UV*2.-1.;
// Vary facets inside the existing velocity-aligned billboard. Keep
// broad faces brief and avoid synchronized white diamonds in a burst.
float roll=sin(5.4*Age+6.28*Seed);
float plane=p.x+p.y*(.5-Seed)*.72;
float d=abs(plane)*(1.16+.57*abs(roll))+abs(p.y)*(.77+.22*Seed);
float cut=1.-smoothstep(.58,.74,d+Age*Age*.51);
float face=smoothstep(-.045,.04,plane+.23*p.y*roll);
float flash=exp2(-14.*abs(Age-.06-.30*Seed));
float rim=smoothstep(.38,.68,d);
float3 glass=lerp(float3(.028,.006,.11),float3(.20,.097,.88),face);
glass+=float3(1.45,.28,3.4)*(.61*rim+.74*flash)*(1.-Age);
float glint=exp2(-19.*abs(p.x+.26*p.y+Age-.84*Seed));
glass+=float3(1.66,3.13,4.81)*glint*rim*(1.-Age);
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
float spokes=pow(saturate(.44+.47*cos(53.*a+n*24.)+.17*noise),15.)*smoothstep(.26,.74,n+.15*noise);
float lift=abs(p.y+p.x*(Seed-.5)*.44);
float flare=exp2(-52.*lift-3.5*abs(p.x))*(1.-smoothstep(.0,.62,t));
float mask=1.-smoothstep(.77,.975,r);
float cut=1.-smoothstep(-.14,.12,d-.12*spokes);
float spark=spokes*exp2(-9.*abs(d-.048));
float core=exp2(-6.7*r)*(1.-smoothstep(.04,.47,t));
float3 light=float3(.41,.024,1.15)*(inner*.65+cut*noise*.61)+float3(.83,.09,2.3)*rim*noise;
light+=float3(4.4,2.7,6.8)*(spark+flare*2.7+core);
light+=float3(.35,1.37,3.44)*inner*noise*(1.-t);
float alpha=saturate(.46*cut+rim+spark+flare*3.+core);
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
// A brief specular pass over a recessed face. Keep negative space
// where the crossed blades and the caster would meet in the middle.
float travel=x+1.-3.95*t;
float head=exp2(-6.*abs(travel));
float aa=clamp(fwidth(d)*.67,.004,.044);
float edge=1.-smoothstep(.003,.014+aa,abs(d));
float bevel=exp2(-21.*abs(d+.035));
float thread=exp2(-71.*abs(d+.31-.18*x));
float split=exp2(-49.*abs(d-.22+.39*x*x));
float back=smoothstep(-.34,-.18,d)*(1.-smoothstep(-.057,.017,d));
float nick=smoothstep(.14,.57,n+.17*head);
float2 track=float2(.63+.94*travel,.5+1.34*(d+.106));
float3 film=Texture2DSample(BladeTex,BladeTexSampler,saturate(track)).rgb;
float flash=max(film.r,max(film.g,film.b))*back*smoothstep(0.,.11,track.x)
            *(1.-smoothstep(.86,1.,track.x));
float bed=back*(.19+.36*nick);
float4 hair=Texture2DSample(FeatherTex,FeatherTexSampler,saturate(float2(x*.47+.5,.53+d*1.15)));
float foil=nick*saturate(hair.r+.34*hair.a);
float3 violet=float3(.53,.045,2.8)*(bevel+.78*thread*nick)+float3(1.5,.13,3.4)*split+float3(.22,1.76,3.4)*foil*(.46*thread+bevel);
float3 gleam=float3(5.7,3.8,8.)*(edge*(.47+1.13*head)+flash*.82);
float fade=(1.-smoothstep(.32,.98,t))*pointFade*gate*(1.-smoothstep(.74,1.,abs(p.y)));
float mask=saturate(bed+edge+flash+(.21+.53*nick)*(thread+split)+.49*bevel);
return float4(float3(.009,.001,.021)+violet+gleam,fade*mask);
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
return float4(tint+lerp(float3(.53,.06,1.47),float3(.19,.62,2.13),Seed)*rim*(1.-Age),.63*edge*peel*(1.-smoothstep(.17,1.,Age)));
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


def material(name, code, grain=False, *, mesh=False, ground_motion=None, surface_maps=()):
    m, fresh = owned(name,u.Material,u.MaterialFactoryNew)
    # Own only this family of graphs. Rebuild their pin layout when adding
    # the ground deformation pass, leaving imported pack materials intact.
    assert not ground_motion or mesh
    layout='Terrain' if ground_motion else 'Emitter'
    previous=assets.get_metadata_tag(m,'ProjectJ.ParticleLayout') or 'Emitter'
    if not fresh and previous!=layout:
        m.modify()
        editor.delete_all_material_expressions(m)
        fresh=True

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
        def custom(label,pins,kind,y):
            item=editor.create_material_expression(m,u.MaterialExpressionCustom,-650,y)
            put(item,'output_type',kind)
            put(item,'desc',label)
            args=[]
            for key in pins:
                arg=u.CustomInput()
                put(arg,'input_name',key)
                args.append(arg)
            put(item,'inputs',args)
            for key,src in pins.items():
                assert editor.connect_material_expressions(src,'',item,key)
            return item

        sources = dict(UV=node(u.MaterialExpressionTextureCoordinate,-190),
                       Age=node(u.MaterialExpressionParticleRelativeTime,60),
                       Seed=node(u.MaterialExpressionParticleRandom,210))
        if grain:
            tex=node(u.MaterialExpressionTextureObject,360)
            put(tex,'texture',u.load_asset(wake['WAKE_MASK']))
            put(tex,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
            sources['Grain']=tex
        if ground_motion:
            pigment=node(u.MaterialExpressionVectorParameter,533)
            put(pigment,'parameter_name','SurfacePigment')
            put(pigment,'use_custom_primitive_data',True)
            put(pigment,'primitive_data_index',12)
            sources['Pigment']=pigment
            motion=custom('Ballistics',{k:sources[k] for k in ('UV','Age')},u.CustomMaterialOutputType.CMOT_FLOAT3,670)
            assert editor.connect_material_property(motion,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
            put(m,'max_world_position_offset_displacement',528.)
        shader=custom('Shading',sources,u.CustomMaterialOutputType.CMOT_FLOAT4,0)
        art.connect_material_output(m,shader)
        assets.set_metadata_tag(m,'ProjectJ.ParticleLayout',layout)
    else:
        custom_nodes=[n for n in editor.get_material_expressions(m) if isinstance(n,u.MaterialExpressionCustom)]
        shader,=[n for n in custom_nodes if not ground_motion or art.get(n,'desc')=='Shading']
        if ground_motion:
            motion,=[n for n in custom_nodes if art.get(n,'desc')=='Ballistics']
    graph_changed=art.connect_surface_maps(m,shader,surface_maps)
    changed=fresh or graph_changed or art.get(shader,'code').strip()!=code.strip()
    if ground_motion and (fresh or art.get(motion,'code').strip()!=ground_motion.strip()):
        motion.modify()
        put(motion,'code',ground_motion)
        changed=True
    if changed:
        m.modify()
        shader.modify()
        put(shader,'code',code)
        errors=list(editor.recompile_material(m))
        assert not errors,errors
        art.save(m)
    if ground_motion:
        import GroundLineMaterials
        GroundLineMaterials.fit_material(m)
    return m


def system(name, layers, *, detail=None):
    ns,fresh=owned(name,u.NiagaraSystem,u.NiagaraSystemFactoryNew)
    spec=[(emitter,mat.get_path_name(),life,size,opts) for emitter,mat,life,size,opts in layers]
    if detail:
        emitter,mesh,seconds=detail
        spec.append((emitter,mesh.get_path_name(),seconds))
    stamp=hashlib.sha256(json.dumps(spec,sort_keys=True).encode()).hexdigest()
    def layout():
        return {str(i.emitter_name):tuple(i.used_renderer_materials) if i.is_enabled else ()
                for i in u.NiagaraFunctionLibrary.get_all_emitters(ns)}
    def emit(context):
        for emitter,mat,life,size,opts in layers:
            sprite(context,emitter,mat,life,size,**opts)
    expected={layer[0]:(layer[1],) for layer in layers}
    def sprites():
        active=layout()
        if detail:
            # Niagara may omit material slots for a static mesh renderer.
            assert detail[0] in active,(name,active)
            active.pop(detail[0])
        return active
    if not fresh:
        actual=sprites()
        # Accept the original three-layer discharge when adding the flash.
        original={k:v for k,v in expected.items() if k!='ImpactFlash'}
        assert actual in (expected,original),(name,actual)
        if assets.get_metadata_tag(ns,'ProjectJ.ParticleRecipe')==stamp:
            return
        tools=u.load_class(None,'/Script/NiagaraToolsets.NiagaraToolset_System')
        assert tools,'Run with -EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets'
        ns.modify()
        for emitter in layout():
            ref=u.NiagaraExt_StackItemReference()
            put(ref,'system',ns)
            put(ref,'emitter_name',emitter)
            u.get_default_object(tools).call_method('RemoveEmitter',(ref,))
        assert not layout(),name
    if layers:wake['edit_particle_system'](ns,emit)
    if detail:
        from SkillGlintAssets import add_detail
        add_detail(ns,detail[1],detail[2],detail[0])
    assert sprites()==expected,(name,layout())
    assets.set_metadata_tag(ns,'ProjectJ.ParticleRecipe',stamp)
    art.save(ns)


# Single translucent section. Leading edge is geometric. Texture breaks
# the ink behind it, never the path of the blade itself.
FRONT="""
float lane=floor(UV.x);
float u=frac(UV.x)/.875;
float v=UV.y*2.-1.;
float seed=frac(lane*.61803+.23);
float tip=smoothstep(.01,.18,u)*(1.-smoothstep(.69,1.,u));
float t=Age-.09*seed;
float3 snow=float3(7.4,4.24,9.2);
float3 ice=float3(2.04,.38,4.35);
float3 indigo=float3(.27,.03,1.47);
float3 soot=float3(.004,.0005,.017);
float aa=clamp(fwidth(v)*.57,.011,.16);
float2 uvDx=ddx(float2(u,v)),uvDy=ddy(float2(u,v));
[branch] if(lane>=20.){
    float travel=saturate((t-.064*seed)*(1.08+seed*.84));
    float head=.09+.89*travel*(2.-travel);
    float len=abs(u-head)*(5.4+seed*5.);
    float blade=1.-smoothstep(.65,1.,abs(v)+len);
    float ridge=exp2(-abs(v-.24)*7.-len*3.);
    float alpha=smoothstep(.01,.19,travel)*(1.-smoothstep(.42,.99,travel));
    float sheen=.16+.67*seed;
    return float4(lerp(soot,ice,step(v,.12)*.59)+snow*ridge*sheen,blade*alpha*tip);
}
float2 f=float2(u*2.48-.45*t+seed,.32*v+.34*seed);
float n=Texture2DSample(Grain,GrainSampler,frac(f)).r;
float sand=Texture2DSample(Grain,GrainSampler,frac(float2(f.x*3.9+t,f.y*4.))).r;
float grain=n*.62+sand*.38;
float curl=sin(u*7.+v*27.+n*6.+sand*9.+lane);
float w=abs(v-.54);
float ridge=1.-smoothstep(.014,.043+aa,w);
float corona=exp2(-w*10.);
float glint=exp2(-abs(u-t*2.87-.04*seed)*9.);
float drag=lane<4.?.28:lane<6.?.18:.34;
float dt=t-drag*u;
float wake=smoothstep(-.06,.067,dt)*(1.-smoothstep(.18,.70,dt));
float tail=1.-smoothstep(.51,.97,t);
float flakes=smoothstep(.14,.72,grain+.16*curl-.16*dt);
float edge=1.-smoothstep(.61,.99,abs(v));
[branch] if(lane<6.){
    float wash=smoothstep(.15,.73,grain*.77+.37+.21*curl+.24*v-.67*dt);
    float scratch=pow(saturate(.39+.33*curl+.35*sand),6.);
    float flay=smoothstep(.04,.54,grain+.4*ridge-.47*dt);
    float mask=saturate(wash+.24*flakes+ridge)*edge*flay;
    float under=1.-smoothstep(.04,.41,abs(v+.41-.16*grain));
    float3 brush=soot+indigo*(.052*flakes+.13*scratch+.37*under*scratch);
    // A travelling cutout rakes across the sheltered face. Sample inside
    // this lane only. Keep the bright bevel at its authored UV position.
    float2 track=float2(.45+(t*2.74+.06*seed-u)*.94,.5+(v-.29)*.72);
    float4 film=Texture2DSampleGrad(BladeTex,BladeTexSampler,saturate(track),
                                   uvDx*float2(-.94,.72),uvDy*float2(-.94,.72));
    float gloss=max(film.r,max(film.g,film.b))*smoothstep(.0,.13,track.x)
                *(1.-smoothstep(.84,1.,track.x));
    float facet=smoothstep(-.57,.05,v)*(1.-smoothstep(.19,.48,v));
    float stepLight=exp2(-18.*abs(v-.12))*flakes;
    float4 hair=Texture2DSampleGrad(FeatherTex,FeatherTexSampler,float2(u,.5+.47*v),
                                     uvDx*float2(1.,.47),uvDy*float2(1.,.47));
    float foil=saturate(hair.r+.23*hair.a);
    float3 c=brush+ice*(.08*scratch+corona*(.29+.43*flakes))+snow*ridge*(.31+glint*1.42);
    c=c*(1.-.53*facet)+ice*stepLight*(.16+.33*glint)+gloss*(ice*.68+snow*gloss*.46);
    c+=float3(.24,1.68,4.12)*foil*(.38*under+.65*corona+scratch*glint);
    return float4(c,max(mask,.53*facet*flay)*wake*tail*tip*(lane<2.?1.:.79));
}
float split=exp2(-abs(.15+v+.09*grain)*14.);
float loc=abs(.62-v);
float trace=1.-smoothstep(.015,.114+aa,loc);
float mask=saturate(split*.73+flakes*.61+trace+.25*corona);
float life=smoothstep(-.02,.12,dt)*(1.-smoothstep(.14,.56,dt));
float tear=smoothstep(.16,.68,grain+.36*glint+.14*curl-.41*dt);
float3 rgb=soot+ice*(split*.31+flakes*.081+.75*corona)+snow*trace*(.28+glint*.76);
return float4(rgb,mask*tear*edge*life*tail*tip*.74);
"""


def front_material():
    from EclipseBrush import FRONT_MAPS
    return material('M_EclipseFront',FRONT,True,mesh=True,surface_maps=FRONT_MAPS)


def shear_material():
    from EclipseBrush import FRONT_MAPS
    return material('M_EclipseShear',SHEAR,True,surface_maps=FRONT_MAPS)


def front_mesh(shape,shader,*,verify=False):
    from EclipseRelease import geometry
    from CombatEffectLOD import bake,screens,source_radius
    vertices,indices=geometry(shape)
    mesh=art.save_mesh('SM_Eclipse'+shape,vertices,indices,shader,folder,verify=verify)
    bake(mesh,[geometry(shape,lod) for lod in (1,2)],screens(source_radius(vertices)),verify=verify)
    return mesh


def directional_fronts(ink,needle,glass,flash):
    from EclipseRelease import PROFILES
    shader=front_material()
    for shape,r in PROFILES.items():
        mesh=front_mesh(shape,shader)
        tight=shape=='Pierce'
        z=69 if shape=='Dive' else 41
        wing={'SweepLeft':-1.,'SweepRight':1.}.get(shape,0.)
        side=68 if tight else 135 if wing else 154
        spark=(.56,wing,.27) if wing else (1,0,.21) if shape=='Backcut' else (1,0,.08) if tight else (.19,0,1)
        chip=(.41,wing,.67) if wing else (1,0,.27) if tight else (.72,0,.48) if shape=='Backcut' else (0,0,1)
        system('NS_Eclipse'+shape,[
            ('Spall',glass,.385,(12,39),dict(duration=.1,count=25,lifetime_min=.17,
                velocity=chip,cone=(r.cone,.55*r.speed),
                size_min=(2,8),spread=((-83,-side,-19),(55,side,z)))),
            ('Sparks',needle,.277,(5,91),dict(duration=.1,count=r.sparks,lifetime_min=.105,
                velocity=spark,cone=(r.cone,r.speed),
                size_min=(1,16),spread=((-71,-side,-20),(104,side,z)))),
            ('Flare',flash,.17,(r.width,r.height),dict(duration=.1,count=1,
                velocity=(0,0,1),align_velocity=False,spread=((34,-5,1),(56,5,27)))),
            ('Veil',ink,.37,(166,113),dict(duration=.1,count=10,lifetime_min=.15,
                velocity=(0,0,1),cone=(r.cone,367.),size_min=(68,38),align_velocity=False,
                spread=((-152,-side,-12),(107,side,35)))),
        ],detail=('PressureFront',mesh,r.seconds))
        u.log(f'ART_RESULT {shape}: {r.sparks+36} sprites and one directional section')


def crossing():
    # A single world-space burst, replacing the facing-camera crescent.
    ink,needle,glass=[art.existing('M_Eclipse'+n,folder) for n in ('Ink','Needle','Splinter')]
    assert all((ink,needle,glass))
    system('NS_EclipseCut',[
        ('Drag',ink,.37,(134,76),dict(duration=.1,count=15,lifetime_min=.19,
            velocity=(0,0,1),cone=(145.,251.),size_min=(46,28),align_velocity=False,
            spread=((-142,-230,-18),(52,230,43)))),
        ('Filings',needle,.31,(4,71),dict(duration=.1,count=56,lifetime_min=.105,
            velocity=(0,0,1),cone=(162.,1180.),size_min=(1,12),
            spread=((-55,-174,-27),(82,174,38)))),
        ('Cinders',glass,.45,(10,32),dict(duration=.1,count=32,lifetime_min=.20,
            velocity=(0,0,1),cone=(138.,528.),size_min=(2,8),
            spread=((-55,-185,-18),(37,185,38)))),
    ])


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
    shear=shear_material()
    glass=material('M_EclipseSplinter',SPLINTER)
    # SpawnPerUnit gates on owner velocity in this Niagara module. Leave headroom
    # for the fastest 30-34 m cuts, without emitting across teleport corrections.
    travel=dict(duration=1., max_step=20000.)
    system('NS_EclipseWake',[
        ('InkEcho',ink,.216,(185,144),dict(**travel,spacing=51.,lifetime_min=.105,
            velocity=(0,-115,34),size_min=(63,44),align_velocity=False,
            spread=((-57,-25,-42),(57,0,19)))),
        ('BladeRays',needle,.22,(4.5,94),dict(**travel,spacing=34.,lifetime_min=.10,
            velocity=(0,-1,.035),cone=(23.,690.),size_min=(1,19),
            spread=((-75,-24,-68),(75,8,80)))),
        ('Kickup',glass,.33,(12,42),dict(**travel,spacing=48.,lifetime_min=.17,
            velocity=(0,-.6,.8),cone=(52.,360.),size_min=(4,17),
            spread=((-46,-18,-75),(46,5,-50)))),
    ])
    system('NS_EclipseBreak',[
        ('Fracture',glass,.41,(12,43),dict(duration=.1,count=35,lifetime_min=.21,
            velocity=(0,0,1),cone=(156.,851.),size_min=(4,12),
            spread=((-41,-50,-34),(71,50,35)))),
        ('Snap',needle,.29,(6,97),dict(duration=.1,count=60,lifetime_min=.12,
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
    crossing()
    seam_break()
    directional_fronts(ink,needle,glass,flash)


if __name__=='__main__':
    if '-SeamParticles' in u.SystemLibrary.get_command_line().split():
        seam_break()
    else:
        build()
