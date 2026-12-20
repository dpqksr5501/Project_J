"""Compare root-relative hand translation warnings in three fixed-rate PIE runs.

python Scripts/Validation/Compare-CalistaLocomotion.py [30.json 60.json 120.json] [--json]
With no paths, read Saved/CalistaFinal{30,60,120}.json. No Unreal or packages
required. Input verdicts are never rewritten. Exit 0 means every reviewed
interval has matching continuous evidence, 1 means review remains (including
no comparable warnings), 2 means invalid input. This is not a PIE pass gate.
"""
import argparse
from collections import Counter
from itertools import groupby
import json
import math
from pathlib import Path
from statistics import median


RATES = (30, 60, 120)
# Playback position and weight are recorded to three decimal places. Compare
# those reported values directly, never a nearest frame from a different run.
STATE = ('case', 'direction', 'button', 'mode', 'grounded', 'rotation', 'combat',
         'montage', 'attach', 'selected', 'played')
# These are cross-run evidence bounds, independent of the PIE alert thresholds.
# Endpoints and net travel must agree within a quarter of the observed stroke.
# Compare every substep to uniform travel with half a substep of tolerance.
TRAJECTORY_ERROR = .25
STEP_ERROR = .5


def position(row):
    return row['pose']['hand_r'][:3]


def displacement(a, b):
    return tuple(y-x for x, y in zip(position(a), position(b)))


def signature(row):
    return tuple(row[k] for k in STATE)


def alignment(a, b):
    length = math.hypot(*a) * math.hypot(*b)
    return sum(x*y for x, y in zip(a, b)) / length if length else 0.


def load(path, hz):
    data = json.loads(path.read_text(encoding='utf-8-sig'))
    rows = data['samples']
    if (not rows or data['gaps'] != [] or data.get('error') or data.get('rig_error')
            or not isinstance(data['passed'], bool) or not isinstance(data['review'], list)
            or not {'evaluated', 'attack', 'recovery', 'jump_land', 'weapon', 'blade_clearance'} <= data['checks'].keys()
            or any(v is not True for v in data['checks'].values())):
        raise ValueError(f'{path}: incomplete PIE report, errors, gaps or failed checks')
    for i, row in enumerate(rows):
        dt = row['dt']
        if (row['invalid'] or len(position(row)) != 3 or not all(map(math.isfinite,
                (*position(row), dt, row['t'], row['asset_time'], row['weight'])))
                or (i and (abs(dt - 1/hz) > .000002 or abs(row['t'] - rows[i-1]['t'] - dt) > .000002))):
            raise ValueError(f'{path}: invalid pose or inconsistent {hz} Hz sampling at frame {i}')
    return data


def audit_markers(report):
    """Reject missing/stale hand flags, including a trimmed list that hides a mismatch.

    Replay only the detector's hand-translation channel with its recorded band.
    This is an integrity check; comparison never changes that detector's output.
    """
    rows = report['samples']
    band = report['bands_cm_deg']['hand_r'][0]
    speeds = [0.] + [math.dist(position(a), position(b)) / (60*b['dt'])
                     for a, b in zip(rows, rows[1:])]
    expected = []
    skip = -1
    for i in range(3, len(rows)-3):
        if i == skip or speeds[i] <= band:
            continue
        local = median(speeds[j] for j in (i-3, i-2, i+2, i+3) if j)
        if speeds[i] < 3 * local:
            continue
        before, row, after = rows[i-1:i+2]
        across = math.dist(position(before), position(after))
        rebound = across < .65 * speeds[i] * row['dt'] * 60
        if rebound:
            skip = i + 1
        expected.append((i, row['case'], round(speeds[i], 2), round(local, 2), rebound))
    recorded = [(m['frame'], m['case'], m['per_60hz'], m['baseline'], m['one_frame_return'])
                for m in report['review'] if (m['bone'], m['metric']) == ('hand_r', 'cm')]
    if expected != recorded:
        raise ValueError('Hand translation markers do not match samples and recorded review band')


def window(rows, i, hz, reference, vector):
    """Resolve the same 1/30 s interval, retaining the outgoing clip at a cut."""
    count = hz // 30
    start = i - count
    if start < 1 or i + 1 >= len(rows):
        return dict(status='missing_neighbors', frame=i)
    section = rows[start:i+1]
    first, last = section[0], section[-1]
    out = dict(frames=[start, i], asset_seconds=[first['asset_time'], last['asset_time']],
               weights=[first['weight'], last['weight']])
    if ([s for s, _ in groupby(section, signature)] != [s for s, _ in groupby(reference, signature)]
            or any(not r['played'] or not 0 < r['weight'] <= 1 or r['montage'] for r in section)
            or any(a['played'] == b['played'] and b['asset_time'] <= a['asset_time']
                   for a, b in zip(section, section[1:]))):
        return dict(out, status='state_or_playback_mismatch')
    # Include one edge on either side, so a one-frame excursion and return
    # cannot look like smooth travel just because the two endpoints agree.
    edges = [displacement(rows[j-1], rows[j]) for j in range(start, i+2)]
    steps = edges[1:-1]
    scale = math.hypot(*vector)
    travel = displacement(first, last)
    cosine = min(alignment(a, b) for a, b in zip(edges, edges[1:]))
    endpoint = max(math.dist(position(a), position(b))
                   for a, b in zip(reference, (first, last)))
    error = math.dist(travel, vector) / scale
    step_error = max(math.dist(tuple(x*count for x in step), vector) for step in steps) / scale
    continuous = cosine > 0 and step_error <= STEP_ERROR and error <= TRAJECTORY_ERROR
    out.update(cm_per_60hz=[round(math.hypot(*v)*hz/60, 3) for v in steps],
               net_cm_per_60hz=round(math.hypot(*travel)/2, 3), min_turn_cosine=round(cosine, 4),
               max_endpoint_cm=round(endpoint, 3), net_error_ratio=round(error, 4),
               max_step_error_ratio=round(step_error, 4), continuous_motion=continuous)
    issues = []
    if first['asset_time'] != reference[0]['asset_time']:
        issues.append('start_time_mismatch')
    if out['weights'] != [r['weight'] for r in reference]:
        issues.append('blend_mismatch')
    if endpoint > scale * TRAJECTORY_ERROR:
        issues.append('position_mismatch')
    if not continuous:
        issues.append('motion_mismatch')
    return dict(out, status='+'.join(issues) if issues else 'continuous')


