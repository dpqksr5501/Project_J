"""Measure low-foot drift, knee extension and locomotion timing in saved PIE poses."""

import argparse
import json
import math
from pathlib import Path
from statistics import median


def load_cases(paths):
    cases = {}
    for path in paths:
        cases.update(json.loads(path.read_text(encoding='utf-8-sig'))['cases'])
    return cases


def knee_angle(hip, knee, foot):
    a,b = ([x-y for x,y in zip(point,knee)] for point in (hip,foot))
    length = math.hypot(*a)*math.hypot(*b)
    cosine = sum(x*y for x,y in zip(a,b))/max(length,.000001)
    return math.degrees(math.acos(max(-1.,min(1.,cosine))))


def stance_metrics(case):
    samples, length = case['samples'],case['length']
    start = case['handoff'] if case['handoff'] >= 0. else length*.65
    window = [s for s in samples if start-.10 <= s[0] <= length+.23]
    settled = [s for s in samples if length+.15 <= s[0] <= length+.35 and s[7]=='Walking']
    if len(settled) < 3 or not window:
        return None
    peak, intervals = 0., []
    for toe in (1,3):
        surface = median(s[5][toe][2] for s in settled)
        runs, run = [], []
        for row in window:
            near_surface = abs(row[5][toe][2]-surface) <= 2.5 and row[7]=='Walking'
            if run and (not near_surface or row[0]-run[-1][0]>.044 or math.dist(row[1][:2],run[0][1][:2])>3.):
                runs.append(run)
                run = []
            if near_surface:
                run.append(row)
        runs.append(run)
        for run in runs:
            if len(run)<4:
                continue
            distance,a,b = max((math.dist(a[5][toe][:2],b[5][toe][:2]),a,b) for i,a in enumerate(run) for b in run[i+1:])
            peak = max(peak,distance)
            if distance>2.0:
                intervals.append(dict(side='left' if toe==1 else 'right',start=a[0],finish=b[0],drift_cm=round(distance,2)))
    names = case['bone_names']
    legs = [tuple(names.index(f'{bone}_{side}') for bone in ('thigh','calf','foot')) for side in ('l','r')]
    knee = lambda row, leg: knee_angle(*(row[3][i] for i in leg))
    speed = max((knee(b,leg)-knee(a,leg) for a,b in zip(window,window[1:]) for leg in legs
                 if .004 <= b[0]-a[0] <= .033),default=0.)
    handoff = next((s[0] for s in window if s[2] >= .5),None)
    return dict(drift_cm=round(peak,2),knee_extension_deg=round(speed,2),handoff=handoff,intervals=intervals)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--before',nargs='+',type=Path,required=True)
    p.add_argument('--after',nargs='+',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    args=p.parse_args()
    before,after=load_cases(args.before),load_cases(args.after)
    rows={}
    for route,case in after.items():
        if route not in before or 'samples' not in case:
            continue
        a,b=stance_metrics(before[route]),stance_metrics(case)
        if a and b:
            rows[route]={'before':a,'after':b}
    args.output.write_text(json.dumps(rows,indent=2),encoding='utf8')
    print(f'Paired captures: {len(rows)}')
    for route,result in rows.items():
        if route.endswith('-idle'):
            a,b=result['before'],result['after']
            print(f"{route:25} drift {a['drift_cm']:6.2f} -> {b['drift_cm']:6.2f} cm   knee {a['knee_extension_deg']:5.2f} -> {b['knee_extension_deg']:5.2f} deg")


if __name__=='__main__':
    main()
