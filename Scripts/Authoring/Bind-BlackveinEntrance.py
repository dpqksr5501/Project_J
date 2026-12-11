"""Bind the existing H08 adit to the Blackvein dungeon catalog and live portal."""

import json
import math
from pathlib import Path
import runpy

import unreal as u


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'Content/World/MainWorld/Source'
CATALOG = '/Game/DataAssetSets/Dungeons'
DUNGEON = '/Game/Maps/BlackveinMine/L_BlackveinMine'
OWNER = 'ProjectJ.Blackvein.H08.Entrance.v1'
PORTAL_LABEL = 'H08_Blackvein_DungeonEntrance'
SIGN_LABEL = 'H08_Blackvein_EntranceSign'


def bind():
    manifest = json.loads((SOURCE / 'MainWorld.manifest.json').read_text(encoding='utf-8'))
    mine = json.loads((SOURCE / 'MainWorld.H08.mine.json').read_text(encoding='utf-8'))
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    assert levels.load_level(manifest['world_asset']), manifest['world_asset']
    save_tools = runpy.run_path(str(ROOT / 'Scripts/World/Starter-OwnedSave.py'))
    scope = save_tools['OwnedSaveScope']()
    library = u.EditorAssetLibrary
    asset_tools = u.AssetToolsHelpers.get_asset_tools()

    def owned_asset(name, asset_class, factory):
        path = f'{CATALOG}/{name}'
        asset = library.load_asset(path) if library.does_asset_exist(path) else None
        if asset is not None:
            assert library.get_metadata_tag(asset, 'ProjectJ.Authoring') == OWNER, path
        else:
            maker = factory()
            maker.set_editor_property('data_asset_class', asset_class)
            asset = scope.own(asset_tools.create_asset(name, CATALOG, asset_class, maker))
            library.set_metadata_tag(asset, 'ProjectJ.Authoring', OWNER)
        scope.own(asset).modify()
        return asset

    loot = owned_asset('DA_BlackveinClearReward', u.Project_JLootTableDefinition, u.DataAssetFactory)
    loot.set_editor_property('loot_table_id', 'Dungeon.BlackveinMine.Clear')
    loot.set_editor_property('min_gold', 100)
    loot.set_editor_property('max_gold', 100)
    definition = owned_asset('DA_BlackveinMine', u.Project_JDungeonDefinition, u.DataAssetFactory)
    destination = library.load_asset(DUNGEON)
    assert destination, DUNGEON
    # Loading the map can refresh animation metadata in this isolated editor process.
    # Only packages owned by this authoring operation are eligible for saving.
    map_load_dependencies = set(save_tools['dirty_packages']()) - set(scope.owned)
    assert all(name.startswith('/Game/Anim_Assets/') for name in map_load_dependencies), map_load_dependencies
    for field, value in dict(dungeon_id='BlackveinMine', display_name='검은맥 광산',
                             entrance_description='개척지 H08 채굴장 갱구',
                             activity_description='선형 던전', allow_menu_entry=True,
                             dungeon_map=destination, min_party_size=1, max_party_size=18,
                             time_limit_seconds=2700.0, clear_loot_table=loot).items():
        definition.set_editor_property(field, value)

    partition = u.WorldPartitionBlueprintLibrary
    grid = manifest['world_grid']
    origin = u.Vector(*grid['unreal_origin_cm'])
    units = grid['centimetres_per_source_metre']
    entrance = origin + u.Vector(*mine['entrance_m']) * units
    yaw = mine['yaw_degrees']
    facing = u.Vector(math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0)
    bounds = u.Box(min=entrance - u.Vector(1500, 1500, 500), max=entrance + u.Vector(1500, 1500, 500))
    records = partition.get_intersecting_actor_descs(bounds)
    records = records[-1] if isinstance(records, tuple) else records
    wanted_labels = {'H08_RidgeMine', PORTAL_LABEL, SIGN_LABEL}
    partition.load_actors([record.get_editor_property('guid') for record in records
                           if str(record.get_editor_property('label')) in wanted_labels])
    loaded = actors.get_all_level_actors()
    assert any('ProjectJ.Starter.H08.Mine.v1' in [str(tag) for tag in actor.tags] for actor in loaded), 'H08 adit is missing'

    def owned_actor(actor_class, label, location, rotation):
        matches = [actor for actor in loaded if actor.get_actor_label() == label]
        assert len(matches) <= 1, label
        if matches:
            actor = matches[0]
            assert isinstance(actor, actor_class) and OWNER in [str(tag) for tag in actor.tags], label
        else:
            actor = actors.spawn_actor_from_class(actor_class, location, rotation)
        scope.own(actor).modify()
        actor.set_actor_label(label)
        actor.set_folder_path('Starter/V4/Hunting/H08/Mine')
        actor.tags = [u.Name(OWNER), u.Name('ProjectJ.Location.H08')]
        actor.set_actor_location_and_rotation(location, rotation, False, False)
        actor.set_editor_property('is_spatially_loaded', True)
        return actor

    outward = u.Rotator(pitch=0, yaw=yaw + 180, roll=0)
    portal = owned_actor(u.Project_JWorldPortal, PORTAL_LABEL, entrance + facing * 135 + u.Vector(0, 0, 120), outward)
    portal.set_editor_property('dungeon_id', definition.dungeon_id)
    prompt = portal.get_component_by_class(u.Project_JInteractionTargetComponent)
    assert prompt
    prompt.modify()
    prompt.set_editor_property('prompt_text', '검은맥 광산')
    sign = owned_actor(u.TextRenderActor, SIGN_LABEL, entrance - facing * 30 + u.Vector(0, 0, 295), outward)
    lettering = sign.get_component_by_class(u.TextRenderComponent)
    lettering.modify()
    lettering.set_text('BLACKVEIN MINE')
    lettering.set_horizontal_alignment(u.HorizTextAligment.EHTA_CENTER)
    lettering.set_world_size(32.0)
    lettering.set_text_render_color(u.Color(217, 181, 128, 255))

    if map_load_dependencies:
        dirty = save_tools['dirty_packages']()
        assert set(dirty) <= set(scope.owned) | map_load_dependencies, sorted(set(dirty) - set(scope.owned))
        packages = sorted(set(dirty) & set(scope.owned))
        assert u.EditorLoadingAndSavingUtils.save_packages([dirty[name] for name in packages], True), packages
    else:
        packages = scope.save()
    u.log(f'BLACKVEIN_ENTRANCE_BOUND dungeon={definition.get_path_name()} portal={portal.get_path_name()} packages={packages}')


if __name__ == '__main__':
    bind()
