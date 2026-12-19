"""Build the reusable scarecrow and place one in the game's Third Person template map."""
import json
from pathlib import Path
import runpy

import unreal as u


ROOT = "/Game/ThirdPerson/Training"
MAP = "/Game/ThirdPerson/Lvl_ThirdPerson"
MESH_PATH = ROOT + "/SM_TrainingScarecrow"
BLUEPRINT_PATH = ROOT + "/BP_TrainingDummy"
IMPACT = "/Game/Effects/ProjectJ/Combat/Shared/Impacts/NS_HuntContact"
VILLAGE = "/Game/Map_Resource/main_1/"
assets = u.EditorAssetLibrary
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
tools = u.AssetToolsHelpers.get_asset_tools()


def load(path):
    result = assets.load_asset(path)
    assert result, path
    return result


def build_mesh():
    if assets.does_asset_exist(MESH_PATH):
        return load(MESH_PATH)
    wood = load(VILLAGE+"Meshes/SM_Worn_Wooden_Beam_tgmsdc0fa_lod3")
    hay = load(VILLAGE+"Meshes/SM_HayBale01")
    sack = load(VILLAGE+"Meshes/SM_Sacks01_Item01")
    barrel = load("/Engine/BasicShapes/Cylinder")
    cone = load("/Engine/BasicShapes/Cone")
    cloth = sack.get_material(0)
    wood_material = wood.get_material(0)
    parts = []

    def part(mesh, position, dimensions, angles=(0,0,0), material=None):
        box = mesh.get_bounding_box()
        diameter = box.max - box.min
        center = (box.min + box.max)*.5
        scale = u.Vector(dimensions[0]/diameter.x, dimensions[1]/diameter.y, dimensions[2]/diameter.z)
        roll,pitch,yaw = angles
        rotation = u.Rotator(roll=roll,pitch=pitch,yaw=yaw)
        transform = u.Transform(rotation=rotation, scale=scale)
        origin = u.Vector(*position) - u.MathLibrary.transform_location(transform, center)
        actor = actors.spawn_actor_from_class(u.StaticMeshActor, origin, rotation, True)
        assert actor
        parts.append(actor)
        component = actor.get_component_by_class(u.StaticMeshComponent)
        component.set_static_mesh(mesh)
        if material:
            component.set_material(0, material)
        actor.set_actor_scale3d(scale)

    try:
        # +X is the front. The base is the mesh pivot so hit reactions flex only the display.
        part(wood, (0,0,82), (16,16,164))
        part(wood, (0,0,6), (85,15,12))
        part(wood, (0,0,9), (15,84,12))
        part(wood, (0,0,134), (15,128,15), (3,0,0))
        part(hay, (6,0,114), (43,68,66), (2,-2,0))
        part(hay, (4,-44,128), (28,23,49), (-67,0,-4))
        part(hay, (4,44,129), (28,23,45), (66,0,4))
        part(sack, (9,0,169), (29,31,38), (-6,-5,0))
        part(barrel, (9,0,182), (56,53,5), (-7,-7,0), cloth)
        part(cone, (8,0,193), (37,37,23), (-7,-7,0), cloth)
        part(barrel, (30,0,119), (36,36,5), (0,90,0), wood_material)

        options = u.MergeStaticMeshActorsOptions()
        options.set_editor_property("base_package_name",ROOT+"/TrainingScarecrow")
        options.set_editor_property("spawn_merged_actor",False)
        options.set_editor_property("destroy_source_actors",False)
        settings = options.get_editor_property("mesh_merging_settings")
        settings.set_editor_property("pivot_type",u.MeshMergePivotType.WORLD_ORIGIN)
        settings.set_editor_property("merge_physics_data",False)
        options.set_editor_property("mesh_merging_settings",settings)
        mesher = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
        mesher.merge_static_mesh_actors(parts,options)
        mesh = load(MESH_PATH)
        assert mesh.get_num_triangles(0) > 0
        assert assets.save_loaded_asset(mesh,False)
        return mesh
    finally:
        for part_actor in parts:
            actors.destroy_actor(part_actor)


def build_blueprint(mesh):
    if assets.does_asset_exist(BLUEPRINT_PATH):
        bp = load(BLUEPRINT_PATH)
    else:
        factory = u.BlueprintFactory()
        factory.set_editor_property("parent_class",u.Project_JTrainingDummy)
        bp = tools.create_asset("BP_TrainingDummy",ROOT,u.Blueprint,factory)
    cdo = u.get_default_object(bp.generated_class())
    visual = cdo.get_editor_property("display_mesh")
    readout = cdo.get_editor_property("readout")
    text_material = build_readout_material()
    impact = load(IMPACT)
    if (visual.get_editor_property("static_mesh") != mesh or cdo.get_editor_property("contact_effect") != impact
            or readout.get_material(0) != text_material):
        bp.modify()
        cdo.modify()
        visual.modify()
        readout.modify()
        visual.set_static_mesh(mesh)
        readout.set_text_material(text_material)
        cdo.set_editor_property("contact_effect", impact)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        assert assets.save_loaded_asset(bp,False), bp
    return bp


