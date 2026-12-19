"""Author a reusable Zap burst and the Spellblade's close-range dash motes."""

import unreal as u


COMBAT_ZAP = '/Game/Effects/ProjectJ/Combat/Shared/Zap'
DODGE = '/Game/Effects/ProjectJ/Combat/Spellblade/Dodge'
OWNER = 'ProjectJ.CombatZap.v1'
ZAP_CODE = '''
float tile = clamp(floor(Variant + .5), 0., 3.);
float2 atlasUV = float2((tile + lerp(.05, .95, UV.x)) * .25, UV.y);
float2 arc = Texture2DSample(Shape, ShapeSampler, atlasUV).rg;
float life = smoothstep(0., .09, Age) * (1. - smoothstep(.25, 1., Age));
float ends = smoothstep(0., .10, UV.y) * (1. - smoothstep(.90, 1., UV.y));
float coverage = saturate(arc.r * .82 + arc.g * Glow) * life * ends;
return float4(lerp(Tint, lerp(Tint, 1., .63), arc.r) * Intensity, coverage * Opacity);
'''
MOTE_CODE = '''
float frame = saturate(Age) * 3.;
float cell = floor(frame);
float u = lerp(.035, .965, UV.x);
float maskA = Texture2DSampleBias(Shape, ShapeSampler, float2((cell + u) * .25, UV.y), 1.8).r;
float maskB = Texture2DSampleBias(Shape, ShapeSampler, float2((min(cell + 1., 3.) + u) * .25, UV.y), 1.8).r;
float mask = lerp(maskA, maskB, frac(frame));
float life = smoothstep(0., .12, Age) * (1. - smoothstep(.31, 1., Age));
float x = (UV.x - .5) * 2.;
float feather = exp2(-2.1 * x * x) * (1. - smoothstep(.67, 1., abs(x))) *
    smoothstep(.0, .36, UV.y) * (1. - smoothstep(.61, 1., UV.y));
float3 color = lerp(float3(.10, .077, .12), float3(.28, .22, .34), mask);
return float4(color, (.11 + .48 * mask) * life * feather);
'''


def material(scope, folder, name, texture_name, code, with_zap_controls=False):
    library = u.EditorAssetLibrary
    editor = u.MaterialEditingLibrary
    tools = u.AssetToolsHelpers.get_asset_tools()
    path = f'{folder}/{name}'
    if library.does_asset_exist(path):
        asset = library.load_asset(path)
        assert library.get_metadata_tag(asset, 'ProjectJ.Authoring') == OWNER, path
        nodes = editor.get_material_expressions(asset)
        if any(isinstance(node, u.MaterialExpressionCustom) and node.get_editor_property('code') == code for node in nodes):
            return asset
        scope.own(asset).modify()
        editor.delete_all_material_expressions(asset)
    else:
        asset = scope.own(tools.create_asset(name, folder, u.Material, u.MaterialFactoryNew()))
        library.set_metadata_tag(asset, 'ProjectJ.Authoring', OWNER)

    def expression(kind, x, y):
        return editor.create_material_expression(asset, kind, x, y)

    def parameter(name, value, y):
        kind = u.MaterialExpressionVectorParameter if isinstance(value, u.LinearColor) else u.MaterialExpressionScalarParameter
        result = expression(kind, -620, y)
        result.set_editor_property('parameter_name', name)
        result.set_editor_property('default_value', value)
        return result

    shape = expression(u.MaterialExpressionTextureObject, -620, -190)
    source = library.load_asset(f'{folder}/{texture_name}')
    assert isinstance(source, u.Texture2D), texture_name
    shape.set_editor_property('texture', source)
    shape.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_MASKS)
    entries = dict(UV=expression(u.MaterialExpressionTextureCoordinate, -620, -350), Shape=shape,
                   Age=expression(u.MaterialExpressionParticleRelativeTime, -620, 0))
    if with_zap_controls:
        entries.update(Tint=parameter('Tint', u.LinearColor(.58, .26, 1., 1.), 160),
                       Intensity=parameter('Intensity', 1.45, 310),
                       Glow=parameter('Glow', .40, 450), Variant=parameter('Variant', 2., 600),
                       Opacity=parameter('Opacity', 1., 750))
    shader = expression(u.MaterialExpressionCustom, -200, 0)
    shader.set_editor_property('code', code)
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT4)
    inputs = []
    for key in entries:
        item = u.CustomInput()
        item.set_editor_property('input_name', key)
        inputs.append(item)
    shader.set_editor_property('inputs', inputs)
    for key, value in entries.items():
        assert editor.connect_material_expressions(value, '', shader, key), (path, key)
    for index, prop in enumerate((u.MaterialProperty.MP_EMISSIVE_COLOR, u.MaterialProperty.MP_OPACITY)):
        channels = expression(u.MaterialExpressionComponentMask, 180, index * 140)
        for channel in ('r', 'g', 'b', 'a'):
            channels.set_editor_property(channel, (channel == 'a') == (index == 1))
        assert editor.connect_material_expressions(shader, '', channels, '')
        assert editor.connect_material_property(channels, '', prop)
    asset.set_editor_property('blend_mode', u.BlendMode.BLEND_ADDITIVE if with_zap_controls
                              else u.BlendMode.BLEND_TRANSLUCENT)
    asset.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    asset.set_editor_property('two_sided', True)
    editor.set_material_usage(asset, u.MaterialUsage.MATUSAGE_NIAGARA_SPRITES)
    editor.recompile_material(asset)
    return asset


