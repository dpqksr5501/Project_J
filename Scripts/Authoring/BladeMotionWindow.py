"""Measure weapon ribbon windows from final Calista tracks, in montage seconds.

Run offline with the motion baker's Python environment. Nothing here edits a
montage, loads a donor, or controls the separate movement and damage windows.
"""
from functools import lru_cache
import importlib
import json
import math
from pathlib import Path

from CalistaGrip import MOUNT, TIP
from LunarGeometry import SEED_ONLY, release
from SpellbladeMobility import MOTION
from SpellbladePackages import ART_MONTAGE, ART_SEQUENCE
from SpellbladeRoutes import LUNAR_NAMES, MOVES, stride


HZ = 120
CATALOG = Path(__file__).resolve().parents[2] / 'Docs/Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json'


@lru_cache(maxsize=1)
def _catalog():
    return json.loads(CATALOG.read_text(encoding='utf-8'))


def authored_window(move):
    """Load an exact sequence's montage-time interval. No fallback to dash time."""
    path = ART_SEQUENCE + move.name
    record = _catalog()[path]
    window = record.get('bladeTrailSeconds')
    enabled = move.name not in SEED_ONLY and MOTION[move.name].uses_blade
    if record['role'] != move.name or enabled != (window is not None):
        raise ValueError(f'Stale blade window for {path}')
    if not enabled:
        return None
    start, end = window
    if not (release(move) <= start <= move.stop <= end and end - start >= move.rate / 30):
        raise ValueError(f'Invalid blade window for {path}')
    return start, end


def arriving_stroke(move, begin, end):
    """When a single melee cut arrives, wait for a stable presentation frame.

    The 100 cm discontinuity guard also observes ordinary, very fast dashes.
    Allow 10 cm for quantization of the sampled trajectory. Multi-hit passes
    retain their individual attack windows, never postpone them to arrival.
    """
    cm = MOTION[move.name].cm
    if cm < 300 or not MOTION[move.name].uses_blade:
        return None
    pos = lambda t: cm * stride(move, t)[0]
    target = pos(end)
    if target - pos(begin) <= 78.:
        return None
    for i in range(math.ceil(begin * HZ), math.floor(end * HZ) + 1):
        t = i / HZ
        if target - pos(t) <= 78. and pos(t) - pos(t - move.rate / 30.) <= 90.:
            if end - t >= move.rate / 30.:
                return t
            break
    raise ValueError(f'No stable melee ribbon window for {move.name}')


def _phase(parts, path, length, at):
    """Map a montage sample back to its sequence, including compressed exits."""
    for slot, asset, start, lo, hi, rate, loops in reversed(parts):
        if start > at:
            continue
        if (slot != 'DefaultSlot' or asset != path or rate <= 0 or loops != 1
                or not 0 <= lo < hi <= length + 1.e-5):
            raise ValueError(f'Unsupported blade segment for {path}')
        t = lo + (at - start) * rate
        if t <= hi + 1.e-5:
            return min(t, hi) / length
        break
    raise ValueError(f'No blade segment for {path} at {at:.6f}s')


