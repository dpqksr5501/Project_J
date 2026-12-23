"""Standalone diagnostic only. The surface readback synchronizes tasks, so never use its timing for profiling.
Pass -GreatswordCape for the knight, otherwise Assassin. Use -UseFixedTimeStep -FPS=60 or
-CapeLow30 -UseFixedTimeStep -FPS=30. Add -CapeShots for screenshots. Inspect Saved/CapeCheck.
"""
import unreal as u, json, runpy, os
from pathlib import Path
r = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / 'CapeCheck'
r.mkdir(exist_ok=True)
options = u.SystemLibrary.get_command_line().split()
low = '-CapeLow30' in options
tag = ('gs' if '-GreatswordCape' in options else 'as') + ('Low30' if low else 'Normal60')
stride = 2 if low else 1
out = r / (tag + '.json')
os.environ['PROJECT_J_HUNT_PACK_REPORT'] = str(out)
os.environ['PROJECT_J_DIRECTED_MAP'] = '/Game/ThirdPerson/Lvl_ThirdPerson'
base = runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
report = base['report']
lib = u.Project_JPlayerLocomotionLibrary
import math

def sub(a, b):
    return [x - y for x, y in zip(a, b)]

def dot(a, b):
    return sum((x * y for x, y in zip(a, b)))

def norm(a):
    return [x / math.hypot(*a) for x in a]

def counts(p, pts):
    """Approximate torso in cm. Count sampled vertices, not unique surface crossings."""
    a = p['pelvis']
    z = norm(sub(p['spine_05'], a))
    x = norm(sub(p['upperarm_r'], p['upperarm_l']))
    f = norm([x[1] * z[2] - x[2] * z[1], x[2] * z[0] - x[0] * z[2], x[0] * z[1] - x[1] * z[0]])
    core = inside = 0
    for v in pts:
        u = sub(v, a)
        h = dot(u, z)
        if not -6 < h < 40:
            continue
        depth = dot(u, f)
        w = math.sqrt(max(0, dot(u, u) - h * h - depth * depth))
        if w * w + depth * depth < 64:
            core += 1
        if w * w / 225 + depth * depth / 121 < 1:
            inside += 1
    return (core, inside)

