"""Bind the free Fab Minotaur to the existing mine encounter and NPC combat stack."""

import re
import runpy
from pathlib import Path

import unreal as u


ROOT = '/Game/Maps/BlackveinMine'
OUT = ROOT + '/Minotaur'
MAP = ROOT + '/L_BlackveinMine'
lib = u.EditorAssetLibrary


def source_assets():
    base = '/Game/minotaur1'
    mesh = lib.load_asset(base + '/Mesh/sk_minotaur1')
    assert isinstance(mesh, u.SkeletalMesh), 'The Fab Minotaur skeletal mesh has not been installed'
    skeleton = mesh.get_editor_property('skeleton')
    names = ['idle', 'walk_forward', 'run', 'hit_1', 'death', 'attack1', 'attack2', 'attack3', 'attack5_kick']
    sequences = [lib.load_asset(f'{base}/Animation/anim_minotaur1_{name}') for name in names]
    assert all(isinstance(seq, u.AnimSequence) and seq.get_editor_property('skeleton') == skeleton
               for seq in sequences), 'Minotaur locomotion and combat clips must share the installed skeleton'
    return mesh, sequences


def clip(sequences, token, variants=()):
    def compact(name):
        return re.sub(r'[^a-z0-9]', '', name.lower())
    valid = [seq for seq in sequences if token in compact(seq.get_name())]
    assert valid, (token, [seq.get_name() for seq in sequences])
    for variant in variants:
        match = next((seq for seq in valid if compact(seq.get_name()).endswith(variant)), None)
        if match:
            return match
    return min(valid, key=lambda seq: (len(seq.get_name()), seq.get_name()))


