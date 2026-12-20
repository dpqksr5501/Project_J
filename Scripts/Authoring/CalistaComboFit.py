"""Fit the two ends of each full-body cut to its neighbours, offline.

A legal switch may occur anywhere between the edge's open time and the
end of its combo window. Both montages continue to advance during the slot
blend. A pair of individually valid poses can therefore send the blade
through the ground or cross the shortest-rotation boundary mid-transition.
Solve once on the character, before support-hand IK and skeleton conversion.
No branches, pose corrections or lookups are installed in the game.
"""
from dataclasses import dataclass

import numpy as np
from scipy.optimize import minimize

CHAIN = ('pelvis', 'spine_01', 'spine_02', 'spine_03', 'spine_04', 'spine_05',
         'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r')
# Regularization scales in degrees. The pelvis can only turn about world Z.
SCALE = np.deg2rad([9., 0., 0., 2., 0., 3., 4., 9., 7., 10.])[None, :, None]
CONTACT = ('_MeleeHit', '_GroundStrike', '_StrikePulse', '_EffectContact')


def _ease(t, start, end):
    if end <= start:
        return np.ones_like(t)
    x = np.clip((t - start) / (end - start), 0., 1.)
    return x*x*(3. - 2.*x)


def envelopes(item, speed, time, key_interval):
    """Separate anticipation and follow-through. Leave contact keys untouched."""
    events = [(t, t+d, kind) for _, t, d, kind in item['nt'] if kind.endswith(CONTACT)]
    if not events:
        raise ValueError('Expected a timed strike or movement contact')
    last = max(end for _, end, _ in events)
    first = min((t for t, _, kind in events if kind.endswith('_MeleeHit')), default=.9*last)
    blend = item['blend_in']['seconds'] * speed
    stop = min(first - key_interval, blend + .11)
    release = last + key_interval
    entry = 1. - _ease(time, min(stop*.5, blend*.6), stop)
    exit = _ease(time, release, release+.16) * (1. - _ease(time, release+.44, release+.66))
    return np.stack([entry, exit], axis=1)


def _dot(a, b):
    return np.sum(a*b, axis=-1, keepdims=True)


def _inverse(q):
    return q * [-1., -1., -1., 1.]


def _multiply(a, b):
    x, y, z, w = np.moveaxis(a, -1, 0)
    u, v, t, r = np.moveaxis(b, -1, 0)
    return np.stack([w*u+x*r+y*t-z*v, w*v+y*r+z*u-x*t,
                     w*t+z*r+x*v-y*u, w*r-x*u-y*v-z*t], axis=-1)


def _rotate(q, p):
    v = np.cross(q[..., :3], p)
    return p + 2.*(q[..., 3:]*v + np.cross(q[..., :3], v))


def _correct(q, angles):
    """Small local rotation expressed as twice the tangent of its half-angle."""
    r = .5 * angles
    r[:, 0] = _rotate(_inverse(q[:, 0]), [0., 0., 1.]) * r[:, 0, :1]
    change = np.concatenate([r, np.ones((*r.shape[:-1], 1))], axis=-1)
    return _multiply(q, change / np.sqrt(_dot(change, change))), r


def _forward(q, translations, tip):
    """Return the point on the blade and each pivot along its parent chain."""
    positions, rotations = [translations[:, 0]], [q[:, 0]]
    for j in range(1, len(CHAIN)):
        positions.append(positions[-1] + _rotate(rotations[-1], translations[:, j]))
        rotations.append(_multiply(rotations[-1], q[:, j]))
    point = positions[-1] + _rotate(rotations[-1], tip)
    return point, np.stack(positions, axis=1), np.stack(rotations, axis=1)


