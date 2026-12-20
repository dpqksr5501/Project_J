"""Move live montages to their real, rigid contact socket. Keep original hit windows."""
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    import SpellbladePackages as packages
finally:
    sys.path.pop(0)

assets = u.EditorAssetLibrary
g = lambda x,k:x.get_editor_property(k)


def blade_tip():
    # Measure the new tip in the same primary contact frame the combat system uses.
    weapon = u.load_asset('/Game/Weapons/Spellblade/SK_Spellblade_longblade')
    grip = weapon.find_socket('WeaponGrip_R_Aligned')
    tip = weapon.find_socket('WeaponGroundProbe_Tip')
    assert g(grip,'bone_name') == g(tip,'bone_name')
    point = u.MathLibrary.inverse_transform_location(
        u.Transform(location=g(grip,'relative_location'), rotation=g(grip,'relative_rotation')),
        g(tip,'relative_location'))
    return point


def longblade_sources():
    root = packages.LONG_ATTACK.rsplit('/', 1)[0]
    for package in sorted(assets.list_assets(root, recursive=False)):
        if package.startswith(packages.LONG_ATTACK):
            yield u.load_asset(package)


def update():
    reg = u.AssetRegistryHelpers.get_asset_registry()
    reg.wait_for_completion()
    style = u.load_asset(packages.STYLE)
    attacks = {g(n, 'attack_definition') for n in g(g(style, 'combo_definition'), 'nodes')}
    attacks.update(g(style, 'additional_attacks'))
    attacks.update(longblade_sources())
    attacks.discard(None)
    point = blade_tip()
    for attack in sorted(attacks, key=lambda item: item.get_path_name()):
        spec = g(attack,'hit_spec')
        if g(spec,'use_canonical_blade_tip_offset'):
            if point.distance(g(spec,'canonical_blade_tip_offset')) > .001:
                attack.modify()
                spec.set_editor_property('canonical_blade_tip_offset',point)
                attack.set_editor_property('hit_spec',spec)
                assert assets.save_loaded_asset(attack, False)
    changed = 0
    for asset in reg.get_assets_by_path(packages.MONTAGES,True):
        if str(asset.asset_class_path.asset_name) != 'AnimMontage':
            continue
        montage = asset.get_asset()
        dirty = False
        for nt in u.AnimationLibrary.get_animation_notify_events(montage):
            state = g(nt,'notify_state_class')
            if not isinstance(state,u.Project_JAnimNotifyState_MeleeHit):
                continue
            before = str(g(state,'socket_name'))
            if before in ('weapon_motion_r','WeaponSource_Longblade'):
                after = 'PalmGrip_R'
            elif before == 'ball_l' and montage.get_name().endswith('_Kick'):
                # The licensed kick extends the right leg. The left is planted.
                after = 'ball_r'
            elif before in ('ball_r','foot_r','lowerarm_r'):
                continue
            else:
                assert before in ('PalmGrip_R','WeaponSource_Longblade'),(montage,before)
                continue
            montage.modify()
            state.set_editor_property('socket_name',after)
            dirty = True
        if dirty:
            assert assets.save_loaded_asset(montage,False)
            changed += 1
    u.log('CALISTA_NOTIFY_OK ' + str(changed))


if __name__ == '__main__':
    update()
