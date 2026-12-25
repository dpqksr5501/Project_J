"""Build bounded star and haze details inside the existing spell Niagara timelines.

Run the binding recipe with -EnablePlugins=CascadeToNiagaraConverter. The converter
authors Niagara graphs in the editor. The saved assets use only Niagara runtime modules.
"""
import math

import unreal as u

import ForwardSlashAssets as art


ROOT = "/Game/Effects/ProjectJ/Combat/Shared/SkillDetails"
SOURCE = "/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_"
EMITTER = "ProjectJ_SkillDetail"
FLASH_TEXTURE = "/Game/Free_Magic/Textures/T_Free_Magic_Flash2"

# Coordinates are forward, lateral, and height in centimeters at unit system scale.
# Burst F uses a tight cloud at the socket. Persistent buffs have a small light pulse.
PROFILES = {
    "Attack_Line": ("Line", .78),
    "Attack1": ("Impact", .62),
    "Attack2": ("Close", .55),
    "Area1": ("Impact", .72),
    "Area2": ("Wide", .75),
    "Hit1": ("Contact", .44),
    "Slash": ("Buff", .60),
}

DETAIL_SHADER = """
float tile = floor(UV.x) - 2;
// RGB zero is the unmodified airborne/contact path, including recycled systems.
float soil = step(.001,dot(Substrate,float3(1.,1.,1.)));
float mode = floor(tile/8);
float phase = fmod(tile,8);
float localAge = Age - phase * (mode == 0 || mode == 3 || mode == 5 || mode >= 7 ? .078 : .038);
""" + art.GLINT_DERIVATIVES + """
[branch] if (mode == 7)
{
    float2 uv = float2(frac(UV.x)/.875, UV.y);
    float2 disk = (uv-.5)*2.;
    float radius = length(disk);
    float time = saturate(localAge*2.);
    float ripple = 1.-smoothstep(.015,.11,abs(radius-lerp(.10,.88,time)));
    float4 flash = Texture2DSampleGrad(FlashTex,FlashTexSampler,uv,sparkDx,sparkDy);
    float rays = max(flash.r,max(flash.g,flash.b))*flash.a;
    float life = smoothstep(0.,.06,localAge)*(1.-smoothstep(.24,.66,localAge));
    return float4(lerp(float3(.23,.053,.52),float3(.8,1.37,3.45),rays),
                  life*saturate(ripple*(.27+.9*rays) + rays*(1.-smoothstep(.15,.87,radius))*.74));
}
[branch] if (mode == 8)
{
    float flight = saturate(localAge/.60);
    float2 uv = float2(frac(UV.x)/.875, UV.y);
    float2 p = (uv - float2(.36+.25*flight,.20+.60*sin(2.42*flight)))*float2(5.4,6.);
    p.x += p.y*(.32-flight*.42);
    float silhouette = 1.-smoothstep(.73,1.,abs(p.x)+abs(p.y)*.88);
    float facet = smoothstep(-.10,.10,p.x+p.y*.22);
    float life = smoothstep(.015,.075,localAge)*(1.-smoothstep(.40,.64,localAge));
    float3 debris = lerp(float3(.072,.025,.105),float3(.93,.32,1.32),facet);
    return float4(lerp(debris,Substrate*(.22+1.9*facet),soil*.9),silhouette*life);
}
[branch] if (mode == 9 || mode == 10)
{
    // A broken, rolling pressure front. Local phase follows the strike from root to tip.
    float2 uv = float2(frac(UV.x)/.875, UV.y);
    float2 p = (uv-.5)*2.;
    float t = saturate(localAge*1.45);
    p.y -= (mode == 10 ? .26 : .42)*t;
    float r = length(p*float2(.88,1.06));
    float2 frequency = float2(1.21,1.08);
    float2 sampleUV = uv*frequency + float2(.23*phase-.39*t,.22-.21*t);
    sampleUV += float2(-p.y,p.x) * (.21+.24*t);
    float2 hazeDx = sparkDx*frequency, hazeDy = sparkDy*frequency;
""" + art.HAZE_SAMPLE + """
    float rim = 1.-smoothstep(.08,.34,abs(r-(.30+.36*t+.13*(wisps-.5))));
    float edge = 1.-smoothstep(.58,.94,r);
    float fade = smoothstep(.0,.12,localAge)*(1.-smoothstep(.43,.90,localAge));
    float alpha = edge*fade*(rim*(.12+.62*density)+.24*density);
    float3 puff = lerp(float3(.043,.014,.065),float3(.52,.17,.67),rim*wisps);
    return float4(lerp(puff,Substrate*(.5+wisps),soil*.8),alpha*(mode==10?.49:.94));
}
[branch] if (mode == 3 || mode == 4)
{
    float2 uv = saturate(float2(frac(UV.x)/.875, UV.y));
    float2 center = uv - .5;
    float2 frequency = float2(1.06,.92);
    float2 sampleUV = uv * frequency + float2(.12 - localAge*.21 + phase*.19, .08 - localAge*.23);
    float2 hazeDx = sparkDx*frequency, hazeDy = sparkDy*frequency;
""" + art.HAZE_SAMPLE + """
    float edge = 1-smoothstep(.16,.50,length(center) + (wisps-.5)*.10);
    float mask = (.19 + .81*density) * edge;
    float fade = smoothstep(0,.10,localAge)*(1-smoothstep(.35,.83,localAge));
    float3 tint = lerp(float3(.039,.013,.061),float3(.30,.105,.415),wisps);
    return float4(tint, fade*mask*.86);
}
""" + art.GLINT_SAMPLE + """
if (mode >= 5)
{
    float2 cell = float2((frac(UV.x)/.875-.5)*2 - saturate(localAge)*.55,(UV.y-.5)*2);
    float chip = pow(saturate(1-dot(cell,cell)),2.2);
    float fade = smoothstep(0,.045,localAge)*(1-smoothstep(.15,.43,localAge));
    return float4(lerp(float3(2.55,.91,3.48),float3(.67,2.91,4.52),saturate(phase*.16)),chip*fade*(.54+.40*mask));
}
float fade = smoothstep(0,.036,localAge)*(1-smoothstep(.16,.49,localAge));
float brightness = mode == 2 ? .48 : 1;
float2 center = (sparkUV-.5)*2;
float softPin = pow(saturate(1-dot(center,center)),4.0);
float facet = exp2(-abs(center.x+.24*center.y)*17.-abs(center.y)*2.) * mask;
return float4(lerp(float3(3.34,1.64,4.48),float3(.48,2.6,5.72),frac(.618*phase)),
              fade*saturate(softPin*(.38+.56*mask)+.77*facet)*brightness);
"""


