"""Fit Calista's motion to existing Spellblade montage contracts, offline.

The scan contains sequence lengths, slots with montage start/sequence in/out/
rate/loop count, and notify names, trigger times, durations and classes.
Knots run from *sequence* seconds to a fraction of the complete new donor.
No animation pose or original motion track is consulted here.
"""
from collections import defaultdict

from CalistaMotionPlan import CLIPS
from SpellbladePackages import sequence_role


_EPSILON = .0001
# These clips have movement or a guarding gesture. Their EffectContact is
# a seed for the next displacement sample, never a sword strike.
_STEPS = {'MistIn', 'MistOut', 'VeilL', 'VeilR', 'ShadeL', 'ShadeR', 'Glide'}
_CASTS = {'Cast_Buff', 'Cast_CastLeft', 'Cast_CastRight'}


def clip_for(path):
    return CLIPS[sequence_role(path)]


def _events(montage, lo, hi):
    result = defaultdict(list)
    for name, at, duration, obj in montage['nt']:
        if not lo - _EPSILON <= at <= hi + _EPSILON:
            continue
        # UE can serialize a state name as None. Its reflected class still
        # distinguishes MeleeHit from a visual cue or combo window.
        label = str(obj or name)
        kind = label.rsplit('_', 1)[-1]
        result[kind].append((at, duration))
    for entries in result.values():
        entries.sort()
    return result


def _hit_time(start, length, events):
    """Choose one visible impact per damage interval, never a trail of probes."""
    center = start + length * .5

    def within(key):
        return [at for at, _ in events[key] if start - _EPSILON <= at <= start + length + _EPSILON]

    times = within('GroundStrike')
    if not times:
        # BladePassage contacts can straddle the real hit on either side.
        # Only a contact paired with the slash reveal is a blade crossing.
        reveals = [at for at, _ in events['CombatPresentationCue']]
        times = [at for at in within('EffectContact')
                 if any(abs(at - reveal) <= _EPSILON for reveal in reveals)]
    if not times:
        # E.g. Twin2's four pulses decorate a single blade rotation.
        times = within('StrikePulse')
    return min(times, key=lambda at: abs(at - center)) if times else center


def _knots(role, clip, montage, lo, hi):
    events = _events(montage, lo, hi)
    start, finish = (lo, clip.start), (hi, clip.end)
    if events['WeaponPresentation']:
        # The transfer is instantaneous, with the full upper-body follow-through.
        return [start, (events['WeaponPresentation'][0][0], clip.impact), finish]
    if role in _STEPS or role == 'Ward':
        # Load the blade during travel. Keep the delayed cut for the next skill.
        if role == 'Ward':
            # The first flash begins while the arm is still rising. Reach
            # the parry in the second flash and hold through the guard.
            at, duration = events['CombatPresentationCue'][-1]
            brace = at + duration * .5
            guard_end = events['EffectContact'][-1][0]
            release = events['ComboWindow'][0][0] if events['ComboWindow'] else hi
            return [start, (brace, clip.impact), ((guard_end + release) * .5, clip.settle), finish]
        at, duration = max(events['CombatPresentationCue'], key=lambda event: event[1])
        return [start, (at + duration * .55, clip.impact), (at + duration, clip.settle), finish]
    if events['MeleeHit']:
        beats = [_hit_time(at, duration, events) for at, duration in events['MeleeHit']]
    elif events['GroundStrike']:
        beats = [at for at, _ in events['GroundStrike']]
    elif events['EffectContact']:
        # LunarGeometry emits intermediate swept samples before the one
        # terminal area/edge. Only that last shape is a striking gesture.
        beats = [events['EffectContact'][-1][0]]
    elif role in _CASTS:
        at, duration = events['CombatPresentationCue'][0]
        beats = [at + duration * .5]
    else:
        # A looping hold, a stride, or the separate non-attacking return
        # sequence in a two-clip montage needs no artificial contact.
        return [start, finish]

    if len(beats) != len(clip.contacts):
        raise ValueError(f'{role} expects {len(clip.contacts)} contacts, got {beats}')
    knots = [start]
    anticipation = beats[0] - lo
    if anticipation > 1.:
        # Keep the long gather on the raised blade, not the actual swing.
        knots.append((beats[0] - .25, clip.start + .79 * (clip.impact - clip.start)))
    knots.extend(zip(beats, clip.contacts))
    last = beats[-1]
    remaining = hi - last
    # Carry momentum out of the last contact and reserve time for the
    # visible recovery, including any compressed montage tail.
    settle = last + min(.42, remaining * .36)
    if clip.settle_on_combo and events['ComboWindow']:
        # A split performance uses matched exit/entry poses. Put the exit
        # at the actual window, before an accelerated solo recovery segment.
        settle = events['ComboWindow'][0][0]
    elif role in _CASTS:
        settle = at + duration
    knots.append((settle, clip.settle))
    if hi - settle > 1.5:
        knots.append((settle + .95, clip.settle + .8 * (clip.end - clip.settle)))
    knots.append(finish)
    return knots


