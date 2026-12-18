"""Record the drawn weapon in pose-source space. Run in isolated MainWorld PIE."""
import json
import os
import runpy
import sys
import time
import traceback
from pathlib import Path

import unreal as u

here = Path(__file__).parent
sys.path.insert(0, str(here.parent / "Validation"))
from PlayerLocomotionRegression import local_inputs

recipe = runpy.run_path(str(here / "Bind-SkillEffects.py"))
from BladeArcGuide import extract
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
settings = u.load_object(None,"/Script/UnrealEd.Default__LevelEditorPlaySettings")
opts = dict(PlayNetMode="PIE_Standalone", PlayNumberOfClients=1, RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings,list(opts))
assert u.ToolsetLibrary.set_object_properties(settings,json.dumps(opts))
dest = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
toggle = u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
names = list(recipe["cuts"])
verify = os.environ.get("PROJECT_J_ARCS_VERIFY") == "1"
if verify:
    names = [name for name in names if name not in recipe["non_arc_cuts"]]
index = names.index("LMB1") if os.environ.get("PROJECT_J_ARCS_GREAT_ONLY") else 0
began = time.monotonic()
ready = 4.
samples = {}
guides = {}
montage = None
great = False
stop_at = 0.


def finish():
    dest.write_text(json.dumps(samples))
    if not verify and 'error' not in samples:
        dest.with_suffix(".guides.json").write_text(json.dumps(guides))
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global index,ready,montage,great,stop_at,rate,last_t,last_pos,windows
    try:
        assert time.monotonic()-began<260
        worlds=u.EditorLevelLibrary.get_pie_worlds(False)
        if not worlds:
            return
        w=worlds[0]
        pc=u.GameplayStatics.get_player_controller(w,0)
        pawn=u.GameplayStatics.get_player_pawn(w,0)
        t=u.GameplayStatics.get_time_seconds(w)
        if not pawn or t<ready:
            return
        if index==len(names):
            return finish()
        name=names[index]
        if name=="LMB1" and not great:
            if pawn.is_combat_mode_active():
                local_inputs(w).inject_input_vector_for_action(toggle,u.Vector(1,0,0),[],[])
                ready=t+2.
                return
            cls=u.load_asset("/Game/Character_BPs/GreatSword/BP_Greatsword").generated_class()
            u.SystemLibrary.execute_console_command(w,"summon "+cls.get_path_name(),pc)
            target,=u.GameplayStatics.get_all_actors_of_class(w,cls)
            pc.possess(target)
            equipment=pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
            equipment.equip_item(u.load_asset("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip"))
            great=True
            ready=t+2.
            return
        if not pawn.is_combat_mode_active():
            local_inputs(w).inject_input_vector_for_action(toggle,u.Vector(1,0,0),[],[])
            ready=t+4.
            return
        mesh=pawn.get_mesh()
        inst=mesh.get_anim_instance()
        weapon=pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
        if not weapon.get_spawned_weapon():
            return
        if not montage:
            if great:
                weapon.attach_weapon_to_drawn_socket()
            prefix="GreatSword/DA_Attack_Greatsword_" if great else "Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"
            attack=u.load_asset("/Game/DataAssetSets/AttackDefinition/"+prefix+name)
            montage=attack.get_editor_property("montage")
            windows=recipe["events"](montage,u.Project_JAnimNotifyState_MeleeHit)
            stop_at=min(montage.get_play_length()-.005,max(a+b for a,b,_ in windows)+.12)
            owner=pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
            owner.begin_attack_presentation(attack.get_editor_property("attack_tag"))
            # Slow world time, preserving the authored ratio between pose
            # playback and blend durations (montage rate alone changes it).
            rate=attack.get_editor_property("play_rate")
            assert rate>0 and inst.montage_play(montage,rate)>0
            last_t,last_pos=t,0.
            if not verify:
                u.GameplayStatics.set_global_time_dilation(w,.24)
            samples[name]=[]
            return
        pos=inst.montage_get_position(montage)
        # The active-instance lookup returns zero during blend-out even
        # though the pose and late notifies are still being evaluated.
        if pos==0 and last_pos>0:
            pos=last_pos+(t-last_t)*rate
        last_pos,last_t=pos,t
        if verify:
            visible = [c for c in pawn.get_components_by_class(u.StaticMeshComponent)
                       if c.is_visible() and c.static_mesh and c.static_mesh.get_name().startswith(("SM_Arc","SM_Eclipse_"))]
            assert len(visible)<=2 and len({fx.static_mesh for fx in visible})==len(visible), name
            for fx in visible:
                assert not fx.get_attach_parent() and fx.get_collision_enabled()==u.CollisionEnabled.NO_COLLISION
                key=fx.static_mesh.get_name()
                if name in recipe["palette_by_cut"]:
                    assert fx.get_material(0).get_name()=="MI_Arc"+recipe["palette_by_cut"][name], name
                if key not in samples[name]:
                    samples[name].append(key)
            if pos>=stop_at:
                expected=[recipe["stroke_name"](name,i) for i in range(len(windows))]
                assert samples[name]==expected, (name,samples[name],expected)
                inst.montage_stop(.04,montage)
                montage=None
                index+=1
                ready=t+.65
            return
        near=any(a-.10<=pos<=a+b+.06 for a,b,_ in windows)
        u.GameplayStatics.set_global_time_dilation(w,.24 if near else 1.)
        row=[round(pos,5)]
        for socket in ("WeaponGroundProbe_Tip","WeaponGrip_R"):
            tf=weapon.get_weapon_socket_transform(socket)
            assert tf,(name,socket,weapon.get_spawned_weapon(),[list(map(str,c.get_all_socket_names()))[:32] for c in weapon.get_spawned_weapon().get_components_by_class(u.SceneComponent)])
            v=u.MathLibrary.inverse_transform_location(mesh.get_world_transform(),tf.translation)
            row.append([round(v.x,3),round(v.y,3),round(v.z,3)])
        samples[name].append(row)
        if pos>=stop_at:
            u.GameplayStatics.set_global_time_dilation(w,1.)
            windows=sorted(recipe["events"](montage,u.Project_JAnimNotifyState_MeleeHit))
            guides[name]=[extract(samples[name],a,b,name,i) for i,(a,b,_) in enumerate(windows)]
            inst.montage_stop(.04,montage)
            u.log("SAMPLE "+name+" "+str(len(samples[name])))
            montage=None
            index+=1
            ready=t+.19
    except Exception:
        samples['error']=traceback.format_exc()
        finish()

u.EditorPythonScripting.set_keep_python_script_alive(True)
handle=u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
