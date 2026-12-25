"""Author the Spellblade dodge profile and clear the retired montage cue."""

from pathlib import Path
import runpy

import unreal as u


FOLDER = '/Game/Effects/ProjectJ/Combat/Spellblade/Dodge'
OWNER = 'ProjectJ.Spellblade.DodgeWake.v1'
WAKE_MASK = '/Game/Effects/ProjectJ/Combat/Shared/Textures/T_SpellbladeDodgeWakeBreakup'
PRESSURE_MASK = f'{FOLDER}/T_SpellbladeDodgePressureRim'
WIND_MASK = f'{FOLDER}/T_SpellbladeDodgeWindGrain'
FLOW_MASK = f'{FOLDER}/T_SpellbladeDodgeEnergyFlow'
DISTORTION_MASK = f'{FOLDER}/T_SpellbladeDodgePressureDistortion'
PARTICLE_MASK = f'{FOLDER}/T_SpellbladeDodgeParticleMasks'
SMOKE_SHADER = '''
float age = max(0., WakeAge - WakeData.r);
float phase = WakeData.g;
float fromHead = HeadDistance - UV.x;
float distanceBehind = max(0., fromHead);
float tail = smoothstep(.6, 7., distanceBehind);
float fade = 1 - smoothstep(.18, .64, age);
float sideCoord = UV.y - .5;
// The wind texture runs vertically. Stretch it along the traveled distance.
float wind = Texture2DSample(Wind, WindSampler,
    float2(UV.y * 2.18 + phase * .49, UV.x * .059 - age * .24 + phase * .23)).r;
float flow = Texture2DSample(Flow, FlowSampler,
    float2(UV.x * .086 - age * .44 + phase * .37, UV.y * .87 + phase * .63)).r;
float wisps = Texture2DSample(Breakup, BreakupSampler,
    float2(UV.x * .082 + phase * .34 - age * .11, UV.y * 1.17 + phase * .61)).r;
float ageFade = smoothstep(.17, .59, age);
float edge = 1 - smoothstep(.11 + .06 * ageFade, .48, abs(sideCoord));
float middleSheet = saturate(1. - abs(phase - .5) * 2.);
float windDetail = smoothstep(.20, .83, wind);
float spread = .027 * ageFade + .036 * (windDetail - .5);
float lowerY = sideCoord - .23 - spread;
float upperY = sideCoord + .22 + spread;
float shoulders = .68 * exp2(-94. * lowerY * lowerY) + .92 * exp2(-101. * upperY * upperY);
float feather = 1 - max(tail, ageFade) * (1 - wisps) * .42;
// Keep a continuous opacity floor. Animated detail changes density inside the ribbons.
float core = exp2(-27. * sideCoord * sideCoord) * lerp(.25, .45, middleSheet);
float fringe = shoulders * lerp(.095, .46, windDetail) * feather * (1. - .66 * middleSheet);
// The front samples age in place when the dash stops. Dissolve the tip inward
// with a wider, rounded transition while the rest of the wake keeps its local fade.
float settle = smoothstep(.065, .39, age);
float trailLength = saturate(HeadDistance);
float tipStart = lerp(-.19, .40 * trailLength, settle);
float tipWidth = lerp(.30, lerp(.47, .73, trailLength), settle);
float corner = 4. * sideCoord * sideCoord * lerp(.12, .45, settle);
float layerOffset = (phase - .5) * .14 * settle;
float tip = smoothstep(tipStart, tipStart + tipWidth, fromHead - corner - layerOffset);
float opacity = (core + fringe) * edge * WakeData.b * fade * tip * lerp(1., .72, tail);
float3 ink = lerp(float3(.006, .005, .011), float3(.123, .105, .150),
                  (.10 + shoulders * .74) * windDetail * feather);
// Violet energy rides inside the center sheet. The gap between the two bands stays shaded.
float veinY = sideCoord - .09;
float echoY = sideCoord + .19;
float vein = exp2(-149. * veinY * veinY);
float echo = .31 * exp2(-189. * echoY * echoY);
float energy = (.42 + .56 * smoothstep(.12, .72, flow)) * (1 - smoothstep(.16, .49, age));
ink += float3(.252, .091, .336) * (vein + echo) * energy * middleSheet;
return float4(ink, min(.73, opacity * OwnerVisibility));
'''
PRESSURE_SHADER = '''
float t = saturate(StageAge / .108);
float timeMask = 1 - smoothstep(.028, .102, StageAge);
float noise = Texture2DSample(Cloud, CloudSampler, float2(UV.x * .47 - t * .24, UV.y * 2.36)).r;
float front = UV.x - lerp(.275, .13, t) + (noise - .5) * .038;
// Read the donor ring from inside to outside along the existing curved launch mesh.
float angle = (UV.y - .5) * .96;
float radius = clamp(.422 - front * 1.83, .15, .495);
float2 ringUV = .5 + float2(cos(angle), sin(angle)) * radius;
float ring = Texture2DSample(PressureRim, PressureRimSampler, ringUV).r;
float rim = pow(saturate(ring), 1.4) * exp2(-front * front * 176.);
float mist = exp2(-(front - .028) * (front - .028) * 176.);
float arc = smoothstep(.025, .245, UV.y) * (1 - smoothstep(.755, .975, UV.y));
float edge = smoothstep(.01, .102, UV.x);
float streak = smoothstep(.24, .77, noise + .15 * sin(UV.y * 82. + UV.x * 1.9));
float taper = smoothstep(0., .12, UV.y) * (1 - smoothstep(.88, 1., UV.y));
float skirt = smoothstep(.035, .15, front) * (1 - smoothstep(.39, .74, front))
    * lerp(.26, 1., streak) * lerp(.40, .92, arc) * taper;
float shock = (.85 * rim + .11 * mist) * arc * edge;
float vapor = .56 * skirt;
float alpha = min(.82, (shock + vapor) * timeMask * OwnerVisibility);
float3 edgeColor = lerp(float3(.16, .42, .80), float3(.72, 1.07, 1.43), rim * lerp(.70, 1., noise));
float3 soot = lerp(float3(.015, .014, .023), float3(.092, .083, .107), .54 * streak);
float3 color = (edgeColor * shock + float3(.12,.31,.83)*shock*shock + soot * vapor) / max(.002, shock + vapor);
// Bend the scene along the pressure front only. Zero is neutral in 2D Offset mode.
float2 warp = Texture2DSample(Distortion, DistortionSampler,
    float2(UV.x * 1.25 - t * .20, UV.y * 1.48)).rg * 2. - 1.;
float frontMask = exp2(-front * front * 230.) * arc * edge;
float nearCamera = smoothstep(110., 240., PixelDepthCm) * (1 - smoothstep(750., 1500., PixelDepthCm));
PressureOffset = warp * (.017 * frontMask * timeMask * nearCamera * OwnerVisibility);
return float4(color, alpha);
'''
WISP_SHADER = '''
float2 center = (UV - .5) * 2.;
float radius = dot(center, center);
float density = exp2(-3.7 * radius) * (1 - smoothstep(.56, 1., radius));
// Sample different parts of the grain while keeping the particle contour soft.
float2 phase = float2(Seed * 1.67 - Age * .15, Seed * 2.31 + Age * .12);
float grain = Texture2DSampleBias(Breakup, BreakupSampler, UV * .81 + phase, 1.5).r;
float fade = smoothstep(0., .23, Age) * (1 - smoothstep(.27, 1., Age));
float3 color = lerp(float3(.035, .029, .045), float3(.135, .084, .194), grain);
return float4(color, density * (.68 + .32 * grain) * fade * .27);
'''
WIND_PARTICLE_SHADER = '''
// Use the Wind sheet as density within a soft, velocity-aligned silhouette.
float life = saturate(Age);
float across = (UV.x - .5) * 2.;
float along = UV.y;
float shape = Texture2DSample(Mask, MaskSampler, float2(along, UV.x)).r;
float side = exp2(-2.9 * across * across) * (1 - smoothstep(.54, 1., abs(across)));
float tips = smoothstep(0., .30, along) * (1 - smoothstep(.61, 1., along));
float fade = smoothstep(0., .08, life) * (1 - smoothstep(.28, 1., life));
float distanceFade = 1 - smoothstep(1900., 4700., PixelDepthCm);
float strands = smoothstep(.10, .86, shape);
float3 color = lerp(float3(.023, .020, .032), float3(.264, .195, .47), strands);
return float4(color, side * tips * fade * distanceFade * (.25 + .38 * strands));
'''
MAGIC_PARTICLE_SHADER = '''
float life = saturate(Age);
float2 p = (UV - .5) * 2.;
float radius = dot(p, p);
float dust = Texture2DSample(Mask, MaskSampler, UV).g;
float flow = Texture2DSample(Flow, FlowSampler, UV * .63 - float2(.12 * life, 0.)).r;
float center = exp2(-6.8 * radius);
float halo = exp2(-2.0 * radius) * (1 - smoothstep(.50, 1., radius));
float fade = smoothstep(0., .09, life) * (1 - smoothstep(.26, 1., life));
float distanceFade = 1 - smoothstep(2100., 4900., PixelDepthCm);
float3 color = lerp(float3(.147, .044, .231), float3(.48, .78, 1.68), .66 * center + .22 * flow);
return float4(color, (center * .76 + halo * (.13 + .20 * dust)) * fade * distanceFade);
'''
ARRIVAL_SHADER = '''
float t = saturate(StageAge / .38);
float2 p = (UV - .5) * 2.;
float r = length(p);
float noise = Texture2DSample(Cloud, CloudSampler, UV * 1.05 - float2(t * .11, 0.)).r;
float front = lerp(.21, .83, 1 - pow(1 - t, 1.44));
float band = (r - front) + (noise - .5) * .082;
float core = exp2(-band * band * lerp(167., 47., t));
float dust = exp2(-(band + .12) * (band + .12) * 27.);
float fade = smoothstep(0., .026, StageAge) * (1 - smoothstep(.075, .38, StageAge));
float margin = 1 - smoothstep(.76, .99, r);
float3 color = lerp(float3(.035, .026, .047), float3(.46, .29, .86), core * lerp(.50, .91, noise));
return float4(color, min(.78, (core * .59 + dust * .24) * margin * fade * lerp(.55, 1., noise) * OwnerVisibility));
'''

