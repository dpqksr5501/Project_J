"""Maintain the editor-only LOD comparison. Never generate or save mesh LODs.

Run in a fresh editor with -ExecutePythonScript=<this file> and one of
-ProjectJCreateLODReview, -ProjectJUpgradeLODReview or -ProjectJVerifyLODReview.
Upgrade requires the legacy meshes on disk until their placements are replaced.
"""
import hashlib
import json
from datetime import datetime, timezone
from pathlib import Path
import unreal

MAP = '/Game/Developers/LODReview/L_MeshLODReview'
POLICY = '/Game/DataAssetSets/Editor/LOD/DA_MeshLOD_Default'
BODY = '/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader'
OLD_BODY = '/Game/Characters/Spellblade/Spellblade_Woman'
OLD_CLOTHES = '/Game/Characters/Spellblade/Clothes/'
PARTS = ('cloak', 'foot', 'hand', 'hel', 'inner', 'lower', 'sho', 'upper')
# Keep historical camera/Outliner labels stable for saved editor shortcuts.
ROWS = (('BareFront', 0, -45, 'ARMOR / three-quarter view'),
        ('DressedFront', -650, -90, 'FRONT / integrated outfit'),
        ('DressedBack', -1300, 90, 'BACK / hair and fabric'))
COLUMNS = (-315, -105, 105, 315)
SWORD = '/Game/Anim_Assets/Great_Sword/Weapon/SM_Sword'
ROOT = Path(unreal.Paths.project_dir())
OUT = ROOT / 'Saved/Validation/MeshLODReview'


def asset_file(path):
    return ROOT / 'Content' / (path.removeprefix('/Game/') + '.uasset')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def protected_files(upgrade=False):
    paths = [BODY, SWORD, '/Game/ThirdPerson/Lvl_ThirdPerson']
    if not upgrade:
        paths.append(POLICY)
    result = {}
    for path in paths:
        filename = asset_file(path)
        if path.endswith('Lvl_ThirdPerson'):
            filename = filename.with_suffix('.umap')
        result[str(filename.relative_to(ROOT))] = digest(filename)
    return result


def review_actors(actors):
    """Never use a duplicate label as authority to replace an actor."""
    result = {}
    for actor in actors:
        label = actor.get_actor_label()
        if not label.startswith(tuple(row[0] + '_' for row in ROWS)) and label not in (
                'Camera_Overview', 'StudioFixedExposure', 'Review_Instructions',
                *('Camera_' + row[0] for row in ROWS)):
            continue
        if label in result:
            raise RuntimeError(f'Duplicate review label {label}')
        result[label] = actor
    return result


def mesh_path(actor):
    mesh = actor.skeletal_mesh_component.get_skinned_asset()
    return mesh.get_path_name().split('.')[0] if mesh else None


def validate_level(actors):
    by_label = review_actors(actors)
    records = []
    for row, x, yaw, _ in ROWS:
        for lod, y in enumerate(COLUMNS):
            label = f'{row}_LOD{lod}_Body'
            actor = by_label[label]
            position = actor.get_actor_location()
            assert abs(position.x - x) < .01 and abs(position.y - y) < .01, label
            rotation = actor.get_actor_rotation()
            assert abs(rotation.roll) < .01 and abs(rotation.pitch) < .01, label
            assert abs(rotation.yaw - yaw) < .01, label
            component = actor.skeletal_mesh_component
            assert mesh_path(actor) == BODY, label
            assert component.get_forced_lod() == lod + 1, label
            assert not component.get_editor_property('sync_attach_parent_lod'), label
            assert not component.is_simulating_physics(), label
            assert component.get_editor_property('disable_post_process_blueprint'), label
            assert not any(f'{row}_LOD{lod}_{part}' in by_label for part in PARTS), label
            assert f'{row}_LOD{lod}_Pedestal' in by_label and f'{row}_LOD{lod}_Label' in by_label
            records.append({'actor': label, 'forced_model': component.get_forced_lod(),
                            'requested_lod': lod, 'asset': BODY})
    assert len(records) == len(ROWS) * len(COLUMNS)
    assert 'Camera_Overview' in by_label and 'Camera_DressedFront' in by_label
    assert 'StudioFixedExposure' in by_label
    for row in ('BareFront', 'DressedFront', 'DressedBack'):
        assert row + '_Backdrop' in by_label
        camera_rotation = by_label['Camera_' + row].get_actor_rotation()
        assert abs(camera_rotation.roll) < .01 and abs(abs(camera_rotation.yaw) - 180) < .01
    return records