def system_path(kind):
    return ROOT + "/Systems/NS_Free_Magic_" + kind if kind != "Slash" else (
        "/Game/Effects/ProjectJ/Combat/Spellblade/Buffs/NS_SpellbladeBuffSlash")


def detail_material():
    name = "M_SkillDetail"
    path = ROOT + "/" + name
    material = art.assets.load_asset(path) if art.assets.does_asset_exist(path) else None
    if material:
        shader, = [n for n in art.editor.get_material_expressions(material) if isinstance(n, u.MaterialExpressionCustom)
                   and any(str(art.get(slot,"input_name")) == "Age" for slot in art.get(n,"inputs"))]
        graph_changed = connect_masks(material, shader)
        if graph_changed or art.get(shader, "code").strip() != DETAIL_SHADER.strip():
            art.put(shader, "code", DETAIL_SHADER)
            assert not list(art.editor.recompile_material(material))
            art.save(material)
        return material

    material = art.tools.create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
    art.put(material, "shading_model", u.MaterialShadingModel.MSM_UNLIT)
    art.put(material, "blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
    art.put(material, "two_sided", True)
    art.put(material, "used_with_niagara_mesh_particles", True)
    shader = art.editor.create_material_expression(material, u.MaterialExpressionCustom, -650, 0)
    art.put(shader, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT4)
    inputs = []
    for name, cls, x, y in (
            ("UV", u.MaterialExpressionTextureCoordinate, -950, 0),
            ("Age", u.MaterialExpressionParticleRelativeTime, -950, 160)):
        slot = u.CustomInput()
        art.put(slot, "input_name", name)
        inputs.append((slot, art.editor.create_material_expression(material, cls, x, y)))
    art.put(shader, "inputs", [slot for slot, _ in inputs])
    for slot, expression in inputs:
        assert art.editor.connect_material_expressions(expression, "", shader, str(art.get(slot, "input_name")))
    connect_masks(material, shader)
    art.put(shader, "code", DETAIL_SHADER)
    art.connect_material_output(material, shader)
    art.editor.recompile_material(material)
    art.save(material)
    return material


def connect_masks(material, shader):
    spark_changed = art.connect_texture(material, shader, art.SPARK_TEXTURE, "SparkTex", 510, art.LEGACY_SPARK)
    haze_changed = art.connect_texture(material, shader, art.HAZE_TEXTURE, "HazeTex", 700, art.LEGACY_SMOKE)
    flash_changed = art.connect_texture(material, shader, FLASH_TEXTURE, "FlashTex", 890, None)
    inputs = list(art.get(shader, "inputs"))
    if not any(str(art.get(i,"input_name"))=="Substrate" for i in inputs):
        tint=art.editor.create_material_expression(material,u.MaterialExpressionVectorParameter,-1100,1150)
        art.put(tint,"parameter_name","CombatSubstrate")
        art.put(tint,"use_custom_primitive_data",True)
        art.put(tint,"primitive_data_index",12)
        slot=u.CustomInput()
        art.put(slot,"input_name","Substrate")
        art.put(shader,"inputs",inputs+[slot])
        assert art.editor.connect_material_expressions(tint,"",shader,"Substrate")
        return True
    return spark_changed or haze_changed or flash_changed


def placements(pattern):
    if pattern == "Line":
        # Close-to-far times are encoded per card. The source attack on +X
        # retains its own physics and smoke; the details have fixed world anchors.
        stars = ((20,-12,21,16,0), (48,23,37,12,1), (84,-24,27,19,2),
                 (118,13,48,15,3), (152,-29,38,19,4), (181,24,63,14,4),
                 (216,-14,44,21,5), (256,25,57,19,6), (294,-18,46,23,7))
        clouds = ((54,-39,54,144,119,0), (145,39,62,160,135,3), (235,-28,69,174,143,5))
        # The bound line is 420 cm at 0.92 scale. Carry the last details along its leading edge.
        stars = [(x*1.46,y,z,size,phase) for x,y,z,size,phase in stars]
        clouds = [(x*1.46,y,z,w,h,phase) for x,y,z,w,h,phase in clouds]
        return stars, clouds, 0

    radius, count, base_z, size = {
        "Impact": (121, 9, 32, 18),
        "Close": (93, 7, 31, 17),
        "Wide": (156, 10, 47, 21),
        "Contact": (52, 5, 14, 18),
        "Buff": (77, 5, 26, 13),
    }[pattern]
    stars = []
    for i in range(count):
        angle = i * math.tau / count + .22
        distance = radius * (.52 + .15*(i % 4))
        stars.append((distance*math.cos(angle), distance*math.sin(angle),
                      base_z + (i % 3)*11, size*(.68 + .17*(i % 3)), 2*(i % 4)))
    if pattern == "Buff":
        return stars, (), 2
    clouds = ((-.24*radius,-.36*radius,base_z*.58,radius*1.46,radius*.91,0),
              (.35*radius,.28*radius,base_z*.64,radius*1.24,radius*1.04,2))
    return stars, clouds, 1


def detail_mesh(pattern, material):
    stars, clouds, mode = placements(pattern)
    vertices, indices = [], []

    def quad(forward, lateral, height, width, length, tile, haze=False, yaw=0., flat=False):
        start = len(vertices)
        cs, sn = math.cos(yaw), math.sin(yaw)
        for s,t in ((0.,0.), (1.,0.), (0.,1.), (1.,1.)):
            side = width * (s-.5)
            up = length * (t-.5)
            # Niagara component local +X is forward after ground placement.
            depth = up if flat else up*(.66 if haze else .38)
            point = (forward + depth*cs - side*sn, lateral + depth*sn + side*cs,
                     height if flat else height + up*(.75 if haze else .925))
            vertices.append((tile+.875*s, t, point))
        indices.extend((start+i,) for i in (0,1,2,2,1,3))

    star_scale = (1.54, 1.32, 1.)[mode]
    for index,(x,y,z,size,phase) in enumerate(stars):
        size *= star_scale
        if mode != 2 and index % 3 != 0:
            quad(x,y,z,size*.77,size*.28,2+(5+mode)*8+phase)
        else:
            quad(x,y,z,size,size,2+mode*8+phase)
    for x,y,z,width,length,phase in clouds:
        length *= 1.12
        height = max(z+6., length*.375+4.)
        quad(x,y,height,width*1.15,length,2+(3 if mode == 0 else 4)*8+phase, haze=True)
    # Each root has a low pressure ring, a rising puff and airborne facets. Stagger
    # the line along +X so even the outermost plume belongs to a particular strike.
    roots = {
        "Impact": ((0.,0.,0,1.),),
        "Wide": ((0.,0.,0,1.18),),
        "Line": ((53.,0.,0,.61),(168.,4.,2,.76),(286.,-8.,4,.82),(411.,3.,6,.76)),
        "Close": ((0.,0.,0,.48),),
        "Contact": ((0.,0.,0,.28),),
        "Buff": (),
    }[pattern]
    for x,y,phase,weight in roots:
        diameter = 164.*weight
        quad(x,y,5.,diameter,diameter,2+7*8+phase,flat=True)
        for j,angle in enumerate((.28, 2.52, 4.48)):
            dx,dy = math.cos(angle),math.sin(angle)
            quad(x+dx*21.*weight,y+dy*21.*weight,46.*weight,
                 83.*weight,105.*weight,2+(3 if mode == 0 else 4)*8+phase,haze=True,yaw=angle)
            quad(x+dx*43.*weight,y+dy*43.*weight,54.*weight,
                 47.*weight,91.*weight,2+8*8+min(7,phase+j),yaw=angle)
    # Oblique vapor cards retain volume from the normal overhead combat camera.
    # Same particle, mesh section and material as the existing details.
    for x,y,phase,weight in roots:
        quad(x+7.*weight,y,44.*weight,135.*weight,119.*weight,2+9*8+phase,haze=True,yaw=.83)
    if pattern in ("Impact","Wide"):
        # Short tangential plumes skirt the spike roots. Leave breaks between
        # them so enemies' feet and the edge of the burst remain readable.
        radius = 108. if pattern=="Impact" else 139.
        for index,angle in enumerate((.32,2.41,4.51)):
            x,y=radius*math.cos(angle),radius*math.sin(angle)
            quad(x,y,27.,109.,68.,2+9*8+2*index,haze=True,yaw=angle)
            quad(x*.93,y*.93,36.,33.,61.,2+8*8+2*index,yaw=angle)
    if pattern == "Buff":
        for index,angle in enumerate((.28,2.39,4.46)):
            quad(43.*math.cos(angle),43.*math.sin(angle),42.,66.,88.,2+10*8+index,
                 haze=True,yaw=angle)
    mesh = art.save_mesh("SM_SkillDetail_"+pattern, vertices, indices, material, ROOT)
    assert mesh.get_num_sections(0) == 1
    if pattern == "Line":
        bounds = mesh.get_bounding_box()
        assert bounds.max.x > 270 and bounds.min.x > -10, bounds
    return mesh


def count_emitters(system, name=EMITTER):
    return sum(("Name=\"" + name + "\"") in handle.export_text()
               for handle in art.get(system, "emitter_handles"))


def converter_module(emitter, name, directory, stage, version=None):
    path = f"/Niagara/Modules/{directory}/{name}.{name}"
    fx = u.FXConverterUtilitiesLibrary
    args = u.CreateScriptContextArgs(fx.create_asset_data(path), version or [])
    return emitter.find_or_add_module_script(name, args, stage)


def parameter(module, name, value):
    assert module.set_parameter(name, value), name


def engine_enum(name, value):
    return u.FXConverterUtilitiesLibrary.create_script_input_enum(f"/Niagara/Enums/{name}.{name}", value)


def add_detail(system, mesh, seconds, emitter_name=EMITTER):
    fx = u.FXConverterUtilitiesLibrary
    context = fx.create_system_conversion_context(system)
    assert context, system
    try:
        emitter = context.add_empty_emitter(emitter_name)
        assert emitter
        emitter.set_local_space(True)
        emitter.set_sim_target(u.NiagaraSimTarget.CPU_SIM)
        scope = u.ScriptExecutionCategory

        state = converter_module(emitter, "EmitterState", "Emitter", scope.EMITTER_UPDATE, [1,0])
        parameter(state, "Life Cycle Mode", engine_enum("ENiagaraEmitterLifeCycleMode", "Self"))
        parameter(state, "Loop Behavior", engine_enum("ENiagara_EmitterStateOptions", "Once"))
        parameter(state, "Inactive Response", engine_enum("ENiagaraInactiveMode", "Complete (Let Particles Finish then Kill Emitter)"))
        parameter(state, "Loop Duration", fx.create_script_input_float(seconds + .04))

        burst = converter_module(emitter, "SpawnBurst_Instantaneous", "Emitter", scope.EMITTER_UPDATE, [1,1])
        parameter(burst, "Spawn Count", fx.create_script_input_int(1))
        parameter(burst, "Spawn Time", fx.create_script_input_float(0.))
        init = converter_module(emitter, "InitializeParticle", "Spawn/Initialization/V2", scope.PARTICLE_SPAWN, [1,0])
        parameter(init, "Lifetime", fx.create_script_input_float(seconds))
        converter_module(emitter, "ParticleState", "Update/Lifetime", scope.PARTICLE_UPDATE, [1,1])
        entry = u.NiagaraMeshRendererMeshProperties()
        art.put(entry, "mesh", mesh)
        renderer = fx.create_mesh_renderer_properties()
        art.put(renderer, "meshes", [entry])
        art.put(renderer, "cast_shadows", False)
        emitter.add_renderer("SkillDetailMesh", renderer)
        context.finalize()
    finally:
        context.cleanup()
    assert count_emitters(system, emitter_name) == 1, system
    art.save(system)


def build():
    assert hasattr(u, "FXConverterUtilitiesLibrary"), "Run with -EnablePlugins=CascadeToNiagaraConverter"
    material = detail_material()
    meshes = {name: detail_mesh(name, material) for name in dict.fromkeys(n for n,_ in PROFILES.values())}
    for kind, (pattern, seconds) in PROFILES.items():
        path = system_path(kind)
        if not art.assets.does_asset_exist(path):
            assert kind != "Slash", path
            assert art.assets.duplicate_asset(SOURCE+kind, path), path
        system = art.assets.load_asset(path)
        count = count_emitters(system)
        assert count in (0,1), system
        if count == 0:
            system.modify()
            add_detail(system, meshes[pattern], seconds)
        u.log(f"Skill detail {kind}: {pattern}, one Niagara emitter in {system.get_path_name()}")
