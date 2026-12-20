"""Spellblade longblade authoring paths. Never consulted by a running game."""

BODY_MESH = '/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader'
STYLE = '/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade'
MAPPING = '/Game/DataAssetSets/Skill_Input_Mapping_Data/Spellblade/DA_Spellblade_Mapping_Data'

SWORD = '/Game/Anim_Assets/Spellblade/Animations/Sword'
SEQUENCES = SWORD + '/Longblade/Sequences'
MONTAGES = SWORD + '/Montage/Longblade'
LONG_NAME = 'AS_Spellblade_Longblade_'
ART_NAME = 'AS_SB_'
STANCE_READY = SEQUENCES + '/Locomotion/Guard/' + LONG_NAME + 'Stance_Ready'

# Prefixes of the packages produced or read by Build-SpellbladeArts.
LONG_ATTACK = '/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_'
ART_ATTACK = '/Game/DataAssetSets/AttackDefinition/Spellblade/Arts/DA_Attack_SB_'
ART_SEQUENCE = SEQUENCES + '/DirectBody/Arts/' + ART_NAME
ART_MONTAGE = MONTAGES + '/Arts/AM_SB_'
ART_PROFILE = '/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_'


def sequence_role(path):
    """A role selects a performance. Several different packages may share it."""
    name = path.rsplit('/', 1)[-1].split('.', 1)[0]
    for prefix in (LONG_NAME, ART_NAME):
        if name.startswith(prefix) and len(name) > len(prefix):
            return name[len(prefix):]
    raise KeyError(f'Not a Spellblade sequence: {path}')


def check_track_targets(packages):
    """Check the whole batch before writing or reading flat <asset>.bin tracks."""
    targets = {}
    for path in packages:
        if (not path.startswith(SEQUENCES + '/') or any(c in path for c in ('.', '\\', ':', '//'))):
            raise ValueError(f'Expected a longblade sequence package: {path}')
        name = path.rsplit('/', 1)[-1]
        role = sequence_role(path)
        if name.startswith(ART_NAME) and path != ART_SEQUENCE + role:
            raise ValueError(f'Unexpected Arts target: {path}, expected {ART_SEQUENCE + role}')
        key = name.casefold()
        if key in targets:
            raise ValueError(f'Conflicting track {name}.bin: {targets[key]} and {path}')
        targets[key] = path
    if not targets:
        raise ValueError('No longblade sequence packages')


def check_contract(items):
    """Keep existing clips, including multi-segment and separate recovery tracks."""
    sequences = {path for path, item in items.items() if item['frames'] is not None}
    check_track_targets(sequences)
    montages = items.keys() - sequences
    if not montages:
        raise ValueError('No longblade montages')
    for owner in montages:
        parts = items[owner]['segments']
        if not owner.startswith(MONTAGES + '/') or not parts:
            raise ValueError(f'Unexpected or empty longblade montage: {owner}')
        for part in parts:
            clip = part[1]
            if clip not in sequences:
                raise ValueError(f'{owner} uses an uncaptured sequence: {clip}')
            if owner.startswith(ART_MONTAGE):
                expected = ART_SEQUENCE + owner[len(ART_MONTAGE):]
                if clip != expected:
                    raise ValueError(f'{owner} uses {clip}, expected {expected}')
    return sequences
