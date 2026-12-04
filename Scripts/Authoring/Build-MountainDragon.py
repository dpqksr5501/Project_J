"""Build the owned field boss assets and its single portable MainWorld encounter."""
import json
import math
import runpy
from pathlib import Path
import unreal as u

scripts = Path(__file__).resolve().parents[1]
helpers = runpy.run_path(str(scripts / "Authoring/Build-HuntMonsters.py"))
asset, make, save, montage, gameplay_mesh = [helpers[k] for k in ("asset", "make", "save", "montage", "gameplay_mesh")]
IMPACT_SYSTEM = helpers["IMPACT_SYSTEM"]
lib = u.EditorAssetLibrary
folder = "/Game/NPCs/FieldBosses/MountainDragon"
pack = "/Game/QuadrapedCreatures/MountainDragon"
original = asset("/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave")
anim = u.AnimationLibrary
source_notify = next(n.get_editor_property("notify_state_class") for n in anim.get_animation_notify_events(original.get_editor_property("montage"))
                     if isinstance(n.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_MeleeHit))


def assign(obj, **props):
    obj.modify()
    for key, value in props.items():
        obj.set_editor_property(key, value)
    return obj


def duplicate(source, name):
    path = f"{folder}/{name}"
    return asset(path) if lib.does_asset_exist(path) else lib.duplicate_loaded_asset(source, path)


def data(name, cls, **props):
    factory = u.DataAssetFactory()
    factory.set_editor_property("data_asset_class", cls)
    obj = assign(make(folder, name, cls, factory), **props)
    save(obj)
    return obj


def seq(name):
    return asset(f"{pack}/Animations/ANIM_MOUNTAIN_DRAGON_{name}")


def attack(name, clip, windows, radius, strength, reach):
    am = montage(folder, "AM_" + name, seq(clip))
    track = "DragonContact"
    if track not in map(str, anim.get_animation_notify_track_names(am)):
        anim.add_animation_notify_track(am, track)
    anim.remove_animation_notify_events_by_track(am, track)
    for bone, begin, end in windows:
        breath = name == "CinderBreath"
        notify = anim.add_animation_notify_state_event(am, track, begin * am.get_play_length(), (end-begin) * am.get_play_length(),
            u.Project_JDragonBreathNotify if breath else u.Project_JAnimNotifyState_MeleeHit)
        assign(notify, socket_name="MOUNTAIN_DRAGON_-" + bone, hit_event_tag=source_notify.get_editor_property("hit_event_tag"))
        if breath:
            assign(notify, plume_radius=radius)
    save(am)
    damage = duplicate(asset("/Game/GEs/GE_TestDamege"), "GE_" + name)
    effect = u.get_default_object(damage.generated_class())
    mods = list(effect.get_editor_property("modifiers"))
    assert len(mods) == 1
    attr = mods[0].get_editor_property("attribute").export_text()
    mods[0].import_text(f"(Attribute={attr},ModifierOp=Additive,ModifierMagnitude=(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=-{strength}.0)))")
    assign(effect, modifiers=mods)
    save(damage)
    attack_tag = u.GameplayTag()
    attack_tag.import_text(f'(TagName="Attack.MountainDragon.{name}")')
    atk = duplicate(original, "DA_" + name)
    spec = atk.get_editor_property("hit_spec")
    spec.set_editor_property("trace_radius", radius)
    spec.set_editor_property("use_canonical_blade_tip_offset", False)
    spec.set_editor_property("slash_reach_cm", 0.)
    assign(atk, attack_tag=attack_tag, montage=am, damage_effect=damage.generated_class(), montage_section_name=u.Name("None"),
           hit_spec=spec, npc_max_melee_targets=12, npc_commit_range_cm=reach, warning_policy=u.Project_JAttackWarningPolicy.NO_WARNING_REQUIRED,
           movement_policy=u.Project_JAttackMovementPolicy.IN_PLACE)
    save(atk)
    return atk


