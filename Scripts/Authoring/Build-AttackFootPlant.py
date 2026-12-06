"""Bake grounded foot support and recovery steps into a montage's private leaf.

The guard and the available recovery window come from evaluated stationary
playback. Attack windows and gameplay root keys stay in their existing owner.
The destination supports the ordinary blend-out and movement/combos still use
their existing handoff. Run through the editor Python commandlet.
"""

import json
import math
import os
from pathlib import Path
import runpy

import unreal as u


lower = runpy.run_path(str(Path(__file__).with_name("Build-AttackLowerRecovery.py")))
shared = lower["shared"]
prop, pose = lower["prop"], lower["pose"]
api, lib = lower["api"], lower["lib"]
local, options = lower["local"], lower["options"]
ease, mix, inverse = lower["ease"], lower["mix"], lower["inverse"]
rotate = u.MathLibrary.quat_rotate_vector
slerp = u.MathLibrary.quat_slerp


def recovery_window(case, track, events, fit_transfer, clearance_arc):
    active = case["samples"]
    length = case["length"]
    fade = next((row[0] for row in active if not row[8]), length)
    protected = max((at + duration for name, at, duration in events if name != "Project_JComboWindow"), default=0.0)
    tail = .22 if clearance_arc else .14 if fit_transfer else .055
    end = min(length-.025, track[-1][1]-.015, fade+tail)
    earliest = max(protected+.022, track[0][0]+.011, end-(.66 if fit_transfer else .60))
    if fit_transfer:
        edge = next(row for row in reversed(active) if row[0] <= end)
        # During root return the reported speed can spike while the capsule
        # moves only a few centimeters. Keep the authored root keys and use
        # measured support displacement to admit the closing steps.
        def stable(row):
            return row[7] == "Walking" and math.dist(row[1][:2],edge[1][:2]) <= 13.0
    else:
        def stable(row):
            return row[7] == "Walking" and math.hypot(*row[6][:2]) < 18.0
    moving = [row[0] for row in active if earliest <= row[0] <= end and not stable(row)]
    if moving:
        earliest = max(earliest, moving[-1]+.012)
    for i in range(len(active)-2):
        group = active[i:i+3]
        if group[0][0] >= earliest and group[-1][0] <= end and all(map(stable,group)):
            start = group[0][0]
            assert end-start >= .175, ("short grounded recovery", start, end)
            return start, end, fade
    raise AssertionError(("no stable support before fade", earliest, end))


def bounded(point, candidate, horizontal, vertical):
    delta = candidate-point
    span = math.hypot(delta.x,delta.y)
    z = max(-vertical,min(vertical,delta.z))
    scale = min(1.,horizontal/max(.001,span))
    return point + u.Vector(delta.x*scale,delta.y*scale,z)


def step(initial, destination, progress, swing, clearance, around=None):
    start, end = swing
    phase = max(0.,min(1.,(progress-start)/(end-start)))
    weight = ease(phase)
    point = mix(initial[0],destination[0],weight)
    if around is not None:
        a,b = initial[0]-around,destination[0]-around
        start_angle = math.atan2(a.y,a.x)
        turn = (math.atan2(b.y,b.x)-start_angle+math.pi)%(2.*math.pi)-math.pi
        radius = mix(math.hypot(a.x,a.y),math.hypot(b.x,b.y),weight)
        direction = start_angle + turn*weight
        outside = around+u.Vector(radius*math.cos(direction),radius*math.sin(direction),point.z-around.z)
        # Leave room for the knee when the straight chord would cross close to
        # the hips. A bounded arc preserves the boot's authored side of the body.
        point = bounded(point,outside,10.,0.)
    point.z += clearance * math.sin(math.pi*phase)**2
    return point,slerp(initial[1],destination[1],weight)


