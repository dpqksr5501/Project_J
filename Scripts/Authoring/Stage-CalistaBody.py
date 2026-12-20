"""Build neutral destination packages in a scratch UE project with the licensed IdaFaber files."""
import json
from pathlib import Path
import unreal as u

local = Path(__file__).resolve().parents[2] / 'Saved'
if Path(u.Paths.project_dir()).resolve() != (local / 'CalistaStage').resolve():
    raise RuntimeError('Stage-CalistaBody must run in Saved/CalistaStage')
e = u.EditorAssetLibrary
src = '/Game/IdaFaber/Meshes/Girl/'
dst = '/Game/Characters/Spellblade/Meshes/SK_Spellblade_'
registry = u.AssetRegistryHelpers.get_asset_registry()
registry.scan_paths_synchronous(['/Game/IdaFaber', '/Game/Characters'], True)


def bind(asset, name):
    if not e.does_asset_exist(dst + name):
        assert e.rename_asset(src + asset, dst + name)
    return e.load_asset(dst + name)


def snapshot(mesh):
    mod = u.SkeletonModifier()
    assert mod.set_skeletal_mesh(mesh)
    ref = {}
    for b in mod.get_all_bone_names():
        t = mod.get_bone_transform(b, False)
        ref[str(b)] = [str(mod.get_parent_name(b)), [*t.translation.to_tuple(), *t.rotation.to_tuple()]]
    return ref


def run():
    # Load first so the rename can fix the skeleton pointer in the same transaction.
    mesh = e.load_asset(dst+'Leader' if e.does_asset_exist(dst+'Leader') else src+'SK_CALISTA_01')
    skel = bind('SKEL_UE5_F', 'Character')
    assert mesh == bind('SK_CALISTA_01', 'Leader') and mesh.skeleton == skel
    skel.set_skeleton_preview_mesh(mesh)
    if '-ApplyCalistaBind' in u.SystemLibrary.get_command_line().split():
        ref = json.loads((local / 'CalistaBind.json').read_text(encoding='utf-8'))
        mod = u.SkeletonModifier()
        assert mod.set_skeletal_mesh(mesh)
        original = {str(b): mod.get_bone_transform(b, True).translation for b in mod.get_all_bone_names()}
        assert set(original) <= set(ref)
        changes = {}
        for name, (parent, raw) in ref.items():
            t = u.Transform()
            t.translation = u.Vector(*raw[:3])
            t.rotation = u.Quat(*raw[3:])
            if name not in original:
                assert name in ('center_of_mass','interaction') and mod.add_bone(name, parent, t)
            else:
                changes[name] = t
        for name, t in changes.items():
            assert mod.set_bone_transform(name, t, True), name
        for name, pos in original.items():
            assert pos.distance(mod.get_bone_transform(name, True).translation) < .01, name
        assert mod.commit_skeleton_to_skeletal_mesh()
        filename = 'CalistaFitted.json'
    else:
        filename = 'CalistaStage.json'
    assert e.save_loaded_asset(skel, False) and e.save_loaded_asset(mesh, False)
    opt = u.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    paths = {str(a.package_name) for a in registry.get_assets_by_path('/Game/IdaFaber', True)}
    paths.update([dst + 'Character', dst + 'Leader'])
    deps = {p: [str(t) for t in registry.get_dependencies(p, opt) or [] if str(t).startswith('/Game/')]
            for p in sorted(paths)}
    info = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem).get_mesh_info(mesh)
    report = {'ref': snapshot(mesh), 'deps': deps, 'lod': str(info)}
    (local / filename).write_text(json.dumps(report, indent=1), encoding='utf-8')
    u.log('CALISTA_STAGE_OK ' + filename)


run()
