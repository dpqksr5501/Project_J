"""Two-player MainWorld check. Schedule overrides live only in the unsaved QA editor."""
import datetime
import json
import os
import sys
import time
import traceback
from pathlib import Path
import unreal as u
sys.path.insert(0,str(Path(__file__).resolve().parent))
from PlayerLocomotionRegression import local_inputs

out = Path(__file__).resolve().parents[2] / "Saved/Validation/MountainDragon"
out.mkdir(parents=True, exist_ok=True)
report_path=Path(os.environ.get("PROJECT_J_STARTER_BOSS_REPORT",out/"PIE.json"))
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
editor = u.EditorLevelLibrary.get_editor_world()
def site(world):
    found = [a for a in u.GameplayStatics.get_all_actors_of_class(world, u.Project_JWorldEncounter)
             if str(a.get_editor_property("encounter_id")) == "WorldBoss.Starter.Lv1_30.B01"]
    assert len(found) == 1, len(found)
    return found[0]

enc = site(editor)
play_start, = u.GameplayStatics.get_all_actors_of_class(editor,u.PlayerStart)
original_start = play_start.get_actor_location()
play_start.set_actor_location(enc.get_actor_location()+u.Vector(720,-85,250),False,True)
assert enc.get_editor_property("daily_boss") and enc.get_editor_property("daily_start_minute_utc") == 720
now = datetime.datetime.now(datetime.timezone.utc)
enc.set_editor_property("daily_start_minute_utc", (now.hour*60 + now.minute - 1) % 1440)
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
overrides = dict(PlayNetMode="PIE_ListenServer", PlayNumberOfClients=2, RunUnderOneProcess=True, bLaunchSeparateServer=False)
original = u.ToolsetLibrary.get_object_properties(settings, list(overrides))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(overrides))
effect = u.load_asset("/Game/GEs/GE_TestDamege").generated_class()
toggle = u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
attack_input = u.load_asset("/Game/Input/Actions/IA_Attack_LMB")
health = u.get_default_object(effect).get_editor_property("modifiers")[0].get_editor_property("attribute")
api = u.AbilitySystemLibrary
def hp(actor):
    value, ok = api.get_float_attribute(actor, health)
    assert ok
    return value

def reduce_hp(actor, source, remaining):
    asc = api.get_ability_system_component(source)
    to = api.get_ability_system_component(actor)
    for _ in range(260):
        before = hp(actor)
        if before <= remaining:
            return
        asc.apply_gameplay_effect_to_target(effect,to,1.,asc.make_effect_context())
        assert hp(actor) < before, (actor.get_name(), before)
    raise AssertionError("Health threshold not reached")

def move_to_ground(pawn, pos, target):
    result = u.SystemLibrary.line_trace_single_for_objects(pawn.get_world(), pos+u.Vector(0,0,1800),pos-u.Vector(0,0,2600),
        [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],False,[pawn,target],u.DrawDebugTrace.NONE,True)
    if not result or not result.to_tuple()[0]:
        return False
    dest = result.to_tuple()[4]+u.Vector(0,0,100)
    return pawn.teleport(dest,u.MathLibrary.find_look_at_rotation(dest,target.get_actor_location()))

report = dict(passed=False, stages=[], attacks=[], phase=[], incoming_damage=False)
mail={}
bridges=[]
callbacks=[]
def inbox(label,entries,success):
    assert success
    mail[label]={e.get_editor_property("mail_id").export_text():str(e.get_editor_property("subject")) for e in entries}

def query_mail(when):
    def callback(label):
        def receive(entries,_cursor,success):
            inbox(label,entries,success)
        return receive
    for i,bridge in enumerate(bridges):
        if len(callbacks)>i:
            bridge.on_mail_inbox.remove_callable(callbacks[i])
        receive=callback(f"{when}{i}")
        if len(callbacks)>i: callbacks[i]=receive
        else: callbacks.append(receive)
        bridge.on_mail_inbox.add_callable_unique(receive)
        bridge.server_request_mail_inbox(u.Guid())
stage = "spawn"
since = 0.
started = time.monotonic()
def advance(name,t):
    global stage,since
    stage,since=name,t
    report["stages"].append([name,round(t,2)])
    u.log(f"DRAGON_PIE {name} {t:.2f}")

