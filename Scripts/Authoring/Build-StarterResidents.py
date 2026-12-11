"""Place the starter Manny residents and save only their new packages."""

from pathlib import Path
import runpy

import unreal as u


MAP = '/Game/World/MainWorld/Maps/L_MainWorld'
FOLDER = '/Game/NPCs/Residents'
BLUEPRINT = f'{FOLDER}/BP_StarterResident'
MANNY = '/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple'
ANIMATION = '/Game/NPCs/Animation/ABP_NPC_Mover_Unarmed'


def result_values(result):
    return result[-1] if isinstance(result, tuple) else result


def main():
    scope_type = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))['OwnedSaveScope']
    scope = scope_type()
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    assets = u.EditorAssetLibrary
    load_descriptors = u.WorldPartitionBlueprintLibrary.load_actors

    assert levels.load_level(MAP), MAP
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    descriptors = result_values(u.WorldPartitionBlueprintLibrary.get_actor_descs())
    labels = {'MainWorld_PlayerStart', 'Resident_StarterGuard', 'Resident_StarterQuartermaster'}
    load_descriptors([d.get_editor_property('guid') for d in descriptors if str(d.get_editor_property('label')) in labels])
    existing = {a.get_actor_label(): a for a in actors.get_all_level_actors() if a.get_actor_label() in labels}
    start = existing['MainWorld_PlayerStart']
    origin = start.get_actor_location()
    extent = u.Vector(1800.0, 1800.0, 1000.0)
    nearby = result_values(u.WorldPartitionBlueprintLibrary.get_intersecting_actor_descs(u.Box(min=origin - extent, max=origin + extent)))
    load_descriptors([d.get_editor_property('guid') for d in nearby])

    mesh = assets.load_asset(MANNY)
    anim = assets.load_blueprint_class(ANIMATION)
    assert mesh and anim
    if not assets.does_asset_exist(BLUEPRINT):
        factory = u.BlueprintFactory()
        factory.set_editor_property('parent_class', u.Project_JResidentNPC)
        bp = u.AssetToolsHelpers.get_asset_tools().create_asset('BP_StarterResident', FOLDER, u.Blueprint, factory)
        scope.own(bp)
        defaults = u.get_default_object(bp.generated_class())
        defaults.modify()
        component = defaults.get_mesh()
        component.modify()
        component.set_skeletal_mesh_asset(mesh)
        component.set_editor_property('anim_class', anim)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
    resident_class = assets.load_blueprint_class(BLUEPRINT)
    defaults = u.get_default_object(resident_class)
    assert isinstance(defaults, u.Project_JResidentNPC)
    assert defaults.get_mesh().get_skinned_asset() == mesh and defaults.get_mesh().get_editor_property('anim_class') == anim

    forward = start.get_actor_forward_vector()
    right = start.get_actor_right_vector()
    for label, lateral in [('Resident_StarterGuard', -310.0), ('Resident_StarterQuartermaster', 310.0)]:
        if label in existing:
            assert existing[label].get_class() == resident_class, label
            continue

        marker = origin + forward * 340.0 + right * lateral
        hit = u.SystemLibrary.line_trace_single(
            world, marker + u.Vector(0.0, 0.0, 250.0), marker - u.Vector(0.0, 0.0, 350.0),
            u.TraceTypeQuery.TRACE_TYPE_QUERY1, True, [start], u.DrawDebugTrace.NONE, True,
        )
        hit = result_values(hit)
        assert hit and hit.to_tuple()[0], f'Missing floor under {label}'
        ground = hit.to_tuple()[4]
        location = u.Vector(marker.x, marker.y, ground.z + defaults.get_capsule_component().get_unscaled_capsule_half_height() + 2.0)
        facing = u.MathLibrary.find_look_at_rotation(location, origin)
        resident = actors.spawn_actor_from_class(resident_class, location, u.Rotator(yaw=facing.yaw))
        scope.own(resident)
        resident.set_actor_label(label)
    u.log(f'PROJECT_J_STARTER_RESIDENTS_SAVED {scope.save()}')


if __name__ == '__main__':
    main()
