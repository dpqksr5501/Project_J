"""UE editor-only authoring for the Dark Knight surface and the Assassin hem.
Run with -run=pythonscript. Only -SavePlayerCapes writes packages.
Use -AssassinOnly or -GreatswordOnly when rebuilding a single outfit.
"""
import json
import unreal as u


def greatsword():
    def vec(horizontal, vertical):
        return dict(x=horizontal, y=horizontal, z=vertical)

    # Bound the inertia transferred from the reference bone. Leave each asset's
    # collision mode, iteration budget, solver substeps and physical LOD intact.
    changes = dict(
        LinearVelocityScale=vec(.62, .46), AngularVelocityScale=.28,
        bEnableLinearAccelerationClamping=True, MaxLinearAcceleration=vec(4300, 3600),
        bEnableAngularAccelerationClamping=True, MaxAngularAcceleration=32.,
        bEnableLinearVelocityClamping=True, MaxLinearVelocity=vec(620, 430),
        bEnableAngularVelocityClamping=True, MaxAngularVelocity=3.5,
        FictitiousAngularScale=.15, DampingCoefficient=.045,
        AnimDriveStiffness=dict(low=.055, high=.055), AnimDriveDamping=dict(low=.16, high=.16))
    meshes = []
    for path in ['/Game/Developers/LocalDarkKnight/SK_DarkKnight_Mantle',
                 '/Game/Characters/LocalDarkKnight/SK_DK_Mantle_Remote']:
        mesh = u.load_asset(path)
        cloth, = mesh.get_editor_property('mesh_clothing_assets')
        config = cloth.get_editor_property('cloth_configs')['ChaosClothConfig']
        assert config.get_outer() == cloth
        mesh.modify()
        cloth.modify()
        config.modify()
        set_props = u.ToolsetLibrary.set_object_properties
        flags = {k: v for k, v in changes.items() if k.startswith('bEnable')}
        assert set_props(config, json.dumps(flags))
        assert set_props(config, json.dumps(changes))
        actual = json.loads(u.ToolsetLibrary.get_object_properties(config, list(changes)))
        assert all(actual[k] for k in flags) and actual['MaxAngularVelocity'] == 3.5
        # Bind-space cm. Follow the back above the waist and release the lower panel.
        assert u.Project_JPlayerLocomotionLibrary.limit_cape_travel(mesh, 105., 30., 4., 37.), path
        meshes.append(mesh)
    return meshes


def assassin():
    path = '/Game/Characters/Assassin/'
    mesh = u.load_asset(path + 'Meshes/SK_Assassin_Leader')
    post = u.load_asset(path + 'Animation/ABP_Assassin_Body')
    hair = u.load_asset(path + 'Physics/PA_Assassin_Hair')
    cape = u.load_asset(path + 'Physics/PA_Assassin_Cape')
    lib = u.Project_JAssetMigrationLibrary
    vertices, indices, faces = lib.read_outfit_surface(mesh)
    cloth = {indices[i*3+j] for i, k in enumerate(faces) if str(k) == 'Cloth_11' for j in range(3)}
    assert cloth and not any(indices[i*3+j] in cloth for i, k in enumerate(faces)
                             if str(k) != 'Cloth_11' for j in range(3))
    sw = u.SkinWeightModifier()
    assert sw.set_skeletal_mesh(mesh) and len(vertices) == sw.get_num_vertices()
    points = [(90., 'pelvis'), (103., 'spine_01'), (111., 'spine_02'),
              (118., 'spine_03'), (127., 'spine_04'), (139., 'spine_05')]

    def clamp(x):
        return max(0., min(1., x))

    def influence(v):
        # Crossfade waist skinning into three weighted hem strands in bind space.
        free = clamp((94. - v.z) / 23.)
        weights = {}
        for (a, n), (b, m) in zip(points, points[1:]):
            if v.z <= b:
                t = clamp((v.z-a)/(b-a))
                weights[n] = (1-t)*(1-free)
                weights[m] = t*(1-free)
                break
        col = clamp(.5 + v.x/38.)*2
        row = 4 + clamp((82. - v.z)/36.)*2
        for j, side in enumerate('rcl'):
            for k in (4, 5, 6):
                weights[f'cape_{side}_{k:02}'] = free*max(0, 1-abs(j-col))*max(0, 1-abs(k-row))
        return {n: w for n, w in weights.items() if w > 1.e-5}

    # Keep the authored shoulder attachment. No other material shares these vertices.
    for i in cloth:
        if vertices[i].z < 139.:
            assert sw.set_vertex_weights(i, influence(vertices[i]), True)
    assert sw.commit_weights_to_skeletal_mesh()
    hairbones = [f'Hair{i}_{s}' for s in 'lr' for i in (1, 2, 3)]
    hem = [f'cape_{s}_{i:02}' for s in 'rcl' for i in (4, 5, 6)]
    foundation = u.load_asset('/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple')
    assert lib.prepare_full_cape_body(mesh, foundation, post, hair, cape, hairbones, hem)

    def audit():
        inspect = u.Project_JPlayerLocomotionLibrary.inspect_secondary_motion_asset
        result = json.loads(inspect(post, mesh, ['pelvis','spine_05','hand_r','hand_l','head','foot_l','foot_r']))
        assert result['accessory_only_proof'] and result['compiled_rigid_nodes'] == 2
        item, = [x for x in result['rigid_nodes'] if x['physics_asset'] == cape.get_path_name()]
        assert item['uses_garment_visibility'] and not item['world_geometry']
        return item

    node = u.load_object(None, audit()['node'])
    cfg = node.get_editor_property('node')
    post.modify()
    node.modify()
    cfg.set_editor_property('component_linear_vel_scale', u.Vector(.68, .68, .12))
    cfg.set_editor_property('component_linear_acc_scale', u.Vector(.04, .04, .02))
    cfg.set_editor_property('component_applied_linear_acc_clamp', u.Vector(520., 520., 240.))
    cfg.set_editor_property('simulation_space', u.SimulationSpace.BASE_BONE_SPACE)
    bone = cfg.get_editor_property('base_bone_ref')
    bone.set_editor_property('bone_name', 'pelvis')
    cfg.set_editor_property('base_bone_ref', bone)
    node.set_editor_property('node', cfg)
    u.BlueprintEditorLibrary.compile_blueprint(post)
    assert {b['bone'] for b in audit()['dynamic_bones']} == set(hem)
    return [mesh, cape, post]


options = u.SystemLibrary.get_command_line().split()
assert not {'-AssassinOnly', '-GreatswordOnly'} <= set(options)
assets = []
if '-AssassinOnly' not in options:
    assets.extend(greatsword())
if '-GreatswordOnly' not in options:
    assets.extend(assassin())
if '-SavePlayerCapes' in options:
    for asset in assets:
        assert u.EditorAssetLibrary.save_loaded_asset(asset, False), asset
