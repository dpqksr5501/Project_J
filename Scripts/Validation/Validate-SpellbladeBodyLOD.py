"""Read back the saved Spellblade body under deliberate LOD changes in D3D12 PIE."""
import json
import math
import os
from pathlib import Path
import sys
import time
import traceback

import unreal as u


project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).resolve()
sys.path.insert(0, str(project / 'Scripts/Validation'))
from PlayerLocomotionRegression import local_inputs, prepare_open_floor

output = Path(os.environ['PROJECT_J_BODY_LOD_REPORT']).resolve()
mode = int(os.environ.get('PROJECT_J_BODY_LOD_UAF_MODE', '3'))
assert mode in (0, 3)
assert output.is_relative_to(project / 'Saved/Validation') and not output.exists()
output.parent.mkdir(parents=True, exist_ok=True)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Lvl_ThirdPerson')
editor_world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
settings = u.load_object(None, '/Script/UnrealEd.Default__LevelEditorPlaySettings')
names = ('PlayNetMode', 'PlayNumberOfClients', 'RunUnderOneProcess', 'bLaunchSeparateServer')
original_settings = u.ToolsetLibrary.get_object_properties(settings, list(names))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(dict(
    PlayNetMode='PIE_Standalone', PlayNumberOfClients=1, RunUnderOneProcess=True, bLaunchSeparateServer=False)))
u.SystemLibrary.execute_console_command(editor_world, f'ProjectJ.Animation.UAFBlendStack {mode}')
actions = {name: u.load_asset('/Game/Input/Actions/IA_' + name) for name in ('Move', 'MoveIntent_Forward', 'ToggleCombat')}
assert all(actions.values())

report = {'passed': False, 'uaf_mode': mode, 'forced_fixture': True, 'samples': [], 'stages': {}}
start_wall = time.monotonic()
start_game = None
restore_floor = None
source = None
render_parts = {}
original_lods = []
captured = set()
sequence = None
duration = 14.
bones = ('pelvis', 'foot_l', 'foot_r', 'hand_r')


def finish(error=None):
    if error:
        report['error'] = error
    report['passed'] = error is None
    output.write_text(json.dumps(report, indent=2), encoding='utf-8')
    u.unregister_slate_post_tick_callback(handle)
    for mesh, forced in original_lods:
        mesh.set_forced_lod(forced)
    if restore_floor:
        restore_floor()
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings, original_settings)
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    if error:
        u.log_error('Body LOD regression failed: ' + str(output))
    else:
        u.log('Body LOD regression passed: ' + str(output))


def select_meshes(pawn):
    pose_source = pawn.get_source_mesh()
    assert isinstance(pose_source.get_anim_instance(), u.Project_JPlayerAnimInstance)
    meshes = {mesh.get_name(): mesh for mesh in pawn.get_components_by_class(u.SkeletalMeshComponent)}
    assert {'Body', 'Hand', 'Foot'} <= meshes.keys(), meshes.keys()
    parts = {name: meshes[name] for name in ('Body', 'Hand', 'Foot')}
    for mesh in parts.values():
        assert mesh.get_skeletal_mesh_asset() and mesh.get_num_lods() >= 1, mesh.get_name()
        assert mesh.get_editor_property('leader_pose_component') == pose_source, mesh.get_name()
        assert mesh.is_visible() and not mesh.get_editor_property('hidden_in_game'), mesh.get_name()
    return pose_source, parts


def check():
    for stage, level in enumerate(sequence):
        frames = [s for s in report['samples'] if s['stage'] == stage]
        route = [s['socket'] for i, s in enumerate(frames) if not i or frames[i - 1]['socket'] != s['socket']]
        assert route == ['weapon_stow_r', 'hand_r', 'weapon_stow_r'], (stage, route)
        assert len({s['weapon'] for s in frames}) == 1, (stage, 'Weapon was replaced')
        metrics = {}
        for pose, lo, hi in [('stowed', 1.6, 2.9), ('drawn', 6.1, 7.4), ('restowed', 11.3, 12.6)]:
            samples = [s for s in frames if lo <= s['t'] <= hi]
            assert len(samples) >= 20, (stage, 'insufficient settled samples', len(samples))
            assert all(s['source_lod'] == min(level, source.get_num_lods() - 1) for s in samples), (stage, 'source LOD did not settle')
            for part_name, mesh in render_parts.items():
                lod = min(level, mesh.get_num_lods() - 1)
                assert all(s['parts'][part_name] == [lod, True] for s in samples), (stage, part_name, lod, 'rendered part LOD did not settle')
            distance = math.dist(samples[0]['pawn_cm'], samples[-1]['pawn_cm'])
            stride = max(s['foot_span_cm'] for s in samples) - min(s['foot_span_cm'] for s in samples)
            socket_error = max(s['grip_error_cm' if pose == 'drawn' else 'weapon_mount_error_cm'] for s in samples)
            assert distance > 80. and stride > 3. and socket_error < 1., (stage, pose, distance, stride, socket_error)
            metrics[pose] = dict(samples=len(samples), travel_cm=distance, foot_span_range_cm=stride, max_error_cm=socket_error)
        report['stages'][str(stage)] = dict(body_lod=level, poses=metrics)