def main():
    mesh, seqs = source_assets()
    idle = clip(seqs, 'idle')
    walk = clip(seqs, 'walk', ('walkf', 'walkforward', 'walk1', 'walk'))
    run = clip(seqs, 'run', ('runf', 'runforward', 'run'))
    hit = next((seq for seq in seqs if 'hit' in seq.get_name().lower()), None)
    falling = clip(seqs, 'death')
    strikes = sorted((seq for seq in seqs if any(key in seq.get_name().lower()
                     for key in ('attack', 'atack', 'swing'))), key=lambda seq: seq.get_name())
    assert len(strikes) >= 3 and hit, [seq.get_name() for seq in seqs]

    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
    if editor.get_editor_world().get_name() != 'L_BlackveinMine':
        assert levels.load_level(MAP)
    scope_type = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))['OwnedSaveScope']
    scope = scope_type(new_world_package=MAP)
    scope.own(editor.get_editor_world())
    assets = u.AssetToolsHelpers.get_asset_tools()

    def create(name, asset_class, factory):
        path = f'{OUT}/{name}'
        asset = lib.load_asset(path) if lib.does_asset_exist(path) else assets.create_asset(name, OUT, asset_class, factory)
        return scope.own(asset)

    def copy(path, name):
        destination = f'{OUT}/{name}'
        asset = lib.load_asset(destination) if lib.does_asset_exist(destination) else lib.duplicate_asset(path, destination)
        return scope.own(asset)

    def data(name, cls):
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class', cls)
        return create(name, cls, factory)

    def montage(name, seq, death=False):
        factory = u.AnimMontageFactory()
        factory.set_editor_property('source_animation', seq)
        factory.set_editor_property('target_skeleton', seq.get_editor_property('skeleton'))
        result = create(name, u.AnimMontage, factory)
        result.modify()
        result.set_editor_property('enable_auto_blend_out', not death)
        for field, seconds in (('blend_in', .16), ('blend_out', .24)):
            blend = result.get_editor_property(field)
            blend.set_editor_property('blend_time', seconds)
            result.set_editor_property(field, blend)
        return result

    def damage(name, amount):
        result = copy(ROOT + '/GE_BlackveinRailDamage', name)
        defaults = u.get_default_object(result.generated_class())
        defaults.modify()
        modifiers = list(defaults.get_editor_property('modifiers'))
        attribute = modifiers[0].get_editor_property('attribute').export_text()
        modifiers[0].import_text(f'(Attribute={attribute},ModifierOp=Additive,ModifierMagnitude='
                                 f'(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=-{amount}.0)))')
        defaults.set_editor_property('modifiers', modifiers)
        return result.generated_class()

    skeleton = mesh.get_editor_property('skeleton')
    graph_factory = u.AnimBlueprintFactory()
    graph_factory.set_editor_property('target_skeleton', skeleton)
    graph_factory.set_editor_property('parent_class', u.Project_JHuntAnimInstance)
    existing_graph = lib.does_asset_exist(OUT + '/ABP_MineMinotaur')
    graph = create('ABP_MineMinotaur', u.AnimBlueprint, graph_factory)
    if not existing_graph:
        assert u.Project_JAssetMigrationLibrary.build_hunt_locomotion(graph, idle, walk, False, run)

    melee = montage('AM_MineMinotaur_Cleave', strikes[0])
    heavy = montage('AM_MineMinotaur_RailStrike', strikes[1])
    windup = montage('AM_MineMinotaur_ChargeWindup', strikes[2])
    stomp = montage('AM_MineMinotaur_Stomp', strikes[-1])

    stats = data('DA_MineMinotaurStats', u.Project_JDefaultAttributeSetData)
    stats.modify()
    stats.set_editor_property('health', 430.)
    stats.set_editor_property('max_health', 430.)
    brain = data('DA_MineMinotaurBrain', u.Project_JNPCBrainDefinition)
    brain.modify()
    for name, value in dict(brain_id='Blackvein.Minotaur', sight_radius_cm=3400., leash_radius_cm=4500.,
                            max_chase_z_delta_cm=450., unreachable_evade_seconds=12.).items():
        brain.set_editor_property(name, value)
    factory = u.BlueprintFactory()
    factory.set_editor_property('parent_class', u.Project_JHuntMonster)
    bp = create('BP_MineMinotaur', u.Blueprint, factory)
    defaults = u.get_default_object(bp.generated_class())
    defaults.modify()
    body = defaults.get_component_by_class(u.SkeletalMeshComponent)
    body.modify()
    body.set_skeletal_mesh_asset(mesh)
    body.set_editor_property('anim_class', graph.generated_class())
    capsule = defaults.get_component_by_class(u.CapsuleComponent)
    capsule.modify()
    capsule.set_capsule_size(63., 123.)
    body.set_relative_location(u.Vector(0, 0, -123), False, True)
    body.set_relative_scale3d(u.Vector(1.12, 1.12, 1.12))
    for name, value in dict(default_attribute_data=stats, brain_definition=brain, body_radius=63.,
                            walk_speed=205., run_blend_full_speed=720., melee_reach=218.,
                            attack_interval=2.05, stagger_damage=240., npc_net_update_frequency=20.,
                            hit_montage=montage('AM_MineMinotaur_Hit', hit),
                            death_montage=montage('AM_MineMinotaur_Death', falling, True)).items():
        defaults.set_editor_property(name, value)
    original = lib.load_asset('/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave')
    notify_ref = next(event.get_editor_property('notify_state_class') for event in
                      u.AnimationLibrary.get_animation_notify_events(original.get_editor_property('montage'))
                      if isinstance(event.get_editor_property('notify_state_class'), u.Project_JAnimNotifyState_MeleeHit))
    anim = u.AnimationLibrary
    if 'MineContact' not in [str(name) for name in anim.get_animation_notify_track_names(melee)]:
        anim.add_animation_notify_track(melee, 'MineContact')
    anim.remove_animation_notify_events_by_track(melee, 'MineContact')
    length = melee.get_play_length()
    notify = anim.add_animation_notify_state_event(melee, 'MineContact', length * .35, length * .28,
                                                   u.Project_JAnimNotifyState_MeleeHit)
    assert notify
    notify.set_editor_property('hit_event_tag', notify_ref.get_editor_property('hit_event_tag'))
    socket = next((key for key in ('weapon_rSocket', 'WeaponSocket', 'weapon_r', 'hand_r')
                   if body.does_socket_exist(key)), None)
    assert socket, 'Minotaur has no suitable right-hand attack socket or bone'
    notify.set_editor_property('socket_name', socket)
    defaults.set_editor_property('right_hand_mesh', lib.load_asset('/Game/minotaur1/Mesh/sm_minotaur1_axe'))
    defaults.set_editor_property('right_hand_socket', socket)
    u.BlueprintEditorLibrary.compile_blueprint(bp)

    attack = copy(original.get_path_name(), 'DA_MineMinotaurCleave')
    attack.modify()
    attack.set_editor_property('montage', melee)
    attack.set_editor_property('damage_effect', damage('GE_MineMinotaurCleave', 16))
    attack.set_editor_property('montage_section_name', u.Name('None'))
    attack.set_editor_property('npc_max_melee_targets', 3)
    attack.set_editor_property('warning_policy', u.Project_JAttackWarningPolicy.NO_WARNING_REQUIRED)
    attack.set_editor_property('movement_policy', u.Project_JAttackMovementPolicy.IN_PLACE)
    spec = attack.get_editor_property('hit_spec')
    spec.set_editor_property('trace_radius', 82.)
    spec.set_editor_property('use_canonical_blade_tip_offset', False)
    attack.set_editor_property('hit_spec', spec)
    activation = copy('/Game/DataAssetSets/NPC/DA_NPC_PrototypeCleaveActivation', 'DA_MineMinotaurCombat')
    activation.modify()
    activation.set_editor_property('attack_definition_override', attack)
    activation.set_editor_property('use_damage_threat', True)

    director, = [actor for actor in u.get_editor_subsystem(u.EditorActorSubsystem).get_all_level_actors()
                 if isinstance(actor, u.Project_JBlackveinMine)]
    scope.own(director)
    director.modify()
    encounter = scope.own(director.get_editor_property('boss_encounter'))
    encounter.modify()
    encounter.set_editor_property('npc_class', bp.generated_class())
    encounter.set_editor_property('combat_definition', activation)
    definitions = [
        (u.Project_JMineAttack.SHOCKWAVE, heavy, 1.65, 2.4, .47, damage('GE_MineMinotaurRail', 42)),
        (u.Project_JMineAttack.CHARGE, windup, 1.95, 2.55, .36, damage('GE_MineMinotaurCharge', 33)),
        (u.Project_JMineAttack.STOMP, stomp, 1.40, 2.3, .46, damage('GE_MineMinotaurStomp', 27)),
    ]
    rows = []
    for kind, animation, warning, recovery, frame, effect in definitions:
        row = u.Project_JMinePattern()
        for name, value in dict(attack=kind, montage=animation, warning_seconds=warning,
                                recovery_seconds=recovery, contact_montage_time=animation.get_play_length() * frame,
                                damage=effect).items():
            row.set_editor_property(name, value)
        rows.append(row)
    director.set_editor_property('patterns', rows)
    director.set_editor_property('stomp_marker_mesh', lib.load_asset('/Engine/BasicShapes/Cylinder'))
    u.log(f'BLACKVEIN_MINOTAUR_SAVED mesh={mesh.get_path_name()} clips={idle.get_name(), walk.get_name(), run.get_name()} '
          f'contact={socket} specials={[item[1].get_name() for item in definitions]} packages={scope.save()}')


if __name__ == '__main__':
    main()
