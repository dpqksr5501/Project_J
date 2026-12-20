"""Check the current 200-avatar Spellblade fixture or an explicit historical capture."""
import argparse
import csv
from pathlib import Path


BODY = '/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader.SK_Spellblade_Leader'
ARCHIVED_PARTS = frozenset(('Lower', 'Sho', 'Hel', 'Upper', 'Head', 'Cloak', 'Foot', 'Hand', 'Inner'))


def validate(path, *, require_production_mesh=True, topology='SingleBody'):
    if topology not in ('SingleBody', 'Modular'):
        raise ValueError(f'{path}: unexpected fixture topology {topology!r}')
    archived = topology == 'Modular'
    owners, parts = {}, {}
    with path.open(encoding='utf-8-sig', newline='') as stream:
        for row in csv.DictReader(stream):
            actor, component = row['actor'], row['component']
            if row['main_retarget_nodes'] != '0' or row['post_retarget_nodes'] != '0':
                raise ValueError(f'{path}: runtime retarget node on {actor}/{component}')
            if component == 'Body' or (component != 'CharacterMesh0' and row['asset'] == BODY):
                raise ValueError(f'{path}: unexpected second body on {actor}')
            if component == 'CharacterMesh0':
                if (actor in owners or row['modular'] != '0' or row['leader'] != 'None'
                        or row['hidden_in_game'] != '0' or not row['asset'] or row['asset'] == 'None'
                        or (require_production_mesh and row['asset'] != BODY)
                        or (not archived and (row['cloth_metadata_all_lod'] != '0' or
                                              int(row['render_lod_count']) != 4 or
                                              row['own_physics_asset'] in ('', 'None')))
                        or not row['main_class'].endswith('.ABP_Player_Master_C')
                        or not row['post_class'].endswith('.ABP_Spellblade_Body_C')):
                    raise ValueError(f'{path}: incorrect or duplicate visible body on {actor}')
                owners[actor] = row
            elif row['modular'] == '1':
                slots = parts.setdefault(actor, set())
                if (not archived or component in slots or component not in ARCHIVED_PARTS or row['leader'] != 'CharacterMesh0'
                        or not row['asset'] or row['asset'] == 'None'):
                    raise ValueError(f'{path}: unexpected part or pose source on {actor}/{component}')
                slots.add(component)
    if set(owners) != {str(i) for i in range(200)} or (archived and owners.keys() != parts.keys()):
        raise ValueError(f'{path}: body and equipment actor IDs do not match the fixture')
    for actor, slots in parts.items():
        if slots != ARCHIVED_PARTS:
            raise ValueError(f'{path}: missing equipment on {actor}: {sorted(ARCHIVED_PARTS - slots)}')
    return list(owners.values()), sum(map(len, parts.values()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('routes', type=Path)
    parser.add_argument('--archived-modular', action='store_true', help='Read a historical nine-part fixture.')
    args = parser.parse_args()
    validate(args.routes, topology='Modular' if args.archived_modular else 'SingleBody')
