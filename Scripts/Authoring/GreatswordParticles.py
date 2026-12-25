"""Author only the Greatsword-only systems. Shared travel and Spellblade assets stay untouched.
Use a rendering editor with -EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets.
Pass -GSMaterialsOnly for a look pass without rebuilding meshes and emitters.
Pass -GSFrontsOnly to refresh stale stroke meshes, LODs and their materials.
"""
from pathlib import Path
import sys,runpy
import unreal as u
HERE=Path(__file__).parent
sys.path.insert(0,str(HERE))
import ForwardSlashAssets as art
import GreatswordBursts as fronts

# The texture is a tiled density field. Domain warp, erosion and a rim lit from
# below replace the visible sprite outline, even on overlapping puffs.
SMOKE="""
float2 p=UV*2.-1.;
float life=1.-smoothstep(.12,.84,Age);
float2 uv=p/(.63+.59*sqrt(Age+.01));
float2 j=float2(Seed,frac(Seed*19.7));
float n=Texture2DSample(Grain,GrainSampler,frac(uv*.32+j+float2(.07,Age*.18))).r;
float f=Texture2DSample(Grain,GrainSampler,frac(uv*.71+j.yx+n*.26+float2(Age*.14,-Age*.27))).r;
float h=Texture2DSample(Grain,GrainSampler,frac(uv*1.69+j-f*.2+Age*.16)).r;
float d=length(uv)+.52*(n-.47)+.31*(f-.5)+.13*(h-.49);
float cloud=smoothstep(.0,.35,.79-d-.41*Age)*(1.-smoothstep(.56,.98,length(p)));
float lit=saturate(d*.77+.31*p.y+.56*f+.14*h-.19);
float3 col=lerp(float3(.003,.0018,.0024),float3(.105,.029,.017),lit*lit);
float fire=pow(saturate(f+.46*h-.14),4.)*(1.-smoothstep(.0,.49,Age));
return float4(col+float3(2.31,.28,.027)*fire*(.24+Seed),cloud*life*.39);
"""
DUST="""
float2 p=UV*2.-1.;
float2 j=float2(Seed,frac(Seed*29.7));
float2 q=p/(.48+.62*sqrt(Age+.01));
float n=Texture2DSample(Grain,GrainSampler,frac(q*.27+j+float2(.03,.15)*Age)).r;
float mid=Texture2DSample(Grain,GrainSampler,frac(q*.68+j.yx-float2(.124,.28)*Age+.30*n)).r;
float grit=Texture2DSample(Grain,GrainSampler,frac(q*1.86-j+.27*mid+Age*.17)).r;
float d=length(q)+.51*(n-.45)+.35*(mid-.51)+.13*(grit-.43);
float fade=(1.-smoothstep(.16,.88,Age))*(1.-smoothstep(.59,.98,length(p)));
float thick=saturate((.89-d-.32*Age)*2.32);
float scatter=saturate(.54*d+.24*n+.36*mid-.28*p.y+.21*Seed);
float3 tint=lerp(float3(.035,.023,.02),float3(.43,.345,.249),scatter*scatter);
float heat=exp2(-6.5*Age)*pow(saturate(mid+.28*grit),2.);
float sparks=smoothstep(.67,.93,grit)*smoothstep(.26,.59,mid);
return float4(tint+float3(1.48,.21,.043)*heat+float3(7.6,2.1,.57)*heat*sparks,fade*thick*(.22+.15*smoothstep(.17,.55,mid)));
"""
# A short flash has no hard star or ring silhouette.
PULSE="""
float2 p=UV*2.-1.;
float d=length(p);
float n=Texture2DSample(Grain,GrainSampler,frac(p*.61+Seed+Age*.23)).r;
float l=1.-smoothstep(.0,.87,Age);
float a=exp2(-6.*d)*(1.-smoothstep(.59,.97,d))*l;
float3 col=float3(4.7,.65,.067)*(.43+n)+float3(21.,7.1,1.45)*exp2(-15.*d)*l;
return float4(col,a);
"""
HEAVE_PULSE="""
float2 p=UV*2.-1.;
float d=length(p);
float n=Texture2DSample(Grain,GrainSampler,frac(p*.61+Seed+Age*.23)).r;
float l=smoothstep(.0,.14,Age)*(1.-smoothstep(.14,.98,Age));
float a=exp2(-6.*d)*(1.-smoothstep(.59,.97,d))*l;
float core=1.-smoothstep(.14,.58,Age);
float3 col=float3(4.1,.61,.075)*(.51+n)+float3(17.,5.9,1.25)*exp2(-15.*d)*core;
return float4(col,a);
"""
SPARK="""
float2 p=UV*2.-1.;
// Fine hot lines contract to short sparks near the end of a flight.
float trail=1.-.77*smoothstep(.08,.84,Age);
p.y=(p.y+.32)/trail-.32;
float w=max(.08,.61-.23*p.y);
float d=abs(p.x)/w;
float h=exp2(-3.1*d-1.7*abs(p.y+.38));
float alpha=(1.-smoothstep(.15,.95,Age))*exp2(-1.7*d)*(1.-smoothstep(.06,.96,abs(p.y)));
float3 col=lerp(float3(3.1,.39,.018),float3(.54,.042,.005),Age)+float3(23.,10.6,2.24)*h*(1.-Age*.84);
return float4(col,alpha);
"""
CHIP="""
float2 p=UV*2.-1.;
float bevel=p.x+(.29-.56*Seed)*p.y;
float d=max(abs(bevel)+.33*abs(p.y),abs(p.y-.19*p.x));
float glint=exp2(-6.*abs(bevel-.16*p.y)-1.86*abs(p.y));
float l=1.-smoothstep(.16,.95,Age);
float3 fire=float3(2.8,.16,.021)*(.34+.66*step(.0,bevel))+float3(16.,5.2,.86)*glint;
float3 ember=lerp(float3(.048,.014,.003),fire*l,smoothstep(.29,.55,Seed))+float3(4.,1.15,.23)*glint*exp2(-14.*abs(Age-.26*Seed));
return float4(ember,(1.-smoothstep(.29,.71,d))*l);
"""


