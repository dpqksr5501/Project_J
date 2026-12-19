"""PIE-only. Run through -ExecutePythonScript with PROJECT_J_HUNT_PACK_REPORT set."""
from pathlib import Path
import os
import runpy
import unreal as u

os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/ThirdPerson/Lvl_ThirdPerson"
base = runpy.run_path(str(Path(__file__).with_name("Verify-DirectedSkillEffectsPIE.py")))
from PlayerLocomotionRegression import prepare_open_floor
report = base["report"]


def run(world, pawn, pc):
    prepare_open_floor(world, pawn)
    pc.set_control_rotation(u.Rotator(pitch=-32, yaw=0))
    inputs = base["local_inputs"](world)
    now = lambda: u.GameplayStatics.get_time_seconds(world)

    def wait(seconds):
        end = now()+seconds
        while now() < end:
            yield

    def cmd(value):
        u.SystemLibrary.execute_console_command(world, value, pc)

    def press(name):
        inputs.inject_input_vector_for_action(u.load_asset("/Game/Input/Actions/IA_"+name), u.Vector(1,0,0), [], [])

    def imprints():
        return [d for d in u.ObjectIterator(u.DecalComponent) if d.get_world()==world and d.is_visible()
                and d.get_decal_material() and d.get_decal_material().get_base_material().get_name()=="M_CombatSurface"]

    def effects():
        return [f for f in u.ObjectIterator(u.NiagaraComponent) if f.get_world()==world and f.is_active()
                and f.get_asset() and "SkillDetails" in f.get_asset().get_path_name()]

    def shot(label):
        path = base["output"].with_name(base["output"].stem+"-"+label+".png")
        cmd(f'HighResShot 1 filename="{path.as_posix()}"')

    for name in ("Shared/SkillDetails/M_SkillDetail","Shared/Surface/M_CombatSurface"):
        material=u.load_asset("/Game/Effects/ProjectJ/Combat/"+name)
        assert material and not list(u.MaterialEditingLibrary.recompile_material(material)), name
    yield from wait(.6)
    if not pawn.is_combat_mode_active():
        press("ToggleCombat")
    yield from wait(3.)
    cue = u.GameplayTag()
    cue.import_text('(TagName="PresentationCue.Combat.Accent")')
    presentation = pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
    cmd("DisableAllScreenMessages")
    cmd("r.MotionBlurQuality 0")
    floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(world,u.StaticMeshActor)
               if a.get_actor_label()=="Floor")
    for key in ("Light01","QuickFollow","GroundGush","AirLight","Disabled","BladeOff","Snow","Dirt"):
        end=now()+10.
        while effects() and now()<end:
            yield
        assert not effects(), [f.get_asset().get_name() for f in effects()]
        if key in ("Snow","Dirt"):
            cmd("ProjectJ.Combat.SurfaceDetail 1")
            surface=u.new_object(u.PhysicalMaterial,outer=floor,name=key)
            floor.static_mesh_component.set_phys_material_override(surface)
            yield from wait(.1)
        if key in ("Light01","BladeOff"):
            press("Attack_LMB")
            end=now()+1.8
            while now()<end and not imprints() and (key!="BladeOff" or not any(m.is_visible() and m.does_socket_exist("ArcFloorMiddle") for m in pawn.get_components_by_class(u.StaticMeshComponent))):
                yield
        else:
            if key=="Disabled":
                cmd("ProjectJ.Combat.SurfaceDetail 0")
            asset = "GroundGush" if key in ("Disabled","Snow","Dirt") else key
            attack=u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"+asset)
            presentation.begin_attack_presentation(attack.get_editor_property("attack_tag"))
            presentation.play_cue(cue)
            if key=="QuickFollow":
                yield from wait(.21)
                shot("QuickFollowEarly")
                yield from wait(.18)
            else:
                yield from wait(.39)
        decals = imprints()
        report[key]=[d.get_world_location().to_tuple() for d in decals]
        yield from wait(.07 if key in ("Light01","BladeOff") else .01)
        shot(key)
        if key in ("Snow","Dirt"):
            pigment=decals[0].get_decal_material().get_vector_parameter_value("Pigment")
            report[key+"Tint"]=[pigment.r,pigment.g,pigment.b]
            assert abs(pigment.r-(.65 if key=="Snow" else .31))<.001,report
        yield from wait(.13)
        if key in ("QuickFollow","GroundGush","AirLight"):
            live=effects()
            assert len(live)==1, [f.get_asset().get_name() for f in live]
            origin=live[0].get_world_location()
            center=decals[0].get_world_location()
            report[key+"Placement"]=dict(system=live[0].get_asset().get_name(),origin=origin.to_tuple(),
                pawn=pawn.get_actor_location().to_tuple(),extent=decals[0].get_editor_property("decal_size").to_tuple())
            if key!="QuickFollow":
                assert abs(origin.x-center.x)+abs(origin.y-center.y)<1.
                yield from wait(.25)
                shot(key+"Late")
        yield from wait(.1)
        if key not in ("Light01","BladeOff"):
            presentation.end_attack_presentation()
        yield from wait(2.6)
        assert not imprints(), ("not retired",key)
    cmd("ProjectJ.Combat.SurfaceDetail 1")
    assert not report["Disabled"] and not report["BladeOff"]
    assert len(report["Light01"])==1 and len(report["QuickFollow"])==3,report
    assert len(report["GroundGush"])==len(report["AirLight"])==1,report
    # Reproduce the overlapping capture, without waiting for particle retirement.
    floor.static_mesh_component.set_phys_material_override(None)
    end=now()+10.
    while effects() and now()<end:
        yield
    assert not effects()
    for asset in ("GroundGush","AirLight"):
        attack=u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"+asset)
        presentation.begin_attack_presentation(attack.get_editor_property("attack_tag"))
        presentation.play_cue(cue)
        if asset=="GroundGush":
            yield from wait(.65)
            presentation.end_attack_presentation()
            yield from wait(1.18)
            shot("AfterRing")
            yield from wait(1.42)
        else:
            yield from wait(.40)
            report["overlap"]=[f.get_asset().get_name() for f in effects()]
            shot("Overlap")
            yield from wait(.32)
            presentation.end_attack_presentation()
    report["passed"]=True


base["tick"].__globals__["run"]=run
