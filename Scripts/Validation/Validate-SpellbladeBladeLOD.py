"""Exercise the saved Spellblade on a rendered PIE floor at three camera ranges."""
import json
import math
import os
from pathlib import Path
import re
import sys
import time
import traceback

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from PlayerLocomotionRegression import local_inputs, prepare_open_floor, starting_weapon_ready

report_path = Path(os.environ['PROJECT_J_BLADE_LOD_REPORT']).resolve()
log_path = Path(os.environ['PROJECT_J_BLADE_LOD_LOG']).resolve()
assert report_path.is_relative_to(Path(__file__).resolve().parents[2] / 'Saved/Validation')
assert not report_path.exists(), report_path
assert log_path.is_file(), log_path
report_path.parent.mkdir(parents=True, exist_ok=True)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Lvl_ThirdPerson')
actions = {name: u.load_asset('/Game/Input/Actions/IA_' + name)
           for name in ('Move', 'MoveIntent_Forward', 'ToggleCombat')}
assert all(actions.values()), actions

# Near, middle, far, and return near. Ranges are camera arm requests in cm.
ranges = (240., 650., 1850., 240.)
duration = 14.
report = {'passed': False, 'samples': [], 'observations': {}}
started = time.monotonic()
scenario_started = None
restore_floor = None
camera_arm = None
original_camera = None
captures = set()


def console(world, command):
    u.SystemLibrary.execute_console_command(world, command)


def set_camera(prop, value):
    # Camera distance is test input on the running PIE actor. Editor change
    # notifications can re-register the pawn's components and recreate its cloth.
    camera_arm.set_editor_property(prop, value, notify_mode=u.PropertyAccessChangeNotifyMode.NEVER)


def finish(error=None):
    if error:
        report['error'] = error
    if original_camera:
        for prop, value in original_camera.items():
            set_camera(prop, value)
    if restore_floor:
        restore_floor()
    report_path.write_text(json.dumps(report, indent=2), encoding='utf-8')
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def record(world, pawn, stage, t):
    presentation = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
    weapon = presentation.get_spawned_weapon() if presentation else None
    assert weapon, 'The production Spellblade weapon did not spawn'
    root = weapon.root_component
    parent = root.get_attach_parent()
    slot = root.get_attach_socket_name()
    assert parent and parent.does_socket_exist(slot), (parent, slot)
    visuals = weapon.get_visual_meshes()
    assert len(visuals) == 2, visuals
    blade = next(mesh for mesh in visuals if mesh.component_has_tag('Blade'))
    asset = blade.get_skeletal_mesh_asset().get_name()
    drawn = asset == 'SK_Spellblade_longblade'
    assert drawn or asset == 'SK_Spellblade_longblade_in', asset
    assert str(slot) == ('hand_r' if drawn else 'weapon_stow_r'), (asset, slot)
    body = pawn.get_actor_location()
    blade_center = blade.get_world_location()
    camera = u.GameplayStatics.get_player_camera_manager(world, 0).get_camera_location()
    root_pos = weapon.get_actor_location()
    montage = pawn.get_current_montage()
    sample = {
        'stage': stage, 't': round(t, 4), 'weapon': weapon.get_name(), 'blade': blade.get_name(),
        'asset': asset, 'mount': str(slot), 'body': body.to_tuple(),
        'camera_distance_cm': math.dist(camera.to_tuple(), blade_center.to_tuple()),
        'root_position': root_pos.to_tuple(), 'relative': root.get_editor_property('relative_location').to_tuple(),
        'montage': montage.get_name() if montage else None,
        'mount_error_cm': math.dist(root_pos.to_tuple(), parent.get_socket_location(slot).to_tuple()),
    }
    if drawn:
        assert blade.does_socket_exist('WeaponGrip_R_Aligned') and parent.does_socket_exist('PalmGrip_R')
        sample['grip_error_cm'] = math.dist(blade.get_socket_location('WeaponGrip_R_Aligned').to_tuple(),
                                             parent.get_socket_location('PalmGrip_R').to_tuple())
    report['samples'].append(sample)
    return sample


