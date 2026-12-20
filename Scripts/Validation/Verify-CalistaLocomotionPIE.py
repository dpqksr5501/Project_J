"""Rendered standalone PIE locomotion / combat handoff probe, no asset writes.

Use -ExecutePythonScript with -RenderOffscreen -UseFixedTimeStep -FPS=60.
PROJECT_J_HUNT_PACK_REPORT is the destination JSON. -CalistaLocomotionShots
adds stills; the JSON frame indices remain available without readbacks.
For a separate high-rate replay of 30 Hz input, add -CalistaCompare30Hz.
Keep the original three runs and use Compare-CalistaLocomotion.py on both sets.
"""
from collections import defaultdict
import math
import os
from pathlib import Path
import re
import runpy
from statistics import median
import time

import unreal as u


# Review bands, not gameplay limits. Values are cm and degrees per 1/60 s.
# Require a locally isolated step as well as an absolute excursion. Measure
# fast attacks and weapon socket transfers independently of locomotion.
BANDS = dict(root_local=(5, 13), pelvis=(4, 12), foot_l=(10, 27), foot_r=(10, 27),
             hand_r=(9, 23), tip=(25, 29))
BONES = ('pelvis', 'foot_l', 'foot_r', 'hand_r')
STATE = ('selected', 'played', 'mode', 'combat', 'montage', 'attach', 'weapon')
STACK = re.compile(r'Index=\d+ Asset=(\S+) Time=([-\d.]+) Length=\S+ Weight=([-\d.]+)')


def _difference(a, b):
    # q and -q are the same orientation. Normalize after telemetry rounding.
    x, y = a[3:], b[3:]
    dot = abs(sum(i*j for i, j in zip(x, y))) / (math.hypot(*x) * math.hypot(*y))
    return math.dist(a[:3], b[:3]), math.degrees(2. * math.acos(min(1., dot)))


def _context(previous, row):
    if any(previous[key] != row[key] for key in ('attach', 'weapon')):
        return 'transfer'
    if row['case'] == 'return_to_run':
        return 'recovery'
    if any('BasicCut' in frame['montage'] for frame in (previous, row)):
        return 'strike'
    if row['case'] in ('draw', 'sheathe', 'setup'):
        return 'equip'
    return 'locomotion'


def _takeoff_offset(rows, index):
    """Distinguish a delayed mesh following a rising capsule from a visible pop."""
    before, row, after = rows[index-1:index+2]
    if row['grounded'] or after['grounded']:
        return None
    # At high sample rates a single rise spans several rendered frames.
    # Accept only the initial, continuous lift away from ground, and only
    # while the mesh is rising more slowly than its capsule.
    at = index - 1
    while at >= 0 and not rows[at]['grounded']:
        if (at == 0 or rows[at]['root_world'][2] <= rows[at-1]['root_world'][2]
                or rows[at]['pose']['root_local'][2] >= rows[at-1]['pose']['root_local'][2]):
            return None
        at -= 1
    if at < 0:
        return None
    delta = [b-a for a, b in zip(before['pose']['root_local'][:3], row['pose']['root_local'][:3])]
    world = row['root_world'][2] - before['root_world'][2]
    following = after['root_world'][2] - row['root_world'][2]
    capsule = row['pawn'][2] - before['pawn'][2]
    if (math.hypot(*delta[:2]) < .1 and delta[2] < 0 and 0 < world < capsule and following > 0
            and world <= BANDS['root_local'][0] * row['dt'] * 60
            and abs(world - capsule - delta[2]) < .1):
        return dict(capsule=round(capsule, 3), root=round(world, 3), next_root=round(following, 3))
    return None


