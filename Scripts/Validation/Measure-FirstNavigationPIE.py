"""Read-only first explicit navigation probe in a fresh PIE instance of the start map."""
import json
import math
import os
from pathlib import Path
from time import perf_counter_ns
import traceback

import unreal as u


MAP = '/Game/ThirdPerson/Lvl_ThirdPerson'
project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).resolve()
report_path = Path(os.environ['PROJECT_J_FIRST_NAV_REPORT']).resolve()
assert report_path.is_relative_to(project / 'Saved/Validation') and not report_path.exists()
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert not u.EditorLevelLibrary.get_pie_worlds(False), 'A PIE world must not already be running'
assert levels.load_level(MAP)
play_settings = u.load_object(None, '/Script/UnrealEd.Default__LevelEditorPlaySettings')
setting_names = ('PlayNetMode', 'PlayNumberOfClients', 'RunUnderOneProcess', 'bLaunchSeparateServer')
original_settings = u.ToolsetLibrary.get_object_properties(play_settings, list(setting_names))
subsystems = u.get_default_object(u.load_class(None, '/Script/Engine.SubsystemBlueprintLibrary'))
partition_type = u.load_class(None, '/Script/Engine.WorldPartitionSubsystem')
nav_mesh_type = u.load_class(None, '/Script/NavigationSystem.RecastNavMesh')
volume_type = u.load_class(None, '/Script/NavigationSystem.NavMeshBoundsVolume')
assert partition_type and nav_mesh_type and volume_type
nav = u.NavigationSystemV1
extent = u.Vector(75, 75, 800)
editor = u.EditorPythonScripting
report = {'passed': False, 'map': MAP,
          'scope': 'First explicit requests by this probe after readiness. Endpoints are projected before pathfinding. OS cache and other actors are not controlled.',
          'readiness': [], 'projections': [], 'queries': []}


def elapsed_ms(since):
    return (perf_counter_ns() - since) / 1_000_000


def readiness(state, **observed):
    entry = {'state': state, **observed}
    if not report['readiness'] or entry != {k: v for k, v in report['readiness'][-1].items() if k != 'elapsed_ms'}:
        report['readiness'].append(dict(entry, elapsed_ms=elapsed_ms(started)))


def finish(error=None):
    if error:
        report['error'] = error
        u.log_error(error)
    with report_path.open('x', encoding='utf-8') as handle:
        json.dump(report, handle, indent=2)
    u.unregister_slate_post_tick_callback(tick_handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(play_settings, original_settings)
    editor.set_keep_python_script_alive(False)


def project(world, nav_mesh, point):
    call_start = perf_counter_ns()
    result = nav.project_point_to_navigation(world, point, nav_mesh, None, extent)
    duration = elapsed_ms(call_start)
    # Blueprint's bool/out-vector pair is exposed as an optional vector in Python.
    horizontal_error = math.dist(result.to_tuple()[:2], point.to_tuple()[:2]) if result is not None else None
    usable = result is not None and horizontal_error <= 75.
    report['projections'].append({'point_cm': point.to_tuple(), 'projected_cm': result.to_tuple() if result is not None else None,
                                  'usable': usable, 'elapsed_ms': duration})
    return result if usable else None


def query(world, nav_mesh, start, goal, candidate, attempt):
    call_start = perf_counter_ns()
    path = nav.find_path_to_location_synchronously(world, start, goal, nav_mesh)
    duration = elapsed_ms(call_start)
    valid = bool(path and path.is_valid())
    partial = bool(valid and path.is_partial())
    points = [point.to_tuple() for point in path.path_points] if valid else []
    reaches_goal = len(points) >= 2 and math.dist(points[-1][:2], goal.to_tuple()[:2]) < 25.
    length = path.get_path_length() if valid else 0.
    success = bool(valid and not partial and reaches_goal and math.isfinite(length) and length >= 100.)
    report['queries'].append(dict(candidate=candidate, attempt=attempt, success=success, valid=valid, partial=partial,
                                  start_cm=start.to_tuple(), goal_cm=goal.to_tuple(), points_cm=points,
                                  length_cm=length, elapsed_ms=duration))
    return success


def verify_paths(world, pawn, nav_mesh, volume):
    center, bounds = volume.get_actor_bounds(False)
    report['nav_mesh'] = nav_mesh.get_path_name()
    report['nav_bounds_volume'] = volume.get_path_name()
    report['nav_bounds_center_cm'] = center.to_tuple()
    report['nav_bounds_extent_cm'] = bounds.to_tuple()
    # Try authored spawn vicinity first, then deterministic axes near the saved bounds center.
    for origin_name, origin in (('pawn', pawn.get_actor_location()), ('bounds_center', center)):
        start = project(world, nav_mesh, origin)
        if start is None:
            continue
        for index, offset in enumerate((u.Vector(300, 0, 0), u.Vector(-300, 0, 0),
                                        u.Vector(0, 300, 0), u.Vector(0, -300, 0))):
            goal = project(world, nav_mesh, origin + offset)
            if goal is None:
                continue
            candidate = f'{origin_name}_{index}'
            if not query(world, nav_mesh, start, goal, candidate, 'initial'):
                continue
            assert all(query(world, nav_mesh, start, goal, candidate, attempt) for attempt in range(1, 6)), 'Repeated path was invalid'
            return
    raise AssertionError('No full path from the fixed start-map endpoint candidates')


def tick(_delta):
    try:
        if elapsed_ms(started) > 70_000:
            raise TimeoutError('Saved Recast, PIE pawn or World Partition did not become ready')
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if not worlds:
            readiness('pending', reason='pie_world_not_started')
            return
        assert len(worlds) == 1, 'Run with one standalone PIE client'
        world = worlds[0]
        assert 'UEDPIE_' in world.get_path_name() and 'Lvl_ThirdPerson' in world.get_path_name()
        report['world'] = world.get_path_name()
        partition = subsystems.call_method('GetWorldSubsystem', args=(world, partition_type))
        pawn = u.GameplayStatics.get_player_pawn(world, 0)
        nav_system = nav.get_navigation_system(world)
        nav_meshes = u.GameplayStatics.get_all_actors_of_class(world, nav_mesh_type)
        volumes = u.GameplayStatics.get_all_actors_of_class(world, volume_type)
        locked = bool(nav_system and nav.is_navigation_being_built_or_locked(world))
        loaded = bool(partition and partition.is_all_streaming_completed())
        ready = bool(pawn and nav_system and len(nav_meshes) == 1 and len(volumes) == 1 and loaded and not locked)
        readiness('ready' if ready else 'pending', pawn=bool(pawn), nav_system=bool(nav_system),
                  recast_count=len(nav_meshes), bounds_count=len(volumes), build_or_lock=locked, partition_complete=loaded)
        if ready:
            verify_paths(world, pawn, nav_meshes[0], volumes[0])
            report['passed'] = True
            finish()
    except Exception:
        finish(traceback.format_exc())


assert u.ToolsetLibrary.set_object_properties(play_settings, json.dumps(dict(
    PlayNetMode='PIE_Standalone', PlayNumberOfClients=1, RunUnderOneProcess=True, bLaunchSeparateServer=False)))
# Time the PIE request and readiness, excluding preparation above.
started = perf_counter_ns()
readiness('pending', reason='before_pie_request')
editor.set_keep_python_script_alive(True)
tick_handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