def validate():
    for stage in range(len(ranges)):
        frames = [s for s in report['samples'] if s['stage'] == stage]
        assert len(frames) >= 120, (stage, len(frames))
        assert len({(s['weapon'], s['blade']) for s in frames}) == 1, (stage, 'Weapon or part respawned')
        route = [s['mount'] for i, s in enumerate(frames) if not i or frames[i - 1]['mount'] != s['mount']]
        assert route == ['weapon_stow_r', 'hand_r', 'weapon_stow_r'], (stage, route)
        assert {'AM_Spellblade_Longblade_Draw', 'AM_Spellblade_Longblade_Sheathe'} <= {s['montage'] for s in frames}
        for phase, lo, hi in [('back', 1.6, 2.9), ('hand', 6.1, 7.4), ('reback', 11.3, 12.6)]:
            frames_in_phase = [s for s in frames if lo <= s['t'] <= hi]
            moving = math.dist(frames_in_phase[0]['body'], frames_in_phase[-1]['body'])
            assert moving > 150., (stage, phase, moving)
            error_key = 'grip_error_cm' if phase == 'hand' else 'mount_error_cm'
            assert max(s[error_key] for s in frames_in_phase) < 1., (stage, phase, max(s[error_key] for s in frames_in_phase))
    assert len({(s['weapon'], s['blade']) for s in report['samples']}) == 1
    assert len(report['observations']) == 12, report['observations']
    expected_lods = (0, 1, 2, 0)
    observation = re.compile(r'WeaponLODSample id=(\w+) owner=\S+ mesh=(\w+) lod=(\d+) forced=(\d+) rendered=(\d+)')
    seen = set()
    with log_path.open(encoding='utf-8', errors='replace') as log:
        for line in log:
            sample = observation.search(line)
            if not sample:
                continue
            key, mesh, lod, forced, rendered = sample.groups()
            assert key not in seen and key in report['observations'], key
            result = report['observations'][key]
            assert mesh == result['asset'] and (int(lod), int(forced), int(rendered)) == (expected_lods[result['stage']], 0, 1), sample.groups()
            result['rendered_lod'] = int(lod)
            seen.add(key)
    assert seen == set(report['observations']), ('Missing engine LOD samples', seen)


def tick(_dt):
    global scenario_started, restore_floor, camera_arm, original_camera
    try:
        assert time.monotonic() - started < 180, 'Timed out waiting for rendered PIE'
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds) != 1:
            return
        world = worlds[0]
        controller = u.GameplayStatics.get_player_controller(world, 0)
        pawn = u.GameplayStatics.get_player_pawn(world, 0)
        if not pawn or not controller:
            return
        now = u.GameplayStatics.get_time_seconds(world)
        if not restore_floor:
            if now < 2.:
                return
            assert 'Spellblade' in pawn.get_class().get_name(), pawn.get_class().get_name()
            if not starting_weapon_ready(pawn, now, 'WeaponGroundProbe_Tip'):
                return
            report['weapon_ready_seconds'] = now
            restore_floor = prepare_open_floor(world, pawn)
            camera_arm = pawn.get_component_by_class(u.SpringArmComponent)
            assert camera_arm
            original_camera = {p: camera_arm.get_editor_property(p) for p in ('target_arm_length', 'do_collision_test')}
            set_camera('do_collision_test', False)
            controller.set_control_rotation(u.Rotator(pitch=-10., yaw=24., roll=0.))
            scenario_started = now + 2.0
        elapsed = now - scenario_started
        if elapsed < 0.:
            set_camera('target_arm_length', ranges[0])
            return
        stage = int(elapsed / duration)
        if stage == len(ranges):
            validate()
            report['passed'] = True
            finish()
            return
        t = elapsed - stage * duration
        set_camera('target_arm_length', ranges[stage])
        subsystem = local_inputs(world)
        move = float(.8 <= t < 3. or 5.3 <= t < 7.7 or 10.6 <= t < 12.9)
        toggle = float(3.7 <= t < 3.82 or 8.8 <= t < 8.92)
        for name, val in [('Move', u.Vector(0., move, 0.)), ('MoveIntent_Forward', u.Vector(move, 0., 0.)),
                          ('ToggleCombat', u.Vector(toggle, 0., 0.))]:
            subsystem.inject_input_vector_for_action(actions[name], val, [], [])
        sample = record(world, pawn, stage, t)
        for phase, check_at in [('back', 2.2), ('hand', 6.8), ('reback', 12.)]:
            key = f'{stage}_{phase}'
            if t >= check_at and key not in captures:
                captures.add(key)
                report['observations'][key] = sample
                console(world, f'ProjectJ.WeaponLOD.Dump {key}')
        for phase, capture_at in [('back', 3.5), ('hand', 8.6)]:
            key = f'{stage}_{phase}_still'
            if stage < 3 and t >= capture_at and key not in captures:
                captures.add(key)
                image = report_path.with_name(f'{report_path.stem}_{key}.png')
                console(world, f'shot -nosuffix filename="{image.as_posix()}"')
    except Exception:
        finish(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
