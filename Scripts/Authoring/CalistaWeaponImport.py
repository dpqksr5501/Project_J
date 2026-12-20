"""Import Project J's Calista blade into a clean UE 5.9 content directory.

Run with UnrealEditor-Cmd -run=pythonscript -script=".../CalistaWeaponImport.py".
An isolated project can build the eight packages at their final paths. Existing
unrelated assets are protected. For an in-project check, -CalistaWeaponVerify
inspects the saved assets and gameplay probes without writing any package.
"""
import json
import math
from pathlib import Path
import traceback

import unreal as u


DEST = '/Game/Weapons/Spellblade'
MESHES = ('SK_Spellblade_longblade', 'SK_Spellblade_longblade_in',
          'SK_Spellblade_aiguillette', 'SK_Spellblade_aiguillette_in')
SKELETON = MESHES[0] + '_Skeleton'
MATERIAL = 'M_CalistaSteel'
TEXTURES = ('T_CalistaSteel_BC', 'T_CalistaSteel_MRE')
OWNER = 'CalistaWeapon'
TAG = 'ProjectJ.Authoring'
ZERO = (0, 0, 0)
TIPS = ((-155.257906, .684371, 25.632), (-105.003407, -7.579988, 74.926066))
ROOT_BONE = 'calista_root'
LOD_SCREEN = (1.0, .35, .18)
COMMAND = u.SystemLibrary.get_command_line()
PROJECT = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).resolve()
VERIFY = '-CalistaWeaponVerify' in COMMAND
LOG = PROJECT / 'Saved' / ('CalistaWeaponVerify.json' if VERIFY else 'CalistaWeaponImport.json')
TOOLS = u.AssetToolsHelpers.get_asset_tools()
ASSETS = u.get_editor_subsystem(u.EditorAssetSubsystem)
SK = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
EDIT = u.MaterialEditingLibrary
REPORT = {'project': str(PROJECT), 'verify_only': VERIFY, 'status': 'started', 'parts': {}}


def configure(obj, **fields):
    for key, value in fields.items():
        obj.set_editor_property(key, value)
    return obj


def handle(name):
    return DEST + '/' + name


def existing(name):
    path = handle(name)
    if not ASSETS.does_asset_exist(path):
        return None
    asset = ASSETS.load_asset(path)
    if not asset or ASSETS.get_metadata_tag(asset, TAG) != OWNER:
        raise RuntimeError('Refusing to modify an unowned asset: ' + path)
    return asset


def task_for(source, factory, options=None):
    task = configure(u.AssetImportTask(), automated=True, destination_name=source.stem,
                     destination_path=DEST, filename=str(source), factory=factory,
                     save=False, replace_existing=True, replace_existing_settings=True)
    if options:
        task.set_editor_property('options', options)
    return task


def run_task(task, name, expected):
    TOOLS.import_asset_tasks([task])
    paths = [str(path) for path in task.get_editor_property('imported_object_paths')]
    obj = next((o for o in task.get_objects() if isinstance(o, expected)), None)
    if obj is None or obj.get_path_name() != handle(name) + '.' + name:
        raise RuntimeError('Unexpected import result for %s: %s' % (name, paths))
    return obj


def build_material(src):
    textures = []
    for i, name in enumerate(TEXTURES):
        task = task_for(src / (name + '.png'), u.TextureFactory())
        tex = run_task(task, name, u.Texture2D)
        configure(tex, srgb=(i == 0), compression_settings=(
            u.TextureCompressionSettings.TC_MASKS if i else u.TextureCompressionSettings.TC_DEFAULT))
        textures.append(tex)

    material = existing(MATERIAL)
    if material is None:
        material = TOOLS.create_asset(MATERIAL, DEST, u.Material, u.MaterialFactoryNew())
    else:
        material.modify()
        EDIT.delete_all_material_expressions(material)

    def sample(tex, y, kind):
        return configure(EDIT.create_material_expression(
            material, u.MaterialExpressionTextureSample, -750, y),
            texture=tex, sampler_type=kind)

    base = sample(textures[0], -100, u.MaterialSamplerType.SAMPLERTYPE_COLOR)
    mre = sample(textures[1], 250, u.MaterialSamplerType.SAMPLERTYPE_MASKS)
    emit = EDIT.create_material_expression(material, u.MaterialExpressionMultiply, -346, 440)
    assert EDIT.connect_material_expressions(base, 'RGB', emit, 'A')
    assert EDIT.connect_material_expressions(mre, 'B', emit, 'B')
    for node, channel, dest in [(base, 'RGB', u.MaterialProperty.MP_BASE_COLOR),
                                (mre, 'R', u.MaterialProperty.MP_METALLIC),
                                (mre, 'G', u.MaterialProperty.MP_ROUGHNESS),
                                (emit, '', u.MaterialProperty.MP_EMISSIVE_COLOR)]:
        assert EDIT.connect_material_property(node, channel, dest), dest
    EDIT.set_material_usage(material, u.MaterialUsage.MATUSAGE_SKELETAL_MESH)
    if '-nullrhi' not in COMMAND.lower() and '-allowcommandletrendering' in COMMAND.lower():
        EDIT.recompile_material(material)
    return textures, material