def build_readout_material():
    path = ROOT+"/M_TrainingReadout"
    if assets.does_asset_exist(path):
        return load(path)
    # Keep the engine's font mask and use an unlit face so nearby surfaces do not tint the numbers.
    material = assets.duplicate_asset("/Engine/EngineMaterials/DefaultTextMaterialOpaque",path)
    assert material
    editing = u.MaterialEditingLibrary
    base_color = u.MaterialProperty.MP_BASE_COLOR
    color = editing.get_material_property_input_node(material,base_color)
    if color:
        output = editing.get_material_property_input_node_output_name(material,base_color)
    else:
        color = editing.create_material_expression(material,u.MaterialExpressionVertexColor,-200,50)
        output = ""
    assert editing.connect_material_property(color,output,u.MaterialProperty.MP_EMISSIVE_COLOR)
    material.set_editor_property("shading_model",u.MaterialShadingModel.MSM_UNLIT)
    editing.recompile_material(material)
    assert assets.save_loaded_asset(material,False)
    return material


def choose_position(start, world):
    origin = start.get_actor_location()
    front = start.get_actor_forward_vector()
    right = start.get_actor_right_vector()
    def trace(a,b):
        return u.SystemLibrary.line_trace_single_for_objects(world,a,b,[u.ObjectTypeQuery.ECC_WORLD_STATIC],
            False,[],u.DrawDebugTrace.NONE,False)
    def walkable_floor(near):
        ground = trace(near+u.Vector(0,0,70),near-u.Vector(0,0,550))
        if ground is not None:
            hit,initial,_,_,_,floor,_,normal,*_ = ground.to_tuple()
            if hit and not initial and normal.z >= .92:
                return floor

    start_floor = walkable_floor(origin)
    assert start_floor is not None, ("PlayerStart has no flat ground underneath", origin, start.get_actor_rotation())
    head = start_floor + u.Vector(0,0,105)
    offsets = ((510,115),(480,-120),(385,110),(340,-120),(570,0),(310,0),
               (275,325),(275,-325),(60,480),(60,-480),(-250,305),(-250,-305),(-470,10))
    tried = []
    for forward,lateral in offsets:
        candidate = origin + front*forward + right*lateral
        floor = walkable_floor(candidate)
        tried.append((forward,lateral,floor.to_tuple() if floor is not None else None))
        if floor is None or abs(floor.z - start_floor.z) > 55.:
            continue
        center = floor + u.Vector(0,0,86)
        toward_start = head-center
        approach = center + toward_start*(128./toward_start.length())
        approach_floor = walkable_floor(approach)
        if approach_floor is None or abs(approach_floor.z - floor.z) > 35.:
            continue
        obstruction = trace(head,center)
        if obstruction is None or not obstruction.to_tuple()[0]:
            return center, u.Rotator(yaw=u.MathLibrary.find_look_at_rotation(center,origin).yaw)
    raise RuntimeError(f"No flat and visible practice position near {origin}: {tried}")


def place(bp):
    repo = Path(__file__).resolve().parents[2]
    assert levels.load_level(MAP)
    wp = u.WorldPartitionBlueprintLibrary
    description = wp.get_actor_descs()
    description = description[-1] if isinstance(description,tuple) else description
    # Load the template actors for the short floor and sight-line queries.
    wp.load_actors([d.get_editor_property("guid") for d in description])
    scene = actors.get_all_level_actors()
    found = [actor for actor in scene if isinstance(actor,u.Project_JTrainingDummy)]
    assert len(found) <= 1, "The template already contains multiple training dummies"
    if found:
        return found[0]
    (start,) = [actor for actor in scene if isinstance(actor,u.PlayerStart)]
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    position,rotation = choose_position(start,world)
    saved = runpy.run_path(str(repo/"Scripts/World/Starter-OwnedSave.py"))["OwnedSaveScope"]()
    dummy = saved.own(actors.spawn_actor_from_class(bp.generated_class(),position,rotation))
    dummy.modify()
    # The editor's spawn placement can pivot-snap a Pawn to the surface.
    dummy.set_actor_location_and_rotation(position,rotation,False,True)
    assert (dummy.get_actor_location()-position).length() < .5
    dummy.set_actor_label("Combat Training Dummy")
    dummy.set_editor_property("is_spatially_loaded",False)
    saved.save()
    return dummy


def main():
    mesh = build_mesh()
    bp = build_blueprint(mesh)
    dummy = place(bp)
    report = Path(u.Paths.project_saved_dir()).resolve()/"Validation/TrainingDummy/Applied.json"
    report.parent.mkdir(parents=True,exist_ok=True)
    report.write_text(json.dumps(dict(actor=dummy.get_path_name(),package=dummy.get_outermost().get_name(),
        xyz=dummy.get_actor_location().to_tuple(),yaw=dummy.get_actor_rotation().yaw,mesh=mesh.get_path_name(),
        triangles=mesh.get_num_triangles(0),sections=mesh.get_num_sections(0)),indent=2))
    u.log("TRAINING_DUMMY_APPLIED: "+dummy.get_actor_label())


if __name__ == "__main__":
    main()