def analyze(rows):
    edges = []
    transitions = []
    peaks = defaultdict(dict)
    gaps = []
    for i, row in enumerate(rows):
        edges.append({})
        if not i:
            continue
        prev = rows[i-1]
        changes = [key for key in STATE if prev[key] != row[key]]
        if changes:
            transitions.append(dict(frame=i, changed=changes))
        dt = row['dt']
        if not .002 <= dt <= .05:
            gaps.append(i)
            continue
        context = _context(prev, row)
        for bone in BANDS:
            if bone not in prev['pose'] or bone not in row['pose']:
                continue
            step = _difference(prev['pose'][bone], row['pose'][bone])
            edges[i][bone] = tuple(n / (dt * 60) for n in step)
            high = peaks[context].setdefault(bone, [[0., 0], [0., 0]])
            for axis, value in enumerate(edges[i][bone]):
                if value > high[axis][0]:
                    high[axis] = [round(value, 3), i]

    review = []
    returns = set()
    for i in range(3, len(rows)-3):
        for bone, pair in edges[i].items():
            for axis, value in enumerate(pair):
                if (i, bone, axis) in returns:
                    continue
                if value <= BANDS[bone][axis]:
                    continue
                # Leave the adjacent return step out of the local baseline.
                nearby = [edges[j][bone][axis] for j in (i-3, i-2, i+2, i+3) if bone in edges[j]]
                if len(nearby) < 3 or value < 3 * median(nearby):
                    continue
                before, row, after = rows[i-1:i+2]
                rebound = False
                if bone in edges[i+1]:
                    across = _difference(before['pose'][bone], after['pose'][bone])[axis]
                    rebound = across < .65 * value * row['dt'] * 60
                    if rebound:
                        returns.add((i+1, bone, axis))
                context = _context(before, row)
                review.append(dict(frame=i, case=row['case'], context=context, bone=bone,
                                   metric=('cm', 'degrees')[axis], per_60hz=round(value, 2),
                                   baseline=round(median(nearby), 2), one_frame_return=rebound))
                if bone == 'root_local' and axis == 0 and not rebound:
                    offset = _takeoff_offset(rows, i)
                    if offset:
                        review[-1]['takeoff_offset_cm'] = offset
    summary = {}
    for field in STATE:
        frames = [r['frame'] for r in transitions if field in r['changed']]
        # A transition is context, not proof that the pose search caused a jump.
        nearby = sorted({h['frame'] for h in review if any(abs(h['frame'] - i) <= 2 for i in frames)})
        summary[field] = dict(count=len(frames), review_within_two_frames=nearby)
    return dict(bands_cm_deg=BANDS, gaps=gaps, transitions=transitions, transition_summary=summary,
                peak_per_60hz_cm_deg=peaks, review=review,
                note='Peaks are [value, frame] for translation and rotation. Inspect adjacent '
                     'frames before attributing a discontinuity to motion matching.')


def _standing_guard(rows):
    # The evaluated standing pose, after locomotion, weapon overlay and hand IK.
    # Keep the draw montage and turns out of the reference interval.
    ready = [r for r in rows if r['case'] == 'draw' and r['grounded'] and r['combat']
             and not r['montage'] and r['attach'] == 'hand_r' and math.hypot(*r['vel'][:2]) < 1.]
    if not ready:
        return {}
    end = ready[-1]['t']
    ready = [r for r in ready if end - r['t'] <= .35]
    if end - ready[0]['t'] < .15 or any('grip_error_cm' not in r for r in ready):
        return {}
    values = defaultdict(list)
    for row in ready:
        pose = row['pose']
        # Character +X is +Y in this mesh's root space.
        _, hip, height = pose['pelvis'][:3]
        _, chest, top = pose['spine_05'][:3]
        values['trunk_degrees'].append(math.degrees(math.atan2(chest-hip, top-height)))
        values['head_forward_cm'].append(pose['head'][1]-hip)
        values['hip_to_mid_ankles_cm'].append(hip - .5*(pose['foot_l'][1]+pose['foot_r'][1]))
    return dict(frames=len(ready), max_grip_error_cm=max(r['grip_error_cm'] for r in ready),
                **{key: round(median(samples), 3) for key, samples in values.items()})