def tick(_):
    global start_game, restore_floor, source, render_parts, sequence
    try:
        assert time.monotonic() - start_wall < 180., 'Timed out waiting for rendered body LOD samples'
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds) != 1:
            return
        world = worlds[0]
        pawn = u.GameplayStatics.get_player_pawn(world, 0)
        now = u.GameplayStatics.get_time_seconds(world)
        if not pawn or now < 2.:
            return
        if start_game is None:
            assert 'Spellblade' in pawn.get_class().get_name(), pawn.get_class().get_name()
            source, render_parts = select_meshes(pawn)
            assert render_parts['Body'].get_num_lods() >= 2, 'The saved render body has no lower LOD'
            sequence = [0, *range(1, min(3, render_parts['Body'].get_num_lods())), 0]
            meshes = (source, *render_parts.values())
            original_lods.extend((mesh, mesh.get_forced_lod()) for mesh in meshes)
            restore_floor = prepare_open_floor(world, pawn)
            report['source'] = dict(component=source.get_name(), asset=source.get_skeletal_mesh_asset().get_name(), lods=source.get_num_lods())
            report['parts'] = {name: dict(asset=mesh.get_skeletal_mesh_asset().get_name(), lods=mesh.get_num_lods())
                               for name, mesh in render_parts.items()}
            start_game = now + 1.5
        elapsed = now - start_game
        if elapsed < 0.:
            return
        stage = int(elapsed / duration)
        if stage == len(sequence):
            check()
            finish()
            return
        t = elapsed - stage * duration
        level = sequence[stage]
        for mesh, _ in original_lods:
            forced = min(level + 1, mesh.get_num_lods())
            if mesh.get_forced_lod() != forced:
                mesh.set_forced_lod(forced)
        inputs = local_inputs(world)
        move = float(.8 <= t < 3. or 5.3 <= t < 7.7 or 10.6 <= t < 12.9)
        toggle = float(3.7 <= t < 3.82 or 8.8 <= t < 8.92)
        inputs.inject_input_vector_for_action(actions['Move'], u.Vector(0., move, 0.), [], [])
        inputs.inject_input_vector_for_action(actions['MoveIntent_Forward'], u.Vector(move, 0., 0.), [], [])
        inputs.inject_input_vector_for_action(actions['ToggleCombat'], u.Vector(toggle, 0., 0.), [], [])
        if t < 1.:
            return
        pose = {}
        for bone in bones:
            part = render_parts['Foot' if bone.startswith('foot') else 'Hand' if bone.startswith('hand') else 'Body']
            assert part.does_socket_exist(bone), (part.get_name(), bone)
            pose[bone] = part.get_socket_transform(bone, u.RelativeTransformSpace.RTS_COMPONENT).translation.to_tuple()
            assert all(math.isfinite(v) for v in pose[bone]), (bone, pose[bone])
        span = math.dist(pose['foot_l'], pose['foot_r'])
        mount = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent).get_spawned_weapon()
        assert mount, 'Expected the saved Spellblade weapon'
        root = mount.root_component
        socket = root.get_attach_socket_name()
        parent = root.get_attach_parent()
        assert parent and str(socket) in ('weapon_stow_r', 'hand_r') and parent.does_socket_exist(socket), (parent, socket)
        mount_error = math.dist(mount.get_actor_location().to_tuple(), parent.get_socket_location(socket).to_tuple())
        sample = dict(stage=stage, t=t, source_lod=source.get_predicted_lod_level(), socket=str(socket), weapon=mount.get_name(),
            parts={name: [mesh.get_predicted_lod_level(), mesh.was_recently_rendered(.25)] for name, mesh in render_parts.items()},
            pawn_cm=pawn.get_actor_location().to_tuple(), bones_component_cm=pose, foot_span_cm=span,
            weapon_mount_error_cm=mount_error)
        if str(socket) == 'hand_r':
            blade = next(mesh for mesh in mount.get_visual_meshes() if mesh.component_has_tag('Blade'))
            assert blade.does_socket_exist('WeaponGrip_R_Aligned') and parent.does_socket_exist('PalmGrip_R')
            sample['grip_error_cm'] = math.dist(blade.get_socket_location('WeaponGrip_R_Aligned').to_tuple(),
                                                parent.get_socket_location('PalmGrip_R').to_tuple())
        report['samples'].append(sample)
        if t >= 6.8 and stage not in captured:
            captured.add(stage)
            image = output.with_name(f'{output.stem}_{stage}_LOD{level}_Drawn.png')
            u.SystemLibrary.execute_console_command(world, f'shot -nosuffix filename="{image.as_posix()}"')
    except Exception:
        finish(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
