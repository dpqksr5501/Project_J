"""Render the same replicated resident from two independently moving observer cameras."""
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
from PlayerLocomotionRegression import prepare_open_floor

output = Path(os.environ['PROJECT_J_AMBIENT_PIE_REPORT']).resolve()
log_path = Path(os.environ['PROJECT_J_AMBIENT_PIE_LOG']).resolve()
assert output.is_relative_to(Path(__file__).resolve().parents[2] / 'Saved/Validation') and not output.exists()
output.parent.mkdir(parents=True, exist_ok=True)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Lvl_ThirdPerson')
settings = u.load_object(None, '/Script/UnrealEd.Default__LevelEditorPlaySettings')
settings_keys = ['PlayNetMode', 'PlayNumberOfClients', 'RunUnderOneProcess', 'bLaunchSeparateServer']
before = u.ToolsetLibrary.get_object_properties(settings, settings_keys)
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(dict(
    PlayNetMode='PIE_ListenServer', PlayNumberOfClients=2, RunUnderOneProcess=True, bLaunchSeparateServer=False)))

report = {'passed': False, 'samples': [], 'probes': {}}
backend = int(os.environ.get('PROJECT_J_AMBIENT_PIE_BACKEND', '1'))
report['backend'] = ('Original', 'MassCharacters', 'UAFMass')[backend]
check_material = backend == 1 and os.environ.get('PROJECT_J_AMBIENT_PIE_CHECK_MATERIAL') == '1'
uaf_type = u.load_class(None, '/Script/UAF.UAFComponent') if backend == 2 else None
assert backend != 2 or uaf_type
restores = []
started = time.monotonic()
epoch = None
host_npc = None
witness_name = None
last_probe = -1
last_camera = -1.
shots = []
material_step = 0
original_material = None


def command(world, pc, cmd):
    u.SystemLibrary.execute_console_command(world, cmd, pc)


