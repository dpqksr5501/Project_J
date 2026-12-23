"""Refresh only the two body-specific Spellblade retarget rigs using Unreal Python.

Default is a read-only preflight. Pass -ApplyCalistaRigs to rebuild and save,
then -VerifyCalistaRigs in a new editor process. Optional -CalistaRigContract=
accepts the SHA-256 printed by preflight/apply for cross-run binding comparison.
"""
import hashlib
import json
import math
from pathlib import Path

import unreal as u


ROOT = '/Game/Characters/Spellblade/'
MESH = ROOT + 'Meshes/SK_Spellblade_Leader'
RIGS = (ROOT + 'Animation/IK_Spellblade_UE5', ROOT + 'Rigs/IK_Spellblade')
CONTENT = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_content_dir()))
LEGACY = ('phy_anchor_hair_', 'phy_cloth_hair_', 'phy_anchor_skirt_', 'deform_chest_soft_', 'bip_weapon')


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def stale_names(path):
    data = (CONTENT / (path.removeprefix('/Game/') + '.uasset')).read_bytes().lower()
    require(data and not data.startswith(b'version https://git-lfs.'), f'Unavailable package {path}')
    return [name for name in LEGACY if name.encode() in data or name.encode('utf-16-le') in data]


def bindings(controller, names):
    """Snapshot authored data only. Cached bone indices and global poses must change."""
    c = controller
    goals, offsets = {}, {}
    for goal in c.get_all_goals():
        prop = goal.get_editor_property
        name = str(prop('goal_name'))
        require(name not in goals, f'Duplicate IK goal {name}')
        goals[name] = dict(bone=str(prop('bone_name')), position=prop('position_alpha'),
                           rotation=prop('rotation_alpha'), preview=str(prop('preview_mode')),
                           expose_position=prop('expose_position'), expose_rotation=prop('expose_rotation'))
        # SetSkeletalMesh updates the rest transform while preserving this authored delta.
        offsets[name] = u.MathLibrary.make_relative_transform(prop('current_transform'), prop('initial_transform'))

    chains = []
    for chain in c.get_retarget_chains():
        key = chain.chain_name
        chains.append(dict(name=str(key), start=str(c.get_retarget_chain_start_bone(key)),
                           end=str(c.get_retarget_chain_end_bone(key)), goal=str(c.get_retarget_chain_goal(key))))
    solvers = []
    for i in range(c.get_num_solvers()):
        solver = c.get_solver_controller(i)
        require(solver, f'Missing IK solver {i}')
        solvers.append(dict(
            type=str(c.get_solver_type(i)), enabled=c.get_solver_enabled(i),
            start=str(c.get_start_bone(i)), end=str(c.get_end_bone(i)),
            settings=solver.get_solver_settings().export_text(),
            connected=sorted(name for name in goals if c.is_goal_connected_to_solver(name, i)),
            goals={str(n): solver.get_goal_settings(n).export_text() for n in c.get_goals_with_settings(i)},
            bones={str(n): solver.get_bone_settings(n).export_text() for n in c.get_bones_with_settings(i)}))
    snapshot = dict(mesh=c.get_skeletal_mesh().get_path_name(), root=str(c.get_root_motion_bone()),
                    pelvis=str(c.get_retarget_root()), excluded=[n for n in names if c.get_bone_excluded(n)],
                    chains=chains, goals=goals, solvers=solvers)
    return snapshot, offsets


def matching_transform(a, b):
    # q and -q represent the same rotation. Both are unit quaternions here.
    dot = sum(x*y for x, y in zip(a.rotation.to_tuple(), b.rotation.to_tuple()))
    return (math.dist(a.translation.to_tuple(), b.translation.to_tuple()) < .01 and
            math.dist(a.scale3d.to_tuple(), b.scale3d.to_tuple()) < .0001 and abs(abs(dot) - 1.) < .00001)


def preflight(path, controller, mesh, reference):
    require(controller.get_skeletal_mesh() == mesh, f'{path}: unexpected preview mesh')
    require(controller.is_skeletal_mesh_compatible(mesh), f'{path}: incompatible with {MESH}')
    data, offsets = bindings(controller, reference)
    used = {data['root'], data['pelvis']}
    for chain in data['chains']:
        used.update((chain['start'], chain['end']))
        require(chain['goal'] in ('', 'None') or chain['goal'] in data['goals'],
                f'{path}: missing goal for {chain["name"]}')
    for solver in data['solvers']:
        used.update((solver['start'], solver['end'], *solver['bones']))
    used.update(g['bone'] for g in data['goals'].values())
    # UE FNames compare case-insensitively. Their display spelling can be
    # inherited from another package loaded earlier in the same process.
    available = {name.casefold() for name in reference} | {'', 'none'}
    missing = {name for name in used if name.casefold() not in available}
    require(not missing, f'{path}: missing bound bones {sorted(missing)}')
    u.log(f'CALISTA_RIG {path} chains={len(data["chains"])} solvers={len(data["solvers"])} '
          f'goals={len(offsets)} stale={stale_names(path)}')
    return data, offsets


