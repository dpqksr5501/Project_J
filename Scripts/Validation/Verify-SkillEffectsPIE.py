"""Render representative montage cues in the actual MainWorld player viewport."""
import json
import math
import os
import sys
import time
import traceback
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs
author=Path(__file__).parent.parent/"Authoring"
sys.path.insert(0,str(author))
from BladeArcGuide import frame
from ForwardSlashAssets import FORWARD_OFFSET_CM
guides=json.loads((author/"BladeArcGuides.json").read_text())
check_points={name:[frame(guides[name][0],i/100) for i in range(10,91)]
              for name in ("Light01","Light02","Light03")}

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
dest = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_Standalone", PlayNumberOfClients=1, RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings, list(options))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(options))
cases = [("Light01","SM_Eclipse_Light01_0_lead"), ("Light02","SM_Eclipse_Light02_0_returning"), ("Light03","SM_Eclipse_Light03_0_finish"),
         ("RightAttack","SM_Eclipse_RightAttack_0_rift"), ("Bash4","SM_Eclipse_Bash4_0_rift"),
         ("Flurry_1","SM_Eclipse_Flurry_1_0_edge"), ("Flurry_2","SM_Eclipse_Flurry_2_0_edge"),
         ("ChordLunge","Attack_Line"), ("Kick","Hit1"), ("ShortDash","Attack2"),
         ("GroundGush","Area1"), ("GroundPulse","Area2")]
report = {"passed":False,"observed":{}}
index = 0
began = last_input = 0.
first_activation = None
first_position = None
mob_stage = 0
running = False
start = time.monotonic()
toggle = u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
attack_input = u.load_asset("/Game/Input/Actions/IA_Attack_LMB")
move = u.load_asset("/Game/Input/Actions/IA_Move")
initial_location = None
frames = set()
follow_through = {"Flurry_1":"SM_Eclipse_Flurry_1_1_edge","Flurry_2":"SM_Eclipse_Flurry_2_1_edge"}
camera_ready = False


def finish():
    dest.write_text(json.dumps(report,indent=2),encoding="utf-8")
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def matching(world, asset_name):
    if asset_name.startswith(("SM_Arc","SM_Eclipse_")):
        pawn=u.GameplayStatics.get_player_pawn(world,0)
        for comp in pawn.get_components_by_class(u.StaticMeshComponent):
            mesh=comp.get_editor_property("static_mesh")
            if mesh and mesh.get_name()==asset_name and comp.is_visible():
                return comp
        return None
    for fx in u.ObjectIterator(u.NiagaraComponent):
        if fx.get_world() == world and fx.is_active():
            asset = fx.get_asset()
            if asset and asset.get_name() == asset_name:
                return fx


def capture_player_camera(world, path):
    u.SystemLibrary.execute_console_command(world, f'HighResShot 1 filename="{path.as_posix()}"')


def check_hunt_swing(world, pawn, pc, t):
    global began,mob_stage
    kinds = ("Stickman","StoneGolem")
    if mob_stage == 4:
        for name in frames:
            assert dest.with_name(dest.stem+"-"+name+"-peak.png").is_file()
        assert all(report["trails"].values())
        for name in check_points:
            # Best approach during contact, allowing for movement after the
            # world-space burst starts. Reject body-centred placement.
            fit = report["tip_fit"][name]
            assert fit["error_cm"] < 12 and 0 < fit["inner_gap_cm"] < 40, (name, fit)
        report["passed"] = True
        finish()
        return
    kind = kinds[mob_stage//2]
    if mob_stage % 2 == 0:
        slot = next(a for a in u.GameplayStatics.get_all_actors_of_class(world,u.Project_JWorldEncounter)
                    if str(a.get_editor_property("encounter_id")) == "Hunt_"+kind+"_01")
        point = slot.get_actor_location()+u.Vector(-170,0,0)
        floor = u.SystemLibrary.line_trace_single_for_objects(world,point+u.Vector(0,0,5000),
            point-u.Vector(0,0,15000),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],False,[],u.DrawDebugTrace.NONE,True)
        assert floor and floor.to_tuple()[0], kind
        assert pawn.teleport(floor.to_tuple()[4]+u.Vector(0,0,145),pawn.get_actor_rotation())
        mob_stage += 1
        began = t
        return
    for fx in u.ObjectIterator(u.NiagaraComponent):
        if fx.get_world() != world or not fx.is_active():
            continue
        asset = fx.get_asset()
        if not asset or asset.get_name() != "NS_HuntSwing":
            continue
        parent = fx.get_attach_parent()
        if parent and kind in parent.get_owner().get_name():
            report["observed"][kind] = dict(system="NS_HuntSwing",socket=str(fx.get_attach_socket_name()))
            mob_stage += 1
            return
    assert t-began < 22, (kind,"no naturally emitted attack trail")


