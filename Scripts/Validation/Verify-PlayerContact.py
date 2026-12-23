"""Read saved BP defaults, rig routes and postprocesses in a fresh UE Python commandlet."""
import unreal as u


def path(obj):
    return obj.get_path_name().split('.')[0] if obj else None


master = u.EditorAssetLibrary.load_blueprint_class('/Game/Character_BPs/BP_Player_Master')
shared = u.load_asset('/Game/Animation_Logic/IK/IK_Player_Contact')
assert path(shared) == '/Game/Animation_Logic/IK/IK_Player_Contact'
controller = u.IKRigController.get_controller(shared)
assert path(controller.get_skeletal_mesh()) == '/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple'
registry = u.AssetRegistryHelpers.get_asset_registry()
hard = u.AssetRegistryDependencyOptions(include_hard_package_references=True,
                                        include_soft_package_references=False)
for folder, job in [('GreatSword', 'Greatsword'), ('Spellblade', 'Spellblade'), ('Assassin', 'Assassin')]:
    cls = u.EditorAssetLibrary.load_blueprint_class('/Game/Character_BPs/' + folder + '/BP_' + job)
    pawn = u.get_default_object(cls)
    assert u.SystemLibrary.is_valid_class(cls) and u.MathLibrary.class_is_child_of(cls, master)
    body = pawn.get_editor_property('mesh')
    mesh = body.get_skeletal_mesh_asset()
    assert path(body.get_editor_property('anim_class')) == '/Game/Animation_Logic/ABPs/ABP_Player_Master'
    bones = u.SkeletonModifier()
    assert bones.set_skeletal_mesh(mesh)
    names = set(map(str, bones.get_all_bone_names()))
    for side in 'lr':
        for finger in ('index', 'middle', 'ring', 'pinky', 'thumb'):
            for joint in (1, 2, 3):
                assert f'{finger}_{joint:02}_{side}' in names, (job, finger, joint, side)
    post = mesh.get_editor_property('post_process_anim_blueprint')
    if job == 'Greatsword':
        # This outfit plays its authored two-handed animation directly.
        assert not post and mesh.find_socket('HandGrip_R') and mesh.find_socket('HandGrip_L')
    else:
        assert path(post) == f'/Game/Characters/{job}/Animation/ABP_{job}_Body'
        # Loading can follow redirectors. Require the on-disk graph to reference the shared asset directly.
        assert path(shared) in set(map(str, registry.get_dependencies(path(post), hard))), job
        assert controller.is_skeletal_mesh_compatible(mesh) and controller.validate_ik_rig(mesh).is_valid
        assert u.Project_JPlayerLocomotionLibrary.bind_direct_body_contact_ik(
            u.load_asset(path(post)), shared, mesh, False), job
        profile = u.get_default_object(post).get_editor_property('hand_grip_profile')
        if job == 'Spellblade':
            assert path(profile) == '/Game/Characters/Spellblade/Profiles/DA_HGP_Spellblade_UE5'
            assert mesh.find_socket('PalmGrip_R') and mesh.find_socket('PalmGrip_L')
        else:
            assert not profile, 'Unarmed Assassin must not inherit Calista grip calibration'
    u.log(f'{job} {path(mesh)} bones={len(names)} post={path(post)}')