@dataclass
class BlendSamples:
    """Each row represents one pair of simultaneous poses in the action slot."""
    a: np.ndarray
    b: np.ndarray
    translation: np.ndarray
    amount: np.ndarray
    previous: np.ndarray
    following: np.ndarray
    out_weight: np.ndarray
    in_weight: np.ndarray
    hemisphere: np.ndarray
    importance: np.ndarray

    def subset(self, mask):
        return BlendSamples(**{k:v[mask] for k, v in vars(self).items()})

    def pose(self, offsets, tip):
        a, ra = _correct(self.a, offsets[self.previous] * self.out_weight)
        b, rb = _correct(self.b, offsets[self.following] * self.in_weight)
        # Match UE's normalized, shortest-path weighted quaternion blend.
        cosine = _dot(a, b)
        wa = 1. - self.amount
        wb = np.where(cosine < 0., -self.amount, self.amount)
        raw = a*wa + b*wb
        length = np.sqrt(_dot(raw, raw))
        q = raw / length
        point, pivots, rotations = _forward(q, self.translation, tip)
        return (point, pivots, rotations, q, cosine[..., 0]*self.hemisphere,
                (a, ra, wa/length), (b, rb, wb/length))

    def loss(self, x, tip):
        """Distance to the floor, distance to 180 degrees and pose regularity.

        Use analytical derivatives along the weapon chain. This needs one
        forward evaluation per sample pair regardless of the graph's node count.
        """
        x = x.reshape(-1, len(CHAIN), 3)
        point, pivots, rotations, q, cosine, first, second = self.pose(x*SCALE, tip)
        # Leave room for frame interpolation and a non-stationary support foot.
        dz = np.minimum(point[:, 2] - 10., 0.)
        # A flip at near zero slot weight has little visual impact. Reserve
        # roughly seven degrees around an equal-weight half-turn.
        error = np.minimum(cosine - .062, 0.)
        weighted = self.importance * error
        regularity = 2.
        cost = dz@dz + (weighted*error).sum() + regularity*(x*x).sum()

        # Point height Jacobian about each joint, in its blended local frame.
        slope = np.cross(point[:, None, :] - pivots, [0., 0., 1.])
        height = _rotate(_inverse(rotations), slope) * dz[:, None, None]
        relative = _multiply(_inverse(first[0]), second[0])
        twist = .5 * (weighted*self.hemisphere)[..., None] * relative[..., :3]
        gradient = np.zeros_like(x)
        for (side, r, share), base, ids, window, penalty in (
                (first, self.a, self.previous, self.out_weight, twist),
                (second, self.b, self.following, self.in_weight, -twist)):
            # Differentiate normalization and the two local quaternion products.
            rel = _multiply(_inverse(q), side)
            d = share * (rel[..., 3:]*height + np.cross(height, rel[..., :3]))
            d = window * (d + penalty)
            d = (d + np.cross(r, d)) / (1. + _dot(r, r))
            d[:, 0, 0] = _rotate(base[:, 0], d[:, 0])[:, 2]
            d[:, 0, 1:] = 0.
            # Many branches contribute to a single anticipation or release.
            for j in np.flatnonzero(SCALE.ravel()):
                for axis in range(3):
                    gradient[:, j, axis] += np.bincount(ids, d[:, j, axis], minlength=len(x))
        return float(cost), (2.*(gradient*SCALE + regularity*x)).ravel()


def _fit(samples, size, tip):
    x = np.zeros((2*size, len(CHAIN), 3))
    active = np.zeros(len(samples.amount), bool)
    for _ in range(3):
        # Work on difficult poses. Recheck all neighbours after each pass.
        point, _, _, _, cosine, *_ = samples.pose(x*SCALE, tip)
        needed = (point[:, 2] < 21.) | ((cosine < .19) & (samples.importance > 0.)).any(axis=1)
        if not needed.any():
            break
        active |= needed
        fit = minimize(samples.subset(active).loss, x.ravel(), args=(tip,), jac=True,
                       method='L-BFGS-B', bounds=[(-2., 2.)]*x.size,
                       options={'maxiter':70, 'maxls':12, 'maxcor':6, 'ftol':2.e-6})
        if not np.all(np.isfinite(fit.x)) or not np.isfinite(fit.fun):
            raise ValueError('Invalid transition fit')
        x = fit.x.reshape(x.shape)
        if fit.success and np.array_equal(needed, active):
            break
    return np.round(x*SCALE, 6).reshape(size, 2, len(CHAIN), 3)