def tick(dt):
    global index,began,running,last_input,first_activation,first_position,initial_location,camera_ready
    try:
        assert time.monotonic()-start < 160, ("timeout", index)
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if not worlds:
            return
        world = worlds[0]
        pc = u.GameplayStatics.get_player_controller(world,0)
        pawn = u.GameplayStatics.get_player_pawn(world,0)
        t = u.GameplayStatics.get_time_seconds(world)
        if not pawn or not pc or t < 4:
            return
        if not camera_ready:
            pc.set_control_rotation(u.Rotator(pitch=-24,yaw=pc.get_control_rotation().yaw))
            camera_ready=True
        if not pawn.is_combat_mode_active():
            if t-last_input > 1:
                local_inputs(world).inject_input_vector_for_action(toggle,u.Vector(1,0,0),[],[])
                last_input = t
            return
        owner = pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
        if index==0 and not running:
            weapon = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
            if not weapon or not weapon.get_weapon_socket_transform("WeaponGroundProbe_Tip"):
                return
        if index == len(cases):
            if mob_stage == 0 and t-began < 9:
                return
            assert not matching(world,"NS_Free_Magic_Area2"), "GroundPulse still active after recovery"
            check_hunt_swing(world,pawn,pc,t)
            return
        name,system = cases[index]
        arc = system.startswith(("SM_Arc","SM_Eclipse_"))
        if name=="Light01" and t>=8.7:
            local_inputs(world).inject_input_vector_for_action(move,u.Vector(0,1,0),[],[])
        if not running:
            if t-began < 3 or t < 9:
                return
            u.SystemLibrary.execute_console_command(world,"ProjectJ.Combat.Presentation.Debug 1",pc)
            # A 30 fps viewport can skip the entire central blade crossing
            # (~25 ms). Preserve montage/blend/movement ratios while sampling.
            if name in check_points:
                u.GameplayStatics.set_global_time_dilation(world,.25)
            if name == "Light01":
                initial_location=pawn.get_actor_location()
                local_inputs(world).inject_input_vector_for_action(attack_input,u.Vector(1,0,0),[],[])
            elif name == "GroundPulse":
                ui = pc.get_component_by_class(u.Project_JPlayerUIComponent)
                ui.press_skill(5)
                ui.release_skill(5)
            else:
                attack = u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"+name)
                owner.begin_attack_presentation(attack.get_editor_property("attack_tag"))
                montage = attack.get_editor_property("montage")
                assert pawn.get_mesh().get_anim_instance().montage_play(montage) > 0, name
            began,running = t,True
            return
        assert t-began < 6, (name,"no visual activation")
        fx = matching(world,system if arc else "NS_Free_Magic_"+system)
        if first_activation is None:
            if not fx:
                return
            first_activation = t
            first_position = list(fx.get_world_location().to_tuple())
            if arc:
                assert not fx.get_attach_parent()
                report.setdefault("trails",{})[name]=bool(matching(world,"NS_CombatTrail"))
        if name=="GroundPulse" and t-first_activation < .085:
            return
        if arc:
            if fx:
                if not report["trails"][name]:
                    report["trails"][name] = bool(matching(world,"NS_CombatTrail"))
                assert (fx.get_world_location()-u.Vector(*first_position)).length()<1, name
                if name in check_points and t-first_activation<.12:
                    counts=report.setdefault("contact_samples",{})
                    counts[name]=counts.get(name,0)+1
                    weapon=pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
                    tip=weapon.get_weapon_socket_transform("WeaponGroundProbe_Tip").translation
                    actual=u.MathLibrary.inverse_transform_location(fx.get_world_transform(),tip).to_tuple()
                    point,axis,_=min(check_points[name],key=lambda row:math.dist(actual,row[0]))
                    err=math.dist(actual,point)
                    best=report.setdefault("tip_fit",{})
                    if name not in best or err<best[name]["error_cm"]:
                        offset=sum((x-y)*d for x,y,d in zip(actual,point,axis))
                        best[name]=dict(error_cm=round(err,2),inner_gap_cm=round(8+FORWARD_OFFSET_CM-offset,2))
            if name in follow_through:
                other=matching(world,follow_through[name])
                if other:
                    report.setdefault("second_swing",{})[name]=follow_through[name]
                if t-began<1.5:
                    return
                assert name in report.get("second_swing",{}) and not other, name
            elif t-first_activation>=.107 and name not in frames:
                frames.add(name)
                capture_player_camera(world,dest.with_name(dest.stem+"-"+name+"-peak.png"))
            if t-first_activation < .85:
                return
            assert not fx, (name,"burst did not finish")
            if name=="Light01":
                report["moving_lmb_cm"]=(pawn.get_actor_location()-initial_location).length()
                assert report["moving_lmb_cm"]>10
        sample = dict(system=system,position=first_position,
                      elapsed=round(t-began,3))
        if name=="GroundPulse":
            shot = dest.with_name(dest.stem+"-"+name+".png")
            capture_player_camera(world,shot)
            sample["capture"]=shot.name
        report["observed"][name]=sample
        if name in check_points:
            u.GameplayStatics.set_global_time_dilation(world,1.)
        index += 1
        running = False
        first_activation = None
        began = t
    except Exception:
        report["error"] = traceback.format_exc()
        finish()


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
