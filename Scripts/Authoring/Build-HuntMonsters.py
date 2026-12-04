"""Author the two Project J ordinary NPCs from their installed Fab packs in Unreal Editor."""
from pathlib import Path
import math
import random
import json
import runpy
import sys
import struct
import wave

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from HuntImpactAssets import IMPACT_SYSTEM

lib = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
root = "/Game/NPCs/Hunting"
migration = u.Project_JAssetMigrationLibrary


def asset(path):
    item = lib.load_asset(path)
    assert item, path
    return item


def make(folder, name, cls, factory):
    path = f"{folder}/{name}"
    if lib.does_asset_exist(path):
        return asset(path)
    obj = tools.create_asset(name, folder, cls, factory)
    assert obj, path
    return obj


def save(obj):
    assert lib.save_loaded_asset(obj, False), obj.get_path_name()


def capture_sound(folder, name, stone, death):
    # Original mono foley: a short wood knock or stone crack, with separate falling debris for death.
    if lib.does_asset_exist(f"{folder}/{name}"):
        return asset(f"{folder}/{name}")
    source = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "HuntAudio" / (name + ".wav")
    source.parent.mkdir(exist_ok=True)
    rng = random.Random(name)
    hz = 24000
    pulses = [(0, 1)] + ([(.12, .52), (.255, .31), (.35, .17)] if death else [])
    samples = []
    low = 0
    for i in range(int((.78 if death else .28) * hz)):
        t = i / hz
        raw = rng.uniform(-1, 1)
        low += (.24 if stone else .48) * (raw - low)
        value = 0
        for onset, gain in pulses:
            age = t - onset
            if age < 0:
                continue
            tone = math.sin(2 * math.pi * (100 if stone else 310) * age) * math.exp(-age * (22 if stone else 41))
            value += gain * (.40 * tone + low * .8 * math.exp(-age * 24)) * min(1, age * 900)
        samples.append(struct.pack("<h", int(max(-1, min(1, value)) * 28500)))
    with wave.open(str(source), "wb") as wav:
        wav.setparams((1, 2, hz, 0, "NONE", "not compressed"))
        wav.writeframes(b"".join(samples))
    task = u.AssetImportTask()
    for k, v in dict(filename=str(source), destination_path=folder, destination_name=name, automated=True, save=True).items():
        task.set_editor_property(k, v)
    tools.import_asset_tasks([task])
    snd = asset(f"{folder}/{name}")
    snd.set_editor_property("attenuation_settings", attenuation)
    save(snd)
    return snd


def montage(folder, name, seq, death=False):
    factory = u.AnimMontageFactory()
    factory.set_editor_property("source_animation", seq)
    factory.set_editor_property("target_skeleton", seq.get_editor_property("skeleton"))
    obj = make(folder, name, u.AnimMontage, factory)
    obj.set_editor_property("enable_auto_blend_out", not death)
    assert obj.get_play_length() > 0
    return obj


def gameplay_mesh(source, folder):
    utility = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
    if utility.get_lod_count(source) < 3:
        dest = folder + "/" + source.get_name() + "_Hunt"
        source = asset(dest) if lib.does_asset_exist(dest) else lib.duplicate_loaded_asset(source, dest)
        if utility.get_lod_count(source) < 3:
            assert utility.regenerate_lod(source, 3, False, False), dest
            save(source)
    counts = [utility.get_num_verts(source, i) for i in range(utility.get_lod_count(source))]
    assert 0 < counts[-1] < counts[0], counts
    u.log(f"HUNT_LODS {source.get_name()} {counts}")
    return source