def add_sprite(context, name, material, lifetime, size, *, count=1, scatter=False):
    fx = u.FXConverterUtilitiesLibrary
    stages = u.ScriptExecutionCategory
    emitter = context.add_empty_emitter(name)
    assert emitter, name
    emitter.set_local_space(False)
    emitter.set_sim_target(u.NiagaraSimTarget.CPU_SIM)

    def module(directory, kind, stage, version=None):
        source = fx.create_asset_data(f'/Niagara/Modules/{directory}/{kind}.{kind}')
        return emitter.find_or_add_module_script(kind, u.CreateScriptContextArgs(source, version or []), stage)

    def put(script, key, value, *visibility):
        assert script.set_parameter(key, value, *visibility), (name, key)

    def option(enum, value):
        return fx.create_script_input_enum(f'/Niagara/Enums/{enum}.{enum}', value)

    state = module('Emitter', 'EmitterState', stages.EMITTER_UPDATE, [1, 0])
    put(state, 'Life Cycle Mode', option('ENiagaraEmitterLifeCycleMode', 'Self'))
    put(state, 'Loop Behavior', option('ENiagara_EmitterStateOptions', 'Once'))
    put(state, 'Inactive Response', option('ENiagaraInactiveMode', 'Complete (Let Particles Finish then Kill Emitter)'))
    put(state, 'Loop Duration', fx.create_script_input_float(lifetime + .025))
    spawn = module('Emitter', 'SpawnBurst_Instantaneous', stages.EMITTER_UPDATE, [1, 1])
    put(spawn, 'Spawn Count', fx.create_script_input_int(count))
    put(spawn, 'Spawn Time', fx.create_script_input_float(0.))
    init = module('Spawn/Initialization/V2', 'InitializeParticle', stages.PARTICLE_SPAWN, [1, 0])
    put(init, 'Lifetime', fx.create_script_input_float(lifetime))
    put(init, 'Sprite Size Mode', option('ENiagara_SizeScaleMode', 'Non-Uniform'))
    put(init, 'Sprite Size', fx.create_script_input_vec2(u.Vector2D(*size)), True, True)
    if scatter:
        drift = module('Spawn/Velocity', 'AddVelocityInCone', stages.PARTICLE_SPAWN)
        put(drift, 'Cone Axis', fx.create_script_input_vector(u.Vector(-.86, 0., .36)))
        put(drift, 'Cone Axis Coordinate Space', option('ENiagaraCoordinateSpace', 'Local'))
        put(drift, 'Cone Angle', fx.create_script_input_float(54.))
        put(drift, 'Velocity Strength', fx.create_script_input_float(228.))
    module('Update/Lifetime', 'ParticleState', stages.PARTICLE_UPDATE, [1, 1])
    if scatter:
        module('Solvers', 'SolveForcesAndVelocity', stages.PARTICLE_UPDATE)
    renderer = u.NiagaraSpriteRendererProperties()
    renderer.set_editor_property('material', material)
    if scatter:
        renderer.set_editor_property('alignment', u.NiagaraSpriteAlignment.VELOCITY_ALIGNED)
    emitter.add_renderer(name, renderer)


def edit_system(system, author):
    fx = u.FXConverterUtilitiesLibrary
    context = fx.create_system_conversion_context(system)
    assert context, system
    try:
        author(context)
        context.finalize()
    finally:
        context.cleanup()


def build(scope):
    library = u.EditorAssetLibrary
    tools = u.AssetToolsHelpers.get_asset_tools()
    zap = material(scope, COMBAT_ZAP, 'M_CombatZapArc', 'T_CombatZapArc', ZAP_CODE, with_zap_controls=True)
    mote = material(scope, DODGE, 'M_DodgeTravelMote', 'T_DodgeTravelMote', MOTE_CODE)

    burst_path = f'{COMBAT_ZAP}/NS_CombatZapBurst'
    if library.does_asset_exist(burst_path):
        burst = library.load_asset(burst_path)
        assert library.get_metadata_tag(burst, 'ProjectJ.Authoring') == OWNER
    else:
        burst = scope.own(tools.create_asset('NS_CombatZapBurst', COMBAT_ZAP,
                                            u.NiagaraSystem, u.NiagaraSystemFactoryNew()))
        edit_system(burst, lambda context: add_sprite(context, 'ZapBurst', zap, .18, (36., 106.)))
        library.set_metadata_tag(burst, 'ProjectJ.Authoring', OWNER)
    assert len(burst.get_editor_property('emitter_handles')) == 1

    travel_path = f'{DODGE}/NS_SpellbladeDodgeTravelMotes'
    if library.does_asset_exist(travel_path):
        travel = library.load_asset(travel_path)
        assert library.get_metadata_tag(travel, 'ProjectJ.Authoring') == OWNER
    else:
        travel = scope.own(tools.create_asset('NS_SpellbladeDodgeTravelMotes', DODGE,
                                             u.NiagaraSystem, u.NiagaraSystemFactoryNew()))
        edit_system(travel, lambda context: add_sprite(context, 'WakeMotes', mote, .25, (17., 50.),
                                                       count=3, scatter=True))
        library.set_metadata_tag(travel, 'ProjectJ.Authoring', OWNER)
    assert len(travel.get_editor_property('emitter_handles')) == 1, travel
    return travel