def finish(error=None):
    if error:
        report['error'] = error
    output.write_text(json.dumps(report, indent=2), encoding='utf-8')
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    assert u.ToolsetLibrary.set_object_properties(settings, before)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def verify():
    assert len(report['samples']) > 100, 'Insufficient PIE samples'
    observed = {}
    marker = None
    record = re.compile(r'AmbientCrowd (?:probe=(\w+) )?world=(\S+) npc=(\S+) instance=(\d+) rendered=(\d+) swaps=(\d+) velocity=([0-9.]+) pos_delta=([0-9.]+) phase_delta=([0-9.]+)(?: uaf_inputs=(\d+) uaf_speed=([0-9.]+))?')
    with log_path.open(encoding='utf-8', errors='replace') as log:
        for line in log:
            tag = re.search(r'ProjectJ\.NPC\.AmbientCrowd\.Dump (\w+)', line)
            if tag:
                marker = tag[1]
            match = record.search(line)
            if not match:
                continue
            probe, world, name, instances, rendered, swaps, speed, dist, phase, uaf_inputs, uaf_speed = match.groups()
            key = probe or marker
            if key not in report['probes']:
                continue
            expected = report['probes'][key]
            if world not in (expected['world'], expected['world_name']) or name != expected['npc']:
                continue
            observed[key] = dict(instanced=int(instances), rendered=int(rendered), swaps=int(swaps),
                                    speed=float(speed), mount_delta_cm=float(dist), phase_delta=float(phase),
                                    uaf_input_frames=int(uaf_inputs or 0), uaf_speed=float(uaf_speed or 0.))
    assert set(observed) == set(report['probes']), (observed, report['probes'])
    report['results'] = observed
    for key, expected in report['probes'].items():
        sample = observed[key]
        assert sample['instanced'] == expected['far'], (key, sample, expected)
        if expected['far']:
            assert sample['rendered'] == 1, (key, sample)
        if expected['far'] == 2:
            assert sample['uaf_input_frames'] > 0, (key, 'No evaluated UAFMass trajectory data', sample)
        if backend and int(key[1]) > 0 and not expected['far']:
            assert sample['swaps'] >= 2, (key, sample)
            if backend == 1:
                assert sample['mount_delta_cm'] < 75. and sample['phase_delta'] < .001, (key, sample)
    movement = {}
    report['movement'] = movement
    failures = []
    for index, side in enumerate(('host', 'client')):
        samples = report['samples']
        positions = [s[side]['position'] for s in samples]
        max_step = max(math.dist(a, b) for a, b in zip(positions, positions[1:]))
        # Capture readbacks happen after 2.3 seconds in each stage. Check the
        # approaches independently so a queued network update after a capture is not
        # mistaken for a presentation handoff.
        handoffs = [(a, b) for a, b in zip(samples, samples[1:]) if a['t'] >= 3. and .2 <= a['t'] % 3. <= 1.4]
        assert handoffs, 'No sampled approach frames'
        handoff_step = max(math.dist(a[side]['position'], b[side]['position']) for a, b in handoffs)
        travel = max(math.dist(positions[0], p) for p in positions)
        near_stage = 2 if index == 0 else 1
        footsteps = [s[side]['foot_separation_cm'] for s in report['samples']
                     if near_stage * 3. + 1.4 < s['t'] < near_stage * 3. + 2.25]
        assert len(footsteps) >= 8, (side, 'Insufficient near pose samples')
        stride_range = max(footsteps) - min(footsteps)
        tracking_error = max(math.dist(s[side]['position'][:2], s[side]['mesh_position'][:2])
                             for s in samples if s['t'] >= 1.4)
        assert handoff_step < 75., (side, 'Mover discontinuity during handoff', handoff_step)
        assert travel > 80., (side, 'NPC did not move', travel)
        assert stride_range > 5., (side, 'Near mesh foot bones did not animate', stride_range)
        movement[side] = dict(max_sample_step_cm=max_step, max_handoff_step_cm=handoff_step,
                              travel_cm=travel, near_foot_range_cm=stride_range,
                              max_horizontal_mesh_offset_cm=tracking_error)
        assert tracking_error < 75., (side, 'NPC mesh did not follow the Mover root', tracking_error)
        if backend == 2:
            far_stage = 1 if index == 0 else 0
            far_feet = [s[side]['foot_separation_cm'] for s in report['samples']
                        if far_stage * 3. + 1.4 < s['t'] < far_stage * 3. + 2.25 and s[side]['uaf']]
            assert len(far_feet) >= 8, (side, 'Insufficient walking samples with UAF active')
            far_range = max(far_feet) - min(far_feet)
            movement[side]['uaf_foot_range_cm'] = far_range
            if far_range <= 5.:
                failures.append((side, 'UAF distant pose remained fixed', far_range))

            # The representation switch is visible in the recorded component lifetime.
            # Compare actual foot-bone steps across it to normal nearby locomotion.
            pairs = list(zip(samples, samples[1:]))
            returns = [b['t'] for a, b in pairs if a[side]['uaf'] and not b[side]['uaf']]
            assert len(returns) == 1, (side, 'Expected one UAF-to-ABP handoff', returns)
            switch_time = returns[0]

            def foot_step(a, b):
                return max(math.dist(x, y) for x, y in zip(a[side]['feet_component_cm'], b[side]['feet_component_cm']))

            stable_steps = [foot_step(a, b) for a, b in pairs
                            if a['t'] > near_stage * 3. + 1.4 and b['t'] < near_stage * 3. + 2.25]
            switch_pairs = [(a, b) for a, b in pairs if switch_time <= b['t'] < switch_time + .18]
            assert len(switch_pairs) >= 2 and max(b['t'] - a['t'] for a, b in switch_pairs) <= .15, (
                side, 'Insufficient sampling around handoff', switch_time)
            switch_steps = [foot_step(a, b) for a, b in switch_pairs]
            normal_peak = max(stable_steps)
            switch_peak = max(switch_steps)
            movement[side].update(uaf_return_time_s=switch_time, near_normal_foot_step_cm=normal_peak,
                                  uaf_return_foot_step_cm=switch_peak)
            if switch_peak > max(15., 1.5 * normal_peak):
                failures.append((side, 'Foot pose jumped at the UAF-to-ABP handoff', switch_peak, normal_peak))
    if backend == 2:
        assert max(s['uaf_speed'] for s in observed.values()) > 80., ('UAFMass did not receive the moving speed', observed)
        assert not failures, failures
    assert all(output.with_name(output.stem + '_' + key + '.png').is_file() for key in observed), 'Missing direct PIE scene captures'