def import_visual(src, name, skeleton, material):
    kind = u.FBXImportType.FBXIT_SKELETAL_MESH
    options = configure(u.FbxImportUI(), automated_import_should_detect_type=False,
                        original_import_type=kind, mesh_type_to_import=kind,
                        import_as_skeletal=True, import_mesh=True,
                        override_full_name=True, import_animations=False,
                        create_physics_asset=False, import_materials=False,
                        import_textures=False, skeleton=skeleton)
    data = options.get_editor_property('skeletal_mesh_import_data')
    configure(data, convert_scene=True, force_front_x_axis=False,
              convert_scene_unit=True, update_skeleton_reference_pose=False,
              normal_import_method=u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
    # The explicit FBX factory keeps the author's Armature wrapper out of
    # the skeleton without changing editor-wide Interchange preferences.
    task = task_for(src / (name + '.fbx'), u.FbxFactory(), options)
    mesh = run_task(task, name, u.SkeletalMesh)
    slots = mesh.get_editor_property('materials')
    assert len(slots) == 1, (name, slots)
    configure(slots[0], material_interface=material, material_slot_name=MATERIAL)
    configure(mesh, materials=slots)
    return mesh


def sockets(stowed):
    aligned = (ZERO, ZERO) if stowed else (
        (.439615, -1.175511, 1.850652), (129.623875, 40.754100, 27.085998))
    return {
        'WeaponGrip_R': (ZERO, ZERO),
        'WeaponGrip_R_Aligned': aligned,
        'WeaponGrip_L': ((14, 0, 0), ZERO),
        'WeaponGroundProbe_Base': (ZERO, ZERO),
        'WeaponGroundProbe_Tip': (TIPS[int(stowed)], ZERO),
    }


def setup_blade(mesh, stowed):
    for key, (point, rpy) in sockets(stowed).items():
        if not mesh.find_socket(key):
            transform = u.Transform(location=u.Vector(*point), rotation=u.Rotator(*rpy),
                                    scale=u.Vector(1, 1, 1))
            SK.add_socket(mesh, key, ROOT_BONE, transform, False)
    if SK.get_lod_count(mesh) != 3:
        assert SK.regenerate_lod(mesh, 3, False, False), mesh
    for index in (1, 2):
        SK.set_lod_properties(mesh, index, {
            'ScreenSize': '(Default=%f)' % LOD_SCREEN[index],
            'LODHysteresis': '0.000000',
            'ReductionSettings': ('(NumOfTrianglesPercentage=%f,bRecalcNormals=False,'
                                  'MaxBonesPerVertex=1,bEnforceBoneBoundaries=True)') %
                                  (.5 ** index),
        })
    assert SK.regenerate_lod(mesh, 3, False, False), mesh


def validate_mesh(mesh, skeleton, material):
    name = mesh.get_name()
    is_blade = name in MESHES[:2]
    stowed = name.endswith('_in')
    record = REPORT['parts'][name] = {'bounds': str(mesh.get_bounds())}
    assert mesh.get_editor_property('skeleton') == skeleton, name
    assert mesh.get_editor_property('physics_asset') is None, name
    slots = mesh.get_editor_property('materials')
    assert len(slots) == 1 and slots[0].get_editor_property('material_interface') == material, name
    assert str(slots[0].get_editor_property('material_slot_name')) == MATERIAL, name
    assert len(SK.list_bones(mesh)) == 8, str(SK.list_bones(mesh))
    ref = SK.get_reference_pose_bone_transform(mesh, ROOT_BONE, True)
    record['root'] = str(ref)
    assert math.dist(ref.translation.to_tuple(), ZERO) < .01, ref
    assert math.dist(ref.scale3d.to_tuple(), (1, 1, 1)) < .0001, ref
    assert abs(abs(ref.rotation.w)-1) < .00001, ref
    count = SK.get_lod_count(mesh)
    assert count == (3 if is_blade else 1), (name, count)
    record['lod_vertices'] = [SK.get_num_verts(mesh, i) for i in range(count)]
    if is_blade:
        a, b, c = record['lod_vertices']
        assert a > b > c > 0, record
        for i in (1, 2):
            props = dict(SK.get_lod_properties(mesh, i))
            assert 'Default=%f' % LOD_SCREEN[i] in str(props['ScreenSize']), props
            assert abs(float(props['LODHysteresis'])) < .00001, props
        for key, (point, rpy) in sockets(stowed).items():
            s = mesh.find_socket(key)
            assert s and str(s.get_editor_property('bone_name')) == ROOT_BONE, key
            assert math.dist(point, s.get_editor_property('relative_location').to_tuple()) < .001, key
            assert math.dist(rpy, s.get_editor_property('relative_rotation').to_tuple()) < .001, key

    # Full Project J audit is available once the built packages reach the target
    # project. An isolated staging project does not load the game's C++ module.
    if hasattr(u, 'Project_JAssetMigrationLibrary'):
        report = json.loads(u.Project_JAssetMigrationLibrary.inspect_reference_skeleton(mesh))
        record.update({k: report[k] for k in ('lod0_vertices', 'lod0_triangles',
                      'weighted_vertex_counts', 'farthest_vertex', 'skeleton_bones')})
        assert report['skeleton_bones'] == 8, record
        assert report['weighted_vertex_counts'] == {ROOT_BONE: report['lod0_vertices']}, record
        assert not report['invalid_influences'] and not report['unweighted_vertices'], record
        if is_blade:
            error = math.dist(report['farthest_vertex'], TIPS[int(stowed)])
            record['tip_distance_cm'] = error
            assert error < .2, record


def run():
    names = (*TEXTURES, MATERIAL, SKELETON, *MESHES)
    loaded = {key: existing(key) for key in names}
    if VERIFY:
        assert all(loaded.values()), [key for key, obj in loaded.items() if not obj]
        for key in MESHES:
            validate_mesh(loaded[key], loaded[SKELETON], loaded[MATERIAL])
        return
    # Import from within this project even when staging. An external source
    # would serialize a path relative to this PC's Engine/Binaries directory.
    src = PROJECT / 'SourceArt' / 'Weapons' / 'Calista'
    REPORT['source'] = str(src)
    for key in (*MESHES, *TEXTURES):
        path = src / (key + ('.fbx' if key in MESHES else '.png'))
        assert path.is_file() and path.stat().st_size > 2048, path
    textures, material = build_material(src)
    skeleton = loaded[SKELETON]
    meshes = []
    for key in MESHES:
        mesh = import_visual(src, key, skeleton, material)
        if not skeleton:
            skeleton = mesh.get_editor_property('skeleton')
            assert skeleton and skeleton.get_path_name() == handle(SKELETON)+'.'+SKELETON, skeleton
        if key in MESHES[:2]:
            setup_blade(mesh, key.endswith('_in'))
        validate_mesh(mesh, skeleton, material)
        meshes.append(mesh)
    for obj in [*textures, material, skeleton, *meshes]:
        ASSETS.set_metadata_tag(obj, TAG, OWNER)
        assert ASSETS.save_loaded_asset(obj, False), obj


try:
    run()
    REPORT['status'] = 'ok'
    u.log('CALISTA_WEAPON_OK ' + str(LOG))
except Exception:
    REPORT.update(status='failed', error=traceback.format_exc())
    raise
finally:
    LOG.write_text(json.dumps(REPORT, indent=2), encoding='utf-8')
