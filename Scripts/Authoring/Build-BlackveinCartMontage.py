"""Create the Minotaur's cart-release kick from the installed Fab animation."""

from pathlib import Path
import runpy

import unreal as u


def main():
    folder = '/Game/Maps/BlackveinMine/Minotaur'
    name = 'AM_MineMinotaur_CartRelease'
    sequence = u.load_asset('/Game/minotaur1/Animation/anim_minotaur1_attack4_kick')
    assert isinstance(sequence, u.AnimSequence)
    scope_type = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'World/Starter-OwnedSave.py'))['OwnedSaveScope']
    scope = scope_type()
    path = f'{folder}/{name}'
    if u.EditorAssetLibrary.does_asset_exist(path):
        montage = u.load_asset(path)
        assert u.EditorAssetLibrary.get_metadata_tag(montage, 'ProjectJ.Authoring') == 'Blackvein.CartRelease.v1'
    else:
        factory = u.AnimMontageFactory()
        factory.set_editor_property('source_animation', sequence)
        factory.set_editor_property('target_skeleton', sequence.get_editor_property('skeleton'))
        montage = scope.own(u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.AnimMontage, factory))
        u.EditorAssetLibrary.set_metadata_tag(montage, 'ProjectJ.Authoring', 'Blackvein.CartRelease.v1')
        for field, seconds in (('blend_in', .18), ('blend_out', .25)):
            blend = montage.get_editor_property(field)
            blend.set_editor_property('blend_time', seconds)
            montage.set_editor_property(field, blend)
        scope.save()
    assert isinstance(montage, u.AnimMontage) and montage.get_play_length() > 0
    u.log(f'BLACKVEIN_CART_MONTAGE_READY {montage.get_path_name()} duration={montage.get_play_length():.3f}')


if __name__ == '__main__':
    main()