def soften(mat,cm):
    ed=art.editor
    nodes=ed.get_material_expressions(mat)
    if any(isinstance(n,u.MaterialExpressionDepthFade) for n in nodes):return
    mask,=[n for n in nodes if isinstance(n,u.MaterialExpressionComponentMask) and art.get(n,'a')]
    mat.modify()
    depth=ed.create_material_expression(mat,u.MaterialExpressionDepthFade,-170,260)
    art.put(depth,'fade_distance_default',cm)
    assert ed.connect_material_expressions(mask,'',depth,'')
    assert ed.connect_material_property(depth,'',u.MaterialProperty.MP_OPACITY)
    assert not list(ed.recompile_material(mat))
    art.save(mat)


def billow(mat,distance):
    # Ground dust has radial inertia independent of the vertical smoke cone.
    # Displace the whole puff by the same amount, using a uniform particle seed.
    code="""
    float r=frac(Seed*37.73);
    float theta=Seed*6.2831853;
    float phase=saturate(Age*(1.55-.49*r));
    float d=RANGE*(.22+.78*r)*(1.-pow(1.-phase,3.));
    return float3(d*cos(theta),d*sin(theta),48.*r*phase);
    """.replace('RANGE',str(float(distance)))
    ed=art.editor
    nodes=ed.get_material_expressions(mat)
    node=next((n for n in nodes if isinstance(n,u.MaterialExpressionCustom)
               and art.get(n,'output_type')==u.CustomMaterialOutputType.CMOT_FLOAT3),None)
    if node and art.get(node,'code')==code:return
    mat.modify()
    if not node:
        node=ed.create_material_expression(mat,u.MaterialExpressionCustom,-650,590)
        art.put(node,'output_type',u.CustomMaterialOutputType.CMOT_FLOAT3)
        pins=[]
        for label in ('Seed','Age'):
            pin=u.CustomInput()
            art.put(pin,'input_name',label)
            pins.append(pin)
        art.put(node,'inputs',pins)
        for cls,label in [(u.MaterialExpressionParticleRandom,'Seed'),(u.MaterialExpressionParticleRelativeTime,'Age')]:
            assert ed.connect_material_expressions(next(v for v in nodes if isinstance(v,cls)),'',node,label)
        assert ed.connect_material_property(node,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    node.modify()
    art.put(node,'code',code)
    art.put(mat,'max_world_position_offset_displacement',distance+25.)
    assert not list(ed.recompile_material(mat))
    art.save(mat)


def impact_core(system, name, pulse, flare, lifetime):
    system(name,[
        ('Heart',pulse,lifetime,(1040,796),dict(duration=.045,count=1,velocity=(0,0,24),align_velocity=False)),
        ('Fountain',flare,.285,(4.1,135),dict(duration=.046,count=32,lifetime_min=.116,
            velocity=(0,0,1),cone=(135.,2830.),size_min=(1.5,23),
            spread=((-73,-78,-16),(90,78,31))))])


def heave_core(mat,system,flare):
    # Bridge the first three rupture beats with one glint. Keep the hot
    # centre brief so the opening fissure remains visible under the halo.
    glow=mat('M_GS_HeaveGlint',HEAVE_PULSE,True)
    soften(glow,13.)
    impact_core(system,'NS_GS_HeaveCore',glow,flare,.32)


def make(*,materials_only=False):
    # An isolated namespace reuses the project's Niagara authoring operations.
    def builder(folder):
        ops=runpy.run_path(str(HERE/'SpellbladeParticles.py'))['system'].__globals__
        ops.update(folder=folder,owner='ProjectJ.Greatsword.Particles.v1')
        return ops
    ops=builder(fronts.MATERIALS)
    mat=ops['material']
    ash=mat('M_GS_Coal',SMOKE,True)
    metal=mat('M_GS_Iron',CHIP)
    flare=mat('M_GS_Cinder',SPARK)
    def earth(label):
        # The standard sprite builder owns a single colour expression. A dust
        # material also has a vertex program once the radial kick is installed.
        obj=art.existing(label,fronts.MATERIALS)
        if not obj:return mat(label,DUST,True)
        assert art.assets.get_metadata_tag(obj,'ProjectJ.Authoring')==ops['owner']
        node,=[n for n in art.editor.get_material_expressions(obj)
               if isinstance(n,u.MaterialExpressionCustom)
               and art.get(n,'output_type')==u.CustomMaterialOutputType.CMOT_FLOAT4]
        if art.get(node,'code').strip()!=DUST.strip():
            obj.modify()
            node.modify()
            art.put(node,'code',DUST)
            assert not list(art.editor.recompile_material(obj))
            art.save(obj)
        return obj
    dust=earth('M_GS_Ochre')
    blast=earth('M_GS_Surge')
    for surface in (ash,dust,blast):soften(surface,29.)
    billow(dust,139.)
    billow(blast,381.)
    pulse=mat('M_GS_Glint',PULSE,True)
    soften(pulse,13.)
    if materials_only:
        soften(mat('M_GS_HeaveGlint',HEAVE_PULSE,True),13.)
        fronts.materials()
        u.log('GS_MATERIALS baked')
        return
    system=builder(fronts.PARTICLES)['system']
    # SpawnPerUnit compares owner velocity. The fastest authored root sweep
    # reaches ~9,000 cm/s. Preserve a finite guard against discontinuities.
    travel=dict(duration=1.35,max_step=12000.)
    system('NS_GS_Mantle',[
        ('Ash',ash,.225,(61,208),dict(**travel,spacing=67.,lifetime_min=.125,
          velocity=(0,-342,7),spread=((-31,-26,-50),(31,0,3)),size_min=(24,117),align_velocity=True)),
        ('Cinders',flare,.28,(3.4,101),dict(**travel,spacing=34.,lifetime_min=.105,velocity=(0,-1,.04),
          cone=(37.,1040.),size_min=(1.2,21),spread=((-64,-32,-74),(64,0,35)))),
        ('Iron',metal,.38,(4.6,7),dict(**travel,spacing=45.,lifetime_min=.15,velocity=(0,-.93,.42),
          cone=(54.,522.),size_min=(1.3,2.5),spread=((-51,-15,-74),(51,9,-38)))),
        ('ImpactFlash',dust,.40,(132,65),dict(**travel,spacing=92.,lifetime_min=.23,velocity=(0,0,9),
          size_min=(61,34),align_velocity=False,spread=((-24,-15,-79),(24,0,-69))))])
    # A leap has its own takeoff and landing. Never drag the earth layer or
    # a second system along the airborne section of a jump.
    system('NS_GS_Flight',[
        ('Slip',ash,.23,(59,192),dict(**travel,spacing=72.,lifetime_min=.125,velocity=(0,-315,-24),
          size_min=(24,101),align_velocity=True,spread=((-35,-29,-36),(35,0,36)))),
        ('Filaments',flare,.305,(3.5,135),dict(**travel,spacing=39.,lifetime_min=.12,velocity=(0,-1,-.125),
          cone=(27.,935.),size_min=(1.4,51),spread=((-57,-28,-51),(57,0,49)))),
        ('Flakes',metal,.39,(5,8),dict(**travel,spacing=49.,lifetime_min=.15,velocity=(0,-1,-.32),
          cone=(41.,539.),size_min=(1.2,1.8),spread=((-54,-24,-55),(54,0,26))))])
    for name,heavy in [('Plant',False),('Stomp',True)]:
        system('NS_GS_'+name,[
            ('Skirt',dust,.66 if heavy else .49,(184,131) if heavy else (137,76),
                dict(duration=.08,count=17 if heavy else 10,lifetime_min=.32,
                     velocity=(0,0,22),size_min=(64,42),align_velocity=False,
                     spread=((-21,-24,-5),(21,24,9)))),
            ('Grit',metal,.35,(4,6),dict(duration=.08,count=22 if heavy else 12,lifetime_min=.12,
                velocity=(0,0,1),cone=(145.,409.),size_min=(1.3,2.),spread=((-25,-20,-6),(25,20,4))))])
    for name,amount,radius,speed,cone,axis in [
            ('Clash',19,23,648,139,(0,0,1)),('Furrow',33,48,1100,58,(1,0,.48)),
            ('Rupture',53,76,1330,143,(0,0,1)),('Crown',78,132,1740,158,(0,0,1)),
            ('Shear',43,62,1250,61,(0,1,.21)),('Spire',52,57,1610,49,(0,0,1)),
            ('Break',49,69,1590,98,(1,0,.37)),('Crash',72,92,1610,130,(0,0,1))]:
        ground=name not in ('Clash','Shear')
        system('NS_GS_'+name,[
            ('Scale',metal,.58,(6.3,9.1),dict(duration=.1,count=amount//2,lifetime_min=.2,
                velocity=axis,cone=(min(160.,cone*1.37),speed*.49),size_min=(1.4,2.1),
                spread=((-radius,-radius,-14),(radius,radius,16)))),
            ('Cinder',flare,.37,(5.1,63),dict(duration=.1,count=amount*3//4,lifetime_min=.12,
                velocity=axis,cone=(float(cone),float(speed)),size_min=(1.6,9),
                spread=((-radius,-radius,-11),(radius,radius,19)))),
            ('Soot',ash,.71 if ground else .5,(198+radius*.88,182+radius*.98),dict(duration=.1,
                count=max(4,amount//5),lifetime_min=.32,velocity=axis,cone=(128.,speed*.225),
                size_min=(71,82),align_velocity=False,spread=((-radius,-radius,-15),(radius,radius,8)))),
            ('ImpactFlash',blast if ground else dust,.75 if ground else .49,(241,155) if ground else (156,98),
                dict(duration=.1,count=max(8,amount//3),lifetime_min=.37,velocity=(0,0,19),
                     size_min=(107,79),align_velocity=False,spread=((-36,-36,-19),(36,36,-4))))])
    system('NS_GS_Flash',[
        ('Flare',pulse,.148,(273,213),dict(duration=.06,count=1,velocity=(0,0,10),align_velocity=False))])
    # At ground contact the same cue slot carries a short, wider hot core.
    # Emit once per cast. The per-target response below stays small.
    impact_core(system,'NS_GS_FallCore',pulse,flare,.167)
    heave_core(mat,system,flare)
    # Victim-space cue, distinct from the cast and world impact. No large
    # dust cloud per victim during an area attack. One pulse and ten sparks.
    system('NS_GS_Contact',[
        ('Contact',pulse,.136,(124,109),dict(duration=.06,count=1,velocity=(0,0,6),align_velocity=False)),
        ('Spray',flare,.24,(4.6,44),dict(duration=.06,count=10,lifetime_min=.095,
            velocity=(0,0,1),cone=(144.,738.),size_min=(1.8,11)))])
    # Keep the common trail and its source material intact. The emissive edge is independent of particle colour.
    def clone(src,label):
        folder=fronts.PARTICLES if label.startswith('NS_') else fronts.MATERIALS
        return art.existing(label,folder) or art.assets.duplicate_asset(src,folder+'/'+label)
    mi=clone('/Game/Effects/ProjectJ/Combat/Shared/Trails/MI_WeaponTrailViolet','MI_GS_Trail')
    mi.modify()
    assert art.editor.set_material_instance_vector_parameter_value(mi,'emissive color',u.LinearColor(.78,.002,.007,1.))
    # A travelling blade can cross the horizon in a single sample. Avoid pulling
    # the sky into the ribbon on the Greatsword-only material instance.
    assert art.editor.set_material_instance_scalar_parameter_value(mi,'mul_Refraction',0.)
    art.editor.update_material_instance(mi)
    art.save(mi)
    trail=clone('/Game/Effects/ProjectJ/Combat/Shared/Trails/NS_CombatTrail','NS_GS_Trail')
    rend,=[v for v in u.ObjectIterator(u.NiagaraRibbonRendererProperties) if v.get_path_name().startswith(trail.get_path_name()+':')]
    trail.modify()
    rend.modify()
    art.put(rend,'material',mi)
    art.save(trail)
    fronts.build()
    u.log('GS_PALETTE baked')

if __name__=='__main__':
    args=u.SystemLibrary.get_command_line().split()
    if '-GSFrontsOnly' in args:
        fronts.build()
        u.log('GS_FRONTS baked')
    else:
        make(materials_only='-GSMaterialsOnly' in args)
