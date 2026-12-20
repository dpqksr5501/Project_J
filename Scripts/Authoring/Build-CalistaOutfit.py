"""UE commandlet. Dry run by default, -ApplyCalistaOutfit saves, -VerifyCalistaOutfit reads back."""
from collections import Counter
import json
import os
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from CalistaOutfit import ITEMS, REGIONS, STARTING, partition, slot

args = u.SystemLibrary.get_command_line().split()
apply = '-ApplyCalistaOutfit' in args
verify = '-VerifyCalistaOutfit' in args
verify_icons = '-VerifyCalistaIcons' in args
assert not (apply and verify) and (not verify_icons or verify)
lib = u.Project_JAssetMigrationLibrary
ed = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
assets = u.EditorAssetLibrary
equipment = '/Game/DataAssetSets/Animation_Profiles/Equip'
source = '/Game/IdaFaber/Meshes/Girl/'
registry = u.AssetRegistryHelpers.get_asset_registry()
registry.scan_paths_synchronous([equipment, '/Game/Characters/Spellblade/Meshes', '/Game/Character_BPs/Spellblade'], True)
mesh = u.load_asset('/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader')
assert mesh and mesh.skeleton.get_name() == 'SK_Spellblade_Character'
report = {}


def read(obj):
    assert obj
    vertices, indices, faces = lib.read_outfit_surface(obj)
    return [v.to_tuple() for v in vertices], list(indices), list(map(str, faces))


def configure(obj, **kwargs):
    for name, value in kwargs.items():
        obj.set_editor_property(name, value)


def make_equipment(key):
    item_slot, title, hidden = ITEMS[key]
    name = 'DA_Calista_' + key
    path = equipment + '/' + name
    item = u.load_asset(path) if assets.does_asset_exist(path) else None
    cls = u.Project_JEquipmentItemDefinition
    item_id = 'Spellblade.Calista.' + key
    if item:
        assert isinstance(item, cls) and str(item.get_editor_property('item_id')) == item_id, path
    else:
        assert not verify, path
        factory = u.DataAssetFactory()
        configure(factory, data_asset_class=cls)
        item = u.AssetToolsHelpers.get_asset_tools().create_asset(name, equipment, cls, factory)
        assert item
    style = 'Calista.' + item_slot
    enum = getattr(u.Project_JEquipmentSlot, item_slot.upper())
    if not verify:
        item.modify()
        configure(item, item_id=item_id, item_name=title, max_stack_count=1, schema_version=1,
                  equipment_slot=enum, integrated_appearance=style, covered_appearance_regions=list(hidden))
    get = item.get_editor_property
    assert str(get('item_id')) == item_id and get('equipment_slot') == enum
    assert str(get('item_name')) == title and str(get('integrated_appearance')) == style
    assert tuple(map(str, get('covered_appearance_regions'))) == hidden
    assert not get('equipment_mesh') and get('schema_version') == 1 and get('max_stack_count') == 1
    return item


def appearance(bp):
    subsystem = u.get_engine_subsystem(u.SubobjectDataSubsystem)
    helpers = u.SubobjectDataBlueprintFunctionLibrary
    handles = subsystem.k2_gather_subobject_data_for_blueprint(bp)
    parts = [helpers.get_object_for_blueprint(helpers.get_data(h), bp) for h in handles]
    cls = u.Project_JAvatarAppearanceComponent
    components = [obj for obj in parts if isinstance(obj, cls)]
    assert len(components) <= 1
    if components:
        return components[0]
    assert not verify, 'missing appearance component'
    handle, why = subsystem.add_new_subobject(u.AddNewSubobjectParams(
        parent_handle=handles[0], new_class=cls, blueprint_context=bp))
    assert why.is_empty(), str(why)
    assert subsystem.rename_subobject(handle, 'AvatarAppearance')
    return helpers.get_object_for_blueprint(helpers.get_data(handle), bp)


