"""Author a safe outside pose in a Spellblade recovery tail from final-pose captures.

Run through the editor Python commandlet. The same captured skeleton space is
used for the two-bone solve and the clearance score. Local rotation offsets
are baked into the leaf sequence after the attack's gameplay windows.
"""

from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import runpy
from statistics import median
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from RecoveryClearance import BONES, gaps

shared = runpy.run_path(str(Path(__file__).with_name("Build-AttackRecovery.py")))
prop = shared["prop"]
ease = shared["ease"]
quat = shared["quat"]
api = shared["API"]
math_lib = u.MathLibrary
inverse = math_lib.quat_inversed
rotate = math_lib.quat_rotate_vector
slerp = math_lib.quat_slerp
between = math_lib.quat_find_between_vectors

SIDES = ("r", "l")
ARMS = {side: tuple(name + "_" + side for name in ("clavicle", "upperarm", "lowerarm", "hand")) for side in SIDES}
EDITED = tuple(bone for names in ARMS.values() for bone in names[1:])


def unit(vec):
    return vec / max(.000001, vec.length())


def position_between(a, b, t):
    return a + (b - a) * t


@dataclass
class Frame:
    time: float
    points: dict
    rotations: dict
    weapon: tuple
    grip: float


def read_frames(case):
    indices = {bone: case["bone_names"].index(bone) for bone in (*BONES, "clavicle_l", "clavicle_r")}
    frames = []
    for row in case["samples"]:
        if not all(row[9][:2]):
            continue
        points = {bone: u.Vector(*row[3][i]) for bone, i in indices.items()}
        rotations = {bone: quat(row[4][i]) for bone, i in indices.items()}
        weapon = tuple(u.Vector(*p) if p else None for p in row[9])
        # The requested grip and the evaluated hand can briefly disagree during its blend.
        grip = ease((18.0 - (points["hand_l"] - weapon[2]).length())/12.0) if row[10] and weapon[2] else 0.0
        frames.append(Frame(row[0], points, rotations, weapon, grip))
    assert frames, "No evaluated blade sockets"
    return frames


def interpolated(frames, time, index):
    while index < len(frames)-2 and frames[index+1].time < time:
        index += 1
    a, b = frames[index:index+2]
    amount = min(1.0, max(0.0, (time-a.time)/max(.00001, b.time-a.time)))
    return index, Frame(time, {n: position_between(p,b.points[n],amount) for n,p in a.points.items()},
        {n: slerp(q,b.rotations[n],amount) for n,q in a.rotations.items()},
        tuple(position_between(p,q,amount) if p and q else p for p,q in zip(a.weapon,b.weapon)),
        a.grip + (b.grip-a.grip)*amount)


def body_axes(points):
    right = unit(points["upperarm_r"] - points["upperarm_l"])
    up = unit(points["neck_01"] - points["spine_02"])
    front = unit(right.cross(up))
    up = unit(front.cross(right))
    return right, front, up


def fit_arm(frame, side, target, pole_offset, hand_rotation):
    clavicle, arm, forearm, hand = ARMS[side]
    a, b, c = (frame.points[name] for name in (arm, forearm, hand))
    upper, lower = (b-a).length(), (c-b).length()
    direction = unit(target-a)
    reach = min(upper+lower-.08, max(abs(upper-lower)+.08, (target-a).length()))
    along = (upper*upper - lower*lower + reach*reach)/(2.0*reach)
    pole = b-a + pole_offset
    pole -= direction*pole.dot(direction)
    if pole.length() < .02:
        original = b-a
        pole = original-direction*original.dot(direction)
    if pole.length() < .02:
        right, front, _ = body_axes(frame.points)
        axis = right if abs(right.dot(direction)) < abs(front.dot(direction)) else front
        pole = axis-direction*axis.dot(direction)
    pole = unit(pole)
    elbow = a + direction*along + pole*math.sqrt(max(0.0, upper*upper-along*along))
    wrist = a + direction*reach
    arm_rotation = between(b-a, elbow-a) * frame.rotations[arm]
    forearm_rotation = between(c-b, wrist-elbow) * frame.rotations[forearm]
    old_arm = inverse(frame.rotations[clavicle]) * frame.rotations[arm]
    old_forearm = inverse(frame.rotations[arm]) * frame.rotations[forearm]
    old_hand = inverse(frame.rotations[forearm]) * frame.rotations[hand]
    delta = {arm: inverse(old_arm) * inverse(frame.rotations[clavicle]) * arm_rotation,
             forearm: inverse(old_forearm) * inverse(arm_rotation) * forearm_rotation,
             hand: inverse(old_hand) * inverse(forearm_rotation) * hand_rotation}
    return elbow, wrist, delta


