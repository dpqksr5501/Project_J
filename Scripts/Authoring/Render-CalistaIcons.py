"""Render the seven equipment thumbnails from the actual game meshes in an unsaved editor world.

Run with a graphics device, -ExecutePythonScript and optionally -ApplyCalistaIcons.
Only the textures and their soft item references can be saved. Never capture skin.
"""
from pathlib import Path
import json
import os
import sys
import time
import traceback
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from CalistaOutfit import slot

apply = '-ApplyCalistaIcons' in u.SystemLibrary.get_command_line().split()
result = Path(os.environ['PROJECT_J_HUNT_PACK_REPORT'])
folder = result.with_suffix('')
folder.mkdir(exist_ok=True)
report = {'passed': False, 'items': []}
assets = u.EditorAssetLibrary
destination = '/Game/Characters/Spellblade/Inventory/'
items = '/Game/DataAssetSets/Animation_Profiles/Equip/'
body = u.load_asset('/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader')
blade = u.load_asset('/Game/Weapons/Spellblade/SK_Spellblade_longblade')
assert body and blade
assert u.EditorLoadingAndSavingUtils.new_blank_map(False)
world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
tools = u.get_editor_subsystem(u.EditorActorSubsystem)
stage = u.Vector(0, 0, 3400)
temporary = []
# Keep both shoulders in the jacket's silhouette. Offset pairs to feature the
# near glove / boot, and face the back when framing a mantle.
views = [
    ('Chest', ('Jacket',), (0, 1, 132), (68, 260, 30), 18.6, 0),
    ('Hands', ('Gauntlets',), (36, -5, 119), (92, 210, 52), 6.9, -15),
    ('Legs', ('Trousers',), (0, 0, 79), (-105, 260, 83), 15.5, 0),
    ('Feet', ('Boots',), (0, 0, 16), (-199, 182, 42), 11.2, -8),
    ('Back', ('CloakLeft', 'CloakRight'), (0, -16, 73), (-180, -292, -35), 24.5, -14),
    ('HalfMantle', ('CloakRight',), (-26, -16, 73), (-164, -270, -42), 26.7, -24),
    ('Starter', (), (-22, 0, 0), (45, 300, 23), 20., 43),
]


def configure(obj, **kwargs):
    for key, value in kwargs.items():
        obj.set_editor_property(key, value)


def spawn(kind, at, rot=u.Rotator()):
    actor = tools.spawn_actor_from_class(kind, at, rot, transient=True)
    assert actor
    temporary.append(actor)
    return actor