def reduce_clothing():
    # Express the distant budget against the entire body including the hidden
    # alternatives. Retain the short layers that overlap the skin at the waist.
    sections = [str(s.get_editor_property('material_slot_name')) for s in ed.list_sections(mesh, 0)]
    priority = [sections.index(slot(k)) for k in ('BaseTop', 'BaseBottom')]
    section_ids = '(' + ','.join(f'(SectionIndex={i})' for i in priority) + ')'
    changed = False
    for level, ratio, weight in ((1, .525, .02), (2, .223, .045), (3, .113, .12)):
        settings = ed.get_lod_properties(mesh, level)
        def matches():
            return (f'NumOfTrianglesPercentage={ratio:.6f}' in settings['ReductionSettings']
                    and abs(float(settings['WeightOfPrioritization']) - weight) < .00001
                    and settings['SectionsToPrioritize'] == section_ids)
        if not verify and not matches():
            ed.set_lod_properties(mesh, level, {
                'ReductionSettings': (f'(NumOfTrianglesPercentage={ratio:.6f},BaseLOD=0,'
                                      f'MaxBonesPerVertex={8 if level == 1 else 4},bEnforceBoneBoundaries=True,'
                                      f'bRemapMorphTargets={level == 1})'),
                'SectionsToPrioritize': section_ids, 'WeightOfPrioritization': str(weight)})
            settings = ed.get_lod_properties(mesh, level)
            changed = True
        u.log(f"OUTFIT_SETTINGS {level} {settings['ReductionSettings']} protected={settings['SectionsToPrioritize']} weight={settings['WeightOfPrioritization']}")
        assert matches(), (level, settings)
    if changed:
        assert ed.regenerate_lod(mesh, 4, False, False)
    return changed


def bind_garment_motion():
    locomotion = u.Project_JPlayerLocomotionLibrary
    root = '/Game/Characters/Spellblade/'
    post = u.load_asset(root + 'Animation/ABP_Spellblade_Body')
    mantle = u.load_asset(root + 'Physics/PA_Spellblade_Skirt')
    assert post and mantle
    slots = [slot('CloakRight'), slot('CloakLeft')]
    if not verify:
        assert locomotion.bind_body_secondary_motion(post, mantle)
        defaults = u.get_default_object(post.generated_class())
        defaults.modify()
        configure(defaults, garment_motion_slots=slots)
    defaults = u.get_default_object(post.generated_class())
    assert list(map(str, defaults.get_editor_property('garment_motion_slots'))) == slots
    audit = json.loads(locomotion.inspect_secondary_motion_asset(
        post, mesh, ['root', 'pelvis', 'spine_05', 'head', 'hand_r', 'hand_l', 'foot_l', 'foot_r', 'ik_hand_gun']))
    assert audit['accessory_only_proof'] and audit['compiled_rigid_nodes'] == 2, audit
    gated = [r['physics_asset'] for r in audit['rigid_nodes'] if r['uses_garment_visibility']]
    assert gated == [mantle.get_path_name()]
    report.update(garment_motion=gated)
    return post


