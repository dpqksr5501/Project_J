"""Bake a return to an equipped guard into a montage's private source tail.

The JSON request supplies a body mesh, exact attack and sequence references,
an idle PIE capture, and the bones to settle in order. A different weapon can
use the same tool with its own captures and bones. See the authoring guide.
"""

import csv
import hashlib
import json
import math
import os
from pathlib import Path
import shutil

import unreal as u


API = u.AnimPoseExtensions
LIB = u.AnimationLibrary
ASSETS = u.EditorAssetLibrary
LOCAL = u.AnimPoseSpaces.LOCAL
COMPONENT = u.AnimPoseSpaces.WORLD
OPTIONS = u.AnimPoseEvaluationOptions()
OPTIONS.set_editor_property("should_retarget", False)


def prop(obj, name):
    return obj.get_editor_property(name)


def clamp(value, low=0.0, high=1.0):
    return min(high, max(low, value))


def ease(value):
    t = clamp(value)
    return t**3 * (10.0 + t * (-15.0 + 6.0 * t))


def dot(left, right):
    return sum(a * b for a, b in zip(left, right))


def same_hemisphere(q, reference):
    return q if dot(q, reference) >= 0.0 else tuple(-v for v in q)


def normalized(q):
    length = math.hypot(*q)
    return tuple(value / length for value in q)


def quat(q):
    return u.Quat(*normalized(q))


def rotation_angle(left, right):
    return math.degrees(2.0 * math.acos(clamp(abs(dot(left, right)))))


def stable_guard(case, bones, root_bone):
    sample_bones = case["bone_names"]
    root_index = sample_bones.index(root_bone)
    indices = [sample_bones.index(bone) for bone in bones]
    rotations = []
    for sample in case["samples"]:
        if not case["length"] + .16 <= sample[0] <= case["length"] + .33:
            continue
        inverse_root = u.MathLibrary.quat_inversed(quat(sample[4][root_index]))
        rotations.append([(inverse_root * quat(sample[4][index])).to_tuple() for index in indices])
    assert len(rotations) >= 4, "Need a settled guard after montage completion"
    # Pick an actual frame near the center of the stable samples. Averaging
    # each bone across unrelated frames can lose the two-handed grip.
    def distance(candidate):
        return sum(rotation_angle(a, b) for other in rotations for a, b in zip(candidate, other))

    return dict(zip(bones, min(rotations, key=distance)))


def milestones(montage):
    events = LIB.get_animation_notify_events(montage)
    return [(str(prop(event, "notify_name")), LIB.get_anim_notify_event_trigger_time(event),
             LIB.get_anim_notify_event_duration(event)) for event in events]


def final_track(montage):
    slot, = prop(montage, "slot_anim_tracks")
    segments = prop(prop(slot, "anim_track"), "anim_segments")
    sequence = prop(segments[-1], "anim_reference")
    track = []
    for segment in reversed(segments):
        if prop(segment, "anim_reference") != sequence:
            break
        assert prop(segment, "looping_count") == 1
        begin, start, finish, rate = (float(prop(segment, name)) for name in
                                     ("start_pos", "anim_start_time", "anim_end_time", "anim_play_rate"))
        assert rate > 0.0
        end = begin + (finish - start) / rate
        if track and (abs(track[-1][0] - end) > .001 or abs(track[-1][2] - finish) > .001):
            break
        track.append((begin, end, start, finish, rate))
    return sequence, list(reversed(track))


def source_position(track, position):
    for begin, end, start, _, rate in track:
        if begin - .001 <= position <= end + .001:
            return start + (position - begin) * rate, rate
    raise ValueError(f"Montage position {position} is outside the editable track")


def montage_position(track, source):
    for begin, _, start, finish, rate in track:
        if source <= finish + .0001:
            return begin + (source - start) / rate
    return track[-1][1] + (source - track[-1][3]) / track[-1][4]


def cubic_rotation(start, lead, target, progress):
    """Follow the outgoing tangent, then arrive at the guard with zero speed."""
    slerp = u.MathLibrary.quat_slerp
    first = slerp(start, lead, progress)
    second = slerp(lead, target, progress)
    return slerp(slerp(first, second, progress), slerp(second, target, progress), progress)


def root_rotation(frame, bone, root_bone):
    root = API.get_bone_pose(frame, root_bone, COMPONENT).rotation
    value = API.get_bone_pose(frame, bone, COMPONENT).rotation
    return u.MathLibrary.quat_inversed(root) * value


