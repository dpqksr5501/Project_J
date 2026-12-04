"""Bake a grounded recovery path while preserving attack root motion and events."""

from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import runpy

import unreal as u


shared = runpy.run_path(str(Path(__file__).with_name("Build-AttackRecovery.py")))
prop = shared["prop"]
ease = shared["ease"]
clamp = shared["clamp"]
api = shared["API"]
options = shared["OPTIONS"]
local = shared["LOCAL"]
component = shared["COMPONENT"]
lib = shared["LIB"]
inverse = u.MathLibrary.quat_inversed
slerp = u.MathLibrary.quat_slerp


@dataclass
class Leg:
    thigh: str
    calf: str
    foot: str
    toe: str


def mix(a, b, weight):
    return a + (b - a) * weight


def unit(value):
    return value / max(.000001, value.length())


def distance(a, b):
    return (b - a).length()


def knee_cosine(hip, knee, ankle):
    return clamp(unit(hip - knee).dot(unit(ankle - knee)), -1.0, 1.0)


def pose(frame, bone, space=component):
    return api.get_bone_pose(frame, bone, space)


def point_in_root(sample, indices, root_name, bone):
    root_index = indices[root_name]
    bone_index = indices[bone]
    root = u.Vector(*sample[3][root_index])
    rotation = inverse(shared["quat"](sample[4][root_index]))
    return (u.MathLibrary.quat_rotate_vector(rotation, u.Vector(*sample[3][bone_index]) - root),
            rotation * shared["quat"](sample[4][bone_index]))


def guard_pose(case, names, root_name):
    indices = {bone: index for index, bone in enumerate(case["bone_names"])}
    settled = [row for row in case["samples"] if case["length"] + .15 <= row[0] <= case["length"] + .33
               and row[7] == "Walking"]
    assert len(settled) >= 3, (case["montage"], "No steady grounded guard in capture")
    frames = [{name: point_in_root(row, indices, root_name, name) for name in names} for row in settled]
    return min(frames, key=lambda a: sum(distance(a[n][0], b[n][0]) for b in frames for n in names))


def prepare_ankles(initial, goals, feet, support, weight, progress):
    targets = []
    for side, original in enumerate(feet):
        if side == support:
            timing = clamp((progress - .48) / .52)
        else:
            timing = clamp((progress - .09) / .54)
        travel = goals[side][0] - initial[side].translation
        planar = math.hypot(travel.x, travel.y)
        lift = min(9.0, max(0.0, (planar - 5.0) * .18)) * math.sin(math.pi * timing)**2
        arc = mix(initial[side].translation, goals[side][0], ease(timing)) + u.Vector(0, 0, lift)
        anchor = weight * ease(progress / .18)
        new = mix(original.translation, arc, anchor)
        rotation = slerp(original.rotation, slerp(initial[side].rotation, goals[side][1], ease(timing)), anchor)
        targets.append((new, rotation))
    return targets


def project_hip(preferred, rotation, offsets, legs, targets, original, weight):
    hip = preferred
    for axis_weight in (1.0, .55, .0):
        hip = u.Vector(mix(original.x, preferred.x, axis_weight), mix(original.y, preferred.y, axis_weight), preferred.z)
        ceilings = []
        for offset, (upper, lower), (ankle, _) in zip(offsets, legs, targets):
            vector = u.MathLibrary.quat_rotate_vector(rotation, offset)
            remaining = (upper + lower - 1.0)**2 - (hip.x + vector.x - ankle.x)**2 - (hip.y + vector.y - ankle.y)**2
            if remaining <= 1.0:
                break
            ceilings.append(ankle.z + math.sqrt(remaining) - vector.z)
        if len(ceilings) == len(targets):
            hip.z = min(hip.z, mix(max(hip.z, original.z), min(ceilings), weight))
            return hip
    return original


def fit_knees(preferred, rotation, offsets, lengths, ankles, cosines, weight, support, priority):
    """Fit two desired knee angles without moving either ankle target."""
    hip = u.Vector(preferred.x, preferred.y, preferred.z)
    for _ in range(5):
        update = u.Vector()
        for side, (offset, (upper, lower), (ankle, _), cosine) in enumerate(zip(offsets, lengths, ankles, cosines)):
            desired = math.sqrt(max(.01, upper*upper + lower*lower - 2.0*upper*lower*cosine))
            delta = hip + u.MathLibrary.quat_rotate_vector(rotation, offset) - ankle
            influence = 1.0 + priority if side == support else 1.0 - priority
            update -= unit(delta) * clamp(delta.length()-desired, -12.0, 12.0) * influence
        hip.x = clamp(hip.x + .13*update.x*weight, preferred.x-9.0, preferred.x+9.0)
        hip.y = clamp(hip.y + .13*update.y*weight, preferred.y-9.0, preferred.y+9.0)
        hip.z = clamp(hip.z + .29*update.z*weight, preferred.z-15.0, preferred.z+15.0)
    return hip


