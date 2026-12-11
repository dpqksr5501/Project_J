"""Apply the Old Mine dressing and arena telegraphs to the saved Blackvein run."""

from pathlib import Path
import runpy

import unreal as u


ROOT = '/Game/Maps/BlackveinMine'
MAP = ROOT + '/L_BlackveinMine'
MEGASCANS = '/Game/Scene_OldMine/Assets/Megascans'
lib = u.EditorAssetLibrary


def load(path, kind):
    asset = lib.load_asset(path)
    assert isinstance(asset, kind), path
    return asset


def charge_warning(scope):
    name = 'M_ChargeWarning'
    path = ROOT + '/' + name
    if lib.does_asset_exist(path):
        return load(path, u.MaterialInterface)
    mat = scope.own(u.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, u.Material, u.MaterialFactoryNew()))
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    graph = u.MaterialEditingLibrary
    uv = graph.create_material_expression(mat, u.MaterialExpressionTextureCoordinate, -650, 0)
    mask = graph.create_material_expression(mat, u.MaterialExpressionCustom, -410, 0)
    inputs = u.CustomInput()
    inputs.set_editor_property('input_name', 'Tex')
    mask.set_editor_property('inputs', [inputs])
    mask.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT1)
    mask.set_editor_property('code', 'float rim = 1.0 - step(0.065, min(Tex.y, 1.0 - Tex.y));\n'
                                     'float bar = step(0.80, frac(Tex.x * 7.0));\n'
                                     'return max(rim * 0.9, 0.24 + bar * 0.43);')
    color = graph.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -400, 180)
    color.set_editor_property('constant', u.LinearColor(4.0, 1.05, .23, 1.))
    assert graph.connect_material_expressions(uv, '', mask, 'Tex')
    assert graph.connect_material_property(mask, '', u.MaterialProperty.MP_OPACITY)
    assert graph.connect_material_property(color, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    graph.recompile_material(mat)
    return mat


def dress(scope, actor_tools, existing):
    def prop(name):
        return load(f'{MEGASCANS}/3D_Assets/{name}/SM_{name}', u.StaticMesh)

    def visible(actor, show):
        scope.own(actor)
        actor.modify()
        actor.set_actor_hidden_in_game(not show)

    def place(label, mesh, center, span, yaw=0):
        label = 'Dressing_' + label
        rot = u.Rotator(yaw=yaw)
        actor = existing.get(label)
        if actor is None:
            actor = actor_tools.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*center), rot)
            assert actor, label
            actor.set_actor_label(label)
        scope.own(actor)
        actor.modify()
        comp = actor.static_mesh_component
        comp.modify()
        comp.set_static_mesh(mesh)
        comp.set_collision_profile_name('NoCollision')
        comp.set_editor_property('can_ever_affect_navigation', False)
        minimum = mesh.get_bounding_box().min
        maximum = mesh.get_bounding_box().max
        size = maximum - minimum
        scale = u.Vector(*(width / max(1., axis) for width, axis in zip(span, size.to_tuple())))
        pivot = (minimum + maximum) * 0.5
        offset = u.MathLibrary.rotate_angle_axis(u.Vector(pivot.x * scale.x, pivot.y * scale.y, pivot.z * scale.z),
                                                  yaw, u.Vector(0, 0, 1))
        actor.set_actor_scale3d(scale)
        actor.set_actor_location_and_rotation(u.Vector(*center) - offset, rot, False, True)
        return actor

    floors = {
        'Workshop_Floor': 'Floor_Mine_Coal_01',
        'Passage_Floor': 'Ground_Stone_Coal_01',
        'Arena_Floor': 'Desert_Western_Ground_Gravel_Slate_01',
    }
    for label, name in floors.items():
        floor = scope.own(existing[label]).static_mesh_component
        floor.modify()
        floor.set_material(0, load(f'{MEGASCANS}/Surfaces/{name}/MI_{name}', u.MaterialInterface))

    rock = load('/Game/Map_Resource/main_1/Meshes/SM_GraniteRockAssembly', u.StaticMesh)
    wall_root = f'{MEGASCANS}/Surfaces/Wall_Mine_Rock_01'
    wall_a = load(f'{wall_root}/MI_Wall_Mine_Rock_01_A', u.MaterialInterface)
    wall_b = load(f'{wall_root}/MI_Wall_Mine_Rock_01_B', u.MaterialInterface)
    rubble = prop('For_Tro_Rock_S_03')
    timber = prop('His_Med_Beam_Wood_Worn_04')
    cart = prop('Ind_Min_Cart_Metal_Old_01')
    cargo = prop('Ind_Min_Cart_Log_Wood_Old_01')
    pick = prop('His_Med_Tools_Pickaxe_Metal_Old_03')
    rail = load(f'{MEGASCANS}/3D_Assets/Ind_Min_Rail_Tracks_Wood_Modular_01/SM_Ind_Min_Rail_Tracks_Wood_Modular_01_A', u.StaticMesh)
    lamp = prop('Ind_War_Light_Bulkhead_Metal_Caged_01')
    jack = prop('Ind_Min_Equipment_Hydraulic_Metal_Old_02')

    # The original shells keep predictable collision and NavMesh. The dressing stays at the edges.
    for room, xs, ys, wall_height in (
        ('Works', (-410, 50, 510, 970, 1430), 850, 620),
        ('Hoist', (2780, 3320, 3860, 4400, 4940, 5480), 972, 745),
    ):
        for index, x in enumerate(xs):
            for sign in (-1, 1):
                yaw = 180 if (index + sign) % 2 else 0
                place(f'{room}_rock_{index}_{sign}', rock, (x, sign * (ys + 13), wall_height * .52),
                      (540, 242, wall_height + 92), yaw)
                place(f'{room}_rubble_{index}_{sign}', rubble, (x + 120, sign * (ys - 125), 22),
                      (120, 76, 40), 31 * (index + sign))
        for index, x in enumerate(xs[::2]):
            for sign in (-1, 1):
                place(f'{room}_upright_{index}_{sign}', timber,
                      (x, sign * (ys - 112), wall_height / 2), (72, 95, wall_height), 17 * sign)
            place(f'{room}_crossbeam_{index}', timber, (x, 0, wall_height - 18), (82, ys * 2 - 100, 95))

    for label, xyz, size, yaw, mesh in (
        ('work_cart', (435, -663, 88), (266, 202, 176), -8, cart),
        ('loaded_cart', (900, 680, 93), (264, 180, 186), 11, cargo),
        ('sorting_rock', (578, -541, 130), (145, 94, 54), 22, rubble),
        ('sorting_pick', (585, -555, 136), (111, 47, 17), -19, pick),
        ('lift_jack_left', (5420, -673, 130), (185, 175, 260), 90, jack),
        ('lift_jack_right', (5420, 673, 130), (185, 175, 260), -90, jack),
    ):
        place(label, mesh, xyz, size, yaw)
    for room, xs, y in (('works', (-300, 430, 1110), -736), ('arena', (2910, 3850, 4890, 5480), 823)):
        for index, x in enumerate(xs):
            place(f'{room}_lamp_{index}', lamp, (x, y, 400), (67, 33, 66), 0 if y > 0 else 180)
    for lane in range(3):
        for section in range(8):
            place(f'rail_{lane}_{section}', rail, (2917 + 352 * section, (lane - 1) * 540, 4), (352, 280, 8))

    for label, actor in existing.items():
        if any(part in label for part in ('_Wall', '_BackWall', '_Bulkhead', '_Ceiling', 'Arena_Entrance_')) and isinstance(actor, u.StaticMeshActor):
            scope.own(actor)
            actor.static_mesh_component.modify()
            actor.static_mesh_component.set_material(0, wall_b if '_Ceiling' in label else wall_a)
        if label.startswith('Hoist_'):
            scope.own(actor)
            actor.static_mesh_component.modify()
            actor.static_mesh_component.set_material(0, timber.get_material(0))
        if label.startswith(('Rail_', 'RailTie_', 'Workshop_Prop_', 'Workshop_Beam_')):
            visible(actor, False)
        if label in ('Workshop_Sign', 'Checkpoint_Sign', 'Dungeon_Clear_Sign'):
            scope.own(actor)
            actor.modify()
            actor.set_actor_rotation(u.Rotator(yaw=180), False)
        if label.startswith(('Workshop_Lamp_', 'Arena_Lamp_', 'Checkpoint_Lamp')):
            scope.own(actor)
            component = actor.get_component_by_class(u.PointLightComponent)
            component.modify()
            is_arena = label.startswith('Arena_')
            component.set_editor_property('light_color', u.Color(r=165, g=189, b=226, a=255) if is_arena
                                          else u.Color(r=255, g=200, b=150, a=255))
            component.set_editor_property('intensity', 1100 if is_arena else 950)
            component.set_editor_property('source_radius', 29)
            x = actor.get_actor_location().x
            if label.startswith('Workshop_Lamp_'):
                actor.set_actor_location(u.Vector(x, -580, 445), False, True)
            if is_arena:
                side = 1 if int(label.rsplit('_', 1)[-1]) % 2 == 0 else -1
                actor.set_actor_location(u.Vector(x, 660 * side, 500), False, True)


def main():
    levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
    editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
    if editor.get_editor_world().get_name() != 'L_BlackveinMine':
        assert levels.load_level(MAP)
    scope_type = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))['OwnedSaveScope']
    scope = scope_type(new_world_package=MAP)
    scope.own(editor.get_editor_world())
    actor_tools = u.get_editor_subsystem(u.EditorActorSubsystem)
    existing = {actor.get_actor_label(): actor for actor in actor_tools.get_all_level_actors()}
    dress(scope, actor_tools, existing)
    director = scope.own(existing['Blackvein_Mine'])
    director.modify()
    director.set_editor_property('stomp_marker_mesh', load('/Engine/BasicShapes/Cylinder', u.StaticMesh))
    director.set_editor_property('charge_warning_material', charge_warning(scope))
    u.log(f'BLACKVEIN_OLD_MINE_SAVED {scope.save()}')


if __name__ == '__main__':
    main()
