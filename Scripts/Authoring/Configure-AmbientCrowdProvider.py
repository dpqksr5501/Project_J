"""Create the 5.9 ambient NPC GPU BlendSpace provider and assign it to the resident BP."""
import unreal as u

folder = '/Game/NPCs/Animation'
path = folder + '/ATP_NPC_Ambient'
visual_folder = '/Game/NPCs/Crowd'
npc_path = '/Game/NPCs/BP_NPC_Test'
blend_path = '/Game/Characters/Mannequins/Anims/Unarmed/BS_Idle_Walk_Run'
mesh_path = '/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple'
assets = u.EditorAssetLibrary
blend = assets.load_asset(blend_path)
mesh = assets.load_asset(mesh_path)
npc_class = assets.load_blueprint_class(npc_path)
base = u.get_default_object(npc_class)
assert blend and mesh and base
assert assets.get_path_name_for_loaded_asset(base.get_editor_property('mesh').get_skeletal_mesh_asset()).startswith(mesh_path)
visual_path = visual_folder + '/SKM_NPC_Ambient'
visual = assets.load_asset(visual_path) if assets.does_asset_exist(visual_path) else assets.duplicate_asset(mesh_path, visual_path)
assert visual and visual.get_editor_property('skeleton') == mesh.get_editor_property('skeleton')
# Collision belongs to the original actor. The 5.9 GPU animation bounds path
# can crash when the separate instanced mesh inherits its Physics Asset.
visual.set_editor_property('physics_asset', None)
utility = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
for lod in range(utility.get_lod_count(visual)):
    build = utility.get_lod_build_settings(visual, lod)
    if not build.get_editor_property('optimize_for_instancing'):
        build.set_editor_property('optimize_for_instancing', True)
        utility.set_lod_build_settings(visual, lod, build)
usage_flags = [next(getattr(u.MaterialUsage, name) for name in vars(u.MaterialUsage)
                    if name.replace('_', '').endswith(flag)) for flag in ('INSTANCEDSKINNEDMESH', 'NANITE')]
materials = list(visual.get_editor_property('materials'))
source_materials = list(mesh.get_editor_property('materials'))
assert len(materials) == len(source_materials)
expected_materials = []
for material, original in zip(materials, source_materials):
    source = original.get_editor_property('material_interface')
    assert isinstance(source, u.MaterialInstanceConstant)
    destination = visual_folder + '/MI_Crowd_' + source.get_name()
    instance = assets.load_asset(destination) if assets.does_asset_exist(destination) else assets.duplicate_loaded_asset(source, destination)
    assert instance
    for usage in usage_flags:
        u.MaterialEditingLibrary.set_material_usage_override(instance, usage, True, True)
        assert u.MaterialEditingLibrary.has_material_usage_override(instance, usage)
    assert assets.save_loaded_asset(instance, False)
    material.set_editor_property('material_interface', instance)
    expected_materials.append(instance)
visual.set_editor_property('materials', materials)
nanite = visual.get_editor_property('nanite_settings')
nanite.set_editor_property('enabled', True)
visual.set_editor_property('nanite_settings', nanite)
assert [item.get_editor_property('material_interface') for item in visual.get_editor_property('materials')] == expected_materials
assert assets.save_loaded_asset(visual, False)
provider = assets.load_asset(path) if assets.does_asset_exist(path) else None
if provider is None:
    provider = u.AssetToolsHelpers.get_asset_tools().create_asset(
        'ATP_NPC_Ambient', folder, u.AnimSequenceTransformProviderData, None)
    assert provider
    source_samples = blend.get_editor_property('sample_data')
    unique = list(dict.fromkeys(sample.get_editor_property('animation') for sample in source_samples))
    assert len(unique) > 1 and all(unique)
    items = []
    for sequence in unique:
        item = u.AnimSequenceTransformProviderSequence()
        item.set_editor_property('sequence', sequence)
        items.append(item)
    space = u.AnimSequenceTransformProviderBlendSpace()
    space.set_editor_property('blend_space', blend)
    provider.set_editor_property('skinned_asset', visual)
    provider.set_editor_property('layers', [u.AnimSequenceTransformProviderLayer()])
    provider.set_editor_property('sequences', items)
    provider.set_editor_property('blend_spaces', [space])
    provider.set_editor_property('enable_blend_tracking', True)
    assert assets.save_loaded_asset(provider, False)

if provider.get_skinned_asset() != visual:
    provider.set_editor_property('skinned_asset', visual)
if provider.get_bounds_quality() != u.AnimSequenceBoundsQuality.CONSERVATIVE:
    provider.set_editor_property('bounds_quality', u.AnimSequenceBoundsQuality.CONSERVATIVE)
assert assets.save_loaded_asset(provider, False)
assert visual.get_editor_property('physics_asset') is None
assert provider.get_skinned_asset() == visual
assert len(provider.get_blend_spaces()) == 1 and provider.get_blend_spaces()[0].get_editor_property('blend_space') == blend
if base.get_editor_property('ambient_crowd_provider') != provider:
    base.set_editor_property('ambient_crowd_provider', provider)
    assert base.get_editor_property('ambient_crowd_provider') == provider
    assert assets.save_asset(npc_path, False)
u.log('Ambient crowd provider linked to ' + npc_path)
