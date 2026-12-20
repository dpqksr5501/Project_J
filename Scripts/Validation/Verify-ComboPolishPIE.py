"""Exercise physical combo chords, damage beats, cast jumps and recovery in Third Person."""
import json
import math
import os
from pathlib import Path
import runpy
import unreal as u

os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/ThirdPerson/Lvl_ThirdPerson"
base = runpy.run_path(str(Path(__file__).with_name("Verify-DirectedSkillEffectsPIE.py")))
report = base["report"]


def run(w, pawn, pc):
    game = u.get_default_object(u.GameplayStatics)
    inputs = base["local_inputs"](w)
    anim = pawn.get_mesh().get_anim_instance()
    now = lambda: u.GameplayStatics.get_time_seconds(w)
    def wait(t):
        end = now()+t
        while now()<end: yield
    def press(key, vector=u.Vector(1,0,0)):
        inputs.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+key),vector,[],[])
    def edge(key, down):
        u.SystemLibrary.execute_console_command(w,"Input."+("+" if down else "-")+"key "+key,pc)
    def tap(key):
        edge(key,True)
        yield from wait(.055)
        edge(key,False)
    def shot(name):
        file=base["output"].with_name(base["output"].stem+"-"+name+".png")
        # High-res dummy frames break the physical-root hit window's adjacent-frame check.
        u.SystemLibrary.execute_console_command(w,f'shot -nosuffix filename="{file.as_posix()}"',pc)
    def spawn(cls,location,rotation=u.Rotator()):
        tm=u.Transform(location=location, rotation=rotation)
        a=game.call_method("BeginDeferredActorSpawnFromClass",(w,cls,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        return game.call_method("FinishSpawningActor",(a,tm))
    def await_montage(suffix):
        end=now()+3.
        while now()<end:
            m=anim.get_current_active_montage()
            if m and m.get_name().endswith("_"+suffix):return m
            yield
        raise AssertionError(suffix)
    def flush(): base["output"].write_text(json.dumps(report,indent=2))
    pc.set_control_rotation(u.Rotator(pitch=-22,yaw=0))
    if not pawn.is_combat_mode_active():press("ToggleCombat")
    yield from wait(3.)
    u.GameplayStatics.set_global_time_dilation(w,.65)
    slash_path = "/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Slash.NS_Free_Magic_Slash"
    def active_slashes():
        return [c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world() == w and c.is_active()
                and c.get_asset() and c.get_asset().get_path_name() == slash_path]

    def elbow():
        # Fixed broadside camera; compare emission direction independently of pawn travel.
        pos=pawn.get_actor_location()
        eye=pos+u.Vector(85,520,56)
        camera=spawn(u.CameraActor.static_class(),eye,u.MathLibrary.find_look_at_rotation(eye,pos+u.Vector(85,0,0)))
        pc.set_view_target_with_blend(camera,0.)
        yield from wait(.2)
        shot("G-rest")
        press("Skill_G")
        m=yield from await_montage("ShortDash")
        times=[]
        while anim.get_current_active_montage()==m:
            fx=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==w and c.is_active() and c.get_asset() and c.get_asset().get_name()=="NS_Free_Magic_Attack2"]
            if fx and not times:times.append(now())
            if times and len(times)<=3 and now()-times[0]>=(.06,.17,.32)[len(times)-1]:
                if fx:
                    comp=fx[0]
                    snapshot=u.NiagaraSimCacheFunctionLibrary.create_niagara_sim_cache(w)
                    cache=u.NiagaraSimCacheFunctionLibrary.capture_niagara_sim_cache_immediate(snapshot,u.NiagaraSimCacheCreateParameters(),comp)
                    if isinstance(cache,tuple):cache=next((v for v in cache if isinstance(v,u.NiagaraSimCache)),None)
                    if cache:
                        frame={}
                        center=comp.get_world_location()
                        heading=pawn.get_actor_forward_vector()
                        frame["system"] = comp.get_asset().get_path_name()
                        frame["rotation"] = comp.get_world_rotation().to_tuple()
                        frame["actor_yaw"] = pawn.get_actor_rotation().yaw
                        frame["scale"] = comp.get_world_scale().to_tuple()
                        frame["release_forward_of_pawn"] = round((center-pawn.get_actor_location()).dot(heading),1)
                        for emitter in snapshot.get_emitter_names():
                            particles=snapshot.read_position_attribute("Position",emitter,True,0)
                            if particles:
                                delta=sum((v-center for v in particles),u.Vector())/len(particles)
                                frame[str(emitter)]=[round(delta.dot(heading),1),round(delta.z,1)]
                        report.setdefault("elbow_forward_up_cm",[]).append(frame)
                shot("G-"+str(len(times)))
                times.append(now())
            yield
        pc.set_view_target_with_blend(pawn,0.)
        camera.destroy_actor()
        assert len(times)==4,times
        frames = report["elbow_forward_up_cm"]
        assert len(frames)==3 and all(f["release_forward_of_pawn"]>0 for f in frames),frames
        for emitter in ("Smoke","Spiral1","Spiral2"):
            forward, up = frames[-1][emitter]
            assert forward>15 and abs(up)<forward*.35,(emitter,frames[-1])
    if os.environ.get("PROJECT_J_COMBO_CASE")=="Elbow":
        yield from elbow()
        report["passed"]=True
        return
    # Record one hit on each beat. Freeze a real mob's AI/movement for the health trace.
    dummy_cls=u.load_asset("/Game/ThirdPerson/Training/BP_TrainingDummy").generated_class()
    mob_cls=u.load_asset("/Game/NPCs/Hunting/StoneGolem/BP_StoneGolem_Unarmored").generated_class()
    damage=u.get_default_object(u.load_asset("/Game/GEs/GE_TestDamege").generated_class())
    attr=damage.get_editor_property("modifiers")[0].get_editor_property("attribute")
    def hp(a):return u.AbilitySystemLibrary.get_float_attribute(a,attr)[0]
    # The chained dashes, recovery cases and elbow all advance along +X.
    # Keep them on one surface without resetting Mover between cases.
    slab=u.Transform(location=u.Vector(4000,3000,1250),scale=u.Vector(120,34,1))
    cube=game.call_method("BeginDeferredActorSpawnFromClass",(w,u.StaticMeshActor.static_class(),slab,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
    cube.static_mesh_component.set_mobility(u.ComponentMobility.MOVABLE)
    cube.static_mesh_component.set_static_mesh(u.load_asset("/Engine/BasicShapes/Cube"))
    cube.static_mesh_component.set_collision_profile_name("BlockAll")
    game.call_method("FinishSpawningActor",(cube,slab))
    assert pawn.teleport(u.Vector(4000,3000,1408),u.Rotator())
    yield from wait(.75)
    press("Attack_LMB")
    yield from wait(.65)
    shot("Basic")
    yield from wait(2.)
    for key,chain in (("E",("Bash1","Bash2","Bash3","Bash4")),("Q",("Twin1","Twin2"))):
        row=report["attacks"][key]={}
        u.GameplayStatics.set_global_time_dilation(w,.18 if key=="Q" else .65)
        edge("CapsLock",True)
        yield from wait(.08)
        yield from tap(key)
        for idx,name in enumerate(chain):
            m=yield from await_montage(name)
            entry=row[name]=dict(arcs=[],hits=[],health=[])
            events=u.AnimationLibrary.get_animation_notify_events(m)
            combo=[e for e in events if isinstance(e.get_editor_property("notify_state_class"),u.Project_JAnimNotifyState_ComboWindow)]
            opening=u.AnimationLibrary.get_anim_notify_event_trigger_time(combo[0])+.035 if combo else 2.
            if name=="Twin2":
                pos=pawn.get_actor_location()
                fwd=pawn.get_actor_forward_vector()
                right=pawn.get_actor_right_vector()
                dummy=spawn(dummy_cls,pos+fwd*78+right*240)  # capsule edge intersects the enlarged Slash
                outside=pos-right*365
                far=spawn(dummy_cls,outside)
                crossing=spawn(dummy_cls,pos+right*375)
                crossing_state=0
                mob=spawn(mob_cls,pos+fwd*81-right*92)
                ctrl=mob.get_controller()
                if ctrl:ctrl.un_possess()
                move=mob.get_component_by_class(u.CharacterMovementComponent)
                if move:move.disable_movement()
                entry["initial_hp"]=hp(mob)
                entry["slash_instances"]=[]
                entry["max_slashes"]=0
            captured=set()
            while anim.get_current_active_montage()==m and anim.montage_get_position(m)<opening:
                t=anim.montage_get_position(m)
                meshes=[c for c in pawn.get_components_by_class(u.StaticMeshComponent)
                        if c.is_visible() and c.static_mesh and c.static_mesh.get_name().startswith("SM_Eclipse_"+name+"_0_")]
                if meshes and not entry["arcs"]:entry["arcs"].append(round(t,3))
                if name=="Twin2":
                    rings = active_slashes()
                    for ring in rings:
                        if ring.get_name() not in entry["slash_instances"]:
                            entry["slash_instances"].append(ring.get_name())
                            entry["slash_system"]=ring.get_asset().get_path_name()
                            entry["slash_forward_cm"]=round((ring.get_world_location()-pawn.get_actor_location()).dot(pawn.get_actor_forward_vector()),1)
                    entry["max_slashes"]=max(entry["max_slashes"],len(rings))
                    stats=dummy.get_editor_property("strike_stats")
                    count=stats.get_editor_property("hit_count")
                    if count and (not entry["hits"] or count!=entry["hits"][-1][0]):
                        entry["hits"].append([count,round(t,3),stats.get_editor_property("last_damage")])
                    if count==2 and crossing_state==0:
                        crossing.set_actor_location(pos+fwd*90-right*55,False,True)
                        crossing_state=1
                    elif count==3 and crossing_state==1:
                        crossing.set_actor_location(pos+right*375,False,True)
                        crossing_state=2
                    val=hp(mob)
                    if not entry["health"] or entry["health"][-1][1]!=val:entry["health"].append([round(t,3),val])
                    for i,mark in enumerate((.27,.38,.49,.62)):
                        if t>=mark and i not in captured:
                            shot(f"{name}-pulse{i+1}")
                            captured.add(i)
                            break
                elif meshes and not captured and t>=entry["arcs"][0]+.065:
                    shot(name)
                    captured.add(1)
                yield
            if name=="Twin2":
                entry["outside_hits"]=far.get_editor_property("strike_stats").get_editor_property("hit_count")
                entry["crossing_hits"]=crossing.get_editor_property("strike_stats").get_editor_property("hit_count")
                for actor in (mob,far,dummy,crossing):actor.destroy_actor()
            flush()
            if idx+1<len(chain):yield from tap(key)
        edge("CapsLock",False)
        u.GameplayStatics.set_global_time_dilation(w,.65)
        yield from wait(2.5)
        if key=="Q":
            row["Twin2"]["remaining_slashes"]=len(active_slashes())

    # Grounded in-place buffs must accept jump at the ordinary input entry and finish.
    for key,clip in (("Z","Focus"),("X","Mend"),("C","Haste")):
        press("Skill_"+key)
        m=yield from await_montage(clip)
        yield from wait(.42)
        z=pawn.get_actor_location().z
        head=lambda:pawn.get_mesh().get_socket_transform("head",u.RelativeTransformSpace.RTS_COMPONENT).rotation.to_tuple()
        press("Jump")
        peak=0.
        rotations=[]
        during=False
        while anim.get_current_active_montage()==m:
            dz=pawn.get_actor_location().z-z
            peak=max(peak,dz)
            if dz>70 and not during:
                during=True
                shot(key+"-jump")
            rotations.append(head())
            yield
        steps=[math.degrees(2*math.acos(min(1.,abs(sum(x*y for x,y in zip(a,b)))))) for a,b in zip(rotations,rotations[1:])]
        yield from wait(.65)
        active=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==w and c.is_active() and c.get_asset()
                and c.get_asset().get_name()=="NS_SpellbladeBuffSlash"]
        report["buffs"][key]=dict(jump_cm=round(peak,1),max_head_frame_deg=round(max(steps,default=0),1),aura=bool(active))
        flush()
        yield from wait(6.)
    # A montage can leave the active map while DefaultSlot is still posing
    # the character. Sample that fade too, before the handoff weight resets.
    mover=pawn.get_mover()
    combo=pawn.get_current_combat_style().get_editor_property("combo_definition")
    attacks=[n.get_editor_property("attack_definition") for n in combo.get_editor_property("nodes")]
    recovery=report["recovery"]={}
    def drive():
        press("Move",u.Vector(0,1,0))
        press("MoveIntent_Forward")
    def approved():
        return anim.get_editor_property("PlayerCharacterProperties").get_editor_property("InputAcceleration").length2d()>1.e-4

    for clip,moving in (("BasicCut01",False),("BasicCut01",True),("Bash1",False),("Bash1",True)):
        case=clip+("-move" if moving else "-idle")
        assert mover.is_on_ground() and not anim.is_any_montage_playing(),case
        if clip=="Bash1":
            edge("CapsLock",True)
            yield from wait(.08)
            yield from tap("E")
            edge("CapsLock",False)
        else:
            press("Attack_LMB")
        m=yield from await_montage(clip)
        attack,=[a for a in attacks if a.get_editor_property("montage")==m]
        locked=attack.get_editor_property("lock_locomotion_during_action")
        meta,=[x for x in u.AnimationLibrary.get_meta_data(m) if isinstance(x,u.Project_JMontageLocomotionHandoff)]
        start=meta.get_editor_property("recovery_start")
        assert 0<=start<m.get_play_length(),(case,start)
        entry=recovery[case]=dict(attack=attack.get_name(),locked=locked,start=start,
                                  fade_frames=0,inputs=0,approved=0,post_approved=0)
        samples=[]
        began=None
        deadline=now()+6.
        while True:
            active=anim.get_current_active_montage()
            slot=anim.blueprint_get_slot_montage_local_weight("DefaultSlot")
            assert now()<deadline and mover.is_on_ground(),(case,pawn.get_actor_location(),slot)
            assert active is None or active==m,(case,active)
            if active is None:
                if slot<=1.e-5:break
                entry["fade_frames"]+=1
            elif began is None and anim.montage_get_position(m)>=start:
                began=now()
                anchor=pawn.get_actor_location()
            if began is not None:
                if moving and (locked or now()-began<.22):
                    drive()
                    entry["inputs"]+=1
                entry["approved"]+=int(approved())
            samples.append(anim.get_editor_property("graph_recovery_locomotion_weight"))
            yield
        assert began is not None and entry["fade_frames"] and samples,(case,entry)
        released=now()
        exit_pos=pawn.get_actor_location()
        entry.update(max=max(samples),end=samples[-1],during_cm=(exit_pos-anchor).length2d())
        # A locked travel attack must suppress held steering until completion,
        # then resume from the same held input without a second key edge.
        while now()-released<.35:
            assert mover.is_on_ground() and not anim.get_current_active_montage(),case
            if moving and locked:drive()
            entry["post_approved"]+=int(approved())
            yield
        entry["post_cm"]=(pawn.get_actor_location()-exit_pos).length2d()
        flush()
        if moving:
            assert entry["inputs"]>0,(case,entry)
            if locked:
                assert entry["max"]<.01 and not entry["approved"],(case,entry)
                assert entry["post_approved"] and entry["post_cm"]>1.,(case,entry)
            else:
                assert entry["end"]>.75 and entry["approved"] and entry["during_cm"]>1.,(case,entry)
        else:
            assert entry["max"]<.01 and not entry["approved"] and not entry["post_approved"],(case,entry)
        yield from wait(.85)
        assert mover.is_on_ground() and anim.get_editor_property("graph_recovery_locomotion_weight")<.01,case
    assert {r["locked"] for r in recovery.values()}=={True,False},recovery
    yield from elbow()
    row=report["attacks"]["Q"]["Twin2"]
    assert row["slash_system"]==slash_path and len(row["slash_instances"])==row["max_slashes"]==1 and not row["arcs"],row
    assert row["remaining_slashes"]==0 and 25<row["slash_forward_cm"]<120,row
    assert [h[0] for h in row["hits"]]==[1,2,3,4] and all(h[2]==2.5 for h in row["hits"]) and row["outside_hits"]==0,row
    assert row["crossing_hits"]==1,row
    assert len(row["health"])==5 and abs(row["health"][0][1]-row["health"][-1][1]-10.)<.01,row["health"]
    assert all(v["arcs"] for v in report["attacks"]["E"].values())
    assert all(v["jump_cm"]>100 and v["aura"] for v in report["buffs"].values()),report["buffs"]
    report["passed"]=True


base["tick"].__globals__["run"]=run
