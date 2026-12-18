"""Real MainWorld actions. Compare final component-space poses and grip transfer before/after changes."""
from pathlib import Path
import sys, os, json, math, traceback, time
import unreal as u
sys.path.insert(0,str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs
dest=Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
mode=int(os.environ.get("PROJECT_J_ACTION_MODE",3))
assert mode in (0,3)
editor_world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
u.SystemLibrary.execute_console_command(editor_world,f"ProjectJ.Animation.UAFBlendStack {mode}")
u.SystemLibrary.execute_console_command(editor_world,"ProjectJ.Animation.CheckUAFLayers /Game/Animation_Logic/ABPs/ABP_Player_Master.ABP_Player_Master")
settings=u.load_object(None,"/Script/UnrealEd.Default__LevelEditorPlaySettings")
opts=dict(PlayNetMode="PIE_Standalone",PlayNumberOfClients=1,RunUnderOneProcess=True)
original=u.ToolsetLibrary.get_object_properties(settings,list(opts))
assert u.ToolsetLibrary.set_object_properties(settings,json.dumps(opts))
report={}
start=time.monotonic()
def run(w,p):
    pc=u.GameplayStatics.get_player_controller(w,0)
    great=os.environ.get("PROJECT_J_ACTION_GREAT")=="1"
    if great:
        # The unpossessed PIE pawn otherwise obstructs the spring arm.
        previous=p
        cls=u.load_asset("/Game/Character_BPs/GreatSword/BP_Greatsword").generated_class()
        u.SystemLibrary.execute_console_command(w,"summon "+cls.get_path_name(),pc)
        p,=u.GameplayStatics.get_all_actors_of_class(w,cls)
        pc.possess(p)
        previous.set_actor_hidden_in_game(True)
        previous.set_actor_enable_collision(False)
        equipment=pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
        equipment.equip_item(u.load_asset("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip"))
    m=p.get_mesh()
    inst=m.get_anim_instance()
    weapon=p.get_component_by_class(u.Project_JWeaponPresentationComponent)
    def now():return u.GameplayStatics.get_time_seconds(w)
    def press(name,move=False):
        action=u.load_asset('/Game/Input/Actions/IA_'+name)
        local_inputs(w).inject_input_vector_for_action(action,u.Vector(0,1,0) if move else u.Vector(1,0,0),[],[])
    while not weapon.get_spawned_weapon() or now()<7:yield
    pc.set_control_rotation(u.Rotator(pitch=-16,yaw=p.get_actor_rotation().yaw))
    report["mesh"]=m.get_skeletal_mesh_asset().get_name()
    report["abp"]=inst.get_class().get_name()
    report["mode"]=u.SystemLibrary.get_console_variable_int_value("ProjectJ.Animation.UAFBlendStack")
    assert report["mode"]==mode
    if p.is_combat_mode_active():
        press("ToggleCombat")
        end=now()+3
        while now()<end:yield
    u.GameplayStatics.set_global_time_dilation(w,.75)
    actions=[("draw","ToggleCombat"),("X","Skill_X"),("C","Skill_C"),("Z","Skill_Z"),
             ("Q","Skill_Q"),("sheathe","ToggleCombat"),("moving_draw","ToggleCombat"),
             ("moving_X","Skill_X"),("moving_C","Skill_C")]
    if great:
        actions=[(name,action) for name,action in actions if action=="ToggleCombat"]
    for name,action in actions:
        while inst.get_current_active_montage():
            yield
        settle=now()+.55
        while now()<settle:yield
        rows=report[name]=[]
        t0=now()
        fired=False
        montage=None
        shot=False
        last_fx=-1.
        payload="SM_Eclipse_QuickSkill_0_edge" if name=="Q" else None
        while now()-t0<3.2 or inst.get_current_active_montage():
            t=now()-t0
            if name.startswith("moving"): press("Move",True)
            if t>=.32 and not fired:
                press(action)
                fired=True
            active=inst.get_current_active_montage()
            if active:montage=active.get_name()
            pos=inst.montage_get_position(active) if active else -1.
            if payload and pos>=0 and t-last_fx>.06:
                last_fx=t
                arcs=[fx.static_mesh.get_name() for fx in p.get_components_by_class(u.StaticMeshComponent)
                      if fx.is_visible() and fx.static_mesh and fx.static_mesh.get_name().startswith(("SM_Arc","SM_Eclipse_"))]
                if name!="Q":
                    assert not arcs, (name,arcs)
                if name not in report.setdefault("payloads",{}):
                    if payload in arcs or any(c.get_world()==w and c.is_active() and c.get_asset()
                                              and c.get_asset().get_name()==payload for c in u.ObjectIterator(u.NiagaraComponent)):
                        report["payloads"][name]=payload
            loc=lambda bone:m.get_socket_transform(bone,u.RelativeTransformSpace.RTS_COMPONENT).translation
            rot=lambda bone:m.get_socket_transform(bone,u.RelativeTransformSpace.RTS_COMPONENT).rotation.to_tuple()
            grip=weapon.get_weapon_socket_transform("WeaponGrip_R" if great else "WeaponGrip_R_Aligned")
            gap=(m.get_socket_location("hand_r" if great else "PalmGrip_R")-grip.translation).length() if grip else -1.
            attach=str(weapon.get_spawned_weapon().get_attach_parent_socket_name())
            if great and grip and "Back" in attach:
                target=m.get_socket_transform("spine_05",u.RelativeTransformSpace.RTS_WORLD)
                report["back_grip"]=u.MathLibrary.inverse_transform_location(target,grip.translation).to_tuple()
            if great and grip and "Combat" in attach:
                target=m.get_socket_transform("hand_r",u.RelativeTransformSpace.RTS_WORLD)
                report["hand_grip"]=u.MathLibrary.inverse_transform_location(target,grip.translation).to_tuple()
            if great and grip and pos>=0:
                # Compare the same grip point on both sides of the handoff.
                # Comparing the wrist to a grip would count the palm offset.
                hand=m.get_socket_transform("hand_r",u.RelativeTransformSpace.RTS_WORLD)
                chest=m.get_socket_transform("spine_05",u.RelativeTransformSpace.RTS_WORLD)
                stow=u.MathLibrary.transform_location(chest,u.Vector(*report["back_grip"]))
                local=u.MathLibrary.inverse_transform_location(hand,stow)
                report.setdefault("contacts",{}).setdefault(name,[]).append([round(pos,4),*local.to_tuple()])
            rows.append([round(t,4),round(pos,4),round(inst.get_editor_property("graph_stationary_cast_leg_weight"),3),
                         *[round(loc(b).z,2) for b in ("pelvis","spine_05","head","hand_l","hand_r")],
                         *[round(x,5) for x in rot("head")],round(gap,2),attach,round(loc("head").y-loc("pelvis").y,2)])
            mark={"draw":.78,"X":1.1,"C":1.1,"Q":.55}.get(name)
            if mark and pos>=mark and not shot:
                path=dest.with_name(dest.stem+"-"+name+".png")
                u.SystemLibrary.execute_console_command(w,f'HighResShot 1 filename="{path.as_posix()}"',pc)
                shot=True
            yield
        report.setdefault("montages",{})[name]=montage
        expected={"X":"Mend","C":"Haste","Z":"Focus","Q":"QuickSkill","draw":"Draw","sheathe":"Sheathe"}
        if great:expected={"draw":"_Equip","sheathe":"_UnEquip"}
        assert montage and montage.endswith(expected[name.removeprefix("moving_")]), (name,montage)
        if name in ("X","C","Z"):
            assert max(row[2] for row in rows)==0 and rows[0][3]-min(row[3] for row in rows)<6,name
        if name in ("draw","sheathe","moving_draw"):
            swaps=[b[1] for a,b in zip(rows,rows[1:]) if a[13]!=b[13]]
            assert len(swaps)==1 and swaps[0]>=0,(name,swaps)
            if great:
                sample=min(report["contacts"][name],key=lambda row:abs(row[0]-swaps[0]))
                distance=math.dist(report["hand_grip"],sample[1:])
                report.setdefault("transfer_gap_cm",{})[name]=round(distance,3)
                assert distance<5.,(name,swaps[0],distance)
    assert great or set(report["payloads"])=={"Q"},report.get("payloads")
    report["passed"]=True
    u.GameplayStatics.set_global_time_dilation(w,1.)

runner=None
def tick(dt):
    global runner
    try:
        assert time.monotonic()-start<140
        if runner is None:
            worlds=u.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:return
            w=worlds[0]
            p=u.GameplayStatics.get_player_pawn(w,0)
            if not p or u.GameplayStatics.get_time_seconds(w)<3:return
            runner=run(w,p)
        next(runner)
        return
    except StopIteration:pass
    except Exception:report["error"]=traceback.format_exc()
    dest.write_text(json.dumps(report))
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings,original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)
u.EditorPythonScripting.set_keep_python_script_alive(True)
handle=u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
