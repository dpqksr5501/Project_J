"""Authoritative in-place starter travel profiles in source seconds and centimetres."""

# Times are in source-sequence seconds, before montage or ability play rate.
# Intermediate keys set travel landmarks without stopping the character.
TRAVEL = {
    'Light.1': ((.12, 0), (.445, 18), (.63, 42)),
    'Light.2': ((.06, 0), (.39, 34), (.65, 53)),
    'Light.3': ((.09, 0), (.31, 17), (.60, 38)),
    'Heavy': ((.27, 0), (.49, 34), (.64, 60)),
    'Quick': ((.045, 0), (.108, 6.7), (.225, 16)),
    'QuickFollow': ((0, 0), (.28, 42), (.53, 59)),
    'Release': ((.48, 0), (.664, 28.1), (.815, 42)),
    'Finisher': ((1.38, 0), (1.707, 18.5), (1.975, 44)),
    'ChordLunge': ((.405, 0), (.549, 21.4), (.725, 65)),
    'SprintAttack': ((.085, 0), (.508, 162.4), (.735, 280)),
    'Air.Light': ((.02, 0), (.16, 17), (.40, 45)),
    'Air.Heavy': ((.06, 0), (.23, 32), (.52, 72)),
    'MovementDash': ((.015, 0), (.108, 349), (.221, 774), (.315, 1000)),
}


def travel_curve(keys):
    widths = [b[0] - a[0] for a, b in zip(keys, keys[1:])]
    speeds = [(b[1] - a[1]) / width for a, b, width in zip(keys, keys[1:], widths)]
    assert all(speed > 0 for speed in speeds)
    # Monotone cubic tangents. Endpoints ease in/out and internal knots share
    # a velocity so the blend between movement phases has no artificial stop.
    tangents = [0.0]
    for h0, h1, v0, v1 in zip(widths, widths[1:], speeds, speeds[1:]):
        w0, w1 = 2 * h1 + h0, h1 + 2 * h0
        tangents.append((w0 + w1) / (w0 / v0 + w1 / v1))
    tangents.append(0.0)

    def sample(time):
        if time <= keys[0][0]:
            return keys[0][1]
        for index, width in enumerate(widths):
            start, distance = keys[index]
            stop, next_distance = keys[index + 1]
            if time <= stop:
                t = (time - start) / width
                t2, t3 = t * t, t * t * t
                return (distance + (next_distance - distance) * (3 * t2 - 2 * t3)
                        + width * (tangents[index] * (t3 - 2 * t2 + t)
                                   + tangents[index + 1] * (t3 - t2)))
        return keys[-1][1]

    return sample