def bind_avatar():
    items = {key: make_equipment(key) for key in ITEMS}
    bp = u.load_asset('/Game/Character_BPs/Spellblade/BP_Spellblade')
    if not verify:
        bp.modify()
        part = appearance(bp)
        regions = dict(part.get_editor_property('regions'))
        for key, (_, style, seam) in REGIONS.items():
            binding = u.Project_JAppearanceRegion()
            configure(binding, part='Body', material_slot=slot(key), required_equipment='Calista.' + style if style else 'None',
                hide_when_all_covered=list(seam))
            regions[u.Name(key)] = binding
        part.modify()
        configure(part, regions=regions)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        cdo = u.get_default_object(bp.generated_class())
        cdo.modify()
        configure(cdo, prototype_starting_armor=[items[k] for k in STARTING],
                  prototype_starting_spare_equipment=[items['HalfMantle']])
    cdo = u.get_default_object(bp.generated_class())
    assert list(cdo.get_editor_property('prototype_starting_armor')) == [items[k] for k in STARTING]
    assert list(cdo.get_editor_property('prototype_starting_spare_equipment')) == [items['HalfMantle']]
    assert str(cdo.get_editor_property('prototype_starting_weapon').get_editor_property('item_id')) == 'Spellblade.Starter'
    saved = {str(k): v for k, v in appearance(bp).get_editor_property('regions').items()}
    for key, (_, style, seam) in REGIONS.items():
        prop = saved[key].get_editor_property
        assert str(prop('part')) == 'Body' and str(prop('material_slot')) == slot(key)
        assert str(prop('required_equipment')) == ('Calista.' + style if style else 'None')
        assert tuple(map(str, prop('hide_when_all_covered'))) == seam
    if verify_icons:
        root = '/Game/Characters/Spellblade/Inventory'
        registry.scan_paths_synchronous([root], True)
        icons = {}
        for key, item in {**items, 'Starter': cdo.get_editor_property('prototype_starting_weapon')}.items():
            path = root + '/T_Calista_' + key
            texture = u.load_asset(path)
            assert texture and item.get_editor_property('icon') == texture, (key, path)
            assert str(assets.get_metadata_tag(texture, 'ProjectJ.Authoring')) == 'CalistaIcon'
            assert texture.get_editor_property('lod_group') == u.TextureGroup.TEXTUREGROUP_UI
            icons[key] = path
        report.update(icons=icons)
    report.update(items=list(items), regions=len(saved))
    return [*items.values(), bp]


_, _, before = read(mesh)
built = slot('BaseTop') in before
if not built:
    assert not verify, 'wardrobe not installed'
    registry.scan_paths_synchronous([source.rstrip('/')], True)
    base = u.load_asset(source + 'SK_CALISTA_Lingerie')
    names, outfit, skin = partition(read(mesh), read(base), lambda k: read(u.load_asset(source + 'Separated/SK_CALISTA_' + k)))
    u.log(f'OUTFIT_SURFACE {len(names)} slots, {len(outfit)} main, {len(skin)-skin.count(-1)} added')
    assert lib.build_outfit_sections(mesh, base, names, outfit, skin), 'outfit build failed'
_, _, after = read(mesh)
counts = Counter(after)
assert len(after) == 86121 and all(counts[slot(key)] > 0 for key in REGIONS)
assert counts[slot('BaseTop')] == 1998 and counts[slot('BaseBottom')] == 1352
assert ed.get_lod_count(mesh) == 4
reduced = reduce_clothing()
lods = []
for level in range(4):
    sections = ed.list_sections(mesh, level)
    names = [str(sec.get_editor_property('material_slot_name')) for sec in sections]
    missing = set(counts).difference(names)
    u.log(f'OUTFIT_LOD {level} sections={len(names)} missing={sorted(missing)}')
    # The far reduction may collapse the tiny tear duct. Every wearable,
    # foundation and transition surface must survive even the last LOD.
    optional = {'MAT_CALISTA_CARUNCLE'} if level == 3 else set()
    assert not (missing - optional), (level, missing)
    lods.append(len(names))
report.update(reused=built, faces=counts, lods=lods)
objects = [*bind_avatar(), bind_garment_motion()]
if apply:
    if not built or reduced or '-RebakeCalistaSoles' in args:
        from CalistaSoles import bake
        report["contact"] = bake(mesh)
        objects.insert(0, mesh)
    for obj in objects:
        assert assets.save_loaded_asset(obj, False), obj
report.update(saved=apply, verified=verify)
if os.environ.get('PROJECT_J_HUNT_PACK_REPORT'):
    Path(os.environ['PROJECT_J_HUNT_PACK_REPORT']).write_text(json.dumps(report, indent=2))
u.log('CALISTA_OUTFIT_OK ' + str(report))