def species(name, base, prefix, clips, mesh_path, health, xp, speed, socket, window, radius):
    folder = f"{root}/{name}"
    mesh = gameplay_mesh(asset(mesh_path), folder)
    idle, walk, swing, hit, fall = [asset(f"{base}/{prefix}{c}") for c in clips]
    attack = montage(folder, f"AM_{name}_Attack", swing)
    hit_m = montage(folder, f"AM_{name}_Hit", hit)
    death = montage(folder, f"AM_{name}_Death", fall, True)
    anim = u.AnimationLibrary
    original = asset("/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave")
    old_events = anim.get_animation_notify_events(original.get_editor_property("montage"))
    source = next(n.get_editor_property("notify_state_class") for n in old_events
                  if isinstance(n.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_MeleeHit))
    track = "HuntContact"
    if track not in [str(t) for t in anim.get_animation_notify_track_names(attack)]:
        anim.add_animation_notify_track(attack, track)
    anim.remove_animation_notify_events_by_track(attack, track)
    length = attack.get_play_length()
    notify = anim.add_animation_notify_state_event(attack, track, length * window[0],
                                                   length * (window[1] - window[0]), u.Project_JAnimNotifyState_MeleeHit)
    assert notify
    notify.set_editor_property("hit_event_tag", source.get_editor_property("hit_event_tag"))
    notify.set_editor_property("socket_name", socket)
    for obj in (attack, hit_m, death):
        save(obj)
    def copy(original_obj, name):
        path = f"{folder}/{name}"
        obj = asset(path) if lib.does_asset_exist(path) else lib.duplicate_asset(original_obj.get_path_name(), path)
        assert obj, path
        return obj

    atk = copy(original, f"DA_{name}_Attack")
    damage = copy(asset("/Game/GEs/GE_TestDamege"), f"GE_{name}_Contact")
    effect = u.get_default_object(damage.generated_class())
    effect.modify()
    modifiers = list(effect.get_editor_property("modifiers"))
    assert len(modifiers) == 1
    attribute = modifiers[0].get_editor_property("attribute").export_text()
    strength = -7 if name == "StoneGolem" else -3
    modifiers[0].import_text(f"(Attribute={attribute},ModifierOp=Additive,ModifierMagnitude=(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value={strength}.0)))")
    effect.set_editor_property("modifiers", modifiers)
    save(damage)
    atk.set_editor_property("damage_effect", damage.generated_class())
    atk.set_editor_property("montage", attack)
    atk.set_editor_property("montage_section_name", u.Name("None"))
    atk.set_editor_property("npc_max_melee_targets", 1)
    atk.set_editor_property("warning_policy", u.Project_JAttackWarningPolicy.NO_WARNING_REQUIRED)
    atk.set_editor_property("movement_policy", u.Project_JAttackMovementPolicy.IN_PLACE)
    spec = atk.get_editor_property("hit_spec")
    spec.set_editor_property("trace_radius", radius)
    spec.set_editor_property("use_canonical_blade_tip_offset", name == "StoneGolem")
    if name == "StoneGolem":
        spec.set_editor_property("canonical_blade_tip_offset", u.Vector(0, 46, 0))
    atk.set_editor_property("hit_spec", spec)
    save(atk)
    activation = copy(asset("/Game/DataAssetSets/NPC/DA_NPC_PrototypeCleaveActivation"), f"DA_{name}_Combat")
    activation.set_editor_property("attack_definition_override", atk)
    activation.set_editor_property("use_damage_threat", True)
    save(activation)
    df = u.DataAssetFactory()
    df.set_editor_property("data_asset_class", u.Project_JDefaultAttributeSetData)
    stats = make(folder, f"DA_{name}_Stats", u.Project_JDefaultAttributeSetData, df)
    stats.set_editor_property("health", health)
    stats.set_editor_property("max_health", health)
    save(stats)
    stone = name == "StoneGolem"
    df.set_editor_property("data_asset_class", u.Project_JNPCBrainDefinition)
    brain = make(folder, f"DA_{name}_Brain", u.Project_JNPCBrainDefinition, df)
    sight = 1050. if stone else 1400.
    for key, value in dict(brain_id=name, sight_radius_cm=sight, leash_radius_cm=2800. if stone else 3400.,
                           max_chase_z_delta_cm=550., unreachable_evade_seconds=4.).items():
        brain.set_editor_property(key, value)
    save(brain)
    props = dict(default_attribute_data=stats, kill_experience=xp, walk_speed=speed,
                 melee_reach=148. if stone else 128., attack_interval=2.35 if stone else 1.7,
                 body_radius=55. if stone else 44.,
                 quest_kill_event_id=f"Hunt.{name}", hit_montage=hit_m, death_montage=death, brain_definition=brain,
                 stagger_damage=10. if stone else 1., stagger_immunity_seconds=2.8 if stone else 1.3,
                 hit_sound=capture_sound(folder, f"SW_{name}_Impact", stone, False),
                 death_sound=capture_sound(folder, f"SW_{name}_Fall", stone, True),
                 impact_effect=asset(IMPACT_SYSTEM))
    if stone:
        props.update(right_hand_mesh=asset("/Game/StoneGolem/Mesh/SM_StoneGolem_Hammer"),
                     left_hand_mesh=asset("/Game/StoneGolem/Mesh/SM_StoneGolem_Shield"))
    if not hasattr(u, "Project_JHuntMonster"):
        return None
    abpf = u.AnimBlueprintFactory()
    abpf.set_editor_property("target_skeleton", mesh.get_editor_property("skeleton"))
    abpf.set_editor_property("parent_class", u.Project_JHuntAnimInstance)
    anim_path = f"{folder}/ABP_{name}"
    if lib.does_asset_exist(anim_path):
        abp = asset(anim_path)
    else:
        abp = make(folder, f"ABP_{name}", u.AnimBlueprint, abpf)
        assert migration.build_hunt_locomotion(abp, idle, walk), anim_path
        save(abp)

    factory = u.BlueprintFactory()
    factory.set_editor_property("parent_class", u.Project_JHuntMonster)
    bp = make(folder, f"BP_{name}", u.Blueprint, factory)
    obj = u.get_default_object(bp.generated_class())
    sm = obj.get_component_by_class(u.SkeletalMeshComponent)
    sm.modify()
    sm.set_skeletal_mesh_asset(mesh)
    sm.set_editor_property("anim_class", abp.generated_class())
    obj.modify()
    budget = obj.get_editor_property("npc_update_budget")
    for key, value in dict(near_update_interval=.32 if stone else .20, mid_update_interval=.55,
                           far_update_interval=.85, hidden_update_interval=1.5).items():
        budget.set_editor_property(key, value)
    obj.set_editor_property("npc_update_budget", budget)
    obj.get_component_by_class(u.Project_JNPCActionComponent).set_editor_property("retry_interval", .5)
    for key, value in props.items():
        obj.set_editor_property(key, value)
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    save(bp)
    classes = [bp.generated_class()]
    if stone:
        factory.set_editor_property("parent_class", bp.generated_class())
        light = make(folder, "BP_StoneGolem_Unarmored", u.Blueprint, factory)
        light_cdo = u.get_default_object(light.generated_class())
        body = gameplay_mesh(asset("/Game/StoneGolem/Mesh/Parts/SKM_StoneGolem_Body"), folder)
        light_cdo.get_component_by_class(u.SkeletalMeshComponent).set_skeletal_mesh_asset(body)
        light_cdo.set_editor_property("left_hand_mesh", None)
        save(light)
        classes.append(light.generated_class())
        factory.set_editor_property("parent_class", light.generated_class())
        crested = make(folder, "BP_StoneGolem_Crested", u.Blueprint, factory)
        crested_cdo = u.get_default_object(crested.generated_class())
        helmet = gameplay_mesh(asset("/Game/StoneGolem/Mesh/Parts/SKM_StoneGolem_Armor_Helmet"), folder)
        crested_cdo.set_editor_property("armor_mesh", helmet)
        crested_cdo.set_editor_property("left_hand_mesh", props["left_hand_mesh"])
        save(crested)
        classes.append(crested.generated_class())
    return classes, activation