def preflight_upgrade(actors):
    """Only original generated followers are eligible for removal."""
    existing = review_actors(actors)
    if all(f'{row}_LOD3_Body' in existing for row, *_ in ROWS):
        validate_level(actors)
        return None, []
    followers = []
    for row, x, _, _ in ROWS:
        for lod, y in enumerate((-300, 0, 300)):
            prefix = f'{row}_LOD{lod}_'
            body = existing[prefix + 'Body']
            if mesh_path(body) != OLD_BODY:
                raise RuntimeError(f'Unexpected review body {prefix}')
            position = body.get_actor_location()
            if abs(position.x - x) > .01 or abs(position.y - y) > .01 or abs(position.z) > .01:
                raise RuntimeError(f'Preserving a modified review placement {prefix}')
            expected = []
            for part in PARTS if row != 'BareFront' else ():
                follower = existing[prefix + part]
                if (not isinstance(follower, unreal.SkeletalMeshActor) or
                        str(follower.get_folder_path()) != 'LODReview' or
                        mesh_path(follower) != OLD_CLOTHES + part or follower.get_attached_actors() or
                        follower.skeletal_mesh_component.get_editor_property('leader_pose_component')
                        != body.skeletal_mesh_component):
                    raise RuntimeError(f'Preserving an unexpected garment or child {prefix + part}')
                expected.append(follower)
            if sorted(a.get_path_name() for a in body.get_attached_actors()) != sorted(a.get_path_name() for a in expected):
                raise RuntimeError(f'Preserving an unexpected attachment {prefix}')
            followers.extend(expected)
            for suffix in ('Body', 'Pedestal', 'Label'):
                actor = existing[prefix + suffix]
                if str(actor.get_folder_path()) != 'LODReview' or (suffix != 'Body' and actor.get_attached_actors()):
                    raise RuntimeError(f'Preserving modified display {prefix + suffix}')
        if any(label.startswith(row + '_LOD3_') for label in existing):
            raise RuntimeError(f'Existing LOD3 display in {row}')
    if len(followers) != 48:
        raise RuntimeError('Expected the original six sets of eight garments')
    return existing, followers


