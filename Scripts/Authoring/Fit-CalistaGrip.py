"""Calibrate primary attachment, contact and sheathed sockets on the integrated body."""
from pathlib import Path
import json
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from CalistaGrip import MOUNT, STOW, PRIMARY, SUPPORT
sys.path.pop(0)

base = '/Game/Characters/Spellblade/'
body = u.load_asset(base + 'Meshes/SK_Spellblade_Leader')
post = u.load_asset(base + 'Animation/ABP_Spellblade_Body')
assets = u.EditorAssetLibrary
lib = u.Project_JAssetMigrationLibrary
ed = u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem)
zero = ((0., 0., 0.), (0., 0., 0., 1.))
sockets = {
    'PalmGrip_R': ('hand_r', PRIMARY),
    'PalmGrip_L': ('hand_l', SUPPORT),
    'WeaponSource_Longblade': ('hand_r', MOUNT),
    'weapon_stow_r': ('spine_05', STOW),
    'ContactGoal_R': ('ik_hand_r', zero),
    'ContactGoal_L': ('ik_hand_l', zero),
    'HandGrip_R': ('hand_r', PRIMARY),
    'HandGrip_L': ('hand_l', SUPPORT),
    'foot_l_Socket': ('foot_l', ((0.,0.,0.), (.5,.5,.5,.5))),
    'foot_r_Socket': ('foot_r', ((0.,0.,0.), (.5,-.5,-.5,.5))),
}
assert 'MAT_CALISTA_CLOTHES' in str(ed.get_mesh_info(body))
# The comparison and loadout-swap fixtures also put the mannequin's
# greatsword on this avatar. Retain those two bone-local mounts without
# modifying the shared skeleton or linking the comparison item at runtime.
reference = u.load_asset('/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple')
profile = u.load_asset('/Game/DataAssetSets/Presentation/Greatsword/DA_Greatsword_Presentation')
for field, bone in (('drawn_socket_name', 'hand_r'), ('sheathed_socket_name', 'spine_05')):
    name = str(profile.get_editor_property(field))
    source = reference.find_socket(name)
    assert name not in sockets and source and str(source.get_editor_property('bone_name')) == bone, name
    pos = source.get_editor_property('relative_location')
    rot = source.get_editor_property('relative_rotation').quaternion()
    sockets[name] = (bone, ((pos.x, pos.y, pos.z), (rot.x, rot.y, rot.z, rot.w)))

for name, (bone, (p, q)) in sockets.items():
    t = u.Transform()
    t.translation, t.rotation = u.Vector(*p), u.Quat(*q)
    socket = body.find_socket(name)
    if not socket:
        assert lib.add_mesh_socket(body, name, bone, t), name
    else:
        assert socket.get_outer() == body
        if str(socket.get_editor_property('bone_name')) != bone:
            assert name == 'weapon_stow_r' and str(socket.get_editor_property('bone_name')) == 'spine_04'
            ed.set_socket_bone(body, name, bone)
            socket = body.find_socket(name)
            assert str(socket.get_editor_property('bone_name')) == bone
        socket.set_editor_property('relative_location',t.translation)
        socket.set_editor_property('relative_rotation',t.rotation.rotator())
assert assets.save_loaded_asset(body, False)
summary = u.Project_JPlayerLocomotionLibrary.inspect_secondary_motion_asset(
    post, body, ['root','pelvis','spine_05','head','hand_r','hand_l','foot_l','foot_r','ik_hand_gun'])
(Path(u.Paths.project_saved_dir()).resolve()/'CalistaSecondary.json').write_text(summary, encoding='utf-8')
u.log('CALISTA_BODY_SOCKETS ' + str(len(sockets)))