def author(mesh, row, case, fit_transfer, clearance_arc, knee_speed, bent_transfer=False):
    definition = u.load_asset(row["attack"])
    montage = prop(definition,"montage")
    assert montage.get_path_name() == row["m"]
    assert row["slots"] == ["DefaultSlot"], "Uses the existing locomotion legs"
    sequence, track = shared["final_track"](montage)
    references = set(u.EditorAssetLibrary.find_package_referencers_for_asset(sequence.get_path_name(),True))
    assert references == {montage.get_path_name().split(".")[0]}, (sequence,references)
    model = prop(sequence,"data_model_interface")
    assert model.get_number_of_transform_curves() == 0, sequence
    count = model.get_number_of_frames()
    fps = count/sequence.get_play_length()
    events = shared["milestones"](montage)
    start, finish, fade = recovery_window(case,track,events,fit_transfer,clearance_arc)
    key_start = math.ceil(shared["source_position"](track,start)[0]*fps)
    key_finish = math.ceil(shared["source_position"](track,finish)[0]*fps)
    key_end = min(count,math.ceil(track[-1][3]*fps))
    start = shared["montage_position"](track,key_start/fps)
    finish = shared["montage_position"](track,key_finish/fps)
    assert key_start < key_finish <= key_end

    hip_name, spine_name, root_name = "pelvis", "spine_01", "root"
    legs = [lower["Leg"](*(name+"_"+side for name in ("thigh","calf","foot","ball"))) for side in ("l","r")]
    assert str(mesh.get_bone_parent(spine_name)) == hip_name
    assert str(mesh.get_bone_parent(hip_name)) == root_name
    for leg in legs:
        assert [str(mesh.get_bone_parent(n)) for n in (leg.thigh,leg.calf,leg.foot)] == [hip_name,leg.thigh,leg.calf]
    guard_names = [hip_name, *(n for leg in legs for n in (leg.thigh,leg.calf,leg.foot))]
    guard = lower["guard_pose"](case,guard_names,root_name)
    raw = [api.get_anim_pose_at_frame(sequence,i,options) for i in range(count+1)]
    anchor = raw[key_start]
    root = pose(anchor,root_name)
    initial = [(u.MathLibrary.inverse_transform_location(root,pose(anchor,l.foot).translation),inverse(root.rotation)*pose(anchor,l.foot).rotation)
               for l in legs]
    final = [guard[leg.foot] for leg in legs]
    around = u.MathLibrary.inverse_transform_location(root,pose(anchor,hip_name).translation) if clearance_arc else None
    strides = [math.hypot(b[0].x-a[0].x,b[0].y-a[0].y) for a,b in zip(initial,final)]
    start_knees = [lower["knee_cosine"](*(pose(anchor,n).translation for n in (leg.thigh,leg.calf,leg.foot))) for leg in legs]
    bend = max(180.-math.degrees(math.acos(knee)) for knee in start_knees)
    # Take the larger step first so that the second has some weight-bearing support.
    # If one foot already stands in the guard footprint it stays mostly planted.
    first = max(range(2),key=lambda side: strides[side])
    swings = [(.6,1.),(.6,1.)]
    swings[first] = (.06,.56) if not fit_transfer else (.03,.63)
    if strides[1-first] < 7.:
        swings[first] = (.07,.89)
    lifts = [min(10.0 if clearance_arc else 16.0,max(0.0,(length-3.)*.28)) for length in strides]
    if bent_transfer:
        assert fit_transfer and around is not None and bend >= 20. and max(strides) >= 22., (
            "no substantial bent-knee step to author", round(bend,2), strides)
        if min(strides) >= 14.:
            # Choose the lower boot closer to the hips as the initial support.
            # Limit the importance of stride size so it cannot hide the weight shift.
            scores = [(p[0].z-around.z)+.20*math.hypot(p[0].x-around.x,p[0].y-around.y)
                      +.085*stride for p,stride in zip(initial,strides)]
            first = 1-min(range(2),key=scores.__getitem__)
        single_step = strides[1-first] < 12.
        swings = [(.64,1.),(.64,1.)]
        swings[first] = (.14,.90) if single_step else (.12,.64)
        lifts = [min(13.,max(0.,(stride-5.)*.32)) for stride in strides]
    if fit_transfer:
        end_knees = [lower["knee_cosine"](*(guard[n][0] for n in (leg.thigh,leg.calf,leg.foot))) for leg in legs]

    tracks = {n:([],[],[]) for n in (hip_name,spine_name,*(n for l in legs for n in (l.thigh,l.calf,l.foot)))}
    largest_error = 0.
    last_time = start
    last_angles = [math.acos(lower["knee_cosine"](*(pose(anchor,n).translation for n in (leg.thigh,leg.calf,leg.foot)))) for leg in legs]
    for index, frame in enumerate(raw):
        edits = {}
        if key_start < index <= key_end:
            clock = shared["montage_position"](track,index/fps)
            progress = min(1.,(clock-start)/(finish-start))
            # Arrive with the same feet the locomotion guard will use. Leave torso
            # component motion intact so existing weapon clearance stays authored.
            enter = ease(progress/.20)
            root = pose(frame,root_name)
            pelvis,spine = pose(frame,hip_name),pose(frame,spine_name)
            guard_hip = root.transform_location(guard[hip_name][0])
            settle = ease((progress-.43)/.57)
            hip = mix(pelvis.translation,bounded(pelvis.translation,guard_hip,10.,15.),settle)
            if bent_transfer:
                support_point = root.transform_location(initial[1-first][0])
                lean = bounded(hip,u.Vector(support_point.x,support_point.y,hip.z),6.,0.)-hip
                # Shift weight while both feet are low, then let the pelvis
                # return over the new support as the first foot lands.
                transfer = ease(progress/.16)*(1.-ease((progress-.26)/.38))
                hip += lean*transfer
            hips = []
            lengths = []
            goals = []
            authored = []
            for side,leg in enumerate(legs):
                a,b,c = (pose(frame,n) for n in (leg.thigh,leg.calf,leg.foot))
                target,rotation = step(initial[side],final[side],progress,swings[side],lifts[side],around)
                goals.append((mix(c.translation,root.transform_location(target),enter),slerp(c.rotation,root.rotation*rotation,enter)))
                hips.append(pose(frame,leg.thigh,local).translation)
                lengths.append(((a.translation-b.translation).length(),(b.translation-c.translation).length()))
                authored.append((a,b,c))
            if fit_transfer:
                rise = ease((progress-.12)/.88) if bent_transfer else ease(progress)
                knee_goals = [mix(a,b,rise) for a,b in zip(start_knees,end_knees)]
                priority = .35*(1.-2.*ease((progress-.42)/.35)) if clearance_arc else .35
                support = 1-first if clearance_arc or progress < .60 else first
                hip = lower["fit_knees"](hip,pelvis.rotation,hips,lengths,goals,knee_goals,enter*.52,support,priority)
            fitted = lower["project_hip"](hip,pelvis.rotation,hips,lengths,goals,pelvis.translation,enter)
            if knee_speed:
                # Convert a per-leg extension limit into the largest hip-to-ankle
                # distance for this key. Move the pelvis first so contacts and
                # swing arcs keep their targets whenever the rig can reach them.
                delta = math.radians(knee_speed*(clock-last_time))
                reaches = []
                for (upper,below),previous in zip(lengths,last_angles):
                    angle = min(math.pi,previous+delta)
                    span = math.sqrt(upper*upper+below*below-2*upper*below*math.cos(angle))
                    reaches.append((span+1.0,0.0))
                fitted = lower["project_hip"](fitted,pelvis.rotation,hips,reaches,goals,fitted,1.0)
            hip = bounded(pelvis.translation,fitted,10.,20.)
            edits[hip_name] = (u.MathLibrary.inverse_transform_location(root,hip),None)
            edits[spine_name] = (rotate(inverse(pelvis.rotation),spine.translation-hip),None)
            for side,(leg,offset,(upper,below),(target,foot_q),(a,b,c)) in enumerate(zip(legs,hips,lengths,goals,authored)):
                start_joint = hip+rotate(pelvis.rotation,offset)
                knee = b.translation-a.translation
                guard_direction = root.transform_location(guard[leg.calf][0])-root.transform_location(guard[leg.thigh][0])
                direction = mix(knee,guard_direction,settle)
                # Translations remain authored, so compare swings to the original
                # segment vectors even after moving the hip anchor.
                thigh_swing,calf_swing,error = lower["solve_leg"](start_joint,target,direction,upper,below,
                    (a.translation,b.translation,c.translation))
                largest_error = max(largest_error,error)
                if knee_speed:
                    reach = min(upper+below,(target-start_joint).length())
                    cosine = (upper*upper+below*below-reach*reach)/(2*upper*below)
                    last_angles[side] = math.acos(max(-1.0,min(1.0,cosine)))
                thigh_q,calf_q = thigh_swing*a.rotation,calf_swing*b.rotation
                edits[leg.thigh] = (None,inverse(pelvis.rotation)*thigh_q)
                edits[leg.calf] = (None,inverse(thigh_q)*calf_q)
                edits[leg.foot] = (None,inverse(calf_q)*foot_q)
            last_time = clock
        for name,(positions,rotations,scales) in tracks.items():
            original = pose(frame,name,local)
            p,q = edits.get(name,(None,None))
            positions.append(original.translation if p is None else p)
            orientation = (original.rotation if q is None else q).to_tuple()
            if rotations:
                orientation = shared["same_hemisphere"](orientation,rotations[-1].to_tuple())
            rotations.append(shared["quat"](orientation))
            scales.append(original.scale3d)
    assert largest_error < 3.0, ("foot unreachable", sequence, largest_error)

    return definition,montage,sequence,tracks,dict(events=events,start=start,arrive=finish,fade=fade,
        step_cm=strides,first=legs[first].foot,step_lift_cm=lifts,reach_error_cm=largest_error,bend_at_start_deg=bend)