def breath_material():
    m = make(folder, "M_CinderBreath", u.Material, u.MaterialFactoryNew())
    edit = u.MaterialEditingLibrary
    edit.delete_all_material_expressions(m)
    assign(m, blend_mode=u.BlendMode.BLEND_ADDITIVE, shading_model=u.MaterialShadingModel.MSM_UNLIT, two_sided=True)
    def node(cls, x, y, **props):
        return assign(edit.create_material_expression(m, cls, x, y), **props)
    panner = node(u.MaterialExpressionPanner, -680, 0, speed_x=.16, speed_y=-1.4)
    noise = node(u.MaterialExpressionTextureSample, -440, 0, texture=asset("/Game/Free_Magic/Textures/T_Free_Magic_Noise1"))
    assert edit.connect_material_expressions(panner, "", noise, "UVs")
    density = node(u.MaterialExpressionPower, -220, 0, const_exponent=2.8)
    assert edit.connect_material_expressions(noise, "R", density, "Base")
    # Fade the wide end and silhouette so the cone's flat cap and triangular edges disappear.
    bounds = node(u.MaterialExpressionObjectLocalBounds, -1400, 500)
    position = node(u.MaterialExpressionLocalPosition, -1400, 300)
    offset = node(u.MaterialExpressionSubtract, -1190, 300)
    normalized = node(u.MaterialExpressionDivide, -970, 300)
    axial = node(u.MaterialExpressionComponentMask, -740, 300, r=False, g=False, b=True, a=False)
    ramp = node(u.MaterialExpressionMultiply, -550, 300, const_b=2.8)
    tip_fade = node(u.MaterialExpressionSaturate, -340, 300)
    fresnel = node(u.MaterialExpressionFresnel, -750, 570, exponent=1.4, base_reflect_fraction=0.)
    edge_fade = node(u.MaterialExpressionOneMinus, -510, 570)
    envelope = node(u.MaterialExpressionMultiply, -95, 320)
    opacity = node(u.MaterialExpressionMultiply, 120, 100)
    fade = node(u.MaterialExpressionDepthFade, 335, 100, fade_distance_default=90.)
    for src, pin, dst, socket in [
        (position,"",offset,"A"), (bounds,"Min",offset,"B"), (offset,"",normalized,"A"),
        (bounds,"Extents",normalized,"B"), (normalized,"",axial,""), (axial,"",ramp,"A"),
        (ramp,"",tip_fade,""), (fresnel,"",edge_fade,""), (tip_fade,"",envelope,"A"),
        (edge_fade,"",envelope,"B"), (density,"",opacity,"A"), (envelope,"",opacity,"B"),
        (opacity,"",fade,"Opacity")]:
        assert edit.connect_material_expressions(src, pin, dst, socket), (src, pin, dst, socket)
    color = node(u.MaterialExpressionConstant3Vector, -200, -200, constant=u.LinearColor(6.,1.2,.12,1.))
    exposure = node(u.MaterialExpressionEyeAdaptationInverse, 0, -200)
    assert edit.connect_material_expressions(color, "", exposure, "")
    assert edit.connect_material_property(exposure, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    assert edit.connect_material_property(fade, "", u.MaterialProperty.MP_OPACITY)
    edit.recompile_material(m)
    save(m)
    return m


mesh = gameplay_mesh(asset(f"{pack}/Meshes/SK_MOUNTAIN_DRAGON"), folder)
rig = u.SkeletonModifier()
assert rig.set_skeletal_mesh(mesh)
head = rig.get_bone_transform("MOUNTAIN_DRAGON_-Head", True).translation
tail = rig.get_bone_transform("MOUNTAIN_DRAGON_-Tail1", True).translation
yaw = -math.degrees(math.atan2(head.y-tail.y, head.x-tail.x))
u.log(f"DRAGON_RIG head={head} tail={tail} yaw={yaw}")
af = u.AnimBlueprintFactory()
assign(af, parent_class=u.Project_JMountainDragonAnimInstance, target_skeleton=mesh.get_editor_property("skeleton"))
if not lib.does_asset_exist(folder + "/ABP_MountainDragon"):
    abp = make(folder, "ABP_MountainDragon", u.AnimBlueprint, af)
    assert u.Project_JAssetMigrationLibrary.build_hunt_locomotion(abp, seq("idleBreathe"), seq("walk"), True)
    save(abp)
abp = asset(folder + "/ABP_MountainDragon")
bite = attack("Bite", "bite", [("Head",.16,.32)], 145., 9, 785.)
left = attack("LeftClaw", "LeftClawsAttackForward", [("L-Hand",.36,.55)], 120., 11, 490.)
right = attack("RightClaw", "rightClawsAttackForward", [("R-Hand",.34,.52)], 120., 11, 490.)
combo = attack("CrossClaw", "ClawsAttack2HitComboForward", [("R-Hand",.22,.36),("L-Hand",.62,.76)], 125., 15, 510.)
breath = attack("CinderBreath", "spreadFire", [("Head",.29,.72)], 135., 18, 1480.)
cycles = []
for order in ([bite, left, bite, right], [breath, left, right, bite], [combo, breath, right, combo, left, breath]):
    cycle = u.Project_JDragonAttackCycle()
    cycle.import_text("(Attacks=(" + ",".join(f'"{a.get_path_name()}"' for a in order) + "))")
    assert list(cycle.get_editor_property("attacks")) == order
    cycles.append(cycle)
activation = duplicate(asset("/Game/DataAssetSets/NPC/DA_NPC_PrototypeCleaveActivation"), "DA_MountainDragon_Combat")
assign(activation, attack_definition_override=bite, use_damage_threat=True)
save(activation)
stats = data("DA_MountainDragon_Stats", u.Project_JDefaultAttributeSetData, health=2400., max_health=2400.)
brain = data("DA_MountainDragon_Brain", u.Project_JNPCBrainDefinition, brain_id="MountainDragon", is_giant_boss=True,
             sight_radius_cm=3300., leash_radius_cm=4800., max_chase_z_delta_cm=1400., unreachable_evade_seconds=7.,
             boss_phase_health_thresholds=[.70,.35])
hit = montage(folder, "AM_MountainDragon_Hit", seq("getHitFront"))
death = montage(folder, "AM_MountainDragon_Death", seq("death"), True)
save(hit)
save(death)
material = breath_material()
factory = u.BlueprintFactory()
assign(factory, parent_class=u.Project_JMountainDragon)
bp = make(folder, "BP_MountainDragon", u.Blueprint, factory)
dragon = u.get_default_object(bp.generated_class())
hit_component = dragon.get_component_by_class(u.Project_JCombatHitValidationComponent)
policy = hit_component.get_editor_property("hit_validation_policy")
policy.set_editor_property("max_trace_start_distance", 1700.)
policy.set_editor_property("max_target_distance", 1700.)
assign(hit_component, hit_validation_policy=policy)
sm = dragon.get_component_by_class(u.SkeletalMeshComponent)
sm.modify()
sm.set_skeletal_mesh_asset(mesh)
assign(sm, anim_class=abp.generated_class(), relative_rotation=u.Rotator(0,0,yaw))
assign(dragon, default_attribute_data=stats, brain_definition=brain, phase_cycles=cycles, hit_montage=hit, death_montage=death,
       breath_cone=asset("/Engine/BasicShapes/Cone"), breath_material=material,
       hit_sound=asset("/Game/NPCs/Hunting/StoneGolem/SW_StoneGolem_Impact"), death_sound=asset("/Game/NPCs/Hunting/StoneGolem/SW_StoneGolem_Fall"),
       impact_effect=asset(IMPACT_SYSTEM), quest_kill_event_id="WorldBoss.Starter.Lv1_30.B01")
u.BlueprintEditorLibrary.compile_blueprint(bp)
save(bp)

source = scripts.parent / "Content/World/MainWorld/Source"
manifest = json.loads((source / "MainWorld.manifest.json").read_text(encoding="utf-8"))
boss = next(b for b in json.loads((source / "MainWorld.bosses.json").read_text(encoding="utf-8"))["bosses"] if b["stable_id"] == "B01")
grid = manifest["world_grid"]
pos = u.Vector(*[a+b*grid["centimetres_per_source_metre"] for a,b in zip(grid["unreal_origin_cm"], boss["arena"]["center_m"])])
assert u.get_editor_subsystem(u.LevelEditorSubsystem).load_level(manifest["world_asset"])
scope = runpy.run_path(str(scripts / "World/Starter-OwnedSave.py"))["OwnedSaveScope"]()
wp = u.WorldPartitionBlueprintLibrary
desc = wp.get_actor_descs()
desc = desc[-1] if isinstance(desc, tuple) else desc
encounter = boss["encounter"]
wp.load_actors([d.get_editor_property("guid") for d in desc if str(d.get_editor_property("label")) == "FieldBossNav_MountainDragon" or
                str(d.get_editor_property("actor_package")) == encounter["owner_package"] or d.get_editor_property("native_class") == u.RecastNavMesh.static_class()])
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
existing = {a.get_actor_label(): a for a in actors.get_all_level_actors()}
def place(label, cls):
    actor = existing.get(label)
    if not actor:
        actor = actors.spawn_actor_from_class(cls, pos)
        assert actor
        actor.set_actor_label(label)
    assert isinstance(actor, cls)
    return scope.own(actor)
nav = place("FieldBossNav_MountainDragon", u.NavMeshBoundsVolume)
if "FieldBossNav_MountainDragon" not in existing:
    assert u.Project_JAssetMigrationLibrary.build_hunt_navigation(nav, u.Vector(15000,15000,6000))
area, = [a for a in existing.values() if isinstance(a,u.Project_JWorldEncounter) and str(a.get_editor_property("encounter_id")) == encounter["id"]]
assert area.get_outermost().get_name() == encounter["owner_package"]
scope.own(area)
binding = runpy.run_path(str(scripts / "World/Starter-BossGameplayContract.py"))
binding["apply"](area, binding["resolve"](encounter))
u.log(f"DRAGON_AUTHORING_OK {scope.save()} pos={pos}")
