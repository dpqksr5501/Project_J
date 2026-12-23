"""Standalone PIE body check. Run with -ExecutePythonScript, -RenderOffscreen,
-UseFixedTimeStep -FPS=60. Review Saved/AssassinTest/play.json and captures.
Pose changes alone cannot establish grip fit, cloth clearance or frame pacing.
"""
import json, math, os, re, runpy
import unreal as u
from pathlib import Path
root = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / 'AssassinTest'
root.mkdir(parents=True, exist_ok=True)
os.environ['PROJECT_J_HUNT_PACK_REPORT'] = str(root / 'play.json')
os.environ['PROJECT_J_DIRECTED_MAP'] = '/Game/ThirdPerson/Lvl_ThirdPerson'
mesh = u.load_asset('/Game/Characters/Assassin/Meshes/SK_Assassin_Leader')
assert all((s.material_interface for s in mesh.materials))
assert len(mesh.get_editor_property('morph_targets')) == 51
api = u.AnimPoseExtensions
ref = api.get_reference_pose(u.load_asset('/Game/Characters/Mannequins/Meshes/SK_Mannequin'))
mod = u.SkeletonModifier()
assert mod.set_skeletal_mesh(mesh)
target = list(map(str, mod.get_all_bone_names()))
assert len(target) == 205
ref_names = list(map(str, api.get_bone_names(ref)))
assert len(ref_names) == 161 and set(ref_names) <= set(target)
for n in ref_names:
    expected = api.get_bone_pose(ref, n, u.AnimPoseSpaces.LOCAL)
    actual = mod.get_bone_transform(n, False)
    assert math.dist(actual.translation.to_tuple(), expected.translation.to_tuple()) < 0.01, n
    assert abs(sum((x * y for x, y in zip(actual.rotation.to_tuple(), expected.rotation.to_tuple())))) > 0.99999, n
    assert math.dist(actual.scale3d.to_tuple(), expected.scale3d.to_tuple()) < 0.001, n
postasset = u.load_asset('/Game/Characters/Assassin/Animation/ABP_Assassin_Body')
contact = u.load_asset('/Game/Animation_Logic/IK/IK_Player_Contact')
assert u.Project_JPlayerLocomotionLibrary.bind_direct_body_contact_ik(postasset, contact, mesh, False)
proof = json.loads(u.Project_JPlayerLocomotionLibrary.inspect_secondary_motion_asset(postasset, mesh, ['root', 'pelvis', 'head', 'foot_l', 'foot_r', 'hand_l', 'hand_r']))
assert proof['accessory_only_proof'] and (not proof['errors']) and (proof['compiled_rigid_nodes'] == 2)
(root / 'reload.json').write_text(json.dumps(proof, indent=2))

# Reuse the existing single-client fixture and its settings restoration.
assassin_class = u.EditorAssetLibrary.load_blueprint_class('/Game/Character_BPs/Assassin/BP_Assassin')
assert assassin_class and u.get_default_object(assassin_class).get_editor_property('mesh').get_skeletal_mesh_asset() == mesh
base = runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import evaluated_body, prepare_open_floor
report = base['report']
report.pop('attacks', None)
report.pop('buffs', None)