def main():
    config = json.loads(Path(os.environ["PROJECT_J_RECOVERY_REQUEST"]).read_text(encoding="utf-8-sig"))
    report = Path(config["report"])
    cases = json.loads(Path(config["capture"]).read_text(encoding="utf-8-sig"))["cases"]
    for capture in config.get("capture_overrides",[]):
        cases.update(json.loads(Path(capture).read_text(encoding="utf-8-sig"))["cases"])
    inventory = json.loads(Path(config["inventory"]).read_text(encoding="utf-8-sig"))
    mesh = u.load_asset(config["mesh"])
    montage_prefix = config.get("montage_prefix", "AM_Spellblade_Longblade_")
    rows, results = {}, {}
    for role in config["roles"]:
        try:
            rows[role] = author(mesh,inventory[montage_prefix+role],cases[role+"-idle"],
                               config.get("fit_transfer",False),config.get("clearance_arc",False),
                               config.get("max_knee_extension_deg_s",0.0),config.get("bent_transfer",False))
            results[role] = rows[role][-1]
        except (AssertionError,ValueError) as exc:
            results[role] = {"rejected":str(exc)}
            u.log_warning(f"Foot plant rejected {role}: {exc}")
    if rows and os.environ.get("PROJECT_J_RECOVERY_APPLY") == "1":
        assert "-run=pythonscript" in u.SystemLibrary.get_command_line().lower()
        backups = shared["archive_originals"](Path(u.Paths.project_dir()).resolve(),report,
            [asset for definition,_,sequence,_,_ in rows.values() for asset in (definition,sequence)])
        try:
            shared["apply_tracks"](mesh,rows)
        except Exception:
            shared["restore_originals"](backups)
            raise
    report.write_text(json.dumps(results,indent=2),encoding="utf8")
    u.log(f"PROJECT_J_ATTACK_FOOT_PLANT_COMPLETE {len(rows)}")


if __name__ == "__main__":
    main()