def make_arcs(sequence, bones, guard, root_bone, begin, finish, fps, track):
    arcs = {}
    for bone, (delay, strength) in bones.items():
        onset = begin + delay * (finish - begin)
        source, rate = source_position(track, onset)
        key = math.ceil(source * fps)
        onset = montage_position(track, key / fps)
        current = root_rotation(API.get_anim_pose_at_frame(sequence, key, OPTIONS), bone, root_bone)
        previous = root_rotation(API.get_anim_pose_at_frame(sequence, key - 1, OPTIONS), bone, root_bone)
        slerp = u.MathLibrary.quat_slerp
        target = slerp(current, quat(guard[bone]), clamp(strength))
        travel = rotation_angle(current.to_tuple(), target.to_tuple())
        velocity = rotation_angle(previous.to_tuple(), current.to_tuple())
        # The leading handle carries the original turn as the body settles.
        # Bound it so a late wrist flick cannot send the sword around the body.
        extension = min((finish - onset) * fps * rate / 3.0, min(20.0, travel * .35) / max(.001, velocity))
        lead = slerp(previous, current, 1.0 + max(0.0, extension))
        if rotation_angle(lead.to_tuple(), target.to_tuple()) > 170.0:
            lead = current
        arcs[bone] = (onset, current, lead, target)
    return arcs


def pose_rotations(frame, parents, targets, root_bone):
    root = API.get_bone_pose(frame, root_bone, COMPONENT).rotation
    rotations = {}

    def resolve(bone):
        if bone not in rotations:
            if bone == root_bone:
                return root
            parent_rotation = resolve(parents[bone])
            local = API.get_bone_pose(frame, bone, LOCAL).rotation
            inherited = parent_rotation * local
            if bone in targets:
                desired, weight = targets[bone]
                inherited = u.MathLibrary.quat_slerp(inherited, root * desired, weight)
            rotations[bone] = inherited
        return rotations[bone]

    return {bone: (u.MathLibrary.quat_inversed(resolve(parents[bone])) * resolve(bone)).to_tuple()
            for bone in targets}


def make_offsets(sequence, parents, bones, guard, root_bone, track, fps, reference):
    source, _ = source_position(track, reference)
    frame = API.get_anim_pose_at_frame(sequence, round(source * fps), OPTIONS)
    goal = pose_rotations(frame, parents, {bone: (quat(value), 1.0) for bone, value in guard.items()}, root_bone)
    identity = u.Quat(0.0, 0.0, 0.0, 1.0)
    offsets = {}
    for bone, (_, strength) in bones.items():
        original = API.get_bone_pose(frame, bone, LOCAL).rotation
        delta = quat(goal[bone]) * u.MathLibrary.quat_inversed(original)
        angle = rotation_angle(identity.to_tuple(), delta.to_tuple())
        # Short or authored finishing tracks keep their path. A small, fixed
        # joint-local correction aligns the landing without re-aiming each key.
        limit = 24.0 * clamp(strength)
        offsets[bone] = u.MathLibrary.quat_slerp(identity, delta, clamp(limit / max(.01, angle)))
    return offsets


