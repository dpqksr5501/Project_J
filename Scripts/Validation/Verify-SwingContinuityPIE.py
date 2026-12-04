"""MainWorld, isolated PIE. PROJECT_J_HUNT_PACK_REPORT names the JSON and screenshot prefix."""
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
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level(os.environ.get("PROJECT_J_DIRECTED_MAP", "/Game/World/MainWorld/Maps/L_MainWorld"))
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_Standalone", PlayNumberOfClients=1, RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings, list(options))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(options))

def tag(name):
    result = u.GameplayTag()
    result.import_text('(TagName="PresentationCue.Combat.'+name+'")')
    return result

report = {"passed":False}
shots = set()
began = time.monotonic()

def exercise(w,p,pc):
    def now():
        return u.GameplayStatics.get_time_seconds(w)
    def wait(duration):
        end = now()+duration
        while now()<end:
            yield
    def console(command):
        u.SystemLibrary.execute_console_command(w,command,pc)
    def shot(label):
        if label not in shots:
            shots.add(label)
            path=dest.with_name(dest.stem+"-"+label+".png")
            console(f'HighResShot 1 filename="{path.as_posix()}"')
    def arc_components():
        return [c for c in p.get_components_by_class(u.StaticMeshComponent)
                if c.is_visible() and c.static_mesh and c.static_mesh.get_name().startswith("SM_Arc")]
    def arcs():
        return sorted(c.static_mesh.get_name() for c in arc_components())
    def trails():
        return [c for c in u.ObjectIterator(u.NiagaraComponent)
                if c.get_world()==w and c.is_active() and c.get_asset() and c.get_asset().get_name()=="NS_CombatTrail"]

    owner=p.get_component_by_class(u.Project_JCombatPresentationComponent)
    inst=p.get_mesh().get_anim_instance()
    def begin(name,rate=0):
        attack=u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"+name)
        owner.begin_attack_presentation(attack.get_editor_property("attack_tag"))
        if rate:
            assert inst.montage_play(attack.get_editor_property("montage"),rate)>0

    pc.set_control_rotation(u.Rotator(pitch=-41,yaw=pc.get_control_rotation().yaw))
    while not p.is_combat_mode_active():
        local_inputs(w).inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_ToggleCombat"),u.Vector(1,0,0),[],[])
        yield from wait(1.)
    yield from wait(4.)
    weapon=p.get_component_by_class(u.Project_JWeaponPresentationComponent)
    while not weapon.get_weapon_socket_transform("WeaponGroundProbe_Tip"):
        yield
    u.GameplayStatics.set_global_time_dilation(w,.08)
    begin("Flurry_2",2.)
    start=now()
    steps=report["overlap"]=[]
    while now()-start<.98:
        elapsed=now()-start
        active=arcs()
        if not steps or steps[-1][1]!=active:
            steps.append([round(elapsed,3),active])
        for label,mark in (("first",.29),("next",.361),("peak",.415)):
            if elapsed>=mark: shot(label)
        yield
    assert [len(a) for _,a in steps]==[0,1,2,1,0],steps
    assert abs(steps[3][0]-steps[1][0]-.53)<.04 and abs(steps[4][0]-steps[2][0]-.51)<.04,steps
    u.GameplayStatics.set_global_time_dilation(w,.5)
    yield from wait(.5)

    # Same-frame flood, same-tag duplicates, a recycled timer and refresh during overlap.
    for i,name in enumerate(("Light01","Light02","Light03")):
        begin(name)
        owner.play_cue(tag("Accent"))
        owner.play_cue(tag("Accent"))
        assert len(arcs())==min(i+1,2),arcs()
    assert arcs()==["SM_ArcMoon","SM_ArcSun"], arcs()
    yield from wait(.55)
    assert arcs()==["SM_ArcSun"],arcs()
    owner.refresh_presentation()
    assert not arcs()
    report["capacity_and_refresh"]=True
    yield from wait(.6)

    # Enter through the real attack input. Turn both pawn and camera once the
    # burst appears. The burst keeps the recovered world pose through its fade.
    click=u.load_asset("/Game/Input/Actions/IA_Attack_LMB")
    local_inputs(w).inject_input_vector_for_action(click,u.Vector(1,0,0),[],[])
    started=now()
    while not arc_components():
        assert now()-started<2.5, "missing basic crescent"
        yield
    first,=arc_components()
    before=first.get_world_transform()
    shot("basic")
    yield from wait(.08)
    facing=p.get_actor_rotation()
    look=pc.get_control_rotation()
    pc.set_control_rotation(u.Rotator(pitch=look.pitch,yaw=look.yaw+110))
    p.set_actor_rotation(u.Rotator(yaw=facing.yaw+110),False)
    row=report["crescent_turn"]={"frames":0, "max_translation_cm":0., "max_rotation_delta":0.}
    while first in arc_components():
        after=first.get_world_transform()
        row["max_translation_cm"]=max(row["max_translation_cm"],(after.translation-before.translation).length())
        angle=max(abs(a-b) for a,b in zip(after.rotation.to_tuple(),before.rotation.to_tuple()))
        row["max_rotation_delta"]=max(row["max_rotation_delta"],angle)
        assert now()-started<3.0,row
        row["frames"]+=1
        if row["frames"]==5: shot("after-turn")
        yield
    assert row["frames"]>=5 and row["max_translation_cm"]<.1 and row["max_rotation_delta"]<.001,row
    pc.set_control_rotation(look)
    yield from wait(.7)

    for mode in ("combo","unpooled","turn","jump","refresh"):
        console("ProjectJ.Combat.Presentation.Pool "+("0" if mode=="unpooled" else "1"))
        begin("Light01",1.)
        start=now()
        while not trails():
            assert now()-start<1.5,mode
            yield
        u.GameplayStatics.set_global_time_dilation(w,.06 if mode=="combo" else .32)
        yield from wait(.08)
        old,=trails()
        assert old.get_attach_parent()
        prev=old.get_world_transform()
        start=now()
        row=report[mode]={"frames":0,"max_drift_cm":0.}
        if mode in ("combo","unpooled"):
            begin("Light02",1.)
            owner.play_cue(tag("Trail"))
            assert any(c!=old and c.get_attach_parent() for c in trails())
        elif mode=="turn":
            rot=p.get_actor_rotation()
            p.set_actor_rotation(u.Rotator(yaw=rot.yaw+150),False)
        elif mode=="jump":
            assert p.teleport(p.get_actor_location()+u.Vector(220,0,4),p.get_actor_rotation())
        else:
            owner.refresh_presentation()
        while old in trails():
            elapsed=now()-start
            assert elapsed<.62 and not old.get_attach_parent(), (mode, elapsed)
            tf=old.get_world_transform()
            row["max_drift_cm"]=max(row["max_drift_cm"],(tf.translation-prev.translation).length())
            assert row["max_drift_cm"]<.1, row
            row["frames"]+=1
            if mode=="combo":
                shot("tail")
                if elapsed>.18: shot("tail-late")
            yield
        row["completed_ms"]=round((now()-start)*1000)
        if mode in ("jump","refresh"):
            assert row["completed_ms"]<25, row
        else:
            # The physical ribbon lives for 85 ms. The longer smoke now lives on the detached crescent.
            assert row["frames"]>=2 and 40 <= row["completed_ms"] < 220, row
        owner.end_attack_presentation()
        inst.montage_stop(.04)
        u.GameplayStatics.set_global_time_dilation(w,.5)
        yield from wait(.6)
        assert not arcs() and not trails(),mode
    report["passed"]=True

runner=None
def tick(dt):
    global runner
    try:
        assert time.monotonic()-began<125
        if runner is None:
            worlds=u.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:return
            w=worlds[0]
            p=u.GameplayStatics.get_player_pawn(w,0)
            if not p or u.GameplayStatics.get_time_seconds(w)<4:return
            runner=exercise(w,p,u.GameplayStatics.get_player_controller(w,0))
        next(runner)
        return
    except StopIteration:
        pass
    except Exception:
        report["error"]=traceback.format_exc()
    dest.write_text(json.dumps(report,indent=2))
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)

u.EditorPythonScripting.set_keep_python_script_alive(True)
handle=u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