def solve_leg(hip, ankle, pole, upper, lower, authored):
    direction = unit(ankle - hip)
    pole = unit(pole - direction * pole.dot(direction))
    if pole.length() < .1:
        pole = unit((authored[1] - authored[0]).cross(direction).cross(direction) * -1.0)
    reach = clamp(distance(hip, ankle), abs(upper - lower) + .07, upper + lower - .07)
    along = (upper * upper - lower * lower + reach * reach) / (2.0 * reach)
    knee = hip + direction * along + pole * math.sqrt(max(0.0, upper * upper - along * along))
    end = hip + direction * reach
    thigh_swing = u.MathLibrary.quat_find_between_vectors(authored[1] - authored[0], knee - hip)
    calf_swing = u.MathLibrary.quat_find_between_vectors(authored[2] - authored[1], end - knee)
    return thigh_swing, calf_swing, distance(end, ankle)


def author(mesh, request, case, config):
    definition = u.load_asset(request["attack"])
    montage = prop(definition, "montage")
    assert montage.get_path_name() == request["montage"] and case["montage"] == request["capture_montage"]
    assert str(prop(prop(montage, "slot_anim_tracks")[0], "slot_name")) == "DefaultSlot", montage
    sequence, track = shared["final_track"](montage)
    assert sequence.get_path_name() == request["sequence"]
    route = montage.get_path_name().split(".")[0]
    references = set(u.EditorAssetLibrary.find_package_referencers_for_asset(sequence.get_path_name(), True))
    assert references == {route}, (sequence, references)
    model = prop(sequence, "data_model_interface")
    assert model.get_number_of_transform_curves() == 0, sequence
    frames = model.get_number_of_frames()
    fps = frames / sequence.get_play_length()
    length = lib.get_sequence_length(montage)
    events = shared["milestones"](montage)
    protected = max((time + duration for name, time, duration in events if name != "Project_JComboWindow"), default=0.0)
    handoff, = (value for value in lib.get_meta_data(montage) if isinstance(value, u.Project_JMontageLocomotionHandoff))
    release = prop(handoff, "recovery_start")
    minimum = track[0][0]
    if request.get("fit_after_travel"):
        quiet = [sample for sample in case["samples"] if sample[0] >= request["start"] and sample[7] == "Walking"][:4]
        assert len(quiet) == 4 and max(math.hypot(*s[6][:2]) for s in quiet) < 48.0, (montage, "Travel still active")
        minimum = max(minimum, quiet[0][0])
    else:
        minimum = max(minimum, release)
    protected = max(protected, minimum)
    _, clip_rate = shared["source_position"](track, protected)
    begin = max(request["start"], protected + .017 + 1.0 / (fps * clip_rate))
    finish = request["arrive"]
    assert begin + .09 < finish < length - .01, (montage, begin, finish, length)
    last_key = min(frames, math.ceil(track[-1][3] * fps))
    restore_key = min(frames, last_key + max(3, round(fps * .18)))
    start_key = math.ceil(shared["source_position"](track, begin)[0] * fps)
    begin = shared["montage_position"](track, start_key / fps)

    root_name = config.get("root_bone", "root")
    hip_name = config.get("pelvis", "pelvis")
    legs = [Leg(**leg) for leg in config["legs"]]
    assert str(mesh.get_bone_parent(hip_name)) == root_name, (mesh, hip_name)
    for leg in legs:
        assert [str(mesh.get_bone_parent(b)) for b in (leg.thigh, leg.calf, leg.foot)] == [hip_name, leg.thigh, leg.calf]
    guard = guard_pose(case, [hip_name, *(name for leg in legs for name in (leg.thigh, leg.calf, leg.foot))], root_name)
    raw = [api.get_anim_pose_at_frame(sequence, i, options) for i in range(frames + 1)]
    anchor = raw[start_key]
    anchor_hip = pose(anchor, hip_name)
    initial_feet = [pose(anchor, leg.foot) for leg in legs]
    start_knees = [math.acos(knee_cosine(*(pose(anchor, name).translation for name in (leg.thigh, leg.calf, leg.foot)))) for leg in legs]
    guard_knees = [math.acos(knee_cosine(*(guard[name][0] for name in (leg.thigh, leg.calf, leg.foot)))) for leg in legs]
    prior = raw[max(0, start_key - 1)]
    support = min(range(2), key=lambda s: (pose(anchor, legs[s].toe).translation.z
        + .55 * distance(pose(prior, legs[s].toe).translation, pose(anchor, legs[s].toe).translation)))
    support = request.get("support_side", support)
    root_goal = pose(raw[min(frames, round(shared["source_position"](track, finish)[0] * fps))], root_name)
    guard_feet = [(root_goal.transform_location(guard[leg.foot][0]), root_goal.rotation * guard[leg.foot][1]) for leg in legs]
    max_move = request.get("max_step_cm", 55.0)
    goals = [(initial.translation + unit(target - initial.translation) * min(max_move, distance(target, initial.translation)), rotation)
             for initial, (target, rotation) in zip(initial_feet, guard_feet)]
    foot_weight = request.get("step_strength", .0)
    hip_weight = request.get("hip_strength", .95)
    guard_shift = request.get("guard_shift", request.get("hip_shift", .24) * foot_weight)
    support_priority = clamp(request.get("support_priority", 0.0))
    max_lift = request.get("max_lift_cm", 35.0)
    return_to_source = request.get("return_to_source", (length, length + .01))
    bone_names = (hip_name, *(name for leg in legs for name in (leg.thigh, leg.calf, leg.foot)))
    tracks = {bone: ([], [], []) for bone in bone_names}
    timeline = []
    raw_peaks = {leg.foot: [0.0, begin] for leg in legs}
    previous_knees = None
    previous_moment = begin
    for index in range(start_key, restore_key + 1):
        frame = raw[index]
        moment = shared["montage_position"](track, index / fps)
        progress = clamp((moment - begin) / (finish - begin))
        falloff = 1.0 - ease((index - last_key) / max(1, restore_key - last_key))
        falloff *= 1.0 - ease((moment - return_to_source[0]) / (return_to_source[1] - return_to_source[0]))
        root = pose(frame, root_name)
        pelvis = pose(frame, hip_name)
        feet = [pose(frame, leg.foot) for leg in legs]
        target = root.transform_location(guard[hip_name][0])
        climb = ease(progress)
        amount = ease(progress / .24) * falloff
        rise = mix(anchor_hip.translation.z, target.z, climb)
        preferred = u.Vector(pelvis.translation.x, pelvis.translation.y,
                             pelvis.translation.z + clamp(rise - pelvis.translation.z, -max_lift, max_lift) * hip_weight * amount)
        transfer = (target - pelvis.translation) * (guard_shift * climb * falloff)
        preferred.x += clamp(transfer.x, -12.0, 12.0)
        preferred.y += clamp(transfer.y, -12.0, 12.0)
        pelvis_q = slerp(pelvis.rotation, root.rotation * guard[hip_name][1],
                        climb * request.get("pelvis_turn", .30) * falloff)
        ankles = prepare_ankles(initial_feet, goals, feet, support, foot_weight * falloff, progress)
        offsets = [pose(frame, leg.thigh, local).translation for leg in legs]
        authored = [[pose(frame, name) for name in (leg.thigh, leg.calf, leg.foot)] for leg in legs]
        bends = [math.degrees(math.acos(knee_cosine(a.translation, b.translation, c.translation))) for a,b,c in authored]
        if previous_knees is not None and index <= last_key:
            for leg, old, new in zip(legs, previous_knees, bends):
                speed = (new - old) / (moment - previous_moment)
                raw_peaks[leg.foot] = max(raw_peaks[leg.foot], [speed, moment])
        previous_knees, previous_moment = bends, moment
        lengths = [(distance(a.translation, b.translation), distance(b.translation, c.translation)) for a,b,c in authored]
        knee_weight = amount * request.get("knee_strength", 0.0)
        if knee_weight:
            cosines = [math.cos(mix(start, end, climb)) for start, end in zip(start_knees, guard_knees)]
            preferred = fit_knees(preferred, pelvis_q, offsets, lengths, ankles, cosines,
                                  knee_weight, support, support_priority * (1.0 - ease((progress - .50) / .43)))
        hip = project_hip(preferred, pelvis_q, offsets, lengths, ankles, pelvis.translation, amount)
        timeline.append([index, moment, hip, pelvis_q, root, pelvis, ankles, offsets, authored, lengths])

    # Limit the vertical speed in montage time across sampling-rate seams.
    # A backward pass also removes spikes forced by the next frame's reach limit.
    max_rate = request.get("pelvis_speed_cm_s", 220.0)
    for order in (timeline, list(reversed(timeline))):
        for previous, entry in zip(order, order[1:]):
            height = previous[2].z + max_rate * abs(entry[1] - previous[1])
            if entry[0] > start_key and entry[0] <= last_key:
                entry[2].z = min(entry[2].z, height)

    edits = {}
    maximum_error = 0.0
    for index, _, hip, pelvis_q, root, pelvis, ankles, offsets, authored, lengths in timeline:
        if index <= start_key or index >= restore_key:
            continue
        local_hip = u.MathLibrary.quat_rotate_vector(inverse(root.rotation), hip - root.translation)
        adjusted = {hip_name: (local_hip, inverse(root.rotation) * pelvis_q)}
        for leg, (target, foot_q), offset, (a,b,c), (upper,lower) in zip(legs, ankles, offsets, authored, lengths):
            start = hip + u.MathLibrary.quat_rotate_vector(pelvis_q, offset)
            thigh_delta, calf_delta, error = solve_leg(start, target, b.translation - a.translation, upper, lower,
                                                      (a.translation,b.translation,c.translation))
            maximum_error = max(maximum_error, error)
            thigh_q, calf_q = thigh_delta * a.rotation, calf_delta * b.rotation
            adjusted[leg.thigh] = (None, inverse(pelvis_q) * thigh_q)
            adjusted[leg.calf] = (None, inverse(thigh_q) * calf_q)
            adjusted[leg.foot] = (None, inverse(calf_q) * foot_q)
        edits[index] = adjusted
    assert maximum_error < request.get("max_contact_error_cm", 3.0), (sequence, maximum_error)

    for i, frame in enumerate(raw):
        for bone, (positions, orientations, scales) in tracks.items():
            transform = pose(frame, bone, local)
            translation, rotation = edits.get(i, {}).get(bone, (None, transform.rotation))
            positions.append(translation if translation is not None else transform.translation)
            orientation = shared["same_hemisphere"](rotation.to_tuple(), orientations[-1].to_tuple()) if orientations else rotation.to_tuple()
            orientations.append(shared["quat"](orientation))
            scales.append(transform.scale3d)
    return definition, montage, sequence, tracks, dict(start=begin, arrive=finish, recovery_start=release,
        montage_length=length, maximum_ankle_error_cm=maximum_error, support=legs[support].foot,
        raw_knee_extension_deg_s=raw_peaks, events=events)