def run(world, previous, pc):
    # The fixture's PlayerState retains the original class's weapon across possession.
    equipment = pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
    for item in list(equipment.get_all_equipped_items()):
        equipment.unequip_item(item)
    assert not equipment.get_all_equipped_items()
    restore = prepare_open_floor(world, previous)
    transform = previous.get_actor_transform()
    previous.set_actor_hidden_in_game(True)
    previous.set_actor_enable_collision(False)
    game = u.get_default_object(u.GameplayStatics)
    actor = game.call_method('BeginDeferredActorSpawnFromClass', (world, assassin_class, transform, u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
    pawn = game.call_method('FinishSpawningActor', (actor, transform))
    pc.possess(pawn)
    yield
    assert u.GameplayStatics.get_player_pawn(world, 0) == pawn
    report['pawn_class'] = pawn.get_class().get_path_name()
    body = evaluated_body(pawn)
    assert body.get_skeletal_mesh_asset() == mesh
    for _ in range(60):
        yield
    assert body.get_skeletal_mesh_asset() == mesh
    anim = body.get_anim_instance()
    post = body.get_post_process_instance()
    report.update(anim=anim.get_class().get_name(), post=post.get_class().get_name() if post else '', rows=[])
    inputs = base['local_inputs'](world)
    actions = {n: u.load_asset('/Game/Input/Actions/IA_' + n) for n in ['Move', 'Jump', 'MoveIntent_Forward', 'MoveIntent_Backward', 'MoveIntent_Right']}

    def command(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def shot(tag):
        command('shot -nosuffix filename="' + (root / (tag + '.png')).as_posix() + '"')
    space = u.RelativeTransformSpace.RTS_COMPONENT
    bones = ['root', 'pelvis', 'hand_r', 'hand_l', 'foot_l', 'foot_r', 'index_03_r', 'thumb_03_l', 'cape_c_06', 'Hair3_r', 'spine_05', 'head']
    assert all((body.get_bone_index(b) >= 0 for b in bones))
    try:
        command('r.MotionBlurQuality 0')
        for case, frames, x, y in [('idle', 60, 0, 0), ('forward', 105, 0, 1), ('reverse', 80, 0, -1), ('right', 70, 1, 0), ('jump', 110, 0, 1), ('stop', 90, 0, 0)]:
            for i in range(frames):
                for k, a in actions.items():
                    value = u.Vector(x, y, 0) if k == 'Move' else u.Vector(float({'Jump': case == 'jump' and i < 4, 'MoveIntent_Forward': y > 0, 'MoveIntent_Backward': y < 0, 'MoveIntent_Right': x > 0}[k]), 0, 0)
                    inputs.inject_input_vector_for_action(a, value, [], [])
                if i == 35:
                    shot(case)
                yield
                assert body.get_skeletal_mesh_asset() == mesh
                row = dict(case=case, v=pawn.get_velocity().to_tuple(), invalid=bool(anim.get_editor_property('PlayerNoValidAnim')), stack=anim.inspect_foundation_playback()[:420])
                for b in bones:
                    t = body.get_socket_transform(b, space)
                    row[b] = [*t.translation.to_tuple(), *t.rotation.to_tuple()]
                    assert all(map(math.isfinite, row[b]))
                report['rows'].append(row)
        # Forced indices start at one, while predicted render LODs start at zero.
        for lod in (1, 2, 3, 4, 1):
            body.set_forced_lod(lod)
            for _ in range(16):
                yield
            report.setdefault('lods', []).append(body.get_predicted_lod_level())
            shot('lod' + str(lod))
        game = u.get_default_object(u.GameplayStatics)

        def camera(pos, delta):
            eye = pos + delta
            tm = u.Transform(location=eye, rotation=u.MathLibrary.find_look_at_rotation(eye, pos))
            a = game.call_method('BeginDeferredActorSpawnFromClass', (world, u.CameraActor.static_class(), tm, u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
            cam = game.call_method('FinishSpawningActor', (a, tm))
            pc.set_view_target_with_blend(cam, 0.0)
        fwd = body.get_right_vector()
        side = body.get_forward_vector()
        for key, bone, dx, dy, dz in [('front', 'pelvis', 210, 35, 0), ('fingers', 'hand_r', 32, -35, -4), ('face', 'head', 53, 0, 5)]:
            pos = body.get_socket_location(bone)
            camera(pos + u.Vector(0, 0, dz), fwd * dx + side * dy)
            for _ in range(32):
                yield
            shot(key)
            for _ in range(4):
                yield
        body.set_morph_target('eyeBlinkLeft', 1.0)
        body.set_morph_target('eyeBlinkRight', 1.0)
        for _ in range(8):
            yield
        shot('blink')
        for _ in range(8):
            yield
        body.set_forced_lod(2)
        for _ in range(16):
            yield
        shot('blink-lod1')
        for _ in range(6):
            yield
        report['blink'] = body.get_morph_target('eyeBlinkLeft')
        rows = report['rows']
        clips = sorted({asset.split('.')[-1] for row in rows for asset in re.findall(' Asset=(\\S+)', row['stack']) if asset != 'None'})
        report['clips'] = clips

        def span(child, parent):
            distances = [math.dist(row[child][:3], row[parent][:3]) for row in rows]
            return max(distances) - min(distances)
        report['checks'] = dict(
            master=report['anim'] == 'ABP_Player_Master_C',
            post=report['post'] == 'ABP_Assassin_Body_C',
            selection=not any((r['invalid'] for r in rows)),
            motion=len(clips) > 1 and max((r['v'][2] for r in rows)) > 50,
            lod=report['lods'] == [0, 1, 2, 3, 0],
            blink=report['blink'] == 1.0,
            fingers=span('index_03_r', 'hand_r') > 0.1 and span('thumb_03_l', 'hand_l') > 0.1,
            cape=span('cape_c_06', 'spine_05') > 1)
        report['passed'] = all(report['checks'].values())
    finally:
        restore()
base['tick'].__globals__['run'] = run