def build_map(stick, golem):
    scripts = Path(__file__).resolve().parents[1]
    source = scripts.parent / "Content/World/MainWorld/Source"
    manifest = json.loads((source / "MainWorld.manifest.json").read_text(encoding="utf-8"))
    grid = manifest["world_grid"]
    def position(p):
        return u.Vector(*[a + b * grid["centimetres_per_source_metre"] for a, b in zip(grid["unreal_origin_cm"], p)])
    grounds = json.loads((source / manifest["hunting_profiles"]).read_text(encoding="utf-8"))["hunting_grounds"]
    clusters = {c["id"]: c for g in grounds for c in g["clusters"]}
    lv = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    assert lv.load_level(manifest["world_asset"])
    scope = runpy.run_path(str(scripts / "World/Starter-OwnedSave.py"))["OwnedSaveScope"]()
    wp = u.WorldPartitionBlueprintLibrary
    desc = wp.get_actor_descs()
    desc = desc[-1] if isinstance(desc, tuple) else desc
    owned_types = (u.Project_JWorldEncounter, u.NavMeshBoundsVolume, u.RecastNavMesh)
    wp.load_actors([d.get_editor_property("guid") for d in desc if
                    d.get_editor_property("native_class") in [cls.static_class() for cls in owned_types]])
    existing = {a.get_actor_label(): a for a in actors.get_all_level_actors()}
    def place(cls, label, pos):
        actor = existing.get(label)
        if not actor:
            actor = actors.spawn_actor_from_class(cls, pos)
            assert actor, label
            actor.set_actor_label(label)
        assert isinstance(actor, cls), label
        scope.own(actor)
        return actor
    for kind, data, group, delay in (("Stickman", stick, "H01.G02", 18.), ("StoneGolem", golem, "H01.G03", 26.)):
        classes, combat = data
        cluster = clusters[group]
        label = f"HuntNav_{kind}"
        bounds = place(u.NavMeshBoundsVolume, label, position(cluster["center_m"]))
        if label not in existing:
            assert migration.build_hunt_navigation(bounds, u.Vector(11000, 11000, 3000))
        for i, point in enumerate(cluster["spawn_candidates"]):
            identity = f"Hunt_{kind}_{i + 1:02d}"
            area = place(u.Project_JWorldEncounter, identity, position(point["position_m"]))
            area.modify()
            for key, value in dict(encounter_id=identity, npc_class=classes[i % len(classes)], combat_definition=combat,
                                   combat_team_id=1, activation_radius=5500., respawn_seconds=delay + i * 2).items():
                area.set_editor_property(key, value)
    recasts = [a for a in actors.get_all_level_actors() if isinstance(a, u.RecastNavMesh)]
    if not recasts:
        recasts = [place(u.RecastNavMesh, "HuntRecast", position(clusters["H01.G02"]["center_m"]))]
    for nav in recasts:
        scope.own(nav)
        nav.modify()
        nav.set_editor_property("runtime_generation", u.RuntimeGenerationType.DYNAMIC)
    u.log(f"HUNT_MAINWORLD_PACKAGES {scope.save()}")