def edit_particle_system(system, author):
    fx = u.FXConverterUtilitiesLibrary
    context = fx.create_system_conversion_context(system)
    assert context, system
    try:
        author(context)
        context.finalize()
    finally:
        context.cleanup()


def add_dodge_sprite(context, name, material, lifetime, size, *, duration, spacing=None,
                    count=None, velocity, cone=None, spread=None, probability=1.,
                    lifetime_min=None, size_min=None, align_velocity=True, max_step=None):
    fx = u.FXConverterUtilitiesLibrary
    stages = u.ScriptExecutionCategory
    emitter = context.add_empty_emitter(name)
    assert emitter, name
    emitter.set_local_space(False)
    emitter.set_sim_target(u.NiagaraSimTarget.CPU_SIM)

    def module(directory, kind, stage, version=None):
        source = fx.create_asset_data(f'/Niagara/Modules/{directory}/{kind}.{kind}')
        return emitter.find_or_add_module_script(kind, u.CreateScriptContextArgs(source, version or []), stage)

    def put(script, key, value):
        assert script.set_parameter(key, value), (name, key)

    def mode(enum, label):
        return fx.create_script_input_enum(f'/Niagara/Enums/{enum}.{enum}', label)

    state = module('Emitter', 'EmitterState', stages.EMITTER_UPDATE, [1, 0])
    put(state, 'Life Cycle Mode', mode('ENiagaraEmitterLifeCycleMode', 'Self'))
    put(state, 'Loop Behavior', mode('ENiagara_EmitterStateOptions', 'Once'))
    put(state, 'Inactive Response', mode('ENiagaraInactiveMode', 'Complete (Let Particles Finish then Kill Emitter)'))
    put(state, 'Loop Duration', fx.create_script_input_float(duration))
    if count is None:
        assert spacing and spacing >= 28.
        spawn = module('Emitter', 'SpawnPerUnit', stages.EMITTER_UPDATE)
        put(spawn, 'Spawn Spacing', fx.create_script_input_float(spacing))
        if max_step is not None:
            assert max_step > spacing
            assert spawn.set_parameter('Max Movement Threshold', fx.create_script_input_float(max_step), True, True)
        elif spread:
            # The dodge component updates this emitter only after accepting the path step.
            assert spawn.set_parameter('Max Movement Threshold', fx.create_script_input_float(0.), True, False)
        if probability < 1.:
            assert spawn.set_parameter('Spawn Probability', fx.create_script_input_float(probability), True, True)
    else:
        spawn = module('Emitter', 'SpawnBurst_Instantaneous', stages.EMITTER_UPDATE, [1, 1])
        put(spawn, 'Spawn Count', fx.create_script_input_int(count))
        put(spawn, 'Spawn Time', fx.create_script_input_float(0.))
    init = module('Spawn/Initialization/V2', 'InitializeParticle', stages.PARTICLE_SPAWN, [1, 0])
    if lifetime_min is None:
        put(init, 'Lifetime', fx.create_script_input_float(lifetime))
    else:
        put(init, 'Lifetime Mode', mode('ENiagara_LifetimeMode', 'Random'))
        put(init, 'Lifetime Min', fx.create_script_input_float(lifetime_min))
        put(init, 'Lifetime Max', fx.create_script_input_float(lifetime))
    if size_min is None:
        put(init, 'Sprite Size Mode', mode('ENiagara_SizeScaleMode', 'Non-Uniform'))
        assert init.set_parameter('Sprite Size', fx.create_script_input_vec2(u.Vector2D(*size)), True, True)
    else:
        put(init, 'Sprite Size Mode', mode('ENiagara_SizeScaleMode', 'Random Non-Uniform'))
        assert init.set_parameter('Sprite Size Min', fx.create_script_input_vec2(u.Vector2D(*size_min)), True, True)
        assert init.set_parameter('Sprite Size Max', fx.create_script_input_vec2(u.Vector2D(*size)), True, True)
    if spread:
        distribution = fx.create_script_context(u.CreateScriptContextArgs(fx.create_asset_data(
            '/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector.RandomRangeVector'), []))
        low, high = spread
        put(distribution, 'Minimum', fx.create_script_input_vector(u.Vector(*low)))
        put(distribution, 'Maximum', fx.create_script_input_vector(u.Vector(*high)))
        offset = fx.create_script_input_dynamic(distribution, u.NiagaraScriptInputType.VEC3)
        assert init.set_parameter('Position Offset', offset, True, True)
        put(init, 'Position Offset Coordinate Space', mode('ENiagaraCoordinateSpace', 'Local'))
    if cone:
        drift = module('Spawn/Velocity', 'AddVelocityInCone', stages.PARTICLE_SPAWN)
        put(drift, 'Cone Axis', fx.create_script_input_vector(u.Vector(*velocity)))
        put(drift, 'Cone Axis Coordinate Space', mode('ENiagaraCoordinateSpace', 'Local'))
        put(drift, 'Cone Angle', fx.create_script_input_float(cone[0]))
        put(drift, 'Velocity Strength', fx.create_script_input_float(cone[1]))
    else:
        drift = module('Spawn/Velocity', 'AddVelocity', stages.PARTICLE_SPAWN, [1, 2])
        put(drift, 'Velocity', fx.create_script_input_vector(u.Vector(*velocity)))
        put(drift, 'Rotation Coordinate Space', mode('ENiagaraCoordinateSpace', 'Local'))
    module('Update/Lifetime', 'ParticleState', stages.PARTICLE_UPDATE, [1, 1])
    module('Solvers', 'SolveForcesAndVelocity', stages.PARTICLE_UPDATE)
    renderer = u.NiagaraSpriteRendererProperties()
    renderer.set_editor_property('material', material)
    if align_velocity:
        renderer.set_editor_property('alignment', u.NiagaraSpriteAlignment.VELOCITY_ALIGNED)
    renderer.set_editor_property('sort_mode', u.NiagaraSortMode.VIEW_DEPTH)
    emitter.add_renderer(name, renderer)


