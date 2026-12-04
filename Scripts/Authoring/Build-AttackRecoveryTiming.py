"""Redistribute upper-body motion within an existing, protected montage tail.

The largest changes in pose get more time in the evaluated upper-body path.
The root, pelvis, feet, notifies and montage length retain their original keys.
"""

from bisect import bisect_right
import json
import math
import os
from pathlib import Path
import runpy

import unreal as u


shared = runpy.run_path(str(Path(__file__).with_name("Build-AttackRecovery.py")))
api, local, component = (shared[k] for k in ("API","LOCAL","COMPONENT"))
prop, ease = shared["prop"], shared["ease"]
bones = ("spine_01","spine_02","spine_03","spine_04","spine_05","neck_01","neck_02","head",
         "clavicle_l","upperarm_l","lowerarm_l","hand_l","clavicle_r","upperarm_r","lowerarm_r","hand_r")
emphasis = {"spine_05":1.2,"head":1.1,"hand_l":.87,"hand_r":1.15}


def redistribute(frames, first, last, strength):
    def pose(sample):
        return {b:api.get_bone_pose(sample,b,component) for b in emphasis}

    spaces = [pose(sample) for sample in frames[first:last+1]]
    angular_motion = []
    for a,b in zip(spaces,spaces[1:]):
        movements = [weight*(shared["rotation_angle"](a[n].rotation.to_tuple(), b[n].rotation.to_tuple())
                     + .65*(a[n].translation-b[n].translation).length()) for n,weight in emphasis.items()]
        angular_motion.append(math.hypot(*movements))

    count = last-first
    assert count >= 7
    average = sum(angular_motion)/count
    assert average > .01
    # Use the adjacent intervals as well, so a single compressed animation key
    # does not create a very abrupt change in source sampling speed.
    durations = []
    for i in range(count):
        before,now,after = (angular_motion[max(0,min(count-1,j))] for j in (i-1,i,i+1))
        importance = (.25*before + .50*now + .25*after)/average
        influence = strength * (.58+.42*ease(min(i,count-i-1)/2.0))
        durations.append(1.0 + influence*(max(.38,min(2.5,importance))-1.0))
    total = sum(durations)
    timeline = [0.0]
    for d in durations:
        timeline.append(timeline[-1] + d*count/total)
    keys = {}
    for i in range(1,count):
        low = min(count-1,bisect_right(timeline,i)-1)
        portion = (i-timeline[low])/(timeline[low+1]-timeline[low])
        keys[first+i] = (first+low,first+low+1,portion)
    return keys


def author(mesh,row,window,guard_case):
    definition=u.load_asset(row["attack"])
    montage=prop(definition,"montage")
    assert montage.get_path_name()==row["m"] and row["slots"]==["DefaultSlot"]
    sequence,track=shared["final_track"](montage)
    references=set(u.EditorAssetLibrary.find_package_referencers_for_asset(sequence.get_path_name(),True))
    assert references=={montage.get_path_name().split(".")[0]},(sequence,references)
    model=prop(sequence,"data_model_interface")
    assert model.get_number_of_transform_curves()==0,sequence
    frames=model.get_number_of_frames()
    fps=frames/sequence.get_play_length()
    events=shared["milestones"](montage)
    protected=max((at+length for name,at,length in events if name!="Project_JComboWindow"),default=0.)
    begin=max(protected,track[0][0],window["begin"])
    end=min(window["end"],track[-1][1])
    first=math.ceil(shared["source_position"](track,begin)[0]*fps-1.e-6)
    # Keep the first key beyond the last notify intact, including the preceding
    # interpolation interval. The last key also matches the next authored pose.
    last=min(frames,math.floor(shared["source_position"](track,end)[0]*fps+1.e-6))
    raw=[api.get_anim_pose_at_frame(sequence,i,shared["OPTIONS"]) for i in range(frames+1)]
    align=window.get("guard_alignment")
    timing={} if align else redistribute(raw,first,last,window.get("strength",.90))
    edit_bones=(align["bone"],) if align else bones
    if align:
        guard=shared["stable_guard"](guard_case,edit_bones,"root")
        destination=shared["quat"](guard[edit_bones[0]])
        parent=str(mesh.get_bone_parent(edit_bones[0]))
    tracks={bone:([],[],[]) for bone in edit_bones}
    for index,frame in enumerate(raw):
        warp=timing.get(index)
        for bone,(positions,rotations,scales) in tracks.items():
            original=api.get_bone_pose(frame,bone,local)
            q=original.rotation
            if warp:
                a,b,f=warp
                q=u.MathLibrary.quat_slerp(api.get_bone_pose(raw[a],bone,local).rotation,
                                          api.get_bone_pose(raw[b],bone,local).rotation,f)
            if align and first < index <= last:
                time=shared["montage_position"](track,index/fps)
                alpha=ease((time-begin)/(align["arrive"]-begin))
                root=api.get_bone_pose(frame,"root",component).rotation
                original_body=api.get_bone_pose(frame,bone,component).rotation
                goal=root*destination
                arc=shared["rotation_angle"](original_body.to_tuple(),goal.to_tuple())
                target=u.MathLibrary.quat_slerp(original_body,goal,
                    min(align["strength"],align["max_degrees"]/max(.001,arc))*alpha)
                q=u.MathLibrary.quat_inversed(api.get_bone_pose(frame,parent,component).rotation)*target
            axis=q.to_tuple()
            if rotations:
                axis=shared["same_hemisphere"](axis,rotations[-1].to_tuple())
            positions.append(original.translation)
            rotations.append(shared["quat"](axis))
            scales.append(original.scale3d)
    return definition,montage,sequence,tracks,dict(events=events, first_key=first,last_key=last,
        start=shared["montage_position"](track,first/fps),end=shared["montage_position"](track,last/fps))


def main():
    req=json.loads(Path(os.environ["PROJECT_J_RECOVERY_REQUEST"]).read_text(encoding="utf-8-sig"))
    report=Path(req["report"])
    inventory=json.loads(Path(req["inventory"]).read_text(encoding="utf-8-sig"))
    mesh=u.load_asset(req["mesh"])
    cases=json.loads(Path(req["capture"]).read_text(encoding="utf-8-sig"))["cases"] if req.get("capture") else {}
    rows={role:author(mesh,inventory["AM_Spellblade_Longblade_"+role],window,cases.get(role+"-idle"))
          for role,window in req["windows"].items()}
    if os.environ.get("PROJECT_J_RECOVERY_APPLY")=="1":
        assert "-run=pythonscript" in u.SystemLibrary.get_command_line().lower()
        backups=shared["archive_originals"](Path(u.Paths.project_dir()).resolve(),report,
                  [asset for definition,_,sequence,_,_ in rows.values() for asset in (definition,sequence)])
        try:
            shared["apply_tracks"](mesh,rows)
        except Exception:
            shared["restore_originals"](backups)
            raise
    report.write_text(json.dumps({role:row[-1] for role,row in rows.items()},indent=2),encoding="utf8")
    u.log(f"PROJECT_J_ATTACK_TIMING_COMPLETE {len(rows)}")


if __name__=="__main__":
    main()