def tick(_dt):
    global epoch, host_npc, witness_name, last_probe, last_camera, material_step, original_material
    try:
        assert time.monotonic() - started < 125, 'Timed out waiting for two PIE worlds'
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds) != 2:
            return
        local = [(w, u.GameplayStatics.get_player_controller(w, 0), u.GameplayStatics.get_player_pawn(w, 0)) for w in worlds]
        if not all(pc and pawn and pawn.is_locally_controlled() for _, pc, pawn in local):
            return
        local.sort(key=lambda row: row[2].get_local_role() != u.NetRole.ROLE_AUTHORITY)
        host, client = local
        if host[2].get_local_role() != u.NetRole.ROLE_AUTHORITY or client[2].get_local_role() != u.NetRole.ROLE_AUTONOMOUS_PROXY:
            return
        now = u.GameplayStatics.get_time_seconds(host[0])
        if not restores:
            if now < 3.:
                return
            restores.extend(prepare_open_floor(w, pawn) for w, pc, pawn in local)
            remote = [p for p in u.GameplayStatics.get_all_actors_of_class(host[0], u.Project_JPlayerCharacter)
                      if p != host[2] and p.get_local_role() == u.NetRole.ROLE_AUTHORITY]
            assert len(remote) == 1, 'Expected the server copy of the client pawn'
            anchor = host[2].get_actor_location()
            assert remote[0].teleport(anchor + u.Vector(400, 400, 0), remote[0].get_actor_rotation())
            command(host[0], host[1], 'ProjectJ.NPC.AmbientCrowd.TestPrepareResident')
            return
        def witness(world):
            candidates = u.GameplayStatics.get_all_actors_of_class(world, u.Project_JNPCCharacter)
            matches = [a for a in candidates if a.get_editor_property('enable_ambient_crowd_presentation') and
                       (a.get_name() == witness_name if witness_name else a.get_actor_location().x < -19000.)]
            assert len(matches) <= 1, matches
            return matches[0] if matches else None
        npcs = [witness(w) for w, _, _ in local]
        if npcs[0] and witness_name is None:
            witness_name = npcs[0].get_name()
        if not all(npcs):
            assert epoch is None, 'Replicated NPC left the observer world during the test'
            return
        host_npc = npcs[0]
        assert npcs[1].get_local_role() == u.NetRole.ROLE_SIMULATED_PROXY
        if epoch is None:
            epoch = now
        t = now - epoch
        stage = min(int(t / 3.), 2)
        if t >= (10.35 if check_material else 8.9):
            assert not check_material or material_step == 3, 'Incomplete material override check'
            verify()
            report['passed'] = True
            finish()
            return
        if check_material and t >= 8.85:
            client_mesh = npcs[1].get_editor_property('mesh')
            if material_step == 0:
                assert client_mesh.get_editor_property('hidden_in_game'), 'Expected remote Mass mesh'
                original_material = client_mesh.get_material(0)
                assert client_mesh.create_dynamic_material_instance(0)
                material_step = 1
            elif material_step == 1 and t >= 9.2:
                assert not client_mesh.get_editor_property('hidden_in_game'), 'Material override did not restore the ABP mesh'
                assert client_mesh.get_material(0) != original_material
                client_mesh.set_material(0, original_material)
                material_step = 2
            elif material_step == 2 and t >= 10.15:
                assert client_mesh.get_editor_property('hidden_in_game'), 'Restoring the original material did not restore Mass'
                report['material_override'] = {'restored_abp': True, 'returned_to_mass': True}
                material_step = 3
        host_npc.set_walk(t < 6.)
        host_npc.set_move_intent(u.Vector2D(0, 1 if t % 2.4 < 1.2 else -1))
        near = (280., 3400., 280.)
        far = (3400., 280., 3400.)
        if t - last_camera > .12:
            for i, (w, pc, _) in enumerate(local):
                distance = (near if i == 0 else far)[stage]
                if stage and t % 3. < 1.15:
                    prior = (near if i == 0 else far)[stage - 1]
                    distance = prior + (distance - prior) * (t % 3.) / 1.15
                command(w, pc, f'ProjectJ.NPC.AmbientCrowd.TestView {distance:.0f} {witness_name}')
            last_camera = t
        row = {'t': t}
        for side, npc in zip(('host', 'client'), npcs):
            mesh = npc.get_editor_property('mesh')
            feet = [mesh.get_socket_location(name).to_tuple() for name in ('foot_l', 'foot_r')]
            row[side] = {'position': npc.get_actor_location().to_tuple(),
                         'speed': math.hypot(*npc.get_velocity().to_tuple()),
                         'foot_separation_cm': math.dist(*feet),
                         'feet_world_cm': feet,
                         'mesh_position': mesh.get_world_location().to_tuple(),
                         'mesh_hidden': mesh.get_editor_property('hidden_in_game')}
            if uaf_type:
                row[side]['uaf'] = bool(npc.get_component_by_class(uaf_type))
                row[side]['feet_component_cm'] = [mesh.get_socket_transform(name, u.RelativeTransformSpace.RTS_COMPONENT)
                                                 .translation.to_tuple() for name in ('foot_l', 'foot_r')]
        report['samples'].append(row)
        if shots:
            w, pc, shot = shots.pop(0)
            command(w, pc, f'ProjectJ.NPC.AmbientCrowd.TestCapture "{shot.as_posix()}"')
        if stage != last_probe and t % 3. > 2.3:
            last_probe = stage
            for i, ((w, pc, _), npc) in enumerate(zip(local, npcs)):
                key = f's{stage}_{i}'
                report['probes'][key] = {'world': w.get_path_name(), 'world_name': w.get_name(),
                                         'npc': npc.get_name(), 'far': backend if (near if i == 0 else far)[stage] > 2200. else 0}
                command(w, pc, f'ProjectJ.NPC.AmbientCrowd.Dump {key}')
                shot = output.with_name(output.stem + '_' + key + '.png')
                shots.append((w, pc, shot))
    except Exception:
        finish(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