def sample(world, previous, pc, cleanup):

    def cmd(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def key(k, on):
        cmd('Input.' + ('+' if on else '-') + 'key ' + k)

    def wait(n):
        for _ in range(0, n, stride):
            yield
    gs = tag.startswith('gs')
    cls = u.load_asset('/Game/Character_BPs/' + ('GreatSword/BP_Greatsword' if gs else 'Assassin/BP_Assassin')).generated_class()
    eq = pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
    for item in list(eq.get_all_equipped_items()):
        eq.unequip_item(item)
    cleanup.append(prepare_open_floor(world, previous))
    tm = previous.get_actor_transform()
    previous.set_actor_hidden_in_game(True)
    previous.set_actor_enable_collision(False)
    game = u.get_default_object(u.GameplayStatics)
    a = game.call_method('BeginDeferredActorSpawnFromClass', (world, cls, tm, u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
    pawn = game.call_method('FinishSpawningActor', (a, tm))
    pc.possess(pawn)
    if gs:
        eq.equip_item(u.load_asset('/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip'))
    pc.set_control_rotation(u.Rotator(yaw=0, pitch=-14))
    cmd('r.MotionBlurQuality 0')
    yield from wait(165)
    body = pawn.get_mesh()
    parts = [x for x in pawn.get_components_by_class(u.SkeletalMeshComponent) if x.get_skeletal_mesh_asset()]
    report['parts'] = [x.get_skeletal_mesh_asset().get_name() for x in parts]
    cape = next((x for x in parts if 'Mantle' in x.get_skeletal_mesh_asset().get_name())) if gs else body

    def prop(obj, key):
        try:
            return json.loads(u.ToolsetLibrary.get_object_properties(obj, [key]))[key]
        except Exception:
            try:
                return str(obj.get_editor_property(key))
            except Exception:
                return 'unavailable'

    def getflags(obj, keys):
        return {k: prop(obj, k) for k in keys.split()}
    report['flags'] = getflags(cape, 'bDisableClothSimulation bCollideWithEnvironment bCollideWithAttachedChildren bForceCollisionUpdate bEnablePerPolyCollision bWaitForParallelClothTask')
    if gs:
        report['flags'].update(getflags(cape, 'bAllowClothQualityBudget bAllowDiscreteRemoteClothCollision bAllowClothExecutionBudget'))
    report['cvars'] = {n: u.SystemLibrary.get_console_variable_int_value(n) for n in ['sg.EffectsQuality', 'p.ClothPhysics', 'ProjectJ.ClothBudget.Enabled', 'ProjectJ.ClothBudget.LocalMaxIterations', 'ProjectJ.ClothBudget.MaxFullRemoteParts', 'ProjectJ.ClothBudget.ParkRemoteVariants', 'ProjectJ.ClothBudget.PauseOptInRemote', 'ProjectJ.AnimationQuality.SecondaryMotionBudget.Enabled', 'ProjectJ.AnimationQuality.SecondaryMotionBudget.MinDisableTier']}
    if not gs:
        report['post'] = getflags(body.get_post_process_instance(), 'bAllowSecondaryMotionBudget bEnableSecondaryMotion bEnableGarmentMotion')
    else:
        report['cloth'] = [getflags(a.get_editor_property('cloth_configs')['ChaosClothConfig'], 'bUseCCD bUseSelfCollisions bUseSelfCollisionSpheres bUseSelfIntersections bEnableLinearAccelerationClamping MaxLinearVelocity bEnableAngularVelocityClamping') for a in cape.get_skeletal_mesh_asset().get_editor_property('mesh_clothing_assets')]
    report['rows'] = []

    def record(label, i):
        data = json.loads(lib.inspect_skinned_mesh_surface(cape, 0, 'None' if gs else 'Cloth_11'))
        assert data.get('finite'), list(data)
        mon = body.get_anim_instance().get_current_active_montage()
        b = {n: body.get_socket_location(n).to_tuple() for n in ['pelvis', 'spine_02', 'spine_04', 'spine_05', 'neck_01', 'upperarm_l', 'upperarm_r', 'thigh_l', 'thigh_r', 'calf_l', 'calf_r']}
        assert data['surface_source'] == ('cloth_simulation' if gs else 'bone_skinning')
        pts = data['positions']
        assert pts
        core, inside = counts(b, pts)
        report['rows'].append(dict(label=label, i=i, speed=pawn.get_velocity().length(), montage=mon.get_name() if mon else '', points=len(pts), core=core, inside=inside))

    def case(label, keys, frames, hold):
        for k in keys:
            key(k, True)
        for i in range(0, frames, stride):
            if hold <= i < hold + stride:
                for k in reversed(keys):
                    key(k, False)
            if i % 4 == 0:
                record(label, i)
            if '-CapeShots' in options and i in (24, 48, 72):
                cmd('shot -nosuffix filename="' + (r / (tag + label + str(i) + '.png')).as_posix() + '"')
            yield
    yield from case('idle', [], 12, 0)
    yield from case('run', ['W', 'LeftShift'], 135, 90)
    yield from case('reverse', ['S'], 92, 48)
    if gs:
        if not pawn.is_combat_mode_active():
            base['local_inputs'](world).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'), u.Vector(1, 0, 0), [], [])
        yield from wait(180)
        yield from case('attack', ['LeftMouseButton'], 150, 3)
        yield from case('heave', ['LeftShift', 'RightMouseButton'], 182, 3)
        yield from case('rush', ['LeftShift', 'G'], 150, 3)
    else:
        # Stress the compatible skeleton without binding a Greatsword kit to Assassin.
        for label, clip in [('attack', 'G01'), ('heave', 'G64')]:
            montage = u.load_asset('/Game/Anim_Assets/Great_Sword/Animations/Sword/Montage/Arts/AM_GS_' + clip)
            assert body.get_anim_instance().montage_play(montage) > 0
            yield from case(label, [], 160, 0)
    rows = report['rows']
    expected = {'AM_GS_G01', 'AM_GS_G64'}
    if gs:
        expected.add('AM_GS_G08')
    disabled = ['bCollideWithEnvironment', 'bCollideWithAttachedChildren',
                'bForceCollisionUpdate', 'bEnablePerPolyCollision', 'bWaitForParallelClothTask']
    flags = report['flags']
    if gs:
        cloth, = report['cloth']
        budget = flags['bAllowClothQualityBudget'] is True
        mode = (cloth['bUseCCD'] is True and all(cloth[k] is False for k in
                ['bUseSelfCollisions', 'bUseSelfCollisionSpheres', 'bUseSelfIntersections']))
    else:
        budget = report['post']['bAllowSecondaryMotionBudget'] is True
        mode = report['post']['bEnableGarmentMotion'] is True
    report['checks'] = dict(
        attacks=expected <= {v['montage'] for v in rows},
        movement=max(v['speed'] for v in rows) > 600,
        core_clear=not any(v['core'] for v in rows),
        component_flags=all(flags[k] is False for k in disabled),
        budget=budget, mode=mode,
        quality=not low or report['cvars']['sg.EffectsQuality'] == 0)
    report['passed'] = all(report['checks'].values())

def run(world, previous, pc):
    quality = u.SystemLibrary.get_console_variable_int_value('sg.EffectsQuality')
    blur = u.SystemLibrary.get_console_variable_int_value('r.MotionBlurQuality')
    cleanup = []
    try:
        if low:
            u.SystemLibrary.execute_console_command(world, 'sg.EffectsQuality 0', pc)
        yield from sample(world, previous, pc, cleanup)
    finally:
        u.SystemLibrary.execute_console_command(world, 'r.MotionBlurQuality ' + str(blur), pc)
        if low:
            u.SystemLibrary.execute_console_command(world, 'sg.EffectsQuality ' + str(quality), pc)
        for key in ('W', 'S', 'LeftShift', 'G', 'LeftMouseButton', 'RightMouseButton'):
            u.SystemLibrary.execute_console_command(world, 'Input.-key ' + key, pc)
        for restore in cleanup:
            restore()
base['tick'].__globals__['run'] = run
