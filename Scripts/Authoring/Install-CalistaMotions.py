"""Install local poses on existing sequence identities. Never edits the combo graph or montages."""
from array import array
import hashlib
import json
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    import SpellbladePackages as packages
finally:
    sys.path.pop(0)

saved = Path(u.Paths.project_saved_dir()).resolve()
root = saved / 'CalistaTracks'
assets = u.EditorAssetLibrary
lib = u.Project_JAssetMigrationLibrary
anim = u.AnimationLibrary
args = u.SystemLibrary.get_command_line().split()
tag = 'ProjectJMotionSource'


def run():
    data = json.loads((root/'index.json').read_text(encoding='utf-8'))
    contract = json.loads((saved/'CalistaStudy.json').read_text(encoding='utf-8'))['items']
    assert sys.byteorder == 'little'
    if packages.check_contract(contract) != data['clips'].keys():
        raise ValueError('Baked clip packages differ from captured longblade contract')
    meshes = [u.load_asset(packages.BODY_MESH),
              u.load_asset('/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple')]
    assert 'MAT_CALISTA_CLOTHES' in str(u.get_editor_subsystem(u.SkeletalMeshEditorSubsystem).get_mesh_info(meshes[0]))
    assert not (u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world())
    for path in data['clips']:
        filename = root/(path.rsplit('/',1)[1]+'.bin')
        assert filename.stat().st_size == contract[path]['frames']*len(data['names'])*28, path
    changed = 0
    for path, spec in sorted(data['clips'].items(), key=lambda x:not x[1]['carry']):
        seq = u.load_asset(path)
        if not seq or seq.get_path_name().split('.', 1)[0] != path:
            raise ValueError(f'Missing or redirected motion target: {path}')
        name = seq.get_name()
        preview, = [m for m in meshes if m.skeleton == seq.get_skeleton()]
        assert contract[path]['frames'] == seq.get_editor_property('number_of_sampled_keys')
        assert abs(contract[path]['length']-seq.get_play_length()) < .0001
        assert not anim.get_animation_notify_events(seq), 'Sequence owns notifies: ' + path
        raw = (root/(name+'.bin')).read_bytes()
        sources = [spec[k].rsplit('/',1)[-1] for k in ('source','overlay') if k in spec]
        stamp = 'Combat Master Bundle (UE5) / '+' + '.join(sources)
        checksum = hashlib.sha256(raw).hexdigest()
        provenance = {tag:stamp, 'ProjectJMotionBake':checksum, 'ProjectJMotionRole':spec['role']}
        reauthor = '-ReinstallCalista' in args or any(
            assets.get_metadata_tag(seq,k) != v for k,v in provenance.items())
        legacy = 'ProjectJ.SpellbladeAttackArmRefit'
        if not reauthor and not assets.get_metadata_tag(seq,legacy):
            continue
        if reauthor:
            if not lib.replace_motion_tracks(seq,preview,data['names'],array('f',raw).tolist()):
                raise RuntimeError('Track replacement failed for ' + name)
            if spec['carry']:
                for key in ('LeftHandCarryIK','LeftHandCarryAuthoredRotation'):
                    anim.add_curve(seq,key,u.RawCurveTrackTypes.RCT_FLOAT,False)
                    anim.add_float_curve_keys(seq,key,[0.,seq.get_play_length()],[1.,1.])
            for key, value in provenance.items():
                assets.set_metadata_tag(seq,key,value)
        if assets.get_metadata_tag(seq,legacy):
            assets.remove_metadata_tag(seq,legacy)
        assert assets.save_loaded_asset(seq,False),path
        changed += 1
        if changed%20==0:
            u.log('CALISTA_TRACKS '+str(changed))
    if changed:
        assert assets.save_loaded_asset(meshes[0].skeleton, only_if_is_dirty=True)
    u.log(f'CALISTA_MOTION_OK {changed} updated / {len(data["clips"])} sequences')


run()
