"""Verify an owning client, server damage and a simulated observer. Add -ProjectJInterruptTwin for early termination."""
import runpy
import unreal as u
from pathlib import Path
root=Path(u.Paths.project_dir()).resolve()
b=runpy.run_path(str(root/"Scripts/Validation/Verify-TerrainStrikeNetworkPIE.py"))
report=b["report"]
def run(server,client,host,hpc,body,replica):
    now=lambda:u.GameplayStatics.get_time_seconds(server)
    def wait(t):
        end=now()+t
        while now()<end:yield
    pc=u.GameplayStatics.get_player_controller(client,0)
    pawn=u.GameplayStatics.get_player_pawn(client,0)
    auth,=[p for p in u.GameplayStatics.get_all_actors_of_class(server,u.Project_JPlayerCharacter) if p!=host and p.get_controller() is not None]
    rotation=u.Rotator(yaw=body.get_actor_rotation().yaw+180)
    origin=body.get_actor_location()+body.get_actor_forward_vector()*108 + body.get_actor_right_vector()*32+u.Vector(0,0,12)
    assert auth.teleport(origin,rotation)
    pc.set_control_rotation(rotation)
    inp=b["local_inputs"](client)
    def press(n):
        inp.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+n),u.Vector(1,0,0),[],[])
    def key(k,down):u.SystemLibrary.execute_console_command(client,"Input."+("+" if down else "-")+"key "+k,pc)
    def tap(k):
        key(k,True)
        yield from wait(.07)
        key(k,False)
    if not pawn.is_combat_mode_active():press("ToggleCombat")
    yield from wait(3.)
    anim=pawn.get_mesh().get_anim_instance()
    sa=auth.get_mesh().get_anim_instance()
    key("CapsLock",True)
    yield from wait(.12)
    yield from tap("Q")
    end=now()+5.
    interrupt="-ProjectJInterruptTwin" in u.SystemLibrary.get_command_line().split()
    stopped=False
    sent=False
    initial=None
    previous=-1
    history=report["damage"]=[]
    effect=u.load_asset("/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Slash")
    seen={"server":set(),"client":set()}
    while now()<end:
        for fx in u.ObjectIterator(u.NiagaraComponent):
            if fx.is_active() and fx.get_asset()==effect:
                for label,world in (("server",server),("client",client)):
                    if fx.get_world()==world:seen[label].add(fx.get_name())
        m=anim.get_current_active_montage()
        sm=sa.get_current_active_montage()
        if m and m.get_name().endswith("_Twin1") and anim.montage_get_position(m)>.75 and not sent:
            sent=True
            yield from tap("Q")
        if initial is None and sm and sm.get_name().endswith("_Twin2"):
            initial=b["hp"](body)[1]
            report["range_cm"]=(body.get_actor_location()-auth.get_actor_location()).length()
        if initial is not None:
            cnt=b["hp"](body)[1]-initial
            if cnt!=previous:
                history.append([cnt,round(now(),3),body.get_editor_property("strike_stats").get_editor_property("last_damage")])
                previous=cnt
            if interrupt and not stopped and sm and sm.get_name().endswith("_Twin2") and cnt==2:
                sa.montage_stop(0.,sm)
                stopped=True
        yield
    key("CapsLock",False)
    report["slash_instances"]={label:sorted(names) for label,names in seen.items()}
    report["server"]=b["hp"](body)
    report["client"]=b["hp"](replica)
    expected=2 if interrupt else 4
    report["interrupted_after_second"]=stopped
    assert initial is not None and stopped==interrupt,report
    assert report["server"]==report["client"] and report["server"][1]-initial==expected,report
    assert all(len(v)==1 for v in seen.values()),seen
    if interrupt:
        report["passed"]=True
        return
    # Cast G from outside blade reach on the owning client. Check the actual
    # confirmed damage on both server and observer after its travelling core.
    end=now()+8.
    while sa.get_current_active_montage() or anim.get_current_active_montage():
        assert now()<end,"Previous attack still owns the montage"
        yield
    yield from wait(.3)
    # A world-space release can move with the windup. Place a new target in
    # the owning client's visible plume, beyond the first contact station.
    pc.set_control_rotation(u.Rotator(yaw=pawn.get_actor_rotation().yaw))
    press("Skill_G")
    end=now()+3.
    seen=set()
    sample=None
    row=report["elbow_contact"]={}
    start=auth.get_actor_location()
    while now()<end:
        active=sa.get_current_active_montage()
        if active:seen.add(active.get_name())
        for fx in u.ObjectIterator(u.NiagaraComponent):
            if not fx.is_active() or not fx.get_asset() or fx.get_asset().get_name()!="NS_Free_Magic_Attack2":continue
            label="server" if fx.get_world()==server else ("client" if fx.get_world()==client else None)
            if not label or label in row:continue
            origin=fx.get_world_location()
            heading=fx.get_forward_vector()
            row[label]=dict(origin=origin.to_tuple(),direction=heading.to_tuple(),time=now())
            if label=="client":
                target=origin+heading*125.
                row["distance_from_start"]=(target-start).length()
                game=u.get_default_object(u.GameplayStatics)
                tm=u.Transform(location=target)
                a=game.call_method("BeginDeferredActorSpawnFromClass",(server,body.get_class(),tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
                sample=game.call_method("FinishSpawningActor",(a,tm))
        yield
    assert any(n.endswith("ShortDash") for n in seen) and sample and "server" in row,row
    replicas=[a for a in u.GameplayStatics.get_all_actors_of_class(client,body.get_class())
              if (a.get_actor_location()-sample.get_actor_location()).length()<5.]
    assert len(replicas)==1,row
    row["confirmed"],row["replicated"]=b["hp"](sample),b["hp"](replicas[0])
    assert row["confirmed"]==row["replicated"] and row["confirmed"][1]==1 and row["distance_from_start"]>160.,row
    press("Skill_X")
    yield from wait(.65)
    z=auth.get_actor_location().z
    press("Jump")
    peak=0
    end=now()+1.3
    while now()<end:
        peak=max(peak,auth.get_actor_location().z-z)
        yield
    report["remote_buff_jump_cm"]=peak
    assert peak>100,report
    report["passed"]=True
b["tick"].__globals__["run"]=run