def finish(error=None):
    if error: report["error"]=error
    report_path.parent.mkdir(parents=True,exist_ok=True)
    report_path.write_text(json.dumps(report,indent=2),encoding="utf-8")
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    enc.set_editor_property("daily_start_minute_utc",720)
    play_start.set_actor_location(original_start,False,True)
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)

def tick(_delta):
    global camera, monster, render_target
    try:
        assert time.monotonic()-started < 220, ("timeout",stage,report.get("last"))
        worlds=u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds)!=2: return
        world=next(w for w in worlds if u.SystemLibrary.is_server(w))
        client=next(w for w in worlds if not u.SystemLibrary.is_server(w))
        t=u.GameplayStatics.get_time_seconds(world)
        if t<1: return
        area=site(world)
        players=[p for p in u.GameplayStatics.get_all_actors_of_class(world,u.Project_JPlayerCharacter) if p.is_player_controlled()]
        if len(players)!=2: return
        boss=area.get_active_npc()
        report["last"]=[round(t,1),str(area.get_editor_property("phase")),area.get_editor_property("spawn_revision"),[round(hp(p),1) for p in players]]
        if stage=="spawn":
            if not boss: return
            local_pcs=[u.GameplayStatics.get_player_controller(w,0) for w in (world,client)]
            if not all(isinstance(pc,u.Project_JPlayerController) and pc.player_state for pc in local_pcs): return
            if not u.GameplayStatics.get_player_pawn(client,0): return
            assert hp(boss)==2400 and area.get_editor_property("spawn_revision")==1
            assert len(u.GameplayStatics.get_all_actors_of_class(world,u.Project_JMountainDragon))==1
            monster=boss
            report["spawn_cm"]=list(boss.get_actor_location().to_tuple())
            report["players_distance_at_spawn"]=[(p.get_actor_location()-boss.get_actor_location()).length() for p in players]
            shapes=boss.get_components_by_class(u.SphereComponent)
            report["parts"]=[str(s.get_editor_property("component_tags")[0]) for s in shapes if s.get_editor_property("component_tags")]
            assert len(set(report["parts"]))==20
            center=boss.get_actor_location()
            # Put players within attack range while leaving room for the two production pawns.
            positions=[center+u.Vector(730,-75,0),center+u.Vector(410,160,0)]
            if not all(move_to_ground(p,q,boss) for p,q in zip(players,positions)): return
            camera_pos=center+u.Vector(800,2150,610)
            transform=u.Transform(location=camera_pos,rotation=u.MathLibrary.find_look_at_rotation(camera_pos,center+u.Vector(360,-90,80)))
            gameplay=u.get_default_object(u.GameplayStatics)
            spawned=gameplay.call_method("BeginDeferredActorSpawnFromClass",args=(world,u.SceneCapture2D.static_class(),transform,
                u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
            camera=gameplay.call_method("FinishSpawningActor",args=(spawned,transform))
            capture=camera.get_component_by_class(u.SceneCaptureComponent2D)
            capture.set_editor_property("capture_source",u.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            capture.set_editor_property("fov_angle",60.)
            exposure=capture.get_editor_property("post_process_settings")
            exposure.set_editor_property("override_auto_exposure_bias",True)
            exposure.set_editor_property("auto_exposure_bias",1.4)
            capture.set_editor_property("post_process_settings",exposure)
            render_target=u.RenderingLibrary.create_render_target2d(world,960,540,u.TextureRenderTargetFormat.RTF_RGBA8)
            capture.set_editor_property("texture_target",render_target)
            capture.set_editor_property("capture_every_frame",True)
            bridges.extend(pc.get_component_by_class(u.Project_JMMOClientBridgeComponent) for pc in local_pcs)
            query_mail("before")
            report["starting_hp"]=[hp(p) for p in players]
            advance("bite",t)
            return
        if stage=="retire":
            if t-since>5 and "after_requested" not in report:
                query_mail("after")
                report["after_requested"]=True
            if t-since>14:
                assert not area.get_active_npc() and area.get_editor_property("spawn_revision")==1
                assert not u.GameplayStatics.get_all_actors_of_class(world,u.Project_JMountainDragon)
                received=[]
                for i in range(2):
                    before,after=mail[f"before{i}"],mail[f"after{i}"]
                    awarded=[after[k] for k in after.keys()-before.keys()]
                    assert awarded==["MAIL_FIELDBOSS_REWARD"], (i,awarded)
                    received.append(len(awarded))
                report["personal_reward_mail_counts"]=received
                report["passed"]=True
                finish()
            return
        assert boss and boss==monster, stage
        peers=u.GameplayStatics.get_all_actors_of_class(client,u.Project_JMountainDragon)
        if not peers: return
        anim=boss.get_mesh().get_anim_instance()
        mont=anim.get_current_active_montage() if anim else None
        name=mont.get_name() if mont else None
        if t-since>35:
            action=boss.get_component_by_class(u.Project_JNPCActionComponent)
            target=action.get_intent_target()
            report["combat_at_timeout"]=dict(state=str(action.get_action_state()),target=target.get_name() if target else None,
                distances=[(p.get_actor_location()-boss.get_actor_location()).length() for p in players],
                head=list(boss.get_mesh().get_socket_location("MOUNTAIN_DRAGON_-Head").to_tuple()))
            raise AssertionError(("stage timeout",stage,report["combat_at_timeout"]))
        if name and name not in report["attacks"]: report["attacks"].append(name)
        phase=boss.get_threat_component().get_editor_property("current_boss_phase")
        if not report["phase"] or report["phase"][-1]!=phase: report["phase"].append(phase)
        report["incoming_damage"] |= any(hp(p)<start for p,start in zip(players,report["starting_hp"]))
        if stage=="bite" and "AM_Bite" in report["attacks"] and t-since>2 and report["incoming_damage"]:
            assert phase==1
            reduce_hp(boss,players[0],1680)
            advance("breath",t)
        elif stage=="breath" and name=="AM_CinderBreath" and anim.montage_get_position(mont)>mont.get_play_length()*.51:
            assert phase==2
            plume=next(c for c in boss.get_components_by_class(u.StaticMeshComponent)
                       if c.get_material(0) and c.get_material(0).get_name()=="M_CinderBreath")
            assert plume.is_visible()
            report["visible_breath_material"]=plume.get_material(0).get_name()
            u.RenderingLibrary.export_render_target(world,render_target,str(out),"Breath.png")
            reduce_hp(boss,players[1],840)
            advance("frenzy",t)
        elif stage=="frenzy" and name=="AM_CrossClaw":
            assert phase==3
            advance("player_swing",t)
        elif stage=="player_swing":
            pawn=u.GameplayStatics.get_player_pawn(world,0)
            pc=u.GameplayStatics.get_player_controller(world,0)
            tail=boss.get_mesh().get_socket_location("MOUNTAIN_DRAGON_-Tail10")
            if "before_swing_hp" not in report:
                report["before_swing_hp"]=hp(boss)
            if hp(boss)>=report["before_swing_hp"]:
                if t<report.get("next_input",0): return
                report["next_input"]=t+.6
                direction=tail-boss.get_actor_location()
                direction.z=0
                spot=tail+direction*(95./max(1.,direction.length()))
                offset=pawn.get_actor_location()-spot
                if offset.x**2+offset.y**2>65.**2:
                    assert move_to_ground(pawn,spot,boss)
                facing=u.MathLibrary.find_look_at_rotation(pawn.get_actor_location(),tail)
                pc.set_control_rotation(u.Rotator(roll=0,pitch=-6,yaw=facing.yaw))
                action=attack_input if pawn.is_combat_mode_active() else toggle
                local_inputs(world).inject_input_vector_for_action(action,u.Vector(1,0,0),[],[])
                return
            report["after_swing_hp"]=hp(boss)
            reduce_hp(boss,players[0],0)
            death=anim.get_current_active_montage()
            assert death and death.get_name()=="AM_MountainDragon_Death"
            report["death_montage"]=death.get_name()
            advance("retire",t)
    except Exception:
        finish(traceback.format_exc())

u.EditorPythonScripting.set_keep_python_script_alive(True)
handle=u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
