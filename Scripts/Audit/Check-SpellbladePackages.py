"""Locate motion owners and compare an optional -KitCheck with captured tracks.

No editor, binary reads or writes. The default checks expected package names
only. Supply --kit and --contract to inspect the bindings observed by Unreal.
"""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
CATALOG = ROOT / 'Docs/Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json'
sys.path.insert(0, str(ROOT / 'Scripts/Authoring'))
try:
    import SpellbladePackages as pkg
    from SpellbladeRoutes import MOTION, MOVES
finally:
    sys.path.pop(0)


def expected_paths(name, generated):
    """Only generated Arts have a one-to-one motion and montage naming rule."""
    row = dict(attack=(pkg.ART_ATTACK if generated else pkg.LONG_ATTACK) + name,
               profile=pkg.ART_PROFILE + name)
    if generated:
        row.update(montage=pkg.ART_MONTAGE + name, sequences=[pkg.ART_SEQUENCE + name])
    return row


def check_bindings(name, expected, row, catalog, contract):
    for field, value in expected.items():
        if row[field] != value:
            raise ValueError(f'{name} {field}: expected {value}, found {row[field]}')
    montage, clips = row['montage'], row['sequences']
    if not montage.startswith(pkg.MONTAGES + '/') or not clips or not set(clips) <= catalog.keys():
        raise ValueError(f'{name}: unknown montage or sequences: {montage}, {clips}')
    if contract is not None:
        parts = contract.get(montage, {}).get('segments', ())
        observed = list(dict.fromkeys(s[1] for s in parts))
        if observed != clips:
            raise ValueError(f'{name}: {montage} captured {observed}, kit uses {clips}')


def check(catalog, kit=None, contract=None):
    pkg.check_track_targets(catalog)
    required = set(catalog) | {pkg.BODY_MESH, pkg.STYLE, pkg.MAPPING, pkg.STANCE_READY}
    if contract is not None:
        difference = pkg.check_contract(contract) ^ catalog.keys()
        if difference:
            raise ValueError(f'Capture and provenance differ: {sorted(difference)}')
        required.update(contract)
    if kit is not None and (kit['write'] or kit.get('packages', {}).keys() != MOTION.keys()):
        raise ValueError('Supply a new -KitCheck report matching the mobility sheet')
    moves = {m.name for m in MOVES}
    required.update(pkg.LONG_ATTACK + m.source for m in MOVES)
    for name in MOTION:
        expected = expected_paths(name, name in moves)
        row = expected if kit is None else kit['packages'][name]
        if kit is not None:
            check_bindings(name, expected, row, catalog, contract)
        required.update((row['attack'], row['profile']))
        if 'montage' in row:
            required.add(row['montage'])
            required.update(row['sequences'])
    missing = [path for path in sorted(required)
               if not (ROOT / 'Content' / (path.removeprefix('/Game/') + '.uasset')).is_file()]
    if missing:
        raise ValueError(f'Missing {len(missing)} package(s): {missing[:8]}')
    return len(required)


def repeated(catalog, field):
    groups = defaultdict(list)
    for path, record in catalog.items():
        groups[record[field]].append(path)
    return {key: sorted(paths) for key, paths in groups.items() if len(paths) > 1}


def find(query, catalog, kit, contract):
    def matches(path):
        return query.casefold() in (path.casefold(), path.rsplit('/', 1)[-1].casefold())

    hits = {path for path, rec in catalog.items() if matches(path) or
            any(matches(rec[key]) for key in ('role', 'source', 'overlay') if key in rec)}
    owners = defaultdict(list)
    for path, item in (contract or {}).items():
        for clip in dict.fromkeys(seg[1] for seg in item.get('segments', ())):
            owners[clip].append(path)
            if matches(path):
                hits.add(clip)
    links = {name: row for name, row in (kit['packages'] if kit else {}).items()
             if matches(name) or hits.intersection(row['sequences'])
             or any(matches(row[k]) for k in ('attack', 'profile', 'montage'))}
    for name, row in links.items():
        print(f'Node {name}\n  {row["attack"]}\n  {row["profile"]}\n  {row["montage"]}')
        for i, clip in enumerate(row['sequences'], 1):
            print(f'  {i}. {clip}')
            hits.add(clip)
    if not hits:
        # Shared locomotion already has a source -> target catalog. Do not copy
        # it into each class or compare its raw fingerprints with bake hashes.
        library = ROOT / 'Scripts/Authoring/Data/PlayerAnimationLibrary.json'
        for entry in json.loads(library.read_text(encoding='utf-8-sig'))['entries']:
            if matches(entry['target_package']) or matches(entry['source_package']):
                print(f'Shared {entry["target_package"]}\n  Source {entry["source_package"]}')
                hits.add(entry['target_package'])
        if hits:
            return
        raise ValueError(f'No match for {query!r}. Use --kit for graph nodes, --contract for montages.')
    for path in sorted(hits):
        rec = catalog[path]
        print(f'Sequence {path}\n  {rec["source"]} [{rec["sha256"][:12]}]')
        if 'overlay' in rec:
            print('  Overlay', rec['overlay'])
        for owner in owners[path]:
            print('  Mounted by', owner)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kit', type=Path, help='Saved JSON from Build-SpellbladeArts.py -KitCheck')
    parser.add_argument('--contract', type=Path, help='Saved/CalistaStudy.json from Capture-CalistaContract.py')
    parser.add_argument('--find', help='Exact role, asset name, package or node')
    parser.add_argument('--duplicates', action='store_true', help='List review candidates without merging')
    args = parser.parse_args()

    def read(path):
        return json.loads(path.read_text(encoding='utf-8-sig'))

    catalog = read(CATALOG)
    kit = read(args.kit) if args.kit else None
    contract = read(args.contract)['items'] if args.contract else None
    count = check(catalog, kit, contract)
    print(f'{count} package paths, {len(catalog)} baked sequences, '
          f'kit: {args.kit or "not checked"}, capture: {args.contract or "not checked"}')
    if kit is not None:
        nodes = kit['packages']
        active = {clip: catalog[clip] for row in nodes.values() for clip in row['sequences']}
        sources = {record['source'] for record in active.values()}
        print(f'Combo: {len(nodes)} nodes, {len(active)} mounted sequences, '
              f'{len(sources)} primary sources, {len(repeated(active, "sha256"))} shared bake groups')
    for field in ('role', 'sha256'):
        groups = repeated(catalog, field)
        print(f'Full catalog: {len(groups)} shared {field} groups (review only)')
        if args.duplicates:
            for key, paths in sorted(groups.items()):
                print(key, *paths, sep='\n  ')
    if args.find:
        find(args.find, catalog, kit, contract)


if __name__ == '__main__':
    try:
        main()
    except (OSError, KeyError, ValueError) as exc:
        raise SystemExit(str(exc)) from exc
