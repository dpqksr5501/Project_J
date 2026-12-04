"""Geometry used by the recovery author and the final-pose audit.

Coordinates are mesh component space in centimeters. Capsules are conservative
body proxies, with separate blade and forearm checks. The intended grip is
outside the blade interval. A negative result is a proxy overlap.
"""

import math


def add(a, b):
    return tuple(x+y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b))


def scale(a, k):
    return tuple(x*k for x in a)


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def unit(a):
    return scale(a, 1.0/max(1.0e-8, math.hypot(*a)))


def clamp(x, lo=0.0, hi=1.0):
    return min(hi, max(lo, x))


def mix(a, b, t):
    return add(a, scale(sub(b, a), t))


def closest_segments(a, b, c, d):
    ab, cd, offset = sub(b, a), sub(d, c), sub(a, c)
    aa, ee = dot(ab, ab), dot(cd, cd)
    f = dot(cd, offset)
    if aa < 1.0e-8:
        s, t = 0.0, clamp(f/max(ee, 1.0e-8))
    else:
        cc = dot(ab, offset)
        if ee < 1.0e-8:
            s, t = clamp(-cc/aa), 0.0
        else:
            bb = dot(ab, cd)
            denominator = aa*ee-bb*bb
            s = clamp((bb*f-cc*ee)/denominator) if denominator > 1.0e-8 else 0.0
            t = (bb*s+f)/ee
            if t < 0.0 or t > 1.0:
                t = clamp(t)
                s = clamp((bb*t-cc)/aa)
    return math.dist(mix(a, b, s), mix(c, d, t))


def body_proxies(pose):
    head_axis = unit(sub(pose['head'], pose['neck_01']))
    return {
        'pelvis': (pose['pelvis'], pose['spine_02'], 12.0),
        'chest': (pose['spine_02'], pose['spine_05'], 12.0),
        'neck': (pose['spine_05'], pose['neck_02'], 8.0),
        'head': (mix(pose['neck_02'], pose['head'], .62), add(pose['head'], scale(head_axis, 8.0)), 8.0),
    }


def segments(pose, weapon):
    # The handle can touch the intended grip. Start the cutting segment above it.
    parts = {'blade': (mix(*weapon, .16), weapon[1], 1.6)} if weapon else {}
    for side in ('l', 'r'):
        shoulder, elbow, wrist = (pose[f'{name}_{side}'] for name in ('upperarm', 'lowerarm', 'hand'))
        parts['forearm_'+side] = (mix(elbow, wrist, .06), wrist, 3.2)
        parts['elbow_'+side] = (mix(shoulder, elbow, .69), elbow, 3.8)
    return parts


def gaps(pose, weapon):
    proxies = body_proxies(pose)
    return {(part, region): closest_segments(a, b, c, d)-width-radius
            for part, (a,b,width) in segments(pose, weapon).items()
            for region, (c,d,radius) in proxies.items()}


def interpolate_weapon(before, after, amount):
    """Move the grip and rotate the blade without shortening the span mid-frame."""
    start = mix(before[0], after[0], amount)
    axis_a, axis_b = sub(before[1], before[0]), sub(after[1], after[0])
    length_a, length_b = math.hypot(*axis_a), math.hypot(*axis_b)
    a, b = unit(axis_a), unit(axis_b)
    cosine = clamp(dot(a, b), -1.0, 1.0)
    if cosine < -.999 or min(length_a, length_b) < .01:
        # A near-180-degree change is undersampled. Do not assume a rotation axis.
        return start, mix(before[1], after[1], amount)
    if cosine > .999:
        direction = unit(mix(a, b, amount))
    else:
        turn = math.acos(cosine)
        direction = scale(add(scale(a, math.sin(turn*(1-amount))), scale(b, math.sin(turn*amount))), 1/math.sin(turn))
    return start, add(start, scale(direction, length_a+(length_b-length_a)*amount))


def swept_gaps(pose_a, weapon_a, pose_b, weapon_b, subdivisions=4):
    """Subsample the interval between captured poses, in matching spaces."""
    result = {}
    for n in range(subdivisions+1):
        portion = n/subdivisions
        pose = {bone: mix(point, pose_b[bone], portion) for bone, point in pose_a.items()}
        weapon = interpolate_weapon(weapon_a, weapon_b, portion) if weapon_a and weapon_b else None
        for pair, value in gaps(pose, weapon).items():
            if pair not in result or value < result[pair][0]:
                result[pair] = (value, portion)
    return result


BONES = ('pelvis', 'spine_02', 'spine_05', 'neck_01', 'neck_02', 'head',
         'upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r')
