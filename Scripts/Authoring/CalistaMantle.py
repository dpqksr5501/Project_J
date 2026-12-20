"""Reuse the budgeted hair and mantle solvers on Calista's single visible mesh."""
import json
import unreal as u


def configure_mantle(mesh, post, mantle):
    lib = u.Project_JPlayerLocomotionLibrary
    checked = ['root','pelvis','spine_05','head','hand_r','hand_l','foot_l','foot_r','ik_hand_gun']
    # When rebuilding over an equipped BP, its two-slot defaults outlive
    # the mesh. Bind only the actual mantle until the outfit is partitioned.
    names = {str(m.get_editor_property('material_slot_name')) for m in mesh.get_editor_property('materials')}
    right, left = 'MAT_CALISTA_CLOTHES_sim', 'MAT_CALISTA_CLOAK_L'
    assert right in names
    if left not in names:
        defaults = u.get_default_object(post.generated_class())
        defaults.modify()
        defaults.set_editor_property('garment_motion_slots', [right])
    audit = json.loads(lib.inspect_secondary_motion_asset(post, mesh, checked))
    assert audit['accessory_only_proof'] and audit['compiled_rigid_nodes'] == 2
    target, = [n for n in audit['rigid_nodes'] if n['physics_asset'] == mantle.get_path_name()]
    node = u.load_object(None, target['node'])
    config = node.get_editor_property('node')
    owner = config.get_editor_property('override_physics_asset')
    assert owner == mantle
    # Local drag follows horizontal velocity. Bound it during long dashes,
    # direction reversal and server correction. Vertical movement is milder.
    node.modify()
    post.modify()
    for key, value in [('component_linear_vel_scale', (2.05,2.05,.18)),
                       ('component_linear_acc_scale', (.12,.12,.045)),
                       ('component_applied_linear_acc_clamp', (1480,1480,390))]:
        config.set_editor_property(key, u.Vector(*value))
    node.set_editor_property('node',config)
    u.BlueprintEditorLibrary.compile_blueprint(post)
    u.log('CALISTA_MANTLE_OK')


def release_surface_cloth(mesh):
    # The supplier's surface simulation is on the same mantle as the body
    # solver. It only binds the highest LOD and is outside the follower budget.
    subsystem = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
    active = list(mesh.get_editor_property('mesh_clothing_assets'))
    if active:
        cloth, = active
        assert cloth.get_name() == 'SK_CALISTA_01_Clothing_0'
        sections = [s for i in range(subsystem.get_lod_count(mesh)) for s in subsystem.list_sections(mesh,i)
                    if str(s.get_editor_property('clothing_asset_name')) not in ('None','')]
        assert sections and all(str(s.get_editor_property('material_slot_name')) == 'MAT_CALISTA_CLOTHES_sim'
                                for s in sections), sections
        error = subsystem.remove_clothing_data(mesh, cloth.get_name())
        assert not mesh.get_editor_property('mesh_clothing_assets'), error
    assert not any(mesh.is_section_using_cloth(i,True) for i in range(subsystem.get_num_sections(mesh,0)))
    u.log('CALISTA_SURFACE_CLOTH_OK')