def prepare(mesh, request, case, config):
    definition = u.load_asset(request["attack"])
    montage = prop(definition, "montage")
    assert montage.get_path_name() == request["montage"], request
    assert case["montage"] == request["capture_montage"], request
    sequence, track = final_track(montage)
    assert sequence.get_path_name() == request["sequence"]
    referencers = ASSETS.find_package_referencers_for_asset(sequence.get_path_name(), True)
    assert list(referencers) == [montage.get_path_name().split(".")[0]], (sequence, referencers)
    events = milestones(montage)
    protected = max((at + duration for name, at, duration in events if name != "Project_JComboWindow"), default=0.0)
    handoffs = [value for value in LIB.get_meta_data(montage) if isinstance(value, u.Project_JMontageLocomotionHandoff)]
    if request.get("upper_only_cast", False):
        slot, = prop(montage, "slot_anim_tracks")
        assert str(prop(slot, "slot_name")) == "CastUpperBody", montage
        assert prop(definition, "movement_policy") == u.Project_JAttackMovementPolicy.IN_PLACE, definition
        assert not prop(definition, "use_flying_movement_mode_for_root_motion"), definition
        segments = prop(prop(slot, "anim_track"), "anim_segments")
        assert all(isinstance(prop(segment, "anim_reference"), u.AnimSequence)
                   and not LIB.is_root_motion_enabled(prop(segment, "anim_reference"))
                   for segment in segments), montage
        # The cast slot already leaves moving legs with locomotion. There is no
        # grounded action root release to wait for when editing its upper tail.
        release = None
    else:
        assert len(handoffs) == 1
        release = prop(handoffs[0], "recovery_start")
        assert release >= 0.0, "Only grounded montages with an existing authored release are eligible"

    model = prop(sequence, "data_model_interface")
    assert model.get_number_of_transform_curves() == 0, sequence
    frame_count = model.get_number_of_frames()
    fps = frame_count / sequence.get_play_length()
    source_end = track[-1][3]
    # The optional overlap applies only to spine/arm settling after contact.
    # Root motion and leg tracks are never written by this script.
    release_floor = protected if release is None or request.get("upper_during_exit_travel") else release
    protected_end = max(protected, release_floor, track[0][0])
    _, protected_rate = source_position(track, protected_end)
    begin = max(request["start"], protected_end + 1.0 / 60.0 + 1.0 / (fps * protected_rate))
    finish = request["arrive"]
    length = LIB.get_sequence_length(montage)
    assert begin + .11 < finish < length - .02, (montage, begin, finish, length)

    groups = request.get("groups", config["groups"])
    assert all(0.0 <= group["delay"] < 1.0 for group in groups), request
    bones = {bone: (group["delay"], group["strength"] * request.get("strength", 1.0))
             for group in groups for bone in group["bones"]}
    root_bone = config.get("root_bone", "root")
    spine_base = config.get("spine_base", "spine_01")
    assert root_bone not in bones and bones, request
    parents = {}
    for bone in bones:
        ancestor = bone
        above_spine = False
        while ancestor != root_bone:
            above_spine |= ancestor == spine_base
            parent = parents.setdefault(ancestor, str(mesh.get_bone_parent(ancestor)))
            assert parent not in ("None", ancestor), (mesh, ancestor)
            ancestor = parent
        assert above_spine, ("Only spine descendants can be settled", bone)
    guard = stable_guard(case, bones, root_bone)
    preserve_motion = request.get("preserve_finish_motion", False)
    if preserve_motion:
        arcs = {}
        offsets = make_offsets(sequence, parents, bones, guard, root_bone, track, fps, finish)
    else:
        arcs = make_arcs(sequence, bones, guard, root_bone, begin, finish, fps, track)
        offsets = {}
    visible_end = min(frame_count, math.ceil(source_end * fps))
    restore_frame = min(frame_count, visible_end + max(2, round(fps * .18)))
    tracks = {bone: ([], [], []) for bone in bones}
    highest_correction = 0.0
    for frame_index in range(frame_count + 1):
        pose = API.get_anim_pose_at_frame(sequence, frame_index, OPTIONS)
        position = montage_position(track, frame_index / fps)
        corrected = {}
        if position > begin and frame_index <= restore_frame:
            restore_weight = 1.0 - ease((frame_index - visible_end) / max(1, restore_frame - visible_end))
            if preserve_motion:
                progress = clamp((position - begin) / (finish - begin))
                for bone, offset in offsets.items():
                    delay = bones[bone][0]
                    weight = restore_weight * ease((progress - delay) / (1.0 - delay))
                    delta = u.MathLibrary.quat_slerp(u.Quat(0.0, 0.0, 0.0, 1.0), offset, weight)
                    corrected[bone] = (delta * API.get_bone_pose(pose, bone, LOCAL).rotation).to_tuple()
            else:
                targets = {}
                for bone, (onset, start, lead, target) in arcs.items():
                    if position >= onset:
                        progress = clamp((position - onset) / (finish - onset))
                        targets[bone] = (cubic_rotation(start, lead, target, progress), restore_weight)
                corrected = pose_rotations(pose, parents, targets, root_bone)
        for bone, (positions, orientations, scales) in tracks.items():
            transform = API.get_bone_pose(pose, bone, LOCAL)
            original = normalized(transform.rotation.to_tuple())
            adjusted = normalized(corrected.get(bone, original))
            highest_correction = max(highest_correction, rotation_angle(original, adjusted))
            positions.append(transform.translation)
            orientations.append(quat(same_hemisphere(adjusted, orientations[-1].to_tuple() if orientations else original)))
            scales.append(transform.scale3d)
    return definition, montage, sequence, tracks, dict(
        start=begin, arrive=finish, montage_length=length, recovery_start=release,
        highest_correction_degrees=highest_correction, events=events)


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def archive_originals(root, report, assets):
    archive = root / "Saved/StorageCleanup_20261104"
    locations = archive / "ArchiveLocations.json"
    data = json.loads(locations.read_text(encoding="utf-8-sig"))
    category = "05_AssetAndRecoveryBackups"
    rows, restore = [], []
    for asset in dict.fromkeys(assets):
        package = asset.get_path_name().split(".")[0].removeprefix("/Game/")
        original = root / "Content" / (package + ".uasset")
        checksum = digest(original)
        label = str(report.parent / "OriginalAssets" / original.name)
        prior = next((item for item in data["files"] if item["oldPath"].casefold() == label.casefold()), None)
        if prior:
            assert prior["sha256"] == checksum, ("Use a new report directory for a different input version", label)
        saved = Path(prior["centralPath"]) if prior else next(
            (Path(item["centralPath"]) for item in data["files"]
             if item["sha256"] == checksum and Path(item["centralPath"]).is_file()), None)
        if saved is None:
            saved = archive / "ArchiveStore" / category / (checksum[:16] + "_AttackRecovery_" + original.name)
            if not saved.exists():
                shutil.copy2(original, saved)
        assert digest(saved) == checksum, saved
        if not prior:
            rows.append(dict(oldPath=label, centralPath=str(saved), bytes=original.stat().st_size,
                             sha256=checksum, category=category, mode="copy"))
        restore.append(dict(original=str(original), backup=str(saved), sha256=checksum))
    if rows:
        data["files"].extend(rows)
        pending = locations.with_name("ArchiveLocations.attack-recovery-pending.json")
        pending.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
        pending.replace(locations)
        index = archive / "ArchiveStore/INDEX.csv"
        with index.open(encoding="utf-8-sig", newline="") as file:
            columns = next(csv.reader(file))
        with index.open("a", encoding="utf8", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=columns, quoting=csv.QUOTE_ALL)
            writer.writerows(rows)
    report.with_name("Originals.json").write_text(json.dumps(restore, indent=2), encoding="utf8")
    return restore


