"""Real jump + right click in MainWorld, including a camera turn before the cue."""
import json
import os
from pathlib import Path
import sys
import time
import traceback

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs

dest = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
baseline = os.environ.get("PROJECT_J_AIR_HEAVY_BASELINE") == "1"
report = {"passed": False, "cases": {}}
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_Standalone", PlayNumberOfClients=1, RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings, list(options))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(options))
start = time.monotonic()


def run(w, p, pc):
    actions = {key: u.load_asset("/Game/Input/Actions/IA_"+key) for key in ("ToggleCombat","Jump","Attack_RMB")}
    enhanced = local_inputs(w)
    mesh = p.get_mesh()
    anim = mesh.get_anim_instance()
    camera = u.GameplayStatics.get_player_camera_manager(w,0)
    now = lambda: u.GameplayStatics.get_time_seconds(w)

    def press(key):
        enhanced.inject_input_vector_for_action(actions[key],u.Vector(1,0,0),[],[])

    def until(t):
        while now() < t:
            yield

    def view_hit():
        eye = camera.get_camera_location()
        ray = u.MathLibrary.get_forward_vector(camera.get_camera_rotation())
        hit = u.SystemLibrary.line_trace_single_for_objects(w,eye,eye+ray*3500,[
            u.ObjectTypeQuery.OBJECT_TYPE_QUERY1,u.ObjectTypeQuery.OBJECT_TYPE_QUERY2
        ],False,[p],u.DrawDebugTrace.NONE,True)
        if hit and hit.to_tuple()[0]:
            return hit.to_tuple()[4]

    def effects():
        return [c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==w and c.is_active()
                and c.get_asset() and c.get_asset().get_name()=="NS_Free_Magic_Area1"]

    def capture(label):
        file = dest.with_name(f"{dest.stem}-{label}.png").as_posix()
        u.SystemLibrary.execute_console_command(w,f'HighResShot 1 filename="{file}"',pc)

    if not p.is_combat_mode_active():
        press("ToggleCombat")
    yield from until(now()+3.)
    assert p.is_combat_mode_active()
    u.GameplayStatics.set_global_time_dilation(w,.55)
    yaw = pc.get_control_rotation().yaw
    cases = (("early",.26),("falling",.68),("sky",.28))
    for name,delay in cases:
        rotation = u.Rotator(pitch=26 if name=="sky" else -38,yaw=yaw)
        pc.set_control_rotation(rotation)
        yield from until(now()+.45)
        expires = now()+8.
        while effects():
            assert now()<expires, "previous Area1 did not retire"
            yield
        ground_z = p.get_actor_location().z
        press("Jump")
        t0 = now()
        yield from until(t0+delay)
        old_hit = view_hit()
        assert p.get_actor_location().z-ground_z>20, (name,p.get_actor_location().z-ground_z)
        press("Attack_RMB")
        started = now()
        row = report["cases"][name] = {"rows":[]}
        turned = False
        active_once = False
        while now()-started < 1.45:
            montage = anim.get_current_active_montage()
            if montage and montage.get_name().endswith("AirHeavy"):
                pos = anim.montage_get_position(montage)
                s1 = mesh.get_socket_location("hand_l")
                s2 = mesh.get_socket_location("hand_r")
                row["rows"].append([round(pos,4),round(p.get_actor_location().z-ground_z,3),
                                    round(p.get_velocity().z,3),round((s1-s2).length(),2)])
                if not turned and pos>.025 and name!="sky":
                    pc.set_control_rotation(u.Rotator(pitch=-42,yaw=yaw+80))
                    turned = True
            fx = effects()
            if fx and not active_once:
                assert len(fx)==1
                active_once = True
                pos = fx[0].get_world_location()
                row["location"] = pos.to_tuple()
                row["tilt"] = fx[0].get_world_rotation().to_tuple()
                if old_hit:
                    row["input_ground_error_cm"] = round((pos-old_hit).length(),2)
                pc.set_control_rotation(rotation)
            yield
        assert row["rows"], name
        row["first_lift"] = next((item for a,item in zip(row["rows"],row["rows"][1:])
                                 if item[2]-a[2] > 22. and .47<item[0]<.63),None)
        if first := row["first_lift"]:
            row["rise_cm"] = round(max(r[1] for r in row["rows"] if r[0]>=first[0])-first[1],2)
        row["max_height"] = max(r[1] for r in row["rows"])
        if not baseline:
            if name=="sky":
                assert not active_once, (name,row)
            else:
                assert old_hit and active_once and row.get("input_ground_error_cm",999)<32., (name,row)
                assert row["first_lift"] is not None and row["rise_cm"]>5., (name,row)
        yield from until(now()+2.3)
    report["passed"] = True
    if not baseline:
        pc.set_control_rotation(u.Rotator(pitch=-38,yaw=yaw))
        yield from until(now()+1.)
        press("Jump")
        yield from until(now()+.28)
        press("Attack_RMB")
        yield from until(now()+.57)
        capture("rise")
        yield from until(now()+.3)


def finish():
    dest.write_text(json.dumps(report, indent=2), encoding="utf-8")
    u.unregister_slate_post_tick_callback(callback)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings, original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


runner = None


def tick(dt):
    global runner
    try:
        assert time.monotonic()-start < 120., "PIE timeout"
        if runner is None:
            worlds = u.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            w = worlds[0]
            p = u.GameplayStatics.get_player_pawn(w,0)
            pc = u.GameplayStatics.get_player_controller(w,0)
            if not p or not pc or u.GameplayStatics.get_time_seconds(w)<7.:
                return
            runner = run(w,p,pc)
        next(runner)
    except StopIteration:
        finish()
    except Exception:
        report["error"] = traceback.format_exc()
        finish()


callback = u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