@dataclass(frozen=True)
class OutsidePose:
    # Right-hand waypoint and blade heading in the attack's chest plane.
    wrist: tuple
    heading: tuple
    left_wrist: tuple = ()
    influence: float = 1.0


def adjusted(frame, amount, choice):
    amount *= choice.influence
    points = dict(frame.points)
    right, front, up = body_axes(points)
    hand_r = points["hand_r"]
    hand_q = frame.rotations["hand_r"]
    blade = frame.weapon
    target = points["upperarm_r"] + right*choice.wrist[0] + front*choice.wrist[1] + up*choice.wrist[2] if any(choice.wrist) else hand_r
    heading = right*choice.heading[0] + front*choice.heading[1] + up*choice.heading[2]
    q = u.Quat(0.,0.,0.,1.)
    deltas = {}
    if any(choice.heading):
        axis = unit(blade[1]-blade[0])
        desired = unit(heading)
        q = slerp(q,between(axis,desired),amount)
    move_right = any(choice.wrist) or any(choice.heading)
    if move_right:
        points["lowerarm_r"], points["hand_r"], deltas = fit_arm(
            frame,"r",position_between(hand_r,target,amount),right*(13*amount if any(choice.wrist) else 0.),q*hand_q)
    weapon = tuple(points["hand_r"] + rotate(q,p-hand_r) if p else None for p in blade)
    if choice.left_wrist or (frame.grip and move_right):
        current = points["hand_l"]
        target = current
        if choice.left_wrist:
            lateral,forward,height = choice.left_wrist
            outside = points["upperarm_l"] - right*lateral + front*forward + up*height
            target = position_between(current,outside,amount*(1.0-frame.grip))
        if frame.grip and weapon[2]:
            target += (weapon[2]-blade[2])*frame.grip
        hand_q = slerp(frame.rotations["hand_l"],q*frame.rotations["hand_l"],frame.grip)
        points["lowerarm_l"], points["hand_l"], corrections = fit_arm(
            frame,"l",target,right*(-14*amount if choice.left_wrist else 0.),hand_q)
        deltas.update(corrections)
    return points, weapon[:2], deltas


def clearance(points, weapon):
    values = gaps({n: points[n].to_tuple() for n in BONES}, tuple(p.to_tuple() for p in weapon))
    return min(values.values()), sum(max(0., 1.25-value)**2 for value in values.values())


def weight(time, start, entry, leave, end):
    return ease((time-start)/max(.008,entry-start)) * ease((end-time)/max(.008,end-leave))


