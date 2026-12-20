"""Configure the single visible hero mesh, post process + shot-independent secondary motion."""
from pathlib import Path
import runpy
import unreal as u

root = '/Game/Characters/Spellblade/'
load = u.load_asset
lib = u.Project_JAssetMigrationLibrary
e = u.EditorAssetLibrary
mesh = load(root + 'Meshes/SK_Spellblade_Leader')
foundation = load('/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple')
post = load(root + 'Animation/ABP_Spellblade_Body')
hair = load(root + 'Physics/PA_Spellblade_Hair')
mantle = load(root + 'Physics/PA_Spellblade_Skirt')
ed = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
assert all([mesh, foundation, post, hair, mantle])
assert 'MAT_CALISTA_CLOTHES' in str(ed.get_mesh_info(mesh))
assert mesh.skeleton != foundation.skeleton and mesh.skeleton.get_name() == 'SK_Spellblade_Character'
accessories = runpy.run_path(str(Path(__file__).with_name('CalistaMantle.py')))
accessories['release_surface_cloth'](mesh)
assert lib.prepare_calista_body(mesh, foundation, post, hair, mantle)
assert ed.get_lod_count(mesh)==4
accessories['configure_mantle'](mesh,post,mantle)
parts = [mesh.skeleton, mesh, hair, mantle, post]
for obj in parts:
    e.set_metadata_tag(obj, 'ProjectJ.CharacterSource', 'Calista UE5 01 / direct compatible body')
    assert e.save_loaded_asset(obj, False), obj
u.log('CALISTA_BODY_OK')