def build(body, upgrade):
    if not upgrade and unreal.EditorAssetLibrary.does_asset_exist(MAP):
        raise RuntimeError('Review map exists; preserve user placements. Open it or verify it instead.')
    cube = unreal.load_asset('/Engine/BasicShapes/Cube')
    sword = unreal.load_asset(SWORD)
    assert cube and sword
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    existing = {}
    if upgrade:
        level_file = asset_file(MAP).with_suffix('.umap')
        initial = digest(level_file)
        world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
        assert world
        existing, followers = preflight_upgrade(actors.get_all_level_actors())
        if existing is None:
            return validate_level(actors.get_all_level_actors())
        if not actors.destroy_actors(followers):
            raise RuntimeError('Failed to detach generated garment displays')
    else:
        assert unreal.EditorLoadingAndSavingUtils.new_blank_map(False)

    def spawn(cls, label, position, rotation=unreal.Rotator()):
        if label in existing:
            actor = existing[label]
            if not isinstance(actor, cls) or str(actor.get_folder_path()) != 'LODReview':
                raise RuntimeError(f'Preserving unrecognized actor {label}')
            actor.modify()
            actor.set_actor_location_and_rotation(unreal.Vector(*position), rotation, False, True)
            return actor
        actor = actors.spawn_actor_from_class(cls, unreal.Vector(*position), rotation)
        assert actor, label
        actor.set_actor_label(label)
        actor.set_folder_path('LODReview')
        return actor

    def text(label, value, position, size=24, color=(230, 230, 230)):
        actor = spawn(unreal.TextRenderActor, label, position)
        component = actor.get_component_by_class(unreal.TextRenderComponent)
        component.set_text(value.replace('\n', '<br>'))
        component.set_text_material(unreal.load_asset('/Engine/EngineMaterials/UnlitText'))
        component.set_world_size(size)
        component.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
        component.set_text_render_color(unreal.Color(r=color[0], g=color[1], b=color[2], a=255))
        return actor

    def block(label, position, scale):
        actor = spawn(unreal.StaticMeshActor, label, position)
        component = actor.static_mesh_component
        component.set_static_mesh(cube)
        component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        actor.set_actor_scale3d(unreal.Vector(*scale))
        return actor

    colors = [(100, 230, 255), (255, 220, 90), (255, 145, 100), (225, 165, 255)]
    for row, x, yaw, title in ROWS:
        for lod, y in enumerate(COLUMNS):
            actor = spawn(unreal.SkeletalMeshActor, f'{row}_LOD{lod}_Body', (x, y, 0),
                          unreal.Rotator(pitch=0, yaw=yaw, roll=0))
            component = actor.skeletal_mesh_component
            component.set_skeletal_mesh_asset(body)
            # Per-component review overrides only; production assets remain untouched.
            component.set_editor_property('disable_post_process_blueprint', True)
            component.set_editor_property('sync_attach_parent_lod', False)
            component.set_forced_lod(lod + 1)
            component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            component.set_simulate_physics(False)
            block(f'{row}_LOD{lod}_Pedestal', (x, y, -8), (1.8, 1.8, .16))
            text(f'{row}_LOD{lod}_Label', f'LOD {lod}\n' + ('REFERENCE' if lod == 0 else 'REDUCED'),
                 (x + 40, y, 260), 16, colors[lod])
        text(row + '_Title', title, (x + 20, 0, 360), 24)
        if upgrade:
            continue
        backdrop = block(row + '_Backdrop', (x - 170, 0, 225), (.1, 11, 4.5))
        backdrop.static_mesh_component.set_cast_shadow(False)
        camera = spawn(unreal.CameraActor, 'Camera_' + row, (x + 450, 0, 140),
                       unreal.Rotator(pitch=-1.8, yaw=180, roll=0))
        camera.get_component_by_class(unreal.CameraComponent).set_field_of_view(90)

    text('Review_Instructions', 'Same scale / Forced LOD 0 to 3 / F to focus\n'
         'Pilot Camera_BareFront, Camera_DressedFront, Camera_DressedBack\n'
         'Reference pose only', (20, 0, 425), 16)
    if upgrade:
        records = validate_level(actors.get_all_level_actors())
        if digest(level_file) != initial:
            raise RuntimeError('Review map changed on disk during the upgrade')
        if not unreal.EditorLoadingAndSavingUtils.save_map(world, MAP):
            raise RuntimeError('Could not save the upgraded review map')
        return records
    block('StudioFloor', (-650, 0, -35), (30, 20, .30))
    text('Review_Header', 'PROJECT J / MESH LOD REVIEW', (20, 0, 475), 34)
    sword_actor = spawn(unreal.StaticMeshActor, 'OriginalSword_Unchanged', (0, -700, 80))
    sword_actor.static_mesh_component.set_static_mesh(sword)
    sword_actor.static_mesh_component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    text('Sword_Label', 'SWORD / ORIGINAL\nNo LOD generated here', (40, -700, 260), 18)
    light = spawn(unreal.DirectionalLight, 'StudioKeyLight', (300, -400, 600),
                  unreal.Rotator(pitch=-35, yaw=160, roll=0))
    light_component = light.get_component_by_class(unreal.DirectionalLightComponent)
    light_component.set_editor_property('mobility', unreal.ComponentMobility.MOVABLE)
    light_component.set_intensity(8)
    fill = spawn(unreal.DirectionalLight, 'StudioFillLight', (-1000, 500, 500),
                 unreal.Rotator(pitch=-35, yaw=-25, roll=0))
    fill.get_component_by_class(unreal.DirectionalLightComponent).set_intensity(3)
    spawn(unreal.SkyLight, 'StudioSkyLight', (0, 0, 500))
    spawn(unreal.SkyAtmosphere, 'StudioSkyAtmosphere', (0, 0, -100))
    exposure = spawn(unreal.PostProcessVolume, 'StudioFixedExposure', (0, 0, 0))
    exposure.set_editor_property('unbound', True)
    settings = unreal.PostProcessSettings()
    settings.set_editor_property('override_auto_exposure_method', True)
    settings.set_editor_property('auto_exposure_method', unreal.AutoExposureMethod.AEM_MANUAL)
    settings.set_editor_property('override_auto_exposure_apply_physical_camera_exposure', True)
    settings.set_editor_property('auto_exposure_apply_physical_camera_exposure', False)
    settings.set_editor_property('override_auto_exposure_bias', True)
    settings.set_editor_property('auto_exposure_bias', 0)
    settings.set_editor_property('ambient_cubemap', unreal.load_asset(
        '/Engine/EditorMaterials/AssetViewer/EpicQuadPanorama_CC+EV1'))
    settings.set_editor_property('override_ambient_cubemap_intensity', True)
    settings.set_editor_property('ambient_cubemap_intensity', .35)
    exposure.set_editor_property('settings', settings)
    camera_position = unreal.Vector(2150, -150, 3200)
    camera_target = unreal.Vector(-450, 0, 150)
    camera_rotation = unreal.MathLibrary.find_look_at_rotation(camera_position, camera_target)
    overview = spawn(unreal.CameraActor, 'Camera_Overview',
                     (camera_position.x, camera_position.y, camera_position.z), camera_rotation)
    overview.get_component_by_class(unreal.CameraComponent).set_field_of_view(58)
    unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).set_level_viewport_camera_info(
        camera_position, camera_rotation)
    actors.set_selected_level_actors([])
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    world.get_world_settings().set_editor_property('default_game_mode', unreal.GameModeBase.static_class())
    records = validate_level(actors.get_all_level_actors())
    assert unreal.EditorLoadingAndSavingUtils.save_map(world, MAP)
    return records