def restore_originals(records):
    for record in records:
        original, backup = Path(record["original"]), Path(record["backup"])
        checksum = record["sha256"]
        assert digest(backup) == checksum, backup
        if digest(original) != checksum:
            pending = original.with_suffix(".attack-recovery-restore.tmp")
            shutil.copy2(backup, pending)
            pending.replace(original)
            assert digest(original) == checksum, original


def shape(definition):
    paths = [prop(definition, "melee_trajectory"), *prop(definition, "additional_melee_trajectories")]
    return [[(prop(key, "montage_time"), prop(key, "mesh_position").to_tuple()) for key in prop(path, "keys")]
            for path in paths]


def bake(mesh, definition, execute):
    return json.loads(u.Project_JAssetMigrationLibrary.bake_canonical_melee_trajectory(definition, mesh, execute, False))


def bake_and_check(mesh, definition, before):
    status = bake(mesh, definition, True)
    assert status["preflight_success"] and (status["executed"] or status.get("unchanged")), status
    after = shape(definition)
    assert [[time for time, _ in path] for path in before] == [[time for time, _ in path] for path in after]
    delta = max((math.dist(a, b) for p, q in zip(before, after) for (_, a), (_, b) in zip(p, q)), default=0.0)
    assert delta < .01, (definition, delta)
    return status["source_stamp"], delta


def apply_tracks(mesh, rows):
    for role, (definition, montage, sequence, tracks, result) in rows.items():
        saved = prop(prop(definition, "melee_trajectory"), "source_stamp")
        if saved:
            assert bake(mesh, definition, False)["source_stamp"] == saved, role
        before = shape(definition)
        controller = prop(sequence, "controller")
        controller.open_bracket("Author attack recovery into the equipped guard", False)
        try:
            for bone, arrays in tracks.items():
                assert controller.set_bone_track_keys(bone, *arrays, False), (role, bone)
        finally:
            controller.close_bracket(False)
        # The canonical trajectory baker intentionally rejects dirty animation sources.
        assert ASSETS.save_loaded_asset(sequence), role
        if saved:
            result["stamp"], result["hit_delta_cm"] = bake_and_check(mesh, definition, before)
        assert milestones(montage) == result["events"], role
        if saved:
            assert ASSETS.save_loaded_asset(definition), role


def main():
    root = Path(u.Paths.project_dir()).resolve()
    config = json.loads(Path(os.environ["PROJECT_J_RECOVERY_REQUEST"]).read_text(encoding="utf-8-sig"))
    report = Path(config["report"])
    mesh = u.load_asset(config["mesh"])
    cases = json.loads(Path(config["capture"]).read_text(encoding="utf-8-sig"))["cases"]
    rows = {role: prepare(mesh, entry, cases[entry.get("case", role + "-idle")], config)
            for role, entry in config["attacks"].items()}
    results = {role: row[-1] for role, row in rows.items()}
    if os.environ.get("PROJECT_J_RECOVERY_APPLY") == "1":
        assert "-run=pythonscript" in u.SystemLibrary.get_command_line().lower(), "Save only in the commandlet"
        restore = archive_originals(root, report, [asset for definition, _, sequence, _, _ in rows.values()
                                                   for asset in (definition, sequence)])
        try:
            apply_tracks(mesh, rows)
        except Exception:
            restore_originals(restore)
            raise
    report.write_text(json.dumps(results, indent=2), encoding="utf8")
    u.log(f"PROJECT_J_ATTACK_RECOVERY_COMPLETE {len(rows)}")


if __name__ == "__main__":
    main()