def run():
    target = u.RenderingLibrary.create_render_target2d(world, 128, 128, u.TextureRenderTargetFormat.RTF_RGBA8)
    camera = spawn(u.SceneCapture2D, stage + u.Vector(0, 320, 120))
    capture = camera.get_component_by_class(u.SceneCaptureComponent2D)
    configure(capture, capture_every_frame=False, capture_on_movement=False,
              capture_source=u.SceneCaptureSource.SCS_FINAL_COLOR_LDR,
              primitive_render_mode=u.SceneCapturePrimitiveRenderMode.PRM_USE_SHOW_ONLY_LIST, texture_target=target)
    grading = capture.get_editor_property('post_process_settings')
    configure(grading, override_auto_exposure_method=True, auto_exposure_method=u.AutoExposureMethod.AEM_MANUAL,
              override_auto_exposure_bias=True, auto_exposure_bias=0.,
              override_auto_exposure_apply_physical_camera_exposure=True, auto_exposure_apply_physical_camera_exposure=False,
              override_motion_blur_amount=True, motion_blur_amount=0., override_vignette_intensity=True, vignette_intensity=.35)
    configure(capture, post_process_settings=grading)
    subject = spawn(u.SkeletalMeshActor, stage)
    mesh = subject.get_component_by_class(u.SkeletalMeshComponent)
    configure(mesh, disable_post_process_blueprint=True)
    mesh.set_forced_lod(1)
    mesh.set_cast_shadow(False)
    capture.show_only_actor_components(subject)
    backdrop = spawn(u.StaticMeshActor, stage)
    plane = backdrop.static_mesh_component
    plane.set_mobility(u.ComponentMobility.MOVABLE)
    plane.set_static_mesh(u.load_asset('/Engine/BasicShapes/Plane'))
    plane.set_cast_shadow(False)
    material = plane.create_dynamic_material_instance(0, u.load_asset('/Engine/BasicShapes/BasicShapeMaterial'))
    material.set_vector_parameter_value('Color', u.LinearColor(.036, .028, .061, 1.))
    backdrop.set_actor_scale3d(u.Vector(5, 5, 5))
    capture.show_only_actor_components(backdrop)
    for vec, power, tint in [((-130, 215, 234), 1300, (1., .89, .72, 1.)),
                             ((175, 115, 93), 960, (.59, .74, 1., 1.)),
                             ((115, -185, 160), 1280, (.87, .76, 1., 1.)),
                             ((-114, -129, 44), 1400, (.62, .45, 1., 1.)),
                             ((-67, 125, 8), 500, (.82, .89, 1., 1.))]:
        light = spawn(u.PointLight, stage + u.Vector(*vec)).get_component_by_class(u.PointLightComponent)
        light.set_mobility(u.ComponentMobility.MOVABLE)
        light.set_intensity(power*.056)
        light.set_light_color(u.LinearColor(*tint))
        light.set_source_radius(38.)
    for key, regions, center, arm, fov, roll in views:
        owner = body if regions else blade
        mesh.set_skeletal_mesh_asset(owner)
        indices = {mesh.get_material_index(slot(region)) for region in regions}
        assert not regions or (min(indices) >= 0 and len(indices) == len(regions))
        for lod in range(mesh.get_num_lods()):
            for mat in range(mesh.get_num_materials()):
                mesh.show_material_section(mat, -1, not regions or mat in indices, lod)
        point = stage + u.Vector(*center)
        eye = point + u.Vector(*arm)
        backdrop.set_actor_location_and_rotation(point-u.Vector(*arm)*.46, u.MathLibrary.make_rot_from_z(u.Vector(*arm)), False, True)
        rot = u.MathLibrary.find_look_at_rotation(eye, point)
        rot.roll = roll
        camera.set_actor_location_and_rotation(eye, rot, False, True)
        configure(capture, fov_angle=fov)
        for _ in range(14):
            yield
        if regions:
            assert {i for i in range(mesh.get_num_materials()) if mesh.is_material_section_shown(i, 0)} == indices
        for _ in range(4):
            capture.capture_scene()
            yield
        u.RenderingLibrary.export_render_target(world, target, str(folder), key + '.png')
        if apply:
            write_icon(key, target)
        report['items'].append(key)
        yield
    report['passed'] = True


def write_icon(key, target):
    path = destination + 'T_Calista_' + key
    item = u.load_asset(items + ('DA_Spellblade_Equip' if key == 'Starter' else 'DA_Calista_' + key))
    assert item
    if assets.does_asset_exist(path):
        texture = u.load_asset(path)
        assert str(assets.get_metadata_tag(texture, 'ProjectJ.Authoring')) == 'CalistaIcon'
        u.RenderingLibrary.convert_render_target_to_texture2d_editor_only(world, target, texture)
    else:
        texture = u.RenderingLibrary.render_target_create_static_texture2d_editor_only(
            target, path, u.TextureCompressionSettings.TC_EDITOR_ICON, u.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    assert texture and texture.get_path_name().split('.')[0] == path, path
    configure(texture, srgb=True, compression_no_alpha=True, lod_group=u.TextureGroup.TEXTUREGROUP_UI,
              compression_settings=u.TextureCompressionSettings.TC_EDITOR_ICON, never_stream=True)
    assets.set_metadata_tag(texture, 'ProjectJ.Authoring', 'CalistaIcon')
    assert assets.save_loaded_asset(texture, False)
    assert item.get_editor_property('icon') in (None, texture)
    item.modify()
    configure(item, icon=texture)
    assert assets.save_loaded_asset(item, False)


routine = run()
started = time.monotonic()


def tick(delta):
    try:
        assert time.monotonic() - started < 120., 'capture timeout'
        next(routine)
        return
    except StopIteration:
        pass
    except Exception:
        report['error'] = traceback.format_exc()
    finally:
        if report['passed'] or 'error' in report:
            result.write_text(json.dumps(report, indent=2))
            for actor in reversed(temporary):
                tools.destroy_actor(actor)
            u.unregister_slate_post_tick_callback(handle)
            u.EditorPythonScripting.set_keep_python_script_alive(False)


handle = u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
