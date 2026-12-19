"""Exercise the production ground-line cue on transient colliders in a rendered Third Person PIE."""
import os
from pathlib import Path
import runpy
import re

import unreal as u

os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/ThirdPerson/Lvl_ThirdPerson"
base=runpy.run_path(str(Path(__file__).with_name("Verify-DirectedSkillEffectsPIE.py")))
report=base["report"]
def exercise(world,pawn,pc):
    owner=pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
    gameplay=u.get_default_object(u.GameplayStatics)
    u.SystemLibrary.execute_console_command(world,"log LogProjectJGroundPath verbose",pc)
    log=next(Path(arg[8:]) for arg in u.SystemLibrary.get_command_line().split() if arg.lower().startswith("-abslog="))
    cube=u.load_asset("/Engine/BasicShapes/Cube")
    attack=u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_QuickFollow")
    cue=u.GameplayTag()
    cue.import_text('(TagName="PresentationCue.Combat.Accent")')
    fx=u.load_asset("/Game/Effects/ProjectJ/Combat/Shared/SkillDetails/Systems/NS_Free_Magic_Attack_Line")
    now=lambda: u.GameplayStatics.get_time_seconds(world)
    def wait(sec):
        end=now()+sec
        while now()<end: yield
    if not pawn.is_combat_mode_active():
        toggle=u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
        base["local_inputs"](world).inject_input_vector_for_action(toggle,u.Vector(1,0,0),[],[])
        yield from wait(3.)
    assert pawn.is_combat_mode_active()
    def block(x,y,z,width,depth,height,pitch=0):
        transform=u.Transform(location=u.Vector(x,y,z),rotation=u.Rotator(pitch=pitch),
                              scale=u.Vector(width/100.,depth/100.,height/100.))
        actor=gameplay.call_method("BeginDeferredActorSpawnFromClass",(world,u.StaticMeshActor.static_class(),transform,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        comp=actor.static_mesh_component
        comp.set_mobility(u.ComponentMobility.MOVABLE)
        comp.set_static_mesh(cube)
        comp.set_collision_profile_name("BlockAll")
        return gameplay.call_method("FinishSpawningActor",(actor,transform))
    # All test objects belong exclusively to the transient PIE world.
    floor=1400.
    results=report["surfaces"]={}
    for i,case in enumerate(("flat","step_up","step_down","ledge_down","ramp","wall","drop","bridge")):
        y=2400.+i*720.
        x=2200.
        block(x-105,y,floor-30,540,395,60)
        offset={"step_up":42,"step_down":-56,"ledge_down":-180,"drop":-245}.get(case,0)
        if case=="ramp":
            angle=22.
            from math import radians, sin, cos
            # Top plane crosses the end of the start platform at x+165.
            extent=410.
            block(x+165+extent*cos(radians(angle))+15*sin(radians(angle)),y,
                  floor+extent*sin(radians(angle))-15*cos(radians(angle)),extent*2,395,30,angle)
        else:
            block(x+485,y,floor+offset-30,640,395,60)
        if case=="wall":
            block(x+230,y,floor+125,14,340,250)
        if case=="bridge":
            block(x+300,y,floor+173,280,365,24)
        assert pawn.teleport(u.Vector(x,y,floor+105.),u.Rotator())
        pc.set_control_rotation(u.Rotator(pitch=-19.,yaw=0))
        yield from wait(.65)
        owner.begin_attack_presentation(attack.get_editor_property("attack_tag"))
        owner.play_cue(cue)
        # A cold Niagara compile may finish after the cue's first update.
        deadline=now()+1.
        while True:
            yield
            found=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==world and c.get_asset()==fx
                   and c.is_active() and abs(c.get_world_location().y-y)<100.]
            if found or now()>=deadline: break
        assert len(found)==1,(case,found,pawn.get_actor_location())
        comp,=found
        matches=re.findall(r"GroundLine frame=(\d+) interval=([\d.]+) travel=([\d.]+) heights=([\d.,-]+)",log.read_text(encoding="utf-8",errors="replace"))
        assert matches,(case,"missing rendered line trace")
        frame,spacing,travel,heights=matches[-1]
        assert len(matches)==i+1 and abs(float(spacing)-52.5)<.1,(case,matches)
        h=list(map(float,heights.split(",")))
        supported=float(travel)
        record=results[case]=dict(travel_cm=supported,heights_cm=h,origin=comp.get_world_location().to_tuple())
        if case in ("wall","drop"):
            assert 38 < supported < 190,(case,record)
        else:
            assert abs(supported-420)<1.,(case,record)
            goal={"flat":0,"step_up":42,"step_down":-56,"ledge_down":-180,"bridge":0}.get(case)
            if goal is not None:
                assert abs(h[-1]-goal)<3,(case,record)
            else:
                assert h[-1]>95 and max(h)>h[3]>0,(case,record)
        if case in ("step_up","ramp","wall"):
            yield from wait(.34)
            def capture(suffix):
                file=base["output"].with_name(base["output"].stem+"-"+suffix+".png")
                u.SystemLibrary.execute_console_command(world,f'HighResShot 1 filename="{file.as_posix()}"',pc)
            comp.set_paused(True)
            capture(case)
            yield from wait(.13)
            if case=="step_up":
                # Same frozen particle poses and camera, using the neutral shader path as the visual control.
                comp.set_custom_primitive_data_float(20,0.)
                yield from wait(.10)
                capture("step_up-unprojected")
                yield from wait(.13)
                comp.set_custom_primitive_data_float(20,float(spacing))
            comp.set_paused(False)
        owner.end_attack_presentation()
        yield from wait(2.3)
    until=now()+7.
    while any(c.get_world()==world and c.get_asset()==fx and c.is_active() for c in u.ObjectIterator(u.NiagaraComponent)):
        assert now()<until,"Ground line still simulating after the last burst"
        yield
    report["retired"]=True
    report["passed"]=True
base["tick"].__globals__["run"]=exercise