def verify(path, controller, mesh, reference, before, offsets):
    after, actual_offsets = bindings(controller, reference)
    changed = [name for name in before if after[name] != before[name]]
    require(not changed, f'{path}: authored settings changed {changed}')
    for goal, original in offsets.items():
        require(matching_transform(actual_offsets[goal], original), f'{path}: changed goal offset {goal}')
    for bone, transform in reference.items():
        require(matching_transform(controller.get_ref_pose_transform_of_bone(bone), transform),
                f'{path}: wrong component-space rest pose for {bone}')
    report = controller.validate_ik_rig(mesh)
    require(report.is_valid, f'{path}: IK errors {list(report.errors)}')
    for warning in report.warnings:
        u.log_warning(f'{path}: {warning}')


def main():
    args = u.SystemLibrary.get_command_line().split()
    apply, verify_only = '-ApplyCalistaRigs' in args, '-VerifyCalistaRigs' in args
    require(not (apply and verify_only), 'Choose apply or verify, not both')
    dirty = {p.get_name() for p in u.EditorLoadingAndSavingUtils.get_dirty_content_packages()}
    require(not dirty.intersection((*RIGS, MESH)), 'Resolve unsaved rig/mesh changes before running')
    mesh = u.load_asset(MESH)
    modifier = u.SkeletonModifier()
    require(mesh and modifier.set_skeletal_mesh(mesh), f'Cannot read {MESH}')
    reference = {str(n): modifier.get_bone_transform(n, True) for n in modifier.get_all_bone_names()}
    require('root' in reference and not any(n.lower().startswith(LEGACY) for n in reference),
            'The replacement mesh must be installed before refreshing its IK rigs')

    rigs, snapshots, offsets = {}, {}, {}
    for path in RIGS:
        rig = u.load_asset(path)
        require(rig and rig.get_path_name().split('.')[0] == path, f'Invalid or redirected IK asset {path}')
        controller = u.IKRigController.get_controller(rig)
        snapshots[path], offsets[path] = preflight(path, controller, mesh, reference)
        rigs[path] = (rig, controller)
    digest = hashlib.sha256(json.dumps(snapshots, sort_keys=True).encode()).hexdigest()
    u.log(f'CALISTA_RIG_CONTRACT {digest}')
    for arg in args:
        if arg.startswith('-CalistaRigContract='):
            require(arg.partition('=')[2].lower() == digest, 'Saved IK bindings differ from preflight')
    if not (apply or verify_only):
        return

    # Reassigning the same mesh invokes UE's Refresh Hierarchy. Keep that operation
    # confined to the two retarget rigs. The shared contact rig previews Manny.
    contact = u.load_asset('/Game/Animation_Logic/IK/IK_Player_Contact')
    post = u.load_asset(ROOT + 'Animation/ABP_Spellblade_Body')
    require(u.Project_JPlayerLocomotionLibrary.bind_direct_body_contact_ik(post, contact, mesh, False),
            'Invalid shared contact bindings. Run Verify-PlayerContact.py before refreshing retarget rigs.')
    for path, (_, controller) in rigs.items():
        if apply:
            require(controller.set_skeletal_mesh(mesh), f'{path}: refresh failed')
            for bone in snapshots[path]['excluded']:
                if not controller.get_bone_excluded(bone):
                    require(controller.set_bone_excluded(bone, True), f'{path}: lost exclusion {bone}')
        verify(path, controller, mesh, reference, snapshots[path], offsets[path])
    if apply:
        editor = u.get_editor_subsystem(u.EditorAssetSubsystem)
        for path, (rig, _) in rigs.items():
            require(editor.save_loaded_asset(rig, False), f'Could not save {path}')
    for path in RIGS:
        stale = stale_names(path)
        require(not stale, f'{path}: old hierarchy still serialized {stale}')
    u.log(f'CALISTA_RIG_OK rigs={len(rigs)} bones={len(reference)} saved={apply}')


if __name__ == '__main__':
    main()