def select_pose(frames, timing, want_blade, want_left):
    candidates = []
    left_points = ((20,17,-9),(27,11,-17),(21,25,13),(11,32,-19)) if want_left else ()
    if want_left:
        candidates.extend(OutsidePose((0,0,0),(0,0,0),point,value) for point in left_points for value in (.64,1.0))
    if want_blade:
        wrists = ((0,0,0),(20,32,-10),(20,32,8),(31,12,-12),(31,12,12),
                  (3,43,-8),(3,43,12),(14,-28,10),(15,15,-25),(27,8,-28),(26,-10,-22))
        headings = ((0,0,0),(1,.25,.53),(1,.25,-.75),(.5,1,-.55),(.4,1,.7),(.25,-1,.5),(1,-.65,.12),(.2,.1,1.))
        for wrist in wrists:
            for heading in headings:
                if any(wrist) or any(heading):
                    candidates.extend(OutsidePose(wrist,heading,left_points[0] if left_points else (),strength)
                                      for strength in (.64,1.0))
    assert candidates
    samples = [(f,weight(f.time,*timing),clearance(f.points, f.weapon[:2])) for f in frames[::2]]
    before_gap = min(value[0] for _,_,value in samples)
    before_cost = sum(value[1] for _,_,value in samples)
    best = None
    for candidate in candidates:
        worst, cost = float("inf"), 0.0
        for frame, amount, old in samples:
            if amount <= .001:
                worst, cost = min(worst,old[0]), cost + old[1]
                continue
            points, blade, _ = adjusted(frame,amount,candidate)
            minimum, penalty = clearance(points,blade)
            worst = min(worst,minimum)
            wrist_shift = (points["hand_r"] - frame.points["hand_r"]).length()
            blade_turn = 1.0 - unit(blade[1]-blade[0]).dot(unit(frame.weapon[1]-frame.weapon[0]))
            cost += penalty + .010 * wrist_shift**2 + 6.0 * blade_turn
        if worst > before_gap+.5 and (best is None or cost < best[0]):
            best = cost, worst, candidate
    # Clearing a brief overlap can take more motion even when its penalty is small.
    # Only allow that tradeoff if the entire sampled path retains a positive margin.
    assert best and (best[0] < before_cost*.9 or (best[1] > .75 and best[0] < before_cost*1.12)), (
        before_gap, before_cost, best)
    return best[2], before_gap, best[1]


def author(role, request, case, intervals):
    definition = u.load_asset(request["attack"])
    montage = prop(definition,"montage")
    assert montage.get_path_name() == request["m"]
    sequence, track = shared["final_track"](montage)
    route = montage.get_path_name().split(".")[0]
    references = set(u.EditorAssetLibrary.find_package_referencers_for_asset(sequence.get_path_name(),True))
    assert references == {route}, (sequence,references)
    model = prop(sequence,"data_model_interface")
    assert model.get_number_of_transform_curves() == 0, sequence
    count = model.get_number_of_frames()
    fps = count/sequence.get_play_length()
    events = shared["milestones"](montage)
    protected = max((at+duration for name,at,duration in events if name != "Project_JComboWindow"),default=0.0)
    frames = read_frames(case)
    intervals = sorted(row for row in intervals if protected+.012 < row[0] < track[-1][1]-.012)
    groups = []
    for row in intervals:
        if not groups or row[0]-groups[-1][-1][0] > .17:
            groups.append([])
        groups[-1].append(row)
    paths, notes = [], []
    for i, group in enumerate(groups):
        entry, leave = group[0][0], group[-1][0]
        body_parts = {row[1] for row in group}
        start = max(protected+.022,track[0][0]+.010,entry-.175)
        end = min(track[-1][1],leave+.175)
        if i:
            start = max(start,(groups[i-1][-1][0]+entry)*.5)
        if i+1 < len(groups):
            end = min(end,(leave+groups[i+1][0][0])*.5)
        if start+.022 >= leave or end <= entry:
            notes.append(dict(first_risk=entry,last_risk=leave,rejected="Insufficient editable recovery keys"))
            continue
        timing = start, max(entry,start+.055), min(leave,end-.045), end
        samples = [f for f in frames if max(protected,start-.04) < f.time < end+.024]
        try:
            candidate, before, predicted = select_pose(samples,timing,
                any(not part.endswith("_l") for part in body_parts),
                any(part.endswith("_l") for part in body_parts))
        except AssertionError as failure:
            notes.append(dict(first_risk=entry,last_risk=leave,rejected=str(failure)))
            continue
        paths.append((timing,candidate))
        notes.append(dict(first_risk=entry,last_risk=leave,start=start,end=end,
            waypoint=list(candidate.wrist),blade_heading=list(candidate.heading),left_waypoint=list(candidate.left_wrist),
            influence=candidate.influence,
            sampled_gap_before_cm=round(before,3),predicted_gap_cm=round(predicted,3)))

    leaf, offset_index = {}, 0
    # Author the path into the source keys. Reapply existing local translations and scales.
    for i in range(count+1):
        moment = shared["montage_position"](track,i/fps)
        path = next(((timing,candidate) for timing,candidate in paths if timing[0]<moment<timing[-1]),None)
        if not path:
            continue
        timing,candidate = path
        offset_index, frame = interpolated(frames,moment,offset_index)
        _, _, correction = adjusted(frame,weight(moment,*timing),candidate)
        leaf[i] = correction
    local = shared["LOCAL"]
    edit_bones = [bone for bone in EDITED if any(bone in d for d in leaf.values())]
    tracks = {bone:([],[],[]) for bone in edit_bones}
    assert tracks, (role,notes)
    for i in range(count+1):
        pose = api.get_anim_pose_at_frame(sequence,i,shared["OPTIONS"])
        for bone,(translations,rotations,scales) in tracks.items():
            transform = api.get_bone_pose(pose,bone,local)
            movement = leaf.get(i,{}).get(bone)
            rotation = transform.rotation*movement if movement else transform.rotation
            axis = rotation.to_tuple()
            axis = shared["same_hemisphere"](axis,rotations[-1].to_tuple()) if rotations else axis
            translations.append(transform.translation)
            rotations.append(quat(axis))
            scales.append(transform.scale3d)
    return definition,montage,sequence,tracks,dict(events=events,paths=notes,edited_bones=edit_bones)