def main():
    command = unreal.SystemLibrary.get_command_line()
    create_mode = '-ProjectJCreateLODReview' in command
    verify_mode = '-ProjectJVerifyLODReview' in command
    upgrade = '-ProjectJUpgradeLODReview' in command
    if sum((create_mode, verify_mode, upgrade)) != 1:
        raise RuntimeError('Choose one explicit create, upgrade or verify mode')
    if (unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages() or
            unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages()):
        raise RuntimeError('Use a fresh editor so unrelated unsaved work stays intact')
    before = protected_files(upgrade)
    policy_hash = digest(asset_file(POLICY))
    policy = unreal.load_asset(POLICY)
    body = unreal.load_asset(BODY)
    lod_tools = unreal.get_editor_subsystem(unreal.SkeletalMeshEditorSubsystem)
    if not policy or not body or lod_tools.get_lod_count(body) != len(COLUMNS):
        raise RuntimeError('Review requires the production mesh with four LODs and the shared LOD policy')

    # Keep all other explicit authoring exemptions in their original order.
    retired = {OLD_CLOTHES + name + '.' + name for name in PARTS}
    def to_text(entry):
        # FSoftObjectPath exports its full package.object name. UE's native
        # Blueprint break node is not exposed as a Python method in 5.9.
        value = entry.export_text() if hasattr(entry, 'export_text') else str(entry)
        value = value.strip('"')
        if value and value != 'None' and not value.startswith('/'):
            raise RuntimeError(f'Unrecognized LOD review soft path {value!r}')
        return value
    entries = list(policy.get_editor_property('manual_review_assets'))
    retained = [entry for entry in entries if to_text(entry) not in retired]
    retained_paths = list(map(to_text, retained))
    removed = [to_text(entry) for entry in entries if to_text(entry) in retired]
    if removed and not upgrade:
        raise RuntimeError('Legacy clothing exemptions remain. Use the explicit upgrade mode first.')

    if verify_mode:
        if not unreal.EditorLoadingAndSavingUtils.load_map(MAP):
            raise RuntimeError('Cannot load LOD comparison level')
        records = validate_level(unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors())
    else:
        records = build(body, upgrade)
    if removed:
        if digest(asset_file(POLICY)) != policy_hash:
            raise RuntimeError('LOD policy changed on disk during the upgrade')
        policy.set_editor_property('manual_review_assets', retained)
        if list(map(to_text, policy.get_editor_property('manual_review_assets'))) != retained_paths:
            raise RuntimeError('Other authoring exemptions must remain unchanged')
        if not unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_loaded_asset(policy, False):
            raise RuntimeError('Could not save the LOD policy')
    after = protected_files(upgrade)
    assert before == after, 'Production input changed unexpectedly'
    OUT.mkdir(parents=True, exist_ok=True)
    mode = 'upgrade' if upgrade else 'create' if create_mode else 'reload_verify'
    receipt = OUT / f'{mode}_{datetime.now(timezone.utc):%Y%m%dT%H%M%S%fZ}.json'
    receipt.write_text(json.dumps({'map': MAP, 'scope': 'Reference-pose geometry comparison only; no mesh generation/save',
                                  'mode': mode, 'bodies': records, 'removed_exemptions': removed,
                                  'policy_before': policy_hash, 'policy_after': digest(asset_file(POLICY)),
                                  'protected_files': after, 'mesh_files_unchanged': True}, indent=2) + '\n', encoding='utf-8')
    unreal.log('PROJECT_J_LOD_REVIEW_READY ' + MAP)


if __name__ == '__main__':
    main()