def main():
    library = u.EditorAssetLibrary
    editor = u.MaterialEditingLibrary
    tools = u.AssetToolsHelpers.get_asset_tools()
    required_textures = (
        WAKE_MASK, PRESSURE_MASK, WIND_MASK, FLOW_MASK, DISTORTION_MASK, PARTICLE_MASK,
        f'{FOLDER}/T_DodgeTravelMote', '/Game/Effects/ProjectJ/Combat/Shared/Zap/T_CombatZapArc',
    )
    missing = [path for path in required_textures if not library.does_asset_exist(path)]
    if missing:
        raise RuntimeError('Dodge authoring needs prepared textures: ' + ', '.join(missing))
    save_tools = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))
    scope = save_tools['OwnedSaveScope']()
    dash = library.load_blueprint_class('/Game/GAs/Spellblade/GA_Spellblade_MovementDash')
    assert dash
    defaults = u.get_default_object(dash)
    montage = defaults.get_editor_property('montage')
    travel_end = defaults.get_editor_property('travel_end_position')
    assert isinstance(montage, u.AnimMontage) and .08 < travel_end < montage.get_play_length()
    style = library.load_asset('/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade')
    assert isinstance(style, u.Project_JCombatStyleDefinition)
    # Animation PostLoad can refresh editor metadata. The binding saves only the owned packages.
    load_dependencies = set(save_tools['dirty_packages']()) - {montage.get_outermost().get_name()}
    assert all(name.startswith('/Game/Anim_Assets/') for name in load_dependencies), load_dependencies

    def connect_inputs(shader, entries):
        inputs = []
        for key in entries:
            value = u.CustomInput()
            value.set_editor_property('input_name', key)
            inputs.append(value)
        shader.set_editor_property('inputs', inputs)
        for key, value in entries.items():
            assert editor.connect_material_expressions(value, '', shader, key), key

    def prepare_material(name, code):
        path = f'{FOLDER}/{name}'
        if library.does_asset_exist(path):
            asset = library.load_asset(path)
            assert library.get_metadata_tag(asset, 'ProjectJ.Authoring') == OWNER, path
            prefix = asset.get_path_name() + ':'
            codes = [node.get_editor_property('code') for node in u.ObjectIterator(u.MaterialExpressionCustom)
                     if node.get_path_name().startswith(prefix)]
            if code in codes:
                return asset, False
            scope.own(asset).modify()
            editor.delete_all_material_expressions(asset)
        else:
            asset = scope.own(tools.create_asset(name, FOLDER, u.Material, u.MaterialFactoryNew()))
            library.set_metadata_tag(asset, 'ProjectJ.Authoring', OWNER)
        asset.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        asset.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
        asset.set_editor_property('two_sided', True)
        return asset, True

    def node(asset, cls, x, y):
        return editor.create_material_expression(asset, cls, x, y)

    def texture(asset, path, y, *, linear_mask=False):
        tex = node(asset, u.MaterialExpressionTextureObject, -620, y)
        tex.set_editor_property('texture', u.load_asset(path))
        assert tex.get_editor_property('texture')
        if linear_mask:
            tex.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_MASKS)
        return tex

    def scalar(asset, name, y):
        parameter = node(asset, u.MaterialExpressionScalarParameter, -620, y)
        parameter.set_editor_property('parameter_name', name)
        if name == 'OwnerVisibility':
            parameter.set_editor_property('default_value', 1.)
        return parameter

    def custom(asset, code, output, entries, y=0):
        shader = node(asset, u.MaterialExpressionCustom, -60, y)
        shader.set_editor_property('code', code)
        shader.set_editor_property('output_type', output)
        connect_inputs(shader, entries)
        return shader

    def output_color(asset, shader, fade_cm=0.):
        rgb = node(asset, u.MaterialExpressionComponentMask, 325, -130)
        alpha = node(asset, u.MaterialExpressionComponentMask, 325, 65)
        for channel in ('r', 'g', 'b', 'a'):
            rgb.set_editor_property(channel, channel != 'a')
            alpha.set_editor_property(channel, channel == 'a')
        assert editor.connect_material_expressions(shader, '', rgb, '')
        assert editor.connect_material_expressions(shader, '', alpha, '')
        assert editor.connect_material_property(rgb, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
        if fade_cm:
            depth = node(asset, u.MaterialExpressionDepthFade, 550, 65)
            depth.set_editor_property('fade_distance_default', fade_cm)
            assert editor.connect_material_expressions(alpha, '', depth, '')
            alpha = depth
        assert editor.connect_material_property(alpha, '', u.MaterialProperty.MP_OPACITY)

    smoke, build_smoke = prepare_material('M_DodgeSoot', SMOKE_SHADER)
    if build_smoke:
        breakup = texture(smoke, WAKE_MASK, -200, linear_mask=True)
        wind = texture(smoke, WIND_MASK, -25, linear_mask=True)
        flow = texture(smoke, FLOW_MASK, 105, linear_mask=True)
        uv = node(smoke, u.MaterialExpressionTextureCoordinate, -620, -400)
        data = node(smoke, u.MaterialExpressionVertexColor, -620, 235)
        motion = dict(UV=uv, WakeData=data, WakeAge=scalar(smoke, 'WakeAge', 360),
                      HeadDistance=scalar(smoke, 'HeadDistance', 470))
        shader = custom(smoke, SMOKE_SHADER, u.CustomMaterialOutputType.CMOT_FLOAT4,
                        dict(**motion, Breakup=breakup, Wind=wind, Flow=flow,
                             OwnerVisibility=scalar(smoke, 'OwnerVisibility', 760)))
        output_color(smoke, shader, fade_cm=30.)
        smoke.set_editor_property('max_world_position_offset_displacement', 0.)
        editor.recompile_material(smoke)

    def stage_material(name, code, rim_mask=None):
        stage, build = prepare_material(name, code)
        if build:
            uv = node(stage, u.MaterialExpressionTextureCoordinate, -620, -400)
            cloud = texture(stage, '/Game/SlashTrail_SoftTofu/Resource/Texture/T_Cloud_Blur_M', -200)
            age = scalar(stage, 'StageAge', 25)
            inputs = dict(UV=uv, Cloud=cloud, StageAge=age, OwnerVisibility=scalar(stage, 'OwnerVisibility', 160))
            if rim_mask:
                inputs['PressureRim'] = texture(stage, rim_mask, -75, linear_mask=True)
                inputs['Distortion'] = texture(stage, DISTORTION_MASK, 280, linear_mask=True)
                inputs['PixelDepthCm'] = node(stage, u.MaterialExpressionPixelDepth, -620, 440)
            shader = custom(stage, code, u.CustomMaterialOutputType.CMOT_FLOAT4, inputs, -100)
            output_color(stage, shader)
            if rim_mask:
                offset = u.CustomOutput()
                offset.set_editor_property('output_name', 'PressureOffset')
                offset.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT2)
                shader.set_editor_property('additional_outputs', [offset])
                stage.set_editor_property('refraction_method', u.RefractionMode.RM_2D_OFFSET)
                assert editor.connect_material_property(shader, 'PressureOffset', u.MaterialProperty.MP_REFRACTION)
            else:
                stage.set_editor_property('refraction_method', u.RefractionMode.RM_NONE)
            editor.recompile_material(stage)
        return stage

    launch = stage_material('M_DodgeLaunchPressure', PRESSURE_SHADER, PRESSURE_MASK)
    arrival = stage_material('M_DodgeArrivalAura', ARRIVAL_SHADER)
    def particle_material(name, code, *, mask_name='Mask', flow=False):
        material, build = prepare_material(name, code)
        if build:
            editor.set_material_usage(material, u.MaterialUsage.MATUSAGE_NIAGARA_SPRITES)
            entries = dict(UV=node(material, u.MaterialExpressionTextureCoordinate, -620, -420),
                           Age=node(material, u.MaterialExpressionParticleRelativeTime, -620, 45))
            mask = WAKE_MASK if mask_name == 'Breakup' else PARTICLE_MASK
            entries[mask_name] = texture(material, mask, -190, linear_mask=True)
            if mask == PARTICLE_MASK:
                entries['PixelDepthCm'] = node(material, u.MaterialExpressionPixelDepth, -620, 150)
            else:
                entries['Seed'] = node(material, u.MaterialExpressionParticleRandom, -620, 150)
            if flow:
                entries['Flow'] = texture(material, FLOW_MASK, 250, linear_mask=True)
            shader = custom(material, code, u.CustomMaterialOutputType.CMOT_FLOAT4, entries)
            output_color(material, shader, fade_cm=17.)
            editor.recompile_material(material)
        return material

    wisp = particle_material('M_DodgeWakeWisp', WISP_SHADER, mask_name='Breakup')
    filament = particle_material('M_DodgeWindFilament', WIND_PARTICLE_SHADER)
    mote = particle_material('M_DodgeMagicMote', MAGIC_PARTICLE_SHADER, flow=True)

    def emitter_layout(system):
        return {str(info.emitter_name): tuple(info.used_renderer_materials) if info.is_enabled else ()
                for info in u.NiagaraFunctionLibrary.get_all_emitters(system)}

    def particle_system(name, renderers, author, *, legacy_emitters=()):
        path = f'{FOLDER}/{name}'
        if library.does_asset_exist(path):
            system = library.load_asset(path)
            assert isinstance(system, u.NiagaraSystem)
            assert library.get_metadata_tag(system, 'ProjectJ.Authoring') == OWNER, path
        else:
            system = scope.own(tools.create_asset(name, FOLDER, u.NiagaraSystem, u.NiagaraSystemFactoryNew()))
            library.set_metadata_tag(system, 'ProjectJ.Authoring', OWNER)
        expected = {emitter: (material,) for emitter, material in renderers.items()}
        actual = emitter_layout(system)
        if actual != expected:
            compatible = {emitter: expected[emitter] for emitter in legacy_emitters}
            if actual and actual != compatible:
                raise RuntimeError(f'{path} has an unexpected Niagara emitter layout: {actual}')
            scope.own(system).modify()
            edit_particle_system(system, lambda context: author(context, len(actual)))
            assert emitter_layout(system) == expected, path
        return system

    def build_travel(context, old_count):
        if old_count == 0:
            add_dodge_sprite(context, 'DarkWakeWisps', wisp, .47, (31., 135.), duration=.56,
                             spacing=114., velocity=(-116., 0., 35.))
        add_dodge_sprite(context, 'WindDrift', wisp, .43, (84., 105.), duration=.52,
                         spacing=44., velocity=(-.73, 0., .37), cone=(67., 181.),
                         spread=((-34., -38., -13.), (24., 38., 32.)),
                         probability=.87, lifetime_min=.29, size_min=(49., 58.), align_velocity=False)
        add_dodge_sprite(context, 'MagicDust', mote, .46, (16., 22.), duration=.53,
                         spacing=32., velocity=(-.58, 0., .46), cone=(74., 201.),
                         spread=((-29., -51., -21.), (23., 51., 38.)),
                         probability=.76, lifetime_min=.19, size_min=(7., 10.), align_velocity=False)

    wisps = particle_system('NS_SpellbladeDodgeWisps', dict(DarkWakeWisps=wisp, WindDrift=wisp, MagicDust=mote),
                            build_travel, legacy_emitters=('DarkWakeWisps',))
    gust = particle_system('NS_SpellbladeDodgeLaunchGust', dict(LaunchWind=filament), lambda context, _: add_dodge_sprite(
        context, 'LaunchWind', filament, .12, (31., 117.), duration=.13, count=11,
        velocity=(-.91, 0., .09), cone=(79., 948.)))
    settling = particle_system('NS_SpellbladeDodgeArrivalEmbers', dict(ArrivalDust=mote), lambda context, _: add_dodge_sprite(
        context, 'ArrivalDust', mote, .33, (13., 21.), duration=.35, count=8,
        velocity=(.23, 0., .65), cone=(118., 237.)))
    accents = runpy.run_path(str(Path(__file__).resolve().with_name('CombatZapAssets.py')))
    travel_accent = accents['build'](scope)
    profile_name = 'DA_SpellbladeDodgePresentation'
    profile_path = FOLDER + '/' + profile_name
    profile = library.load_asset(profile_path) if library.does_asset_exist(profile_path) else None
    if profile:
        assert isinstance(profile, u.Project_JDodgePresentationProfile)
        assert library.get_metadata_tag(profile, 'ProjectJ.Authoring') == OWNER
    else:
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class', u.Project_JDodgePresentationProfile)
        profile = scope.own(tools.create_asset(profile_name, FOLDER, u.Project_JDodgePresentationProfile, factory))
        library.set_metadata_tag(profile, 'ProjectJ.Authoring', OWNER)
    bindings = dict(launch_pressure=launch, launch_system=gust, wake=smoke, cinders=None,
                    travel_system=wisps, travel_detail_burst=travel_accent,
                    arrival_aura=arrival, arrival_system=settling,
                    plane=u.load_asset('/Engine/BasicShapes/Plane'))
    for field, value in bindings.items():
        assert value or field == 'cinders'
        if profile.get_editor_property(field) != value:
            scope.own(profile).modify()
            profile.set_editor_property(field, value)

    if style.get_editor_property('dodge_presentation') != profile:
        scope.own(style).modify()
        style.set_editor_property('dodge_presentation', profile)

    animation = u.AnimationLibrary
    if 'Dodge Wake' in [str(track) for track in animation.get_animation_notify_track_names(montage)]:
        scope.own(montage).modify()
        animation.remove_animation_notify_track(montage, 'Dodge Wake')
        assert 'Dodge Wake' not in [str(track) for track in animation.get_animation_notify_track_names(montage)]
    dirty = save_tools['dirty_packages']()
    assert set(dirty) <= set(scope.owned) | load_dependencies, sorted(set(dirty) - set(scope.owned))
    packages = sorted(set(dirty) & set(scope.owned))
    if packages:
        assert u.EditorLoadingAndSavingUtils.save_packages([dirty[name] for name in packages], True), packages
    u.log(f'DODGE_WAKE_AUTHORED montage={montage.get_path_name()} profile={profile.get_path_name()} '
          f'travel_end={travel_end:.3f} saved={packages}')


if __name__ == '__main__':
    main()