def main():
    request = json.loads(Path(os.environ["PROJECT_J_RECOVERY_REQUEST"]).read_text(encoding="utf-8-sig"))
    report = Path(request["report"])
    inventory = json.loads(Path(request["inventory"]).read_text(encoding="utf-8-sig"))
    measured = json.loads(Path(request["clearance"]).read_text(encoding="utf-8-sig"))
    captures = {}
    for path in request["captures"]:
        captures.update(json.loads(Path(path).read_text(encoding="utf-8-sig"))["cases"])
    results, rows = {}, {}
    for role in request["roles"]:
        routes = [route for route in (role+"-idle",role+"-forward") if route in measured]
        # Prefer an idle witness for a recovery that penetrates while stationary.
        # A later arm swing from the locomotion cycle should not select the attack waypoint.
        idle = role+"-idle"
        witness = idle if idle in measured and measured[idle]["windows"] else min(
            routes,key=lambda route: min(value[0] for value in measured[route]["pairs"].values()))
        intervals = [row for row in measured[witness]["intervals"] if row[0] < captures[witness]["length"]]
        if not intervals:
            results[role] = {"skipped":"No body clearance issue in the measured recovery"}
            continue
        try:
            rows[role] = author(role,inventory["AM_Spellblade_Longblade_"+role],captures[witness],intervals)
        except (AssertionError, KeyError, ValueError) as failure:
            results[role] = {"rejected":str(failure),"witness":witness}
            u.log_warning(f"Recovery path rejected for {role}: {failure}")
            continue
        results[role] = rows[role][-1]
        results[role]["witness"] = witness
    if rows and os.environ.get("PROJECT_J_RECOVERY_APPLY") == "1":
        assert "-run=pythonscript" in u.SystemLibrary.get_command_line().lower(), "Save only in the commandlet"
        root = Path(u.Paths.project_dir()).resolve()
        backups = shared["archive_originals"](root,report,[asset for definition,_,sequence,_,_ in rows.values()
                                                         for asset in (definition,sequence)])
        try:
            shared["apply_tracks"](u.load_asset(request["mesh"]),rows)
        except Exception:
            shared["restore_originals"](backups)
            raise
    report.write_text(json.dumps(results,indent=2),encoding="utf8")
    u.log(f"PROJECT_J_ATTACK_CLEARANCE_COMPLETE {len(rows)}")


if __name__ == "__main__":
    main()