def _check(rows, guard):
    grouped = defaultdict(list)
    for row in rows:
        grouped[row['case']].append(row)

    def seen(case, test):
        return any(test(r) for r in grouped[case])

    checks = {}
    for prefix in ('free', 'combat'):
        for suffix, axis, sign in [('start', 0, 1), ('reverse', 0, -1),
                                   ('right', 1, 1), ('left', 1, -1)]:
            case = prefix + '_' + suffix
            checks[case] = seen(case, lambda r: sign*r['vel'][axis] > 100 and r['combat'] == (prefix == 'combat'))
        checks[prefix + '_stop'] = seen(prefix + '_stop', lambda r: math.hypot(*r['vel'][:2]) < 20)
    air = [r['t'] for r in grouped['jump'] if not r['grounded']]
    checks['jump_land'] = bool(air and seen('jump', lambda r: r['grounded'] and r['t'] > max(air)))
    checks['draw'] = seen('draw', lambda r: r['montage'].endswith('_Draw'))
    checks['standing_guard'] = bool(guard) and -1.5 < guard['trunk_degrees'] < 5.5
    checks['support_grip'] = bool(guard) and guard['max_grip_error_cm'] < 1.
    checks['sheathe'] = seen('sheathe', lambda r: r['montage'].endswith('_Sheathe')) and not rows[-1]['combat']
    checks['stowed'] = all(r['attach'] == 'weapon_stow_r' and 'tip' in r['pose']
                           for r in rows if r['case'].startswith('free_')) and rows[-1]['attach'] == 'weapon_stow_r'
    checks['attack'] = all(seen('chain', lambda r: r['montage'].endswith(cut)) for cut in CUTS)
    checks['recovery'] = seen('return_to_run', lambda r: not r['montage'] and r['vel'][0] > 100)
    checks['weapon'] = all('tip' in r['pose'] for r in rows if r['combat'] and r['case'].startswith('combat_'))
    checks['blade_clearance'] = all(r.get('tip_clearance_cm', -1) >= 0 for r in rows
                                    if r['case'].startswith(('combat_', 'post_combo', 'chain', 'return_to_run')))
    checks['evaluated'] = any(r['played'] for r in rows) and not any(r['invalid'] for r in rows)
    return checks


def _pack(transform):
    return [*[round(v, 3) for v in transform.translation.to_tuple()],
            *[round(v, 6) for v in transform.rotation.to_tuple()]]


def _blade_tip(socket, stowed_rotation):
    # CalistaWeaponGeometry.mount pre-rotates the stowed mesh, while both
    # probes have zero local rotation. Express the blade in the drawn frame
    # for angular continuity. The probe's actual translation stays intact.
    x, y, z, w = socket[3:]
    a, b, c, d = stowed_rotation
    return [*socket[:3], w*a + x*d + y*c - z*b, w*b + y*d + z*a - x*c,
            w*c + z*d + x*b - y*a, w*d - x*a - y*b - z*c]


def _foot_sources(rows, review, assets):
    """Compare matching times after recording, so sampling cannot skew a transition."""
    api = u.AnimPoseExtensions
    options = u.AnimPoseEvaluationOptions()
    options.set_editor_property('extract_root_motion', False)
    options.set_editor_property('should_retarget', False)
    space = u.AnimPoseSpaces.WORLD
    results = []
    seen = set()
    for warning in review:
        i, foot = warning['frame'], warning['bone']
        if not foot.startswith('foot_') or (i, foot) in seen:
            continue
        seen.add((i, foot))
        a, b = rows[i-1:i+1]
        if not assets[i] or assets[i] != assets[i-1] or b['asset_time'] <= a['asset_time']:
            continue
        seq = u.load_asset(assets[i])
        if not isinstance(seq, u.AnimSequence):
            continue
        def source(row):
            pose = api.get_anim_pose_at_time(seq, min(row['asset_time'], seq.get_play_length()), options)
            return _pack(u.MathLibrary.make_relative_transform(
                api.get_bone_pose(pose, foot, space), api.get_bone_pose(pose, 'root', space)))
        def step(before, after):
            return [round(v, 3) for v in _difference(before, after)]
        ik = 'ik_' + foot
        results.append(dict(frame=i, bone=foot, sequence=assets[i],
                            source_cm_deg=step(source(a), source(b)),
                            rendered_cm_deg=step(a['pose'][foot], b['pose'][foot]),
                            ik_cm_deg=step(a['pose'][ik], b['pose'][ik]) if ik in a['pose'] else None))
    return results