def _window(move, earliest, duration, forward):
    """Keep just the contiguous front-facing pass containing the terminal hit."""
    hit = move.stop
    # The point of a thrust stays out in front during recovery. Stop emitting
    # earlier than on a sweep, even when the tip never crosses behind the body.
    reach, follow = (.120, .050) if MOTION[move.name].shape == '관통' else (.100, .090)
    lo, hi = max(earliest, hit - reach), min(duration, hit + follow)
    if not (0 <= lo < hit < hi and move.rate > 0):
        raise ValueError(f'Invalid blade bounds for {move.name}')
    # Include both exact limits and the actual hit, even off the sample lattice.
    ticks = range(-math.ceil(reach * HZ), math.ceil(follow * HZ) + 1)
    times = [lo] + [hit + i / HZ for i in ticks if lo < hit + i / HZ < hi] + [hi]
    depth = forward(times)
    if len(depth) != len(times) or not all(map(math.isfinite, depth)):
        raise ValueError(f'Invalid blade samples for {move.name}')
    left = right = times.index(hit)
    if depth[left] <= 0:
        raise ValueError(f'Blade behind character at contact for {move.name}')
    while left and depth[left - 1] >= 0:
        left -= 1
    while right + 1 < len(times) and depth[right + 1] >= 0:
        right += 1
    # Round inwards for the published table. Never spill before release
    # or extend a bad performance behind the character just to gain a frame.
    start = math.ceil(round(times[left] * 1.e6, 6)) / 1.e6
    end = math.floor(round(times[right] * 1.e6, 6)) / 1.e6
    if not start <= hit <= end or end - start < move.rate / 30:
        raise ValueError(f'No full 30 fps blade frame for {move.name}')
    return start, end


def build_windows(root):
    """Return {role: (start, end)} from the captured graph and baked keys."""
    import numpy as np
    from CalistaComboFit import CHAIN, _forward, _rotate
    from CalistaMotionPlan import CLIPS, path as source_path

    interpolate = importlib.import_module('Bake-CalistaMotions').interpolate
    saved = Path(root) / 'Saved'
    tracks = saved / 'CalistaTracks'
    index = json.loads((tracks / 'index.json').read_text(encoding='utf-8-sig'))
    study = json.loads((saved / 'CalistaStudy.json').read_text(encoding='utf-8-sig'))
    items = study['items']
    names = index['names']
    chain = [names.index(bone) for bone in CHAIN]
    tip = _rotate(np.asarray(MOUNT[1]), np.asarray(TIP)) + MOUNT[0]
    moves = {m.name: m for m in MOVES}
    windows = {}
    for name in sorted(LUNAR_NAMES - SEED_ONLY):
        if not MOTION[name].uses_blade:
            continue
        move = moves[name]
        path, owner = ART_SEQUENCE + name, ART_MONTAGE + name
        clip, montage = items[path], items[owner]
        performance = CLIPS[name]
        baked = index['clips'][path]
        # A recaptured montage can still be paired with the previous bake.
        # Require the fitted donor impact knot at this exact terminal station.
        hit = clip['length'] * _phase(montage['segments'], path, clip['length'], move.stop)
        aligned = any(abs(t - hit) < 1.e-5 and abs(p - performance.impact) < 1.e-5
                      for t, p in zip(baked['times'], baked['phases']))
        contacts = [t for _, t, _, kind in montage['nt'] if kind.endswith('_EffectContact')]
        if (not contacts or abs(max(contacts) - move.stop) > 1.e-5
                or abs(study['combo'][owner]['rate'] - move.rate) > 1.e-5
                or not aligned or baked['source'] != source_path(performance)
                or baked['role'] != name or clip['sk'].endswith('SK_Mannequin')):
            raise ValueError(f'Recapture and rebake the direct Calista motion for {name}')
        data = np.fromfile(tracks / (path.rsplit('/', 1)[1] + '.bin'), dtype='<f4')
        keys = data.reshape(len(names), clip['frames'], 7)
        # The actor owns root displacement. Calista faces mesh +Y, so test
        # the palm-mounted tip in the same root-locked frame as the combo fit.
        if not np.allclose(keys[names.index('root'), :, 3:6], 0., atol=1.e-5):
            raise ValueError(f'Unexpected rotating root in {name}')
        local = keys[chain].transpose(1, 0, 2).astype(float)

        def forward(times):
            phase = [_phase(montage['segments'], path, clip['length'], t) for t in times]
            pose = interpolate(local, phase)
            points, _, _ = _forward(pose[:, :, 3:], pose[:, :, :3], tip)
            return points[:, 1]

        windows[name] = _window(move, release(move), montage['length'], forward)
    return windows
