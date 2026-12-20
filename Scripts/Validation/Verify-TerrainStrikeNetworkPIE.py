"""Check remote and host ground casts, hit counts and replicated burst positions in two-player PIE."""
import json
import os
from pathlib import Path
import sys
import time
import traceback
import unreal as u

root = Path(u.Paths.project_dir()).resolve()
sys.path.insert(0,str(root/"Scripts/Validation"))
from PlayerLocomotionRegression import local_inputs
result = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/ThirdPerson/Lvl_ThirdPerson")
settings = u.load_object(None,"/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_ListenServer",PlayNumberOfClients=2,RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings,list(options))
assert u.ToolsetLibrary.set_object_properties(settings,json.dumps(options))
report = dict(passed=False)
started = time.monotonic()
run_timeout = 100.
runner = None


def hp(actor):
    health, found = u.AbilitySystemLibrary.get_float_attribute(actor,attr)
    assert found
    stats = actor.get_editor_property("strike_stats")
    text = str(actor.get_editor_property("readout").get_editor_property("text"))
    return health,stats.get_editor_property("hit_count"),text


def run(server,client,host,hpc,body,replica):
    now=lambda:u.GameplayStatics.get_time_seconds(server)
    def wait(t):
        end=now()+t
        while now()<end: yield
    report["trials"]=[]
    u.SystemLibrary.execute_console_command(server,"ProjectJ.Combat.Presentation.Debug 1",hpc)
    pc=u.GameplayStatics.get_player_controller(client,0)
    remote=u.GameplayStatics.get_player_pawn(client,0)
    auth,=[p for p in u.GameplayStatics.get_all_actors_of_class(server,u.Project_JPlayerCharacter) if p!=host and p.get_controller() is not None]
    target=body.get_actor_location()
    area=u.load_asset("/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse/NS_EclipseCrown")
    assert area
    for w,p,server_p,control in ((client,remote,auth,pc),(server,host,host,hpc)):
        label="client" if w==client else "host"
        inputs=local_inputs(w)
        def press(n): inputs.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+n),u.Vector(1,0,0),[],[])
        direction=body.get_actor_forward_vector()
        origin=target+direction*540.+u.Vector(0,0,12)
        rot=u.MathLibrary.find_look_at_rotation(origin,target)
        assert server_p.teleport(origin,u.Rotator(yaw=rot.yaw))
        control.set_control_rotation(u.Rotator(yaw=rot.yaw,pitch=-20))
        yield from wait(.85)
        if not p.is_combat_mode_active(): press("ToggleCombat")
        yield from wait(3.)
        assert p.is_combat_mode_active(), label
        initial=hp(body)[1]
        press("Skill_T")
        end=now()+5.
        positions={}
        mounts=set()
        while now()<end:
            m=p.get_mesh().get_anim_instance().get_current_active_montage()
            if m:mounts.add(m.get_name())
            for name,world in (("server",server),("client",client)):
                for c in u.ObjectIterator(u.NiagaraComponent):
                    if c.get_world()==world and c.is_active() and c.get_asset()==area:
                        positions[name]=c.get_world_location().to_tuple()
            yield
        trial=dict(caster=label,hit_before=initial,server=hp(body),client=hp(replica),positions=positions,
                   montages=sorted(mounts),target=target.to_tuple(),player=server_p.get_actor_location().to_tuple())
        report["trials"].append(trial)
        result.write_text(json.dumps(report,indent=2))
        assert hp(body)[:2]==hp(replica)[:2]==(100.,initial+1),trial
        assert len(positions)==2,trial
        assert (u.Vector(*positions["server"])-u.Vector(*positions["client"])).length()<4.,trial
        yield from wait(2.)
    report["passed"]=True
effect = u.load_asset("/Game/GEs/GE_TestDamege").generated_class()
attr=u.get_default_object(effect).get_editor_property("modifiers")[0].get_editor_property("attribute")


def finish():
    result.write_text(json.dumps(report,indent=2))
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global runner
    try:
        elapsed=time.monotonic()-started
        if runner is None:
            assert elapsed<100., "Two-player PIE never reached the test"
            worlds = u.EditorLevelLibrary.get_pie_worlds(False)
            if len(worlds)!=2:
                return
            server=next(w for w in worlds if u.SystemLibrary.is_server(w))
            client=next(w for w in worlds if w!=server)
            pawn=u.GameplayStatics.get_player_pawn(server,0)
            pc=u.GameplayStatics.get_player_controller(server,0)
            actors=[u.GameplayStatics.get_all_actors_of_class(w,u.Project_JTrainingDummy) for w in (server,client)]
            if not pawn or not pc or not u.GameplayStatics.get_player_pawn(client,0) or not all(actors):
                return
            if u.GameplayStatics.get_time_seconds(server)<6.:
                return
            runner=run(server,client,pawn,pc,actors[0][0],actors[1][0])
        assert elapsed<run_timeout, "Two-player PIE test exceeded execution budget"
        next(runner)
    except StopIteration:
        finish()
    except Exception:
        report["error"]=traceback.format_exc()
        finish()


handle=u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
