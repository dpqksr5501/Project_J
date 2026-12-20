"""Reorient the UE5 arm frames for the shared locomotion skeleton.

Run with local NumPy/SciPy, then Stage-CalistaBody.py inside the isolated
asset project. Bone centres and skinning geometry must not move in bind pose.
"""
import json
from pathlib import Path

import numpy as np
from scipy.spatial.transform import Rotation as R

saved = Path(__file__).resolve().parents[2] / 'Saved'


def unit(v):
    return v / np.linalg.norm(v)


def world(ref):
    result = {}
    for name, (parent, local) in ref.items():
        p, q = result.get(parent, (np.zeros(3), R.identity()))
        result[name] = (p + q.apply(local[:3]), q * R.from_quat(local[3:]))
    return result


def hand(bones, side):
    wrist = bones['hand_' + side][0]
    knuckles = [bones[f'{digit}_01_{side}'][0] - wrist
                for digit in ('index', 'middle', 'ring', 'pinky')]
    x = unit(np.mean(knuckles, axis=0))
    y = unit(np.cross(knuckles[0] - knuckles[-1], x))
    return R.from_matrix(np.column_stack((x, y, np.cross(x, y))))


def fit():
    measured = json.loads((saved / 'CalistaStage.json').read_text(encoding='utf-8'))['ref']
    index = json.loads((saved / 'CalistaMotionSources/index.json').read_text(encoding='utf-8'))
    data = next(iter(index.values()))
    foundation = dict(zip(data['names'], zip(data['parents'], data['ref'])))
    src = world(foundation)
    target = world(measured)
    corrected = dict(target)
    for side in ('r', 'l'):
        # Instead of stretching the arms, keep each segment's measured length.
        for parent, child in [('clavicle', 'upperarm'), ('upperarm', 'lowerarm'), ('lowerarm', 'hand')]:
            b, c = [s + '_' + side for s in (parent, child)]
            p, q = target[b]
            a = unit(q.apply(foundation[c][1][:3]))
            goal = unit(target[c][0] - p)
            arc = np.r_[np.cross(a, goal), 1. + np.dot(a, goal)]
            corrected[b] = p, R.from_quat(arc) * q
            for twist in ('_twist_01_', '_twist_02_'):
                t = parent + twist + side
                if t in corrected:
                    corrected[t] = target[t][0], corrected[b][1] * src[b][1].inv() * src[t][1]
        # Align the flexion axis to the index-to-pinky line. The donor's palm
        # is open at rest, so copying the wrist rotation alone kinks the grip.
        b = 'hand_' + side
        delta = hand(target, side) * hand(src, side).inv()
        corrected[b] = target[b][0], delta * src[b][1]
        for digit in ('index', 'middle', 'ring', 'pinky', 'thumb'):
            for part in ('metacarpal', '01', '02', '03'):
                f = f'{digit}_{part}_{side}'
                if f not in target:
                    continue
                corrected[f] = target[f][0], delta * src[f][1]

    new_ref = {}
    for b, (parent, _) in measured.items():
        p, q = corrected[b]
        pt, qt = corrected.get(parent, (np.zeros(3), R.identity()))
        new_ref[b] = [parent, [*qt.inv().apply(p - pt), *(qt.inv() * q).as_quat()]]
    for name in ('center_of_mass', 'interaction'):
        if name not in new_ref and name in foundation:
            new_ref[name] = foundation[name]
    check = world(new_ref)
    assert max(np.linalg.norm(check[k][0] - v[0]) for k, v in target.items()) < .0001
    (saved / 'CalistaBind.json').write_text(json.dumps(new_ref, indent=1), encoding='utf-8')


if __name__ == '__main__':
    fit()
