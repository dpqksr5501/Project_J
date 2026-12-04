"""Report sampled weapon and forearm margins from an evaluated Spellblade pose capture."""

import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Authoring'))
from RecoveryClearance import BONES, swept_gaps


ALIASES = {'RightCtrl': 'RightAttack', 'ChargeFromChord': 'ChargeRelease'}
OVERLAP_THRESHOLD_CM = -2.0


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def measure(case, events):
    impact = max((at + duration for name, at, duration in events if name != 'Project_JComboWindow'), default=0.)
    length, handoff = case['length'], case['handoff']
    start = max(impact + .018, min(handoff, length - .22), length*.44 if handoff < 0 else -1.)
    indices = {bone: case['bone_names'].index(bone) for bone in BONES}
    samples = []
    for row in case['samples']:
        if len(row) <= 9 or not start <= row[0] <= length + .13:
            continue
        weapon = row[9][:2] if all(row[9][:2]) else None
        samples.append((row[0], {bone: row[3][index] for bone, index in indices.items()}, weapon))

    closest, windows, intervals = {}, {}, []
    for (time_a, pose_a, blade_a), (time_b, pose_b, blade_b) in zip(samples, samples[1:]):
        duration = time_b - time_a
        if not .001 < duration <= .043:
            continue
        clearances = swept_gaps(pose_a, blade_a, pose_b, blade_b, subdivisions=2)
        for (part, region), (value, portion) in clearances.items():
            pair = f'{part}/{region}'
            moment = time_a + portion*duration
            if pair not in closest or value < closest[pair][0]:
                closest[pair] = (value, moment)
            if value < OVERLAP_THRESHOLD_CM:
                timestamp = round(moment, 4)
                intervals.append([timestamp, part, region, round(value, 3)])
                windows.setdefault(pair, []).append(timestamp)
    return dict(start=start, end=length, sample_count=len(samples), intervals=sorted(set(map(tuple, intervals))),
                pairs={pair: [round(gap, 3), round(moment, 4)] for pair, (gap, moment) in closest.items()},
                windows={pair: [min(times), max(times), len(times)] for pair, times in windows.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inventory', type=Path, required=True, help='Montage inventory with the notify events')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('captures', nargs='+', type=Path)
    args = parser.parse_args()
    inventory = read(args.inventory)
    output = {}
    for path in args.captures:
        for route, case in read(path)['cases'].items():
            if 'samples' not in case:
                continue
            role = route.rsplit('-', 1)[0]
            row = inventory.get('AM_Spellblade_Longblade_' + ALIASES.get(role, role), {})
            output[route] = measure(case, row.get('events', []))
    args.output.write_text(json.dumps(output, indent=2), encoding='utf8')
    print(f'Sampled clearance in {len(output)} input cases')


if __name__ == '__main__':
    main()
