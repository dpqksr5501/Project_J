"""Test actual equipped attack inputs at positions sampled from the rendered attack."""
import json
import os
from pathlib import Path
import runpy
import sys
import unreal as u

os.environ["PROJECT_J_DIRECTED_MAP"]="/Game/ThirdPerson/Lvl_ThirdPerson"
HERE=Path(__file__).resolve().parent
base=runpy.run_path(str(HERE/"Verify-DirectedSkillEffectsPIE.py"))
report=base["report"]


def first_cut_samples():
    """Use the visible body of the arc independently of the server capsules.

    The three floor sockets are minima of UV bins. One can be the last
    millimetre of a tapered tip. Adding a fixed sideways distance can then
    land on the *other* side of the same slash.
    """
    authoring=HERE.parent/"Authoring"
    sys.path.insert(0,str(authoring))
    try:
        from EclipseBrush import BREADTH, style_for
        from ForwardSlashAssets import cutting_strips, STROKE_SECTIONS
    finally:
        sys.path.pop(0)
    guide=json.loads((authoring/"BladeArcGuides.json").read_text())["Light01"][0]
    _,motif=style_for("Light01",None)
    strip=cutting_strips("Dawn",guide,1,breadth=BREADTH[motif])
    quarter=STROKE_SECTIONS//4
    return [u.Vector(*strip[i*quarter*3+1][2]) for i in range(5)]


def cut_probes(fx,samples):
    left,inside,mid,opposite,right=[
        u.MathLibrary.transform_location(fx.get_world_transform(),p) for p in samples]
    chord=right-left
    chord.z=0.
    assert chord.length()>300.,chord
    outside=chord*(170./chord.length())
    # Two independent positives, controls outside both ends and beyond the front.
    forward=u.Vector(chord.y,-chord.x,0.)
    if forward.dot(mid-(left+right)*.5)<0:forward=forward*-1.
    return [inside,opposite,left-outside,right+outside,mid+forward*(220./forward.length())]


