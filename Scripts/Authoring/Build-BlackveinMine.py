"""Author the saved two-room Blackvein Mine blockout and its room bindings."""

from pathlib import Path
import runpy

import unreal as u


ROOT = '/Game/Maps/BlackveinMine'
MAP = f'{ROOT}/L_BlackveinMine'
GOLEMS = '/Game/NPCs/Hunting/StoneGolem'


def main():
    scope_type = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))['OwnedSaveScope']
    scope = scope_type(new_world_package=MAP)
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
    library = u.EditorAssetLibrary
    tools = u.AssetToolsHelpers.get_asset_tools()
    materials = u.MaterialEditingLibrary
    new_map = not library.does_asset_exist(MAP)
    assert (levels.new_level(MAP, False) if new_map else levels.load_level(MAP)), MAP
    world = editor.get_editor_world()
    if any(isinstance(actor, u.Project_JBlackveinMine) for actor in actors.get_all_level_actors()):
        u.log('BLACKVEIN_AUTHORING_ALREADY_PRESENT')
        return
    scope.own(world)
    cube = library.load_asset('/Engine/BasicShapes/Cube')
    activation = library.load_asset(f'{GOLEMS}/DA_StoneGolem_Combat')
    assert cube and activation

    def create(name, cls, factory):
        path = f'{ROOT}/{name}'
        existing = library.load_asset(path) if library.does_asset_exist(path) else None
        return existing or scope.own(tools.create_asset(name, ROOT, cls, factory))

    def duplicate(source, name):
        path = f'{ROOT}/{name}'
        existing = library.load_asset(path) if library.does_asset_exist(path) else None
        return existing or scope.own(library.duplicate_asset(source, path))

    def material(name, colour, opacity=None):
        if library.does_asset_exist(f'{ROOT}/{name}'):
            return library.load_asset(f'{ROOT}/{name}')
        obj = create(name, u.Material, u.MaterialFactoryNew())
        colour_node = materials.create_material_expression(obj, u.MaterialExpressionConstant3Vector, -200, 0)
        colour_node.set_editor_property('constant', u.LinearColor(*colour, 1.0))
        value = materials.create_material_expression(obj, u.MaterialExpressionConstant, -200, 160)
        if opacity is None:
            value.set_editor_property('r', 0.85)
            assert materials.connect_material_property(colour_node, '', u.MaterialProperty.MP_BASE_COLOR)
            assert materials.connect_material_property(value, '', u.MaterialProperty.MP_ROUGHNESS)
        else:
            obj.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
            obj.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
            value.set_editor_property('r', opacity)
            assert materials.connect_material_property(colour_node, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
            assert materials.connect_material_property(value, '', u.MaterialProperty.MP_OPACITY)
        materials.recompile_material(obj)
        return obj

    floor = material('M_MineFloor', (0.16, 0.17, 0.19))
    rock = material('M_MineRock', (0.088, 0.11, 0.15))
    timber = material('M_MineTimber', (0.22, 0.115, 0.057))
    iron = material('M_MineIron', (0.32, 0.24, 0.13))
    warning = material('M_RailWarning', (2.8, 0.72, 0.04), 0.58)
    impact = material('M_RailImpact', (5.4, 0.18, 0.032), 0.78)

    boss_stats = duplicate(f'{GOLEMS}/DA_StoneGolem_Stats', 'DA_BlackveinWardenStats')
    scope.own(boss_stats)
    boss_stats.set_editor_property('health', 240.0)
    boss_stats.set_editor_property('max_health', 240.0)
    factory = u.BlueprintFactory()
    factory.set_editor_property('parent_class', library.load_blueprint_class(f'{GOLEMS}/BP_StoneGolem_Crested'))
    boss = create('BP_BlackveinWarden', u.Blueprint, factory)
    scope.own(boss)
    defaults = u.get_default_object(boss.generated_class())
    defaults.modify()
    defaults.set_editor_property('default_attribute_data', boss_stats)
    defaults.set_editor_property('stagger_damage', 40.0)
    u.BlueprintEditorLibrary.compile_blueprint(boss)

    effect = duplicate(f'{GOLEMS}/GE_StoneGolem_Contact', 'GE_BlackveinRailDamage')
    scope.own(effect)
    damage = u.get_default_object(effect.generated_class())
    damage.modify()
    modifiers = list(damage.get_editor_property('modifiers'))
    assert len(modifiers) == 1
    attribute = modifiers[0].get_editor_property('attribute').export_text()
    modifiers[0].import_text(f'(Attribute={attribute},ModifierOp=Additive,ModifierMagnitude='
                             '(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=-42.0)))')
    damage.set_editor_property('modifiers', modifiers)

    def spawn(cls, label, xyz, yaw=0):
        obj = actors.spawn_actor_from_class(cls, u.Vector(*xyz), u.Rotator(yaw=yaw))
        assert obj, label
        obj.set_actor_label(label)
        scope.own(obj)
        return obj

    def box(label, xyz, size, palette, collision=True):
        actor = spawn(u.StaticMeshActor, label, xyz)
        component = actor.static_mesh_component
        component.set_static_mesh(cube)
        component.set_material(0, palette)
        component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
        actor.set_actor_scale3d(u.Vector(*(value / 100.0 for value in size)))
        return actor

    def light(label, xyz, colour, radius, strength):
        actor = spawn(u.PointLight, label, xyz)
        lamp = actor.get_component_by_class(u.PointLightComponent)
        red, green, blue = colour
        lamp.set_editor_property('light_color', u.Color(r=red, g=green, b=blue, a=255))
        lamp.set_editor_property('attenuation_radius', radius)
        lamp.set_editor_property('intensity', strength)

    def sign(label, xyz, value, size=55):
        actor = spawn(u.TextRenderActor, label, xyz, yaw=0)
        text = actor.get_component_by_class(u.TextRenderComponent)
        text.set_text(value)
        text.set_world_size(size)
        text.set_horizontal_alignment(u.HorizTextAligment.EHTA_CENTER)
        return actor

    def encounter(label, npc_class, xyz):
        actor = spawn(u.Project_JWorldEncounter, label, xyz, yaw=180)
        actor.set_editor_property('encounter_id', label)
        actor.set_editor_property('npc_class', npc_class)
        actor.set_editor_property('combat_definition', activation)
        actor.set_editor_property('managed_dungeon_spawn', True)
        return actor

    world.get_world_settings().set_editor_property(
        'default_game_mode', library.load_blueprint_class('/Game/ThirdPerson/Blueprints/BP_Project_JGameMode'),
    )
    spawn(u.PlayerStart, 'Blackvein_PlayerStart', (-510, 0, 104))
    entry = spawn(u.TargetPoint, 'Blackvein_EntryCheckpoint', (-530, 0, 104))
    checkpoint = spawn(u.TargetPoint, 'Blackvein_BossCheckpoint', (2080, 0, 104))

    box('Workshop_Floor', (450, 0, -40), (2400, 1700, 80), floor)
    box('Passage_Floor', (2075, 0, -40), (900, 660, 80), floor)
    box('Arena_Floor', (4100, 0, -40), (3200, 1850, 80), floor)
    for sign_y in (-1, 1):
        box(f'Workshop_Wall_{sign_y}', (450, 855 * sign_y, 320), (2400, 90, 640), rock)
        box(f'Passage_Wall_{sign_y}', (2075, 365 * sign_y, 320), (900, 90, 640), rock)
        box(f'Arena_Wall_{sign_y}', (4100, 970 * sign_y, 380), (3200, 90, 760), rock)
        box(f'Workshop_Bulkhead_{sign_y}', (1625, 587 * sign_y, 320), (55, 560, 640), rock)
        box(f'Arena_Entrance_{sign_y}', (2520, 640 * sign_y, 380), (75, 650, 760), rock)
    box('Entry_Wall', (-770, 0, 320), (60, 1740, 640), rock)
    box('Arena_BackWall', (5710, 0, 380), (70, 1900, 760), rock)
    box('Workshop_Ceiling', (450, 0, 680), (2400, 1730, 80), rock)
    box('Passage_Ceiling', (2075, 0, 650), (900, 710, 80), rock)
    box('Arena_Ceiling', (4100, 0, 820), (3200, 1950, 80), rock)
    workshop_gate = box('Workshop_Gate', (1625, 0, 310), (40, 632, 620), iron)
    arena_gate = box('Arena_Gate', (2535, 0, 310), (40, 632, 620), iron)

    for index, x in enumerate((-300, 430, 1110)):
        for y in (-770, 770):
            box(f'Workshop_Prop_{index}_{y}', (x, y, 320), (54, 72, 640), timber)
        box(f'Workshop_Beam_{index}', (x, 0, 612), (63, 1540, 55), timber)
        light(f'Workshop_Lamp_{index}', (x, 0, 420), (255, 182, 109), 1050, 2400)
    box('Sorting_Bench', (585, -545, 55), (275, 120, 110), timber)
    box('Sorting_Bins', (870, 560, 70), (250, 135, 140), timber)
    box('Hoist_Platform', (5550, 0, 180), (230, 870, 360), iron)
    for y in (-420, 420):
        box(f'Hoist_Upright_{y}', (5480, y, 430), (125, 105, 650), timber)
    box('Hoist_Crossbar', (5480, 0, 705), (155, 970, 120), timber)
    for index, x in enumerate((2850, 3850, 4930, 5460)):
        light(f'Arena_Lamp_{index}', (x, 0, 490), (151, 197, 255) if index < 3 else (255, 163, 88), 1350, 3900)
    light('Checkpoint_Lamp', (2075, 0, 415), (117, 255, 195), 690, 2250)
    sign('Workshop_Sign', (390, 0, 323), 'BLACKVEIN  /  SORTING WORKS')
    sign('Checkpoint_Sign', (2340, 0, 286), 'CHECKPOINT  /  HOIST CHAMBER', 36)
    clear = sign('Dungeon_Clear_Sign', (5450, 0, 430), 'BLACKVEIN MINE CLEARED', 68)
    clear.set_actor_hidden_in_game(True)

    light_golem = encounter('Blackvein.Workshop.Light', library.load_blueprint_class(f'{GOLEMS}/BP_StoneGolem_Unarmored'), (645, -270, 90))
    heavy_golem = encounter('Blackvein.Workshop.Heavy', library.load_blueprint_class(f'{GOLEMS}/BP_StoneGolem'), (1170, 240, 90))
    warden = encounter('Blackvein.Boss.Warden', boss.generated_class(), (5140, 0, 90))
    director = spawn(u.Project_JBlackveinMine, 'Blackvein_Mine', (4150, 0, 0))
    for prop, value in dict(workshop_encounters=[light_golem, heavy_golem], boss_encounter=warden,
                            workshop_gate=workshop_gate, arena_gate=arena_gate, entry_checkpoint=entry,
                            boss_checkpoint=checkpoint, clear_sign=clear, rail_damage=effect.generated_class(),
                            rail_marker_mesh=cube, warning_material=warning, impact_material=impact).items():
        director.set_editor_property(prop, value)

    for lane in range(3):
        center = director.get_rail_lane_center(lane)
        for offset in (-125, 125):
            box(f'Rail_{lane}_{offset}', (center.x, center.y + offset, 3), (2820, 13, 6), iron, collision=False)
        for tie_x in (2800, 3200, 3600, 4000, 4400, 4800, 5200, 5500):
            box(f'RailTie_{lane}_{tie_x}', (tie_x, center.y, 1), (31, 315, 2), timber, collision=False)

    bounds = spawn(u.NavMeshBoundsVolume, 'Blackvein_NavBounds', (2450, 0, 300))
    assert u.Project_JAssetMigrationLibrary.build_hunt_navigation(bounds, u.Vector(6800, 2300, 1250))
    navigation = [actor for actor in actors.get_all_level_actors() if isinstance(actor, u.RecastNavMesh)]
    if not navigation:
        navigation = [spawn(u.RecastNavMesh, 'Blackvein_NavMesh', (0, 0, 0))]
    for mesh in navigation:
        scope.own(mesh)
        mesh.set_editor_property('runtime_generation', u.RuntimeGenerationType.DYNAMIC)
    u.log(f'BLACKVEIN_AUTHORING_SAVED {scope.save()}')


if __name__ == '__main__':
    main()