def compare_event(reports, marker):
    base = reports[30]['samples']
    i = marker['frame']
    if not isinstance(i, int) or not 3 <= i < len(base)-3 or marker['case'] != base[i]['case']:
        raise ValueError(f'Invalid review marker {marker}')
    if (marker['bone'], marker['metric']) != ('hand_r', 'cm'):
        return dict(marker=marker, status='unsupported_marker')
    ref = base[i-1:i+1]
    end = ref[1]
    vector = displacement(*ref)
    cosine = min(alignment(displacement(base[i-2], ref[0]), vector),
                 alignment(vector, displacement(end, base[i+1])))
    result = dict(marker=marker, clips=[r['played'] for r in ref], cases=[r['case'] for r in ref],
                  source_seconds=[r['asset_time'] for r in ref], min_turn_cosine=round(cosine, 4))
    if marker['one_frame_return'] is not False:
        return dict(result, status='one_frame_return')
    if cosine <= 0:
        return dict(result, status='source_stall_or_reversal')
    evidence = {}
    for hz in (60, 120):
        rows = reports[hz]['samples']
        matches = [j for j, row in enumerate(rows)
                   if signature(row) == signature(end) and row['asset_time'] == end['asset_time']]
        if len(matches) != 1:
            evidence[hz] = dict(status='ambiguous' if matches else 'unmatched', candidates=matches)
            continue
        evidence[hz] = window(rows, matches[0], hz, ref, vector)
    exact = all(v['status'] == 'continuous' for v in evidence.values())
    return dict(result, evidence=evidence, status='continuous' if exact else 'review')


def compare(paths):
    reports = {hz: load(path, hz) for hz, path in zip(RATES, paths)}
    base = reports[30]
    for key in ('mesh', 'anim', 'space', 'bands_cm_deg', 'foot_settings', 'tip_frame', 'checks'):
        if not base[key] or any(d[key] != base[key] for d in reports.values()):
            raise ValueError(f'Missing or different {key} across PIE runs')
    for report in reports.values():
        audit_markers(report)
    inputs = {hz: dict(file=str(p), frames=len(reports[hz]['samples']), passed=reports[hz]['passed'],
                        review_counts=dict(Counter(r['context'] for r in reports[hz]['review'])))
              for hz, p in zip(RATES, paths)}
    targets = [r for r in base['review'] if r['context'] in ('locomotion', 'recovery')]
    if len({(r['frame'], r['bone'], r['metric']) for r in targets}) != len(targets):
        raise ValueError('Duplicate 30 Hz review markers')
    results = [compare_event(reports, r) for r in targets]
    supported = sum(r['status'] == 'continuous' for r in results)
    complete = bool(results) and supported == len(results) and all(reports[n]['passed'] for n in (60, 120))
    return dict(inputs=inputs, targets=len(results), continuous=supported, events=results,
                comparison_bounds=dict(trajectory_error_ratio=TRAJECTORY_ERROR, substep_error_ratio=STEP_ERROR),
                comparison='all_intervals_supported' if complete else 'manual_review',
                note='Offline evidence only. Original PIE verdicts and review bands are unchanged.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports', type=Path, nargs='*', help='PIE JSON files in 30, 60, 120 Hz order')
    parser.add_argument('--json', action='store_true', help='Write machine-readable evidence to stdout')
    args = parser.parse_args()
    saved = Path(__file__).resolve().parents[2] / 'Saved'
    paths = args.reports or [saved / f'CalistaFinal{hz}.json' for hz in RATES]
    if len(paths) != 3:
        parser.error('Expected exactly three reports in 30, 60, 120 Hz order')
    try:
        result = compare(paths)
    except (OSError, ValueError, TypeError, KeyError, IndexError, AttributeError, OverflowError) as exc:
        parser.error(str(exc))
    if args.json:
        print(json.dumps(result, indent=2, allow_nan=False))
    else:
        print('PIE verdicts:', {hz: r['passed'] for hz, r in result['inputs'].items()})
        for event in result['events']:
            m = event['marker']
            print(f"{m['frame']:4d}  {m['case']}  {m['bone']}  {event['status']}",
                  ' -> '.join(event.get('clips', [])), event.get('source_seconds', []))
            for hz, w in event.get('evidence', {}).items():
                print(f"      {hz:3d} Hz  {w['status']}", w.get('frames', []), w.get('asset_seconds', []),
                      'cm/60Hz', w.get('cm_per_60hz', []), 'max endpoint cm', w.get('max_endpoint_cm'))
        print(f"{result['continuous']}/{result['targets']} intervals supported. {result['comparison']}")
        print(result['note'])
    return int(result['comparison'] == 'manual_review')


if __name__ == '__main__':
    raise SystemExit(main())