def run(world,pawn,pc):
    game=u.get_default_object(u.GameplayStatics)
    inputs=base["local_inputs"](world)
    dummy=u.load_asset("/Game/ThirdPerson/Training/BP_TrainingDummy").generated_class()
    now=lambda:u.GameplayStatics.get_time_seconds(world)
    def wait(t):
        end=now()+t
        while now()<end: yield
    def press(action):
        inputs.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+action),u.Vector(1,0,0),[],[])
    def spawn(cls,tm,box=False):
        a=game.call_method("BeginDeferredActorSpawnFromClass",(world,cls,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        if box:
            a.static_mesh_component.set_mobility(u.ComponentMobility.MOVABLE)
            a.static_mesh_component.set_static_mesh(u.load_asset("/Engine/BasicShapes/Cube"))
            a.static_mesh_component.set_collision_profile_name("BlockAll")
        return game.call_method("FinishSpawningActor",(a,tm))
    def box(pos,scale):return spawn(u.StaticMeshActor.static_class(),u.Transform(location=pos,scale=scale),True)
    def stats(a):
        s=a.get_editor_property("strike_stats")
        return [s.get_editor_property("hit_count"),s.get_editor_property("last_damage")]
    samples_on_blade=first_cut_samples()
    floor=1300.
    box(u.Vector(4000,3000,floor-50.),u.Vector(64,55,1))
    assert pawn.teleport(u.Vector(3700,3000,floor+105.),u.Rotator())
    pc.set_control_rotation(u.Rotator(yaw=0,pitch=-18))
    if not pawn.is_combat_mode_active():press("ToggleCombat")
    yield from wait(3.)
    u.GameplayStatics.set_global_time_dilation(world,.65)
    for key,asset in (("Attack_LMB","SM_Eclipse_Light01_0_edge"),("Interact","NS_Free_Magic_Hit1"),("Skill_G","NS_Free_Magic_Attack2")):
        row=report["attacks"][key]={}
        offset=None
        cut_offsets=[]
        layouts=["calibrate","contact"]
        if key=="Skill_G":layouts.append("wall")
        if key=="Interact":layouts.append("extension")
        for layout in layouts:
            origin=pawn.get_actor_location()
            objects=[]
            targets=[]
            if offset is not None:
                point=origin+u.Vector(offset.x,offset.y,0)
                if layout=="extension":
                    # Beyond the release sphere, inside the leading edge at measured foot extension.
                    samples=row["calibrate"]["foot_cm"]
                    a,b=(u.Vector(*samples[i][1:]) for i in (0,3))
                    d=b-a
                    d.z=0.
                    point=origin+b+d*(71./d.length())
                if layout=="wall":objects.append(box(u.Vector(point.x-70.,point.y,floor+145),u.Vector(.18,2.0,2.9)))
                locations=[origin+delta for delta in cut_offsets] or [point,point+u.Vector(0,530,0)]
                for location in locations:
                    x,y=location.x,location.y
                    a=spawn(dummy,u.Transform(location=u.Vector(x,y,floor+88)))
                    objects.append(a)
                    targets.append(a)
                yield from wait(.15)
            press(key)
            end=now()+2.2
            released_at=None
            found=False
            while now()<end:
                if not found:
                    if key=="Attack_LMB":
                        fx=next((c for c in pawn.get_components_by_class(u.StaticMeshComponent)
                                 if c.is_visible() and c.static_mesh and c.static_mesh.get_name()==asset),None)
                    else:
                        fx=next((c for c in u.ObjectIterator(u.NiagaraComponent) if c.get_world()==world and c.is_active()
                                 and c.get_asset() and c.get_asset().get_name()==asset),None)
                    if fx:
                        found=True
                        released_at=now()
                        if key=="Attack_LMB":
                            points=cut_probes(fx,samples_on_blade)
                            point=points[0]
                            projected=[p-origin for p in points]
                            if not cut_offsets:
                                cut_offsets=projected
                            else:
                                # Check that a displaced attack did not move away from the fixture.
                                assert all((a-b).length()<12. for a,b in zip(projected,cut_offsets)), projected
                            row["probes_cm"]=[p.to_tuple() for p in projected]
                        elif key=="Skill_G":point=fx.get_world_location()+pawn.get_actor_forward_vector()*135.
                        else:point=fx.get_world_location()
                        if offset is None:offset=point-origin
                        row[layout]={"core_offset":(point-origin).to_tuple()}
                        if layout=="contact":
                            yield from wait(.16)
                            path=base["output"].with_name(base["output"].stem+"-"+key+".png")
                            u.SystemLibrary.execute_console_command(world,f'HighResShot 1 filename="{path.as_posix()}"',pc)
                if key=="Interact" and layout=="calibrate" and found and fx.is_active():
                    samples=row[layout].setdefault("foot_cm",[])
                    if len(samples)<6 and now()-released_at>=len(samples)*.06:
                        loc=fx.get_world_location()
                        samples.append([round(now()-released_at,3),*(round(v,1) for v in (loc-origin).to_tuple())])
                yield
            assert found,(key,layout,row)
            if targets:row[layout]["damage"]=[stats(a) for a in targets]
            base["output"].write_text(json.dumps(report,indent=2))
            for a in objects:a.destroy_actor()
            yield from wait(2.5)
    for key,row in report["attacks"].items():
        expected=([[1,10.]]*2+[[0,0.]]*3 if key=="Attack_LMB" else [[1,10.],[0,0.]])
        assert row["contact"]["damage"]==expected,(key,row)
    assert report["attacks"]["Interact"]["extension"]["damage"]==[[1,10.],[0,0.]],report["attacks"]["Interact"]
    assert report["attacks"]["Skill_G"]["wall"]["damage"][0][0]==0,report["attacks"]["Skill_G"]
    pulse=u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GA_Spellblade_GroundPulse")
    radius=u.get_default_object(pulse.generated_class()).get_editor_property("radius_cm")
    # Keep the marker on the static world floor and put bodies on both sides of its boundary.
    pc.set_control_rotation(u.Rotator(yaw=0))
    for key,down in (("CapsLock",True),("T",True),("T",False),("CapsLock",False)):
        u.SystemLibrary.execute_console_command(world,"Input."+("+" if down else "-")+"key "+key,pc)
        yield from wait(.055)
    warnings=u.GameplayStatics.get_all_actors_of_class(world,u.Project_JGroundAttackWarning)
    assert len(warnings)==1,warnings
    center=warnings[0].get_actor_location()
    actors=[spawn(dummy,u.Transform(location=center+u.Vector(0,y,83))) for y in (radius+12.,-radius-100.)]
    yield from wait(2.)
    damage=[stats(a) for a in actors]
    report["ground_pulse"]=dict(radius=radius,damage=damage)
    assert damage[0][0]==1 and damage[0][1]>0 and damage[1][0]==0,damage
    for a in actors:a.destroy_actor()
    report["passed"]=True

base["tick"].__globals__["run"]=run
