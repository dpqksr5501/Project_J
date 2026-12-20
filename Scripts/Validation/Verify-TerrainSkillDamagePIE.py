"""Use equipped skills against measured GAS targets on temporary Third Person terrain."""
import json
import math
import os
from pathlib import Path
import runpy
import unreal as u

os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/ThirdPerson/Lvl_ThirdPerson"
base = runpy.run_path(str(Path(__file__).with_name("Verify-DirectedSkillEffectsPIE.py")))
report = base["report"]


def run(world, pawn, pc):
    game = u.get_default_object(u.GameplayStatics)
    cube = u.load_asset("/Engine/BasicShapes/Cube")
    dummy = u.load_asset("/Game/ThirdPerson/Training/BP_TrainingDummy").generated_class()
    inputs = base["local_inputs"](world)
    anim = pawn.get_mesh().get_anim_instance()
    now = lambda: u.GameplayStatics.get_time_seconds(world)
    def wait(t):
        until = now()+t
        while now()<until: yield
    def press(name):
        inputs.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+name),u.Vector(1,0,0),[],[])
    fixtures=[]
    def spawn(cls, tm, stone=False):
        obj = game.call_method("BeginDeferredActorSpawnFromClass",(world,cls,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        if stone:
            mesh = obj.static_mesh_component
            mesh.set_mobility(u.ComponentMobility.MOVABLE)
            mesh.set_static_mesh(cube)
            mesh.set_collision_profile_name("BlockAll")
        placed=game.call_method("FinishSpawningActor",(obj,tm))
        if stone: placed.static_mesh_component.set_mobility(u.ComponentMobility.STATIC)
        fixtures.append(placed)
        return placed
    def block(x,y,z,l,w,h,pitch=0.):
        return spawn(u.StaticMeshActor.static_class(),u.Transform(location=u.Vector(x,y,z),
                     scale=u.Vector(l/100.,w/100.,h/100.),rotation=u.Rotator(pitch=pitch)),True)
    def victim(x,y,ground):
        return spawn(dummy,u.Transform(location=u.Vector(x,y,ground+86.),rotation=u.Rotator(yaw=180.)))
    def stats(obj):
        stats=obj.get_editor_property("strike_stats")
        return (stats.get_editor_property("hit_count"),stats.get_editor_property("last_damage"))
    def capture(name):
        path=base["output"].with_name(base["output"].stem+"-"+name+".png")
        u.SystemLibrary.execute_console_command(world,f'HighResShot 1 filename="{path.as_posix()}"',pc)
    if not pawn.is_combat_mode_active(): press("ToggleCombat")
    ready=now()+12.
    while not pawn.is_combat_mode_active():
        assert now()<ready, "combat input failed"
        yield
    yield from wait(2.)

    for cmd in ("Project_J.Combat.ComboDebug 1","ProjectJ.Combat.Presentation.Debug 1","log LogProjectJGroundPath verbose"):
        u.SystemLibrary.execute_console_command(world,cmd,pc)
    cases=report["casts"]={}
    floor=1400.
    start=3600.
    mover=pawn.get_component_by_class(u.MoverComponent)
    settings=next(s for s in mover.get_editor_property('shared_settings') if isinstance(s,u.CommonLegacyMovementSettings))
    limit=float(settings.get_editor_property('max_step_height'))
    report['step_limit_cm']=limit
    offsets={}
    scenarios=(("Q","calibration"),("Q","step"),("Q","ledge"),("Q","ramp"),("Q","wall"),
                                        ("Q","drop"),("Q","low"),("Q","bridge"),("T","calibration"),("T","step"),
                                        ("AirLight","calibration"),("AirLight","step"),
                                        ("AirHeavy","calibration"),("AirHeavy","step"))
    args=u.SystemLibrary.get_command_line().split()
    extra=os.environ.get("PROJECT_J_TERRAIN_SET")=="combos" or "-TerrainCombos" in args
    if extra or "-SpellbladeTerrain" in args:
        skills=("Chord","Gush","LR1") if extra else ("Chord","Gush")
        scenarios=[(s,t) for s in skills for t in ("calibration","step")]
        report["terrain_skills"]=skills
    for i,(skill,terrain) in enumerate(scenarios):
        wave=skill=="LR1"
        passage=skill in ("Q","Chord","Gush")
        if skill=="LR1" and terrain=="calibration":
            previous=pawn
            cls=u.load_asset("/Game/Character_BPs/GreatSword/BP_Greatsword").generated_class()
            tm=u.Transform(location=previous.get_actor_location()+u.Vector(0,145.,4.),rotation=u.Rotator())
            new_pawn=game.call_method("BeginDeferredActorSpawnFromClass",(world,cls,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
            pawn=game.call_method("FinishSpawningActor",(new_pawn,tm))
            pc.possess(pawn)
            previous.set_actor_hidden_in_game(True)
            previous.set_actor_enable_collision(False)
            equipment=pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
            equipment.equip_item(u.load_asset("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip"))
            anim=pawn.get_mesh().get_anim_instance()
            yield from wait(1.)
            if not pawn.is_combat_mode_active(): press("ToggleCombat")
            yield from wait(3.5)
        # Mover owns the simulated pawn transform. Rebuild the disposable lane
        # around its actual settled position between casts, keeping the same floor.
        for obj in fixtures: obj.destroy_actor()
        fixtures.clear()
        if i:
            actual=pawn.get_actor_location()
            start,lane=actual.x,actual.y
            # Crossing a ramp changes the takeoff elevation of the following
            # case. Do not build the next floor through a settled capsule.
            floor=actual.z-pawn.get_component_by_class(u.CapsuleComponent).get_scaled_capsule_half_height()-2.15
        else:
            lane=2500.
        # Recast Spellblade cuts measure contact along the body path. The
        # Greatsword control still launches a separate travelling ground wave.
        estimate=offsets.get(skill,{"Q":800.,"Chord":1000.,"Gush":2000.}.get(skill,200.))
        seam=start+(estimate*.51 if passage else estimate+(175. if wave else -140.))
        left=start-1200.
        right=max(seam+1500.,start+estimate+940.)
        block((left+seam)/2,lane,floor-30,seam-left,1150,60)
        # The old ground wave crossed a 44 cm step without moving the pawn.
        # Measure both a passable step and the original riser with body collision.
        diff={"step":min(30.,limit*.75) if passage else 44.,"ledge":44.,"drop":-275.}.get(terrain,0.)
        if terrain=="ramp":
            a=math.radians(22.)
            half=700.
            block(seam+half*math.cos(a)+15*math.sin(a),lane,floor+half*math.sin(a)-15*math.cos(a),
                  half*2,1150,30,22.)
        else:
            block((seam+right)/2,lane,floor+diff-30,right-seam,1150,60)
        if terrain in ("bridge","low"):
            # Test both the old 165 cm clearance and a traversable bridge.
            deck=176. if terrain=="low" else 249.
            block(seam+220.,lane,floor+deck,410.,550.,22.)
        if terrain=="wall": block(seam+15,lane,floor+160.,22.,1050,320.)
        if i==0: assert pawn.teleport(u.Vector(start,lane,floor+105),u.Rotator())
        pc.set_control_rotation(u.Rotator(pitch=-25.,yaw=0.))
        yield from wait(.65)
        targets={}
        if terrain!="calibration":
            x=start+estimate
            if passage:
                far=start+estimate*.82
                near=start+estimate*.25
                far_z=floor+diff+max(0.,far-seam)*(math.tan(math.radians(22)) if terrain=="ramp" else 0)
                targets["far"]=victim(far,lane+33.,far_z)
                targets["near"]=victim(near,lane+22.,floor)
                targets["side"]=victim(far,lane+(875. if skill=="Gush" else 449.),far_z)
                if terrain in ("bridge","low"): targets["upper"]=victim(far,lane-20.,floor+deck+11.)
                if skill=="Gush":targets["outer"]=victim(x+176.,lane+446.,floor+diff)
            elif wave:
                far=x+351.
                targets["far"]=victim(far,lane+19,floor+diff+max(0.,far-seam)*(math.tan(math.radians(22)) if terrain=="ramp" else 0))
                targets["side"]=victim(far,lane+205,floor+diff)
                targets["near"]=victim(x+122.,lane-42,floor)
                if terrain=="bridge": targets["upper"]=victim(far,lane-20,floor+187.)
            else:
                targets["center"]=victim(x,lane+24,floor+diff)
                targets["side"]=victim(x,lane+600,floor+diff)
                targets["edge"]=victim(x,lane-650,floor+diff)
                if skill=="T": targets["hilt"]=victim(start+97.,lane+74.,floor)
        key=skill+"-"+terrain
        row=cases[key]=dict(start_cm=pawn.get_actor_location().to_tuple(),montages=[],combat=pawn.is_combat_mode_active())

        current={"Chord":"Pierce","Gush":"Fault","Q":"Rend","T":"Crown","AirHeavy":"Fault"}
        if skill in current:
            fx=u.load_asset("/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse/NS_Eclipse"+current[skill])
        else:
            classic={"LR1":"Attack_Line","AirLight":"Attack1"}
            fx=u.load_asset("/Game/Effects/ProjectJ/Combat/Shared/SkillDetails/Systems/NS_Free_Magic_"+classic[skill])
        assert fx,skill
        previous_fx={c.get_path_name():c.get_world_location().to_tuple() for c in u.ObjectIterator(u.NiagaraComponent)
                     if c.get_world()==world and c.is_active() and c.get_asset()==fx}
        baseline={k:0 for k in targets}
        def key_edge(key,down):
            u.SystemLibrary.execute_console_command(world,"Input."+("+" if down else "-")+"key "+key,pc)
        if skill=="Chord":
            key_edge("LeftMouseButton",True)
            key_edge("RightMouseButton",True)
            yield from wait(.08)
            key_edge("LeftMouseButton",False)
            key_edge("RightMouseButton",False)
        elif skill=="Gush":
            key_edge("CapsLock",True)
            yield
            key_edge("V",True)
            yield from wait(.08)
            key_edge("V",False)
            key_edge("CapsLock",False)
        elif skill=="LR1":
            press("Attack_LMB")
            yield from wait(.30)
        else: press({"Q":"Skill_Q","T":"Skill_T","AirLight":"Jump","AirHeavy":"Jump"}[skill])
        if skill=="Q": yield from wait(.32)
        if skill.startswith("Air"):
            yield from wait(.22)
            press("Attack_LMB" if skill=="AirLight" else "Attack_RMB")
        t0=now()
        found=False
        times={}
        follow_began=False
        visible_component=None
        while now()-t0<4.:
            m=anim.get_current_active_montage()
            if m and m.get_name() not in row["montages"]: row["montages"].append(m.get_name())
            if skill=="LR1" and now()-t0<.80 and not (m and ("LR1" in m.get_name() or "LMBToRMB" in m.get_name())): press("Attack_RMB")
            if skill=="Q" and not row.get("tapped") and m and anim.montage_get_position(m)>.43:
                key_edge("LeftMouseButton",True)
                row["tapped"]=now()
            if row.get("tapped") and now()-row["tapped"]>.066 and not row.get("released"):
                key_edge("LeftMouseButton",False)
                row["released"]=now()
            if skill in ("Q","LR1") and not follow_began and m and any(t in m.get_name() for t in ("QuickFollow","LR1","LMBToRMB")):
                baseline={k:stats(v)[0] for k,v in targets.items()}
                times.clear()
                follow_began=True
            for k,v in targets.items():
                if stats(v)[0]>baseline[k] and k not in times: times[k]=round(now()-t0,3)
            if not found:
                matches=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==world and c.is_active()
                         and c.get_asset()==fx and abs(c.get_world_location().y-lane)<300.
                         and previous_fx.get(c.get_path_name())!=c.get_world_location().to_tuple()]
                if matches:
                    found=True
                    visible_component=matches[0]
                    loc=visible_component.get_world_location()
                    row["origin_cm"]=loc.to_tuple()
                    row["yaw"]=matches[0].get_world_rotation().yaw
                    row["caster_cm"]=pawn.get_actor_location().to_tuple()
                    row["release_s"]=round(now()-t0,3)
                    if terrain=="calibration": offsets[skill]=loc.x-start
                    if "edge" in targets:
                        # Enter the outer band after the initial core resolves, using the actual aimed origin.
                        radius={"AirLight":165.,"AirHeavy":320.,"T":315.,"Gush":320.}[skill]
                        targets["edge"].set_actor_location(u.Vector(loc.x,loc.y-radius-12.,loc.z+82.),False,True)
            if terrain=="calibration" and found and not wave and not passage and visible_component.is_active():
                samples=row.setdefault("particle_radius_cm",[])
                if len(samples)<2 and now()-t0>row["release_s"]+(.24,.50)[len(samples)]:
                    snapshot=u.NiagaraSimCacheFunctionLibrary.create_niagara_sim_cache(world)
                    u.NiagaraSimCacheFunctionLibrary.capture_niagara_sim_cache_immediate(snapshot,u.NiagaraSimCacheCreateParameters(),visible_component)
                    footprint={}
                    for emitter in snapshot.get_emitter_names():
                        positions=snapshot.read_position_attribute("Position",emitter,True,0)
                        if positions:
                            distances=sorted(math.hypot(v.x-loc.x,v.y-loc.y) for v in positions)
                            footprint[str(emitter)]=[round(distances[len(distances)//2],1),round(distances[-1],1)]
                    samples.append(footprint)
            if found and now()-t0>row["release_s"]+(.38 if wave else .25) and terrain in ("step","ramp") and "capture" not in row:
                capture(key)
                row["capture"]=True
            if found and now()-t0>row["release_s"]+1.20: break
            yield
        row["finish"]=pawn.get_actor_location().to_tuple()
        row["prior_hits"]=baseline
        row["hits"]={k:(stats(v)[0]-baseline[k],stats(v)[1]) for k,v in targets.items()}
        row["hit_seconds"]=times
        row["target_cm"]={k:v.get_actor_location().to_tuple() for k,v in targets.items()}
        base["output"].write_text(json.dumps(report,indent=2))
        row["found"]=found
        yield from wait(2.5)
    for key,row in cases.items():
        assert row["found"], (key,row)
        hits=row["hits"]
        if not hits: continue
        assert hits["side"][0]==0,(key,row)
        if "hilt" in hits: assert hits["hilt"][0]==0,(key,row)
        if "upper" in hits: assert hits["upper"][0]==0,(key,row)
        if key.startswith("Gush-"):
            assert all(hits[k][0]==1 for k in ("near","far","outer")),(key,row)
            assert row["hit_seconds"]["near"]<row["hit_seconds"]["outer"],(key,row)
        elif key.split("-")[0] in ("Q","Chord","LR1"):
            assert hits["near"]==(1,10.),(key,row)
            stopped=key in ("Q-wall","Q-drop","Q-low") or (key=="Q-ledge" and limit<44.)
            assert hits["far"][0]==(0 if stopped else 1),(key,row)
            if key=="Q-ledge" and limit<44.:
                assert row["finish"][0]-row["start_cm"][0]<offsets["Q"]*.51,(key,row)
            if hits["far"][0]: assert row["hit_seconds"]["near"] < row["hit_seconds"]["far"],(key,row)
        else:
            assert hits["center"]==(1,10.),(key,row)
            assert hits["edge"]==(1,10.) and row["hit_seconds"]["edge"]-row["release_s"]>.25,(key,row)
    if "terrain_skills" in report:
        report["passed"]=True
        return
    for action,asset,label in (("Skill_G","NS_EclipseSurge","ShortDash"),("Skill_X","NS_SpellbladeBuffSlash","Buff")):
        press(action)
        end=now()+(8. if label=="Buff" else 3.)
        while now()<end:
            visible=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==world and c.is_active()
                     and c.get_asset() and c.get_asset().get_name()==asset]
            if visible: break
            yield
        assert len(visible)==1,(label,visible)
        yield from wait(.20)
        capture(label)
        report.setdefault("details",{})[label]=asset
        yield from wait(2.8)
    report["passed"]=True

base["tick"].__globals__["run"] = run