def main():
    config = json.loads(Path(os.environ["PROJECT_J_RECOVERY_REQUEST"]).read_text(encoding="utf-8-sig"))
    report = Path(config["report"])
    root = Path(u.Paths.project_dir()).resolve()
    mesh = u.load_asset(config["mesh"])
    cases = {}
    for file in config["captures"]:
        cases.update(json.loads(Path(file).read_text(encoding="utf-8-sig"))["cases"])
    results = {}
    rows = {}
    for role, request in config["attacks"].items():
        try:
            rows[role] = author(mesh, request, cases[role + "-idle"], config)
            results[role] = rows[role][-1]
        except AssertionError as failure:
            results[role] = {"failure": str(failure)}
            u.log_warning(f"Attack recovery preview rejected {role}: {failure}")
    if os.environ.get("PROJECT_J_RECOVERY_APPLY") == "1":
        assert "-run=pythonscript" in u.SystemLibrary.get_command_line().lower(), "Save only in a commandlet"
        assert rows, results
        backups = shared["archive_originals"](root, report, [asset for definition, _, sequence, _, _ in rows.values()
                                                                   for asset in (definition, sequence)])
        try:
            shared["apply_tracks"](mesh, rows)
        except Exception:
            shared["restore_originals"](backups)
            raise
    report.write_text(json.dumps(results, indent=2), encoding="utf8")
    u.log(f"PROJECT_J_ATTACK_LOWER_RECOVERY_COMPLETE {len(rows)}")


if __name__ == "__main__":
    main()
