"""Stage only missing, local UE5 wardrobe sources after the main body was installed.

Ordinary Python, from repository root. No vendor package is downloaded, replaced,
checked in, or deleted. The manifest is a receipt for later reference checks.
"""
from argparse import ArgumentParser
from hashlib import sha256
from time import time_ns
import json
from pathlib import Path
import re
from zipfile import ZipFile

from CalistaOutfit import PARTS


def plan(archive, root):
    folder = 'Content/IdaFaber/Meshes/Girl/'
    wanted = {folder + 'SK_CALISTA_Lingerie.uasset', folder + 'Separated/SK_CALISTA_BODY_PART_03.uasset'}
    wanted.update(folder + 'Separated/SK_CALISTA_' + name + '.uasset'
                  for parts in PARTS.values() for name in parts)
    pending = list(wanted)
    while pending:
        entry = pending.pop()
        if (not re.fullmatch(r'Content/IdaFaber/[A-Za-z0-9_/]+\.uasset', entry) or
                (root / entry).resolve() != root / entry or archive.getinfo(entry).file_size > 128*1024**2):
            raise ValueError(f'Unexpected archive entry {entry}')
        if (root / entry).exists():
            continue
        for path in set(re.findall(rb'/Game/IdaFaber/[A-Za-z_0-9/]+', archive.read(entry))):
            other = 'Content/' + path[6:].decode() + '.uasset'
            if other in archive.NameToInfo and other not in wanted:
                wanted.add(other)
                pending.append(other)
    return {k: sha256(archive.read(k)).hexdigest() for k in sorted(wanted) if not (root / k).exists()}


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--stage', action='store_true')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    if not (root / 'Project_J.uproject').is_file():
        raise ValueError('Project_J root required')
    with ZipFile(args.archive) as archive:
        hashes = plan(archive, root)
        print('Missing wardrobe dependencies', len(hashes))
        if not hashes or not args.stage:
            return
        receipt = root / 'Saved' / f'CalistaWardrobeStage-{time_ns()}.json'
        print('Staging receipt', receipt)
        receipt.parent.mkdir(exist_ok=True)
        with receipt.open('x', encoding='utf-8') as manifest:
            json.dump(hashes, manifest, indent=2)
        for entry, digest in hashes.items():
            path = root / entry
            path.parent.mkdir(exist_ok=True, parents=True)
            with path.open('xb') as target:
                target.write(archive.read(entry))
            if sha256(path.read_bytes()).hexdigest() != digest:
                raise IOError(f'Stage verification failed for {entry}')


if __name__ == '__main__':
    main()