class ComboFit:
    """One pair of smooth offsets per mounted attack, shared by every route."""

    def __init__(self, graph, items, tracks, tip, interpolate, ready):
        self.items = items
        self.graph = graph
        self.tip = np.asarray(tip)
        self.ready = ready
        self.interpolate = interpolate
        self.links = sorted({(n, m, start, end) for n, row in graph.items()
                             for m, start, end in row['edges']})
        if not self.links:
            raise ValueError('Recapture the active combat graph before fitting')
        nodes = sorted({name for edge in self.links for name in edge[:2]})
        self.ids = {name:i for i, name in enumerate(nodes)}
        # Include starts from guard. Other slots use locomotion and have no
        # full-body blend partner in the graph.
        self.cases = self.links + [(None, m, 0., 0.) for m in nodes if graph[m]['starter']]
        self.tracks = {}
        self.owner = {}
        self.weights = {}
        for name in nodes:
            item = items[name]
            blend = item['blend_in']
            if (blend['seconds'] <= 0. or 'HERMITE_CUBIC' not in blend['curve']
                    or not item['segments'] or any(s[0] != 'DefaultSlot' for s in item['segments'])):
                raise ValueError(f'Expected a full-body cubic transition for {name}')
            # Map sequence key times back to montage seconds, including the
            # accelerated settle segment and independent return sequences.
            for slot, path, at, lo, hi, rate, loops in item['segments']:
                if self.owner.setdefault(path, name) != name or rate <= 0. or loops != 1:
                    raise ValueError(f'Ambiguous transition timing for {path}')
                if path not in self.tracks:
                    track = self.tracks[path] = tracks(path).copy()
                    q = track[..., 3:]
                    signs = np.where(_dot(q[1:], q[:-1]) < 0., -1., 1.)
                    q[1:] *= np.cumprod(signs, axis=0)
                    self.weights[path] = np.zeros((len(track), 2))
                duration = items[path]['length']
                times = np.linspace(0., duration, len(self.tracks[path]))
                mask = (times >= lo-1.e-6) & (times <= hi+1.e-6)
                seconds = at + (times[mask] - lo)/rate
                self.weights[path][mask] = envelopes(item, graph[name]['rate'], seconds, times[1]/rate)

    def _sample(self, name, seconds, side):
        data = np.empty((len(seconds), len(CHAIN), 7))
        weight = np.empty(len(seconds))
        for _, path, at, lo, hi, rate, _ in self.items[name]['segments']:
            mask = seconds >= at
            at_key = np.clip(lo+(seconds[mask]-at)*rate, lo, hi) / self.items[path]['length']
            data[mask] = self.interpolate(self.tracks[path], at_key)
            weights = self.weights[path][:, side]
            weight[mask] = np.interp(at_key*(len(weights)-1), np.arange(len(weights)), weights)
        return data, weight

    def samples(self, starts, phases, *, cases=None):
        """Advance both montages at their own speed over the target blend time."""
        frames = np.linspace(0., 1., phases)
        cases = self.cases if cases is None else cases
        count = len(cases)*starts*phases
        poses = np.empty((2, count, len(CHAIN), 7))
        ids = np.empty((2, count), dtype=int)
        weights = np.empty((2, count, 1, 1))
        for i, (n, m, start, close) in enumerate(cases):
            region = slice(i*starts*phases, (i+1)*starts*phases)
            dt = frames * self.items[m]['blend_in']['seconds']
            old = np.linspace(start, close, starts)[:, None] + dt*(self.graph[n]['rate'] if n else 0.)
            new = np.tile(dt*self.graph[m]['rate'], starts)
            for side, name, t in ((0, n, old.ravel()), (1, m, new)):
                if not name:
                    poses[side, region] = self.ready
                    ids[side, region] = 0
                    weights[side, region] = 0.
                    continue
                pose, weight = self._sample(name, t, 1-side)
                poses[side, region] = pose
                ids[side, region] = self.ids[name]*2 + 1-side
                weights[side, region, 0, 0] = weight
        phase = np.tile(frames, len(cases)*starts)
        alpha = _ease(phase, 0., 1.)[:, None, None]
        translation = poses[0, ..., :3]*(1.-alpha) + poses[1, ..., :3]*alpha
        a, b = poses[..., 3:]
        # Pick the same sign across the entire opening range, so a late
        # press doesn't silently choose a different direction of rotation.
        d = _dot(a, b).reshape(len(cases), starts, phases, len(CHAIN))
        mean = (d*np.sin(np.pi*frames)[None, None, :, None]).sum(axis=(1, 2))
        sign = np.repeat(np.where(mean < 0., -1., 1.), starts*phases, axis=0)
        importance = 120.**2 * _ease(4.*phase*(1.-phase), .12, .54)[:, None]
        return BlendSamples(a, b, translation, alpha, *ids, *weights, sign, importance)

    def verify(self):
        """Resample the fitted keys at a finer grid before emitting any files.

        The minimizer can reach a finite compromise on an impossible link.
        Check actual interpolation again, in batches so memory stays bounded.
        Ignore sign changes only at the tails where one pose contributes less
        than 4.3% of the cubic blend. A blade below ground fails at any phase.
        """
        starts, phases = 11, 25
        block = starts*phases
        zero = np.zeros((len(self.ids)*2, len(CHAIN), 3))
        minimum = np.inf
        for first in range(0, len(self.cases), 32):
            batch = self.cases[first:first+32]
            s = self.samples(starts, phases, cases=batch)
            z = s.pose(zero, self.tip)[0][:, 2]
            invalid = np.flatnonzero(~np.isfinite(z) | (z < 0.))
            if len(invalid):
                i = invalid[0]
                raise ValueError(f'Invalid blade height {z[i]:.3f} cm on {batch[i//block]}')
            minimum = min(minimum, z.min())
            cosine = _dot(s.a, s.b).reshape(-1, phases, len(CHAIN))
            flips = np.argwhere(np.diff(cosine[:, 3:-3] < 0., axis=1))
            if len(flips):
                row, phase, joint = flips[0]
                raise ValueError(f'Rotation flip on {batch[row//starts]} at {CHAIN[joint]}, '
                                 f'start sample {row%starts}, phase {phase+3}')
        return float(minimum)

    def solve(self):
        samples = self.samples(7, 21)
        params = _fit(samples, len(self.ids), self.tip)
        result = {}
        for path, weights in self.weights.items():
            turn = np.einsum('ij,jkl->ikl', weights, params[self.ids[self.owner[path]]])
            if not np.any(turn):
                continue
            track = self.tracks[path]
            q, _ = _correct(track[..., 3:], turn)
            track[..., 3:] = q
            result[path] = q
        return result