if __name__ == "__main__":
    attenuation = make(root, "ATT_HuntContact", u.SoundAttenuation, u.SoundAttenuationFactory())
    settings = attenuation.get_editor_property("attenuation")
    settings.set_editor_property("attenuation_shape_extents", u.Vector(85, 0, 0))
    settings.set_editor_property("falloff_distance", 1900)
    attenuation.set_editor_property("attenuation", settings)
    save(attenuation)
    stick = species("Stickman", "/Game/ROG_Creatures/Stickman/Animations", "A_Stickman_",
                   ["Idle", "Walk", "Attack_01", "hit_body_left", "Death"],
                   "/Game/ROG_Creatures/Stickman/Meshes/SK_Stickman", 45, 25, 155, "hand_r", (.30, .56), 66)
    golem = species("StoneGolem", "/Game/StoneGolem/Animations", "AS_StoneGolem_",
                    ["idle1", "walkF", "attack1", "gethit1", "death1"],
                    "/Game/StoneGolem/Mesh/SKM_StoneGolem", 85, 45, 120, "weapon_rSocket", (.23, .40), 48)
    if stick and golem:
        build_map(stick, golem)
        u.log("PROJECT_J_HUNT_AUTHORING_COMPLETE")
    else:
        u.log("PROJECT_J_HUNT_COMBAT_ASSETS_READY")