def _placement_fields(rig):
    """These variables are optional on other rigs and less verbose cooked graphs."""
    settings, anchors = {}, []
    if rig:
        for name in ('PinBlendOutSmoothingTime', 'PinYawLimitDegrees', 'MaxFootPinRadius',
                     'FootContactLockThreshold', 'LeftFootPinTransformWorldSpace',
                     'RightFootPinTransformWorldSpace', 'LeftFootPinAnimTransformWorldSpace',
                     'RightFootPinAnimTransformWorldSpace'):
            try:
                value = rig.get_editor_property(name)
            except Exception:  # The graph may keep the variable private.
                continue
            if isinstance(value, u.Transform):
                anchors.append(name)
            elif isinstance(value, (int, float)):
                settings[name] = value
    return settings, anchors


CUTS = ('BasicCut01', 'BasicCut02', 'BasicCut03Ground')

def run(world, pawn, pc):
    body = evaluated_body(pawn)
    anim = body.get_anim_instance()
    grip = Path(u.Paths.project_dir()).resolve() / 'Scripts' / 'Authoring' / 'CalistaGrip.py'
    stowed_rotation = runpy.run_path(str(grip))['SHEATH_FRAME'][1]
    report['tip_frame'] = dict(stowed_to_drawn_xyzw=stowed_rotation,
                               raw_stowed_socket='pose.tip_socket', comparison='pose.tip')
    weapon = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
    assert weapon and all(body.get_bone_index(b) >= 0 for b in (*BONES, 'root'))
    # The avatar can start moving before the asynchronously requested weapon
    # arrives. Start each playback comparison with the same presentation state.
    # Report the cold start separately rather than forcing a synchronous load.
    start = time.monotonic()
    wait_frames = 0
    while True:
        actor = weapon.get_spawned_weapon()
        expected = 'hand_r' if pawn.is_combat_mode_active() else 'weapon_stow_r'
        if actor and str(actor.get_attach_parent_socket_name()) == expected and not anim.is_any_montage_playing():
            break
        if time.monotonic() - start > 15.:
            raise RuntimeError(f'Weapon did not reach initial socket {expected} after {wait_frames} frames')
        wait_frames += 1
        yield
    report['initial_weapon'] = dict(socket=expected, wait_frames=wait_frames,
                                    wall_seconds=round(time.monotonic() - start, 3))
    mover = pawn.get_mover()
    inputs = base['local_inputs'](world)
    axes = dict(Forward=(0, 1), Backward=(0, -1), Left=(-1, 0), Right=(1, 0))
    intents = ['MoveIntent_' + key for key in axes]
    actions = {n: u.load_asset('/Game/Input/Actions/IA_' + n)
               for n in ('Move', 'Jump', 'ToggleCombat', *intents)}
    assert all(actions.values())
    rows = []
    assets = []
    foot_markers = [b for b in ('ik_foot_l', 'ik_foot_r', 'ball_l', 'ball_r') if body.get_bone_index(b) >= 0]
    rig = next((r for r in u.ObjectIterator(u.ControlRig) if r.get_outer() == body
                and r.get_class().get_name() == 'CR_ProjectJ_Manny_FootPlacement_C'), None)
    report['foot_settings'], anchors = _placement_fields(rig)
    report.update(samples=rows, shots={}, mesh=body.get_skeletal_mesh_asset().get_path_name(),
                  anim=anim.get_class().get_path_name(),
                  space='pose = animated root relative, except root_local = mesh relative. '
                        'root_world and pawn are world space. Transforms are [x,y,z,qx,qy,qz,qw].')
    args = u.SystemLibrary.get_command_line().split()
    shots = '-CalistaLocomotionShots' in args
    compare_30 = '-CalistaCompare30Hz' in args
    report['hold_grid_hz'] = 30 if compare_30 else None
    now = lambda: u.GameplayStatics.get_time_seconds(world)
    clock = now()
    original = pc.get_control_rotation()
    world_space = u.RelativeTransformSpace.RTS_WORLD
    relative = u.MathLibrary.make_relative_transform

    def command(text):
        u.SystemLibrary.execute_console_command(world, text, pc)

    def snap(label):
        if shots and label not in report['shots']:
            path = base['output'].with_name(base['output'].stem + '-' + label + '.png')
            command(f'shot -nosuffix filename="{path.as_posix()}"')
            report['shots'][label] = [len(rows)-1, path.name]

    def drive(direction='', button=''):
        x, y = axes.get(direction, (0, 0))
        for key, action in actions.items():
            v = u.Vector(x, y, 0) if key == 'Move' else u.Vector(float(key in (button, 'MoveIntent_' + direction)), 0, 0)
            inputs.inject_input_vector_for_action(action, v, [], [])

    def record(case, direction, button):
        t = now() - clock
        root = body.get_socket_transform('root', world_space)
        pose = {b: _pack(relative(body.get_socket_transform(b, world_space), root)) for b in (*BONES, *foot_markers)}
        pose['root_local'] = _pack(relative(root, body.get_world_transform()))
        actor = weapon.get_spawned_weapon()
        attach = str(actor.get_attach_parent_socket_name()) if actor else ''
        if actor:
            tip = weapon.get_weapon_socket_transform('WeaponGroundProbe_Tip')
            if tip:
                pose['tip'] = _pack(relative(tip, root))
                if attach == 'weapon_stow_r':
                    pose['tip_socket'] = pose['tip']
                    pose['tip'] = _blade_tip(pose['tip_socket'], stowed_rotation)
        montage = anim.get_current_active_montage()
        stack = anim.get_editor_property('PlayerBlendStackInputs')
        selected = stack.get_editor_property('Anim')
        played = [entry for entry in STACK.findall(anim.inspect_foundation_playback())
                  if entry[0] != 'None' and float(entry[2]) > 0.]
        asset, pos, weight = max(played, key=lambda hit: float(hit[2]), default=('', '-1', '0'))
        assets.append(asset)
        placement = dict(enabled=bool(anim.get_editor_property('PlayerFootPlacementEnable')),
                         offset=bool(anim.get_editor_property('PlayerOffsetRootBoneEnabled')),
                         contact=[round(anim.get_curve_value(n), 4) for n in ('contact_l', 'contact_r')])
        if rig:
            placement.update({n: rig.get_editor_property(n) for n in
                              ('LeftFootPinned', 'RightFootPinned', 'LeftPinWeight', 'RightPinWeight')})
            placement.update({n: _pack(rig.get_editor_property(n)) for n in anchors})
        rows.append(dict(t=round(t, 6), dt=round(t - rows[-1]['t'], 6) if rows else 0.,
                         case=case, direction=direction, button=button, pose=pose, root_world=_pack(root), placement=placement,
                         pawn=_pack(pawn.get_actor_transform()), vel=[round(v, 2) for v in pawn.get_velocity().to_tuple()],
                         selected=selected.get_name() if selected else '', played=asset.split('.')[-1],
                         asset_time=float(pos), weight=float(weight), invalid=bool(anim.get_editor_property('PlayerNoValidAnim')),
                         mode=str(mover.get_movement_mode_name()), grounded=mover.is_on_ground(),
                         rotation=str(anim.get_editor_property('PlayerRotationMode')), combat=pawn.is_combat_mode_active(),
                         montage=montage.get_name() if montage else '',
                         montage_time=round(anim.montage_get_position(montage), 5) if montage else -1.,
                         weapon=actor.get_name() if actor else '',
                         attach=attach))
        if 'tip' in pose:
            rows[-1]['tip_clearance_cm'] = round(tip.translation.z - surface_z, 3)
        if case == 'draw' and not montage and actor and attach == 'hand_r':
            for bone in ('spine_05', 'head'):
                pose[bone] = _pack(relative(body.get_socket_transform(bone, world_space), root))
            grip = weapon.get_weapon_socket_transform('WeaponGrip_L')
            if grip:
                rows[-1]['grip_error_cm'] = round((grip.translation-body.get_socket_location('PalmGrip_L')).length(), 3)

    def play(case, seconds, direction='', button='', shot=None):
        start = now()
        if compare_30:
            # A 650 ms hold spans 20 whole 30 Hz frames. Match the release
            # boundary while sampling every simulation frame at the higher rate.
            # Allow for float game-clock precision at the edge of the interval.
            seconds = math.ceil(seconds * 30 - 1e-6) / 30 - 1e-5
        while now() - start < seconds:
            before = now()
            key = button if before - start < .065 else ''
            drive(direction, key)
            yield
            while now() == before:
                yield
            record(case, direction, key)
            if shot is not None and now() - start >= shot:
                snap(case)
            if case == 'jump' and len(rows) > 1 and rows[-1]['grounded'] and not rows[-2]['grounded']:
                snap('land')

    def chain():
        for i, cut in enumerate(CUTS):
            command('Input.+key LeftMouseButton')
            yield from play('chain', .052)
            command('Input.-key LeftMouseButton')
            deadline = now() + 1.6
            while not rows[-1]['montage'].endswith(cut) and now() < deadline:
                yield from play('chain', .001)
            assert rows[-1]['montage'].endswith(cut), f'Missing {cut}'
            m = anim.get_current_active_montage()
            if i < 2:
                window, = [e for e in u.AnimationLibrary.get_animation_notify_events(m)
                           if isinstance(e.get_editor_property('notify_state_class'), u.Project_JAnimNotifyState_ComboWindow)]
                target = u.AnimationLibrary.get_anim_notify_event_trigger_time(window) - .14
            else:
                target = .70
            while anim.get_current_active_montage() == m and anim.montage_get_position(m) < target:
                assert now() < deadline, cut
                yield from play('chain', .001)
            assert anim.get_current_active_montage() == m, f'Early exit from {cut}'
        snap('LMB3')

    def route(prefix):
        yield from play(prefix + '_start', 1.05, 'Forward', shot=.17)
        yield from play(prefix + '_stop', .95, shot=.15)
        yield from play(prefix + '_approach', 1., 'Forward')
        yield from play(prefix + '_reverse', 1.15, 'Backward', shot=.20)
        yield from play(prefix + '_right', .95, 'Right')
        yield from play(prefix + '_left', 1., 'Left', shot=.20)
        yield from play(prefix + '_idle', .80)

    restore = prepare_open_floor(world, pawn)
    floor, = [a for a in u.GameplayStatics.get_all_actors_of_class(world, u.StaticMeshActor)
              if a.get_actor_label() == 'Floor']
    center, extent = floor.get_actor_bounds(True)
    surface_z = center.z + extent.z
    try:
        pc.set_control_rotation(u.Rotator(pitch=-18, yaw=0))
        if pawn.is_combat_mode_active():
            yield from play('setup', 3., button='ToggleCombat')
        yield from play('idle', .85)
        yield from route('free')
        yield from play('pre_jump', .65, 'Forward')
        yield from play('jump', 2.5, 'Forward', 'Jump', shot=.35)
        yield from play('pre_draw', 1.)
        yield from play('draw', 3., button='ToggleCombat', shot=.71)
        yield from route('combat')
        yield from chain()
        yield from play('return_to_run', 1.95, 'Forward', shot=.42)
        yield from play('post_combo', 1.)
        yield from play('sheathe', 3., button='ToggleCombat', shot=1.08)
    finally:
        command('Input.-key LeftMouseButton')
        drive()
        pc.set_control_rotation(original)
        restore()
        if rows:
            report.update(analyze(rows))
            report['standing_guard'] = _standing_guard(rows)
            report['checks'] = _check(rows, report['standing_guard'])
    report['foot_sources'] = _foot_sources(rows, report['review'], assets)
    report['passed'] = all(report['checks'].values()) and not report['gaps'] and not any(
        hit['context'] in ('locomotion', 'recovery') and 'takeoff_offset_cm' not in hit for hit in report['review'])
    u.log(f'CALISTA_LOCOMOTION_DONE frames={len(rows)} review={len(report["review"])} passed={report["passed"]}')


os.environ['PROJECT_J_DIRECTED_MAP'] = '/Game/ThirdPerson/Lvl_ThirdPerson'
base = runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import evaluated_body, prepare_open_floor

report = base['report']
base['tick'].__globals__['run'] = run