def _phase(knots, t):
    for (a, x), (b, y) in zip(knots, knots[1:]):
        # Preserve exact boundaries shared by adjacent and cropped segments.
        if t == b:
            return y
        if t <= b:
            return x + (y - x) * max(0., (t - a) / (b - a))
    return knots[-1][1]


def approach_phases(path, items, clip, times, phases):
    """Change the wind-up only. Rejoin before the first sampled hit key.

    PCHIP tangents depend on adjacent knots. Changing clip.start directly
    can rotate the weapon even after contact. Instead decay the entrance
    offset to zero with zero slope, in the first playing segment only.
    """
    if clip.lead_from is None:
        return phases
    path = path.split('.')[0]
    spans = [(part, owner) for owner in items.values()
             for part in owner.get('segments', ()) if part[1] == path]
    (_, _, at, left, right, rate, _), owner = min(spans, key=lambda row: row[0][2])
    hits = _events(owner, at, at + (right-left) / rate)['MeleeHit']
    if not hits:
        raise ValueError(f'Approach requires a first-segment melee hit: {path}')
    end = left + (hits[0][0] - at) * rate - 2. * (times[1] - times[0])
    if end <= left:
        raise ValueError(f'Insufficient approach samples: {path}')
    t = ((times - left) / (end - left)).clip(0., 1.)
    result = phases + (clip.lead_from - clip.start) * (1.-t)**2 * (1.+t)
    if (result[1:] < result[:-1]).any():
        raise ValueError(f'Approach reverses the performance: {path}')
    return result


def phase_map(path, items, clip):
    """Return strictly increasing sequence seconds and nondecreasing phases."""
    path = path.split('.')[0]
    duration = items[path]['length']
    if duration <= 0:
        raise ValueError(f'Empty sequence: {path}')
    owners = []
    for item in items.values():
        parts = [s for s in item.get('segments', ()) if s[1] == path]
        if parts:
            owners.append((item, sorted(parts, key=lambda s: s[2])))
    if not owners:
        # Unmounted poses and locomotion use their whole normalized interval.
        return [0., duration], [clip.start, clip.end]
    if len(owners) > 1:
        raise ValueError(f'Multiple montage owners require separate retiming: {path}')

    montage, parts = owners[0]
    spans = []
    for _, _, at, left, right, rate, loops in parts:
        if rate <= 0 or right <= left or left < 0 or right > duration + _EPSILON or loops != 1:
            raise ValueError(f'Unsupported sequence segment in {path}: {parts}')
        end = at + (right - left) / rate
        if spans and (abs(spans[-1][1] - at) > _EPSILON or abs(spans[-1][3] - left) > _EPSILON):
            raise ValueError(f'Non-contiguous retiming in {path}: {parts}')
        spans.append((at, end, left, right, rate))

    # Notify times are montage-local. The montage rate scale affects the
    # entire performance uniformly. Only segment rates change this mapping.
    lo, hi = spans[0][0], spans[-1][1]
    knots = _knots(sequence_role(path), clip, montage, lo, hi)
    if any(a >= b or x > y for (a, x), (b, y) in zip(knots, knots[1:])):
        raise ValueError(f'Invalid contact order for {path}: {knots}')
    seconds, phases = [0.], [clip.start]
    for at, end, left, right, rate in spans:
        if left > seconds[-1] + _EPSILON:
            seconds.append(left)
            phases.append(_phase(knots, at))
        for t, value in knots:
            if at + _EPSILON < t < end - _EPSILON:
                seconds.append(left + (t - at) * rate)
                phases.append(value)
        seconds.append(min(right, duration))
        phases.append(_phase(knots, end))
    # A cropped montage must reach the exit *before* the unused sequence tail.
    if seconds[-1] < duration - _EPSILON:
        seconds.append(duration)
        phases.append(clip.end)
    else:
        seconds[-1] = duration
    if any(a >= b for a, b in zip(seconds, seconds[1:])) or any(x > y for x, y in zip(phases, phases[1:])):
        raise ValueError(f'Non-monotone sequence mapping for {path}: {seconds}, {phases}')
    return seconds, phases
