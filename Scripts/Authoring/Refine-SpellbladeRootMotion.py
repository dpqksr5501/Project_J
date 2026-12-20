"""Verify starter travel. Only the fitted-motion authoring pass writes these tracks."""

import math
import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from SpellbladeBaseTravel import TRAVEL, travel_curve
from SpellbladeRoutes import RECAST_NAMES
sys.path.pop(0)


def get(obj, property_name):
    return obj.get_editor_property(property_name)


def resolve_routes():
    style = u.load_asset('/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade')
    combo = get(style, 'combo_definition')
    routes = {}
    prefix = 'Attack.Spellblade.'
    for node in get(combo, 'nodes'):
        attack = get(node, 'attack_definition')
        tag = str(u.GameplayTagLibrary.get_tag_name(get(attack, 'attack_tag')))
        assert tag.startswith(prefix), tag
        role = tag[len(prefix):]
        if role in TRAVEL:
            # Recasts retain the original input tag but have a different
            # sequence and travel profile. The kit check validates the active
            # branch against MOVES and checks its montage's segment bindings.
            # Check its source independently against the base travel keys.
            if role in RECAST_NAMES:
                donor = u.load_asset('/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/'
                                     'DA_Attack_Spellblade_Longblade_' + role)
                assert donor and donor != attack, role
                assert str(u.GameplayTagLibrary.get_tag_name(get(donor, 'attack_tag'))) == tag, role
                attack = donor
            assert get(attack, 'movement_policy') == u.Project_JAttackMovementPolicy.ROOT_MOTION_MONTAGE, tag
            routes[role] = get(attack, 'montage')
    dash = u.EditorAssetLibrary.load_blueprint_class('/Game/GAs/Spellblade/GA_Spellblade_MovementDash')
    routes['MovementDash'] = get(u.get_default_object(dash), 'montage')
    return routes


def check_travel(roles=TRAVEL):
    player = u.EditorAssetLibrary.load_blueprint_class('/Game/Character_BPs/Spellblade/BP_Spellblade')
    mesh = u.get_default_object(player).get_component_by_class(u.SkeletalMeshComponent)
    forward = u.MathLibrary.quat_unrotate_vector(
        u.MathLibrary.conv_rotator_to_quaternion(get(mesh, 'relative_rotation')), u.Vector(1, 0, 0))
    assert abs(forward.z) < 0.001
    routes = resolve_routes()
    assert set(roles) <= set(TRAVEL) <= set(routes)
    api = u.AnimPoseExtensions
    options = u.AnimPoseEvaluationOptions()
    options.set_editor_property('optional_skeletal_mesh', mesh.get_skeletal_mesh_asset())
    options.set_editor_property('should_retarget', False)
    options.set_editor_property('extract_root_motion', False)
    space = u.AnimPoseSpaces.LOCAL
    for role, montage in routes.items():
        segments = [segment for slot in get(montage, 'slot_anim_tracks')
                    for segment in get(get(slot, 'anim_track'), 'anim_segments')]
        assert segments and all(get(get(segment, 'anim_reference'), 'enable_root_motion') for segment in segments), role
        if role not in roles:
            continue
        clips = {get(segment, 'anim_reference') for segment in segments}
        clip, = clips
        keys = TRAVEL[role]
        assert any(get(segment, 'anim_start_time') <= keys[0][0] < keys[-1][0] <= get(segment, 'anim_end_time')
                   for segment in segments), role
        assert not get(clip, 'force_root_lock'), role
        curve = travel_curve(keys)
        count = get(clip, 'number_of_sampled_keys')
        times = [clip.get_play_length() * i / (count - 1) for i in range(count)]
        distance = [curve(time) for time in times]
        assert all(a <= b + 0.0001 for a, b in zip(distance, distance[1:])), role
        assert math.isclose(distance[-1] - distance[0], keys[-1][1], abs_tol=0.001), role
        for i, value in enumerate(distance):
            pose = api.get_anim_pose_at_frame(clip, i, options)
            actual = api.get_bone_pose(pose, 'root', space).translation
            if (forward * value).distance(actual) > .05:
                raise RuntimeError(f'{role} / {clip.get_name()} frame {i}: expected {value:.3f} cm, got {actual}')
    u.log(f'SPELLBLADE_BASE_TRAVEL_OK {len(roles)}')


if __name__ == '__main__':
    check_travel()
