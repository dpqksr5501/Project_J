"""Exercise the placed practice target with ordinary player combat input in Third Person PIE."""
import json
import os
from pathlib import Path
import sys
import time
import traceback

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs


output = Path(os.environ["PROJECT_J_TRAINING_DUMMY_REPORT"]).resolve()
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/ThirdPerson/Lvl_ThirdPerson")
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_Standalone",PlayNumberOfClients=1,RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings,list(options))
assert u.ToolsetLibrary.set_object_properties(settings,json.dumps(options))
report = dict(passed=False, damage_cycles=[])
effect = u.load_asset("/Game/GEs/GE_TestDamege").generated_class()
health_attr = u.get_default_object(effect).get_editor_property("modifiers")[0].get_editor_property("attribute")
started = time.monotonic()
runner = None


def run(world,pawn,controller,dummy):
    inputs = local_inputs(world)
    mesh = dummy.get_editor_property("display_mesh")
    caption = dummy.get_editor_property("readout")
    growth = controller.player_state.get_component_by_class(u.Project_JProgressionComponent)
    initial_reward = (growth.get_experience(),pawn.get_character_level())
    now = lambda: u.GameplayStatics.get_time_seconds(world)

    def hp():
        value, found = u.AbilitySystemLibrary.get_float_attribute(dummy,health_attr)
        assert found
        return value

    def stats():
        s = dummy.get_editor_property("strike_stats")
        return s.get_editor_property("hit_count"),s.get_editor_property("last_damage")

    def wait(seconds):
        end = now()+seconds
        while now() < end:
            yield

    def dispatch(name):
        action = u.load_asset("/Game/Input/Actions/IA_"+name)
        inputs.inject_input_vector_for_action(action,u.Vector(1,0,0),[],[])

    def screenshot(tag):
        target = output.with_name(output.stem+"-"+tag+".png").as_posix()
        u.SystemLibrary.execute_console_command(world,f'HighResShot 1 filename="{target}"',controller)

    def strike():
        u.SystemLibrary.execute_console_command(world,"Input.+key LeftMouseButton",controller)
        yield from wait(.075)
        u.SystemLibrary.execute_console_command(world,"Input.-key LeftMouseButton",controller)

    def inspect_contact():
        return [fx for fx in u.ObjectIterator(u.NiagaraComponent)
                if fx.get_world()==world and fx.is_active() and fx.get_asset()
                and fx.get_asset().get_name()=="NS_HuntContact"]

    center = dummy.get_actor_location()
    initial_distance = (center-pawn.get_actor_location()).length()
    report["spawn_distance_cm"] = round(initial_distance,1)
    assert 280 < initial_distance < 850, initial_distance
    assert not dummy.get_controller() and not dummy.is_actor_tick_enabled()
    assert mesh.get_editor_property("static_mesh").get_name()=="SM_TrainingScarecrow"
    reference_health = hp()
    assert reference_health > 0. and stats() == (0,0.)
    yaw = u.MathLibrary.find_look_at_rotation(pawn.get_actor_location(),center).yaw
    controller.set_control_rotation(u.Rotator(pitch=-12,yaw=yaw))
    if not pawn.is_combat_mode_active():
        dispatch("ToggleCombat")
    yield from wait(2.7)
    assert pawn.is_combat_mode_active(), pawn
    screenshot("FromSpawn")
    yield from wait(.10)
    yield from strike()
    end = now()+1.5
    while now()<end:
        assert hp()==reference_health and stats()==(0,0.) and not inspect_contact()
        yield
    report["out_of_range_whiff"] = True

    face = dummy.get_actor_forward_vector()
    start = center + face*128 + u.Vector(0,0,30)
    yaw = u.MathLibrary.find_look_at_rotation(start,center).yaw
    assert pawn.teleport(start,u.Rotator(yaw=yaw))
    controller.set_control_rotation(u.Rotator(pitch=-11,yaw=yaw))
    yield from wait(.65)
    standing = mesh.get_world_rotation()

    def attack_for_damage(capture=False):
        idle = now()+2.4
        while pawn.is_attacking and now()<idle:
            yield
        assert not pawn.is_attacking, "The preceding action did not finish"
        yield from wait(.16)
        count_before, _ = stats()
        yield from strike()
        began = now()
        while stats()[0] == count_before and now()-began < 1.25:
            yield
        count_after,damage = stats()
        assert count_after==count_before+1 and damage>0., (count_before,stats())
        assert hp()==reference_health and not dummy.call_method("IsDead",())
        report["damage_cycles"].append(dict(damage=damage,hits=count_after,health=hp()))
        if capture:
            began, samples, captured = now(), [], False
            while now()-began < .38:
                effects = inspect_contact()
                tilt = u.MathLibrary.normalized_delta_rotator(mesh.get_world_rotation(),standing)
                angle = abs(tilt.pitch)+abs(tilt.roll)
                if effects:
                    cue = min(effects,key=lambda fx: (fx.get_world_location()-center).length())
                    distance = (cue.get_world_location()-center).length()
                    samples.append((round(now()-began,3),round(angle,2),round(distance,2),dummy.is_actor_tick_enabled()))
                    if angle > 1. and distance < 120. and not captured:
                        report["contact"] = dict(offset_cm=round(distance,1), mesh_tilt_deg=round(angle,1),
                                                world_space=not cue.get_attach_parent())
                        report["visible_effects_at_hit"] = sorted({fx.get_asset().get_path_name()
                            for fx in u.ObjectIterator(u.NiagaraComponent) if fx.get_world()==world and fx.is_active()
                            and fx.get_asset() and (fx.get_world_location()-center).length() < 400.})
                        screenshot("Hit")
                        captured = True
                yield
            report["contact_samples"] = samples[::3]
            if not captured:
                screenshot("HitDiagnostic")
                yield from wait(.1)
            assert captured, samples
            assert (dummy.get_actor_location()-center).length() < .1

    yield from attack_for_damage(True)
    for _ in range(13):
        yield from wait(.80)
        yield from attack_for_damage()
    total = sum(row["damage"] for row in report["damage_cycles"])
    assert total > reference_health, (total,reference_health)
    report["measured_total"] = total
    retained = stats()
    yield from wait(4.4)
    assert stats()==retained and hp()==reference_health and not dummy.call_method("IsDead",())
    rest = u.MathLibrary.normalized_delta_rotator(mesh.get_world_rotation(), standing)
    assert not dummy.is_actor_tick_enabled() and max(abs(rest.roll),abs(rest.pitch),abs(rest.yaw)) < .01
    assert (growth.get_experience(),pawn.get_character_level())==initial_reward
    assert "HP UNLIMITED" in str(caption.get_editor_property("text"))
    report.update(immortal=True, stats_retained_after_idle=True, no_progression_reward=True)
    yield from attack_for_damage()
    report.update(passed=True, damage_after_idle=True)


def finish():
    output.write_text(json.dumps(report,indent=2),encoding="utf-8")
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global runner
    try:
        assert time.monotonic()-started < 140.,"PIE timeout"
        if runner is None:
            worlds = u.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            world = worlds[0]
            pawn = u.GameplayStatics.get_player_pawn(world,0)
            controller = u.GameplayStatics.get_player_controller(world,0)
            if not pawn or not controller or u.GameplayStatics.get_time_seconds(world)<7.:
                return
            (dummy,) = u.GameplayStatics.get_all_actors_of_class(world,u.Project_JTrainingDummy)
            runner = run(world,pawn,controller,dummy)
        next(runner)
    except StopIteration:
        finish()
    except Exception:
        report.update(passed=False,error=traceback.format_exc())
        finish()


handle = u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
