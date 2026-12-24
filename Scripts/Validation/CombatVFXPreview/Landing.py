"""The greatsword drives into the ground, lifting broken copper and stone above a low pressure front."""

from math import cos, sin, exp
from random import Random


COAL = (0.095, 0.035, 0.021)
RUST = (0.36, 0.055, 0.023)
COPPER = (2.82, 0.47, 0.096)
HOT = (8.9, 4.6, 1.9)
SOIL = (0.25, 0.155, 0.09)


def sat(x):
    return max(0.0, min(1.0, x))


def polar(a, r, z):
    return (r * cos(a), r * sin(a), z)


def puff(fx, p, w, h, color, alpha, seed, mode="dust"):
    # Tilt towards the gameplay camera. Stretch and roll around the same birth axis.
    roll = (seed - 0.5) * 1.25
    u, v = cos(roll), sin(roll)
    fx.card(p, (-0.25 * w * v, w * u, w * v), (-0.25 * h * u, -h * v, h * u), color, alpha, mode, seed)


def compression(fx, t, z):
    if t > 0.155:
        return
    energy = sat(1 - t / 0.155)
    for i, y in enumerate((-45, 31, 49)):
        rows = []
        for j in range(7):
            u = j / 6
            h = (1 - u) * (135 - 20 * i) * energy**3
            w = (22 if i == 1 else 9) * (0.25 + u)
            rows.append(
                [
                    (
                        (37 + h * 0.15, y * (1 + 0.002 * h) + w * k, z + 5 + h),
                        u,
                        0.5 + 0.5 * k,
                        HOT if k == 0 else COPPER,
                        energy * u,
                    )
                    for k in (-1, 0, 1)
                ]
            )
        fx.strip(rows, "body", 0.23 * i)
    puff(fx, (15, 0, z + 17), 175 + 200 * t, 61, COPPER, energy, 0.5, "soft")
    puff(fx, (6, 0, z + 13), 125, 24, HOT, energy, 0.5, "soft")


def pressure(fx, t, z):
    rng = Random(351)
    for i in range(13):
        a = i * 0.483 + rng.uniform(-0.09, 0.09)
        arc = rng.uniform(0.27, 0.62)
        phase = rng.random()
        age = t - 0.015 - 0.028 * phase
        reach = rng.uniform(535, 600)
        if not 0 < age < 0.39:
            continue
        radius = 38 + (reach - 38) * (1 - (1 - sat(age / 0.32)) ** 2)
        alpha = sat((0.39 - age) / 0.23)
        for offset, width, color, opacity in (
            (-37, 81, RUST, 0.43),
            (0, 27, COPPER, 0.42),
            (8, 6, HOT, 0.61),
            (-53, 5, COPPER, 0.46),
        ):
            rows = []
            floor = fx.ground(*polar(a, 440, 0)[:2])
            if floor is None:
                continue
            for j in range(13):
                u = j / 12
                theta = a + arc * (u - 0.5)
                curl = sin(6 * u + phase * 8)
                crest = radius + offset + curl * 4 + offset * 0.35 * u
                lift = z + 17 + 8 * curl + phase * 19
                lift += (floor - z) * min(1.0, radius / 440)
                rows.append(
                    [
                        (
                            polar(theta, crest + width * k, lift + width * 0.13 * k),
                            u,
                            0.5 + 0.5 * k,
                            color,
                            alpha * opacity * sin(3.14159 * u),
                        )
                        for k in (-1, 0, 1)
                    ]
                )
            fx.strip(rows, "body" if width > 10 else "thread", phase)


def plume(fx, a, reach, height, width, age, seed, z):
    if not 0 < age < 0.54:
        return
    rng = Random(seed)
    extent = 1 - exp(-age * 15)
    fade = sat((0.54 - age) / 0.34)
    heat = sat((0.33 - age) / 0.25)
    foot = 28 + 185 * age
    twist = rng.uniform(-0.24, 0.24)

    def point(u, side, depth):
        r = foot + reach * extent * (u * 0.72 + 0.28 * u * u) + depth
        h = height * extent * u * (1.12 - 0.18 * u) - 320 * age * age * u
        theta = a + twist * u * u
        return (r * cos(theta) - side * sin(theta), r * sin(theta) + side * cos(theta), z + 8 + max(0, h))

    # Scattered clods at the leading edge, copper light leaking between them.
    for i in range(11):
        u = rng.uniform(0.22, 1.04)
        size = width * rng.uniform(0.27, 0.71) * (0.58 + extent * 0.6)
        p = point(u, rng.uniform(-0.58, 0.58) * width, rng.uniform(-0.35, 0.35) * width)
        noise = rng.random()
        puff(fx, p, size, size * 1.15, COAL if i % 3 else SOIL, 0.63 * fade, noise)
        puff(
            fx,
            (p[0] - 6, p[1], p[2] - size * 0.27),
            size * 0.85,
            size * 0.75,
            RUST if u > 0.54 else COPPER,
            0.41 * heat,
            noise,
        )

    if heat == 0:
        return
    # As the plume cools, its root tears away first.
    for i in range(9):
        side = rng.uniform(-0.68, 0.68) * width
        depth = rng.uniform(-0.5, 0.35) * width
        span = rng.uniform(0.36, 1.08)
        bend = width * rng.uniform(-0.65, 0.65)
        noise = rng.random()
        size = width * (0.8, 0.44, 0.24, 0.135, 0.083, 0.052, 0.042, 0.028, 0.017)[i]
        rows = []
        for j in range(10):
            u = j / 9
            s = span * (u + (1 - u) * (1 - heat) * 0.58)
            w = size * (0.16 + sin(3.14 * u) ** 0.7) * (0.84 + 0.16 * sin(14 * u + noise * 7))
            mid = side * s + bend * sin(3.14 * s)
            alpha = (
                heat
                * (0.49 + 0.51 * sin(s * 17 + noise * 7) ** 2)
                * sin(3.14159 * u) ** 0.59
                * (0.55 + 0.4 * sin(u * 9 + noise * 11) ** 2)
            )
            rows.append(
                [
                    (
                        point(s, mid + w * k, depth * s + abs(k) * w * 0.45),
                        u,
                        0.5 + 0.5 * k,
                        (RUST if i == 0 else COPPER) if k else (COPPER if i < 2 else HOT),
                        alpha,
                    )
                    for k in (-1, 0, 1)
                ]
            )
        fx.strip(rows, "body" if i < 5 else "thread", noise)


def debris(fx, a, height, age, seed, z):
    rng = Random(89 + seed)
    for i in range(47):
        heavy = i < 9
        dt = age - rng.uniform(0, 0.085)
        theta = a + rng.uniform(-0.24, 0.24)
        distance = rng.uniform(135, 580)
        peak = rng.uniform(0.16, 1.25) * height
        duration = 0.46 + 0.38 * (peak / 400) ** 0.5 if heavy else rng.uniform(0.21, 0.57)
        size = rng.uniform(1.9, 8.2) if heavy else rng.uniform(0.52, 1.95)
        spin = rng.uniform(-17, 17)
        q = dt / duration
        if not 0 < q < 1:
            continue
        alpha = sat((1 - q) * 4)
        r = 30 + (distance - 30) * (1 - (1 - q) ** (1.3 if heavy else 2.4))
        h = z + 4 + 4 * peak * q * (1 - q)
        p = polar(theta, r, h)
        if heavy:
            # Three faces share a rotating ridge. The hot underside cools in flight.
            b = spin * dt + theta
            dx, dy = size * cos(theta), size * sin(theta)
            x, y, _ = p
            l = (x - dx * cos(b), y - dy * cos(b), h - size * sin(b))
            tip = (x + 1.45 * dx * cos(b), y + 1.45 * dy * cos(b), h + 1.45 * size * sin(b))
            edge = (x - dy, y + dx, h + 0.32 * size)
            ridge = (x - dx * sin(b) + 0.4 * dy, y - dy * sin(b) - 0.4 * dx, h + size * cos(b))
            fx.tri(l, tip, edge, COAL, alpha)
            fx.tri(l, edge, ridge, SOIL, alpha)
            fx.tri(tip, edge, ridge, COPPER if dt < 0.1 else COAL, alpha)
        else:
            trail = min(0.9 * q, 0.013 / duration)
            prev = q - trail
            old_r = 30 + (distance - 30) * (1 - (1 - prev) ** 2.4)
            dr, dh = (r - old_r) * 0.5, 2 * peak * (q * (1 - q) - prev * (1 - prev))
            axis = polar(theta, dr, dh)
            fx.card(
                p,
                axis,
                polar(theta + 1.57, size, 0.42 * size),
                HOT if q < 0.57 else COPPER,
                alpha,
                "thread",
                0.33,
            )
            puff(fx, p, 3 * size, 2 * size, COPPER, alpha * 0.46, 0.5, "soft")


def draw(fx, t, hit):
    # This preview opens on contact. No target reaction is implied.
    if t < 0 or t >= 1.1:
        return
    z = fx.ground(0, 0)
    if z is None:
        return
    compression(fx, t, z)
    pressure(fx, t, z)
    # Short, turbulent pressure pulses break the uniform radial contour.
    rng = Random(1901)
    for i in range(84):
        a = rng.uniform(-2.1, 2.1)
        phase = rng.random()
        age = t - 0.026 - 0.105 * phase
        speed = rng.uniform(180, 560)
        lift = rng.uniform(18, 135)
        width = rng.uniform(34, 98)
        q = age / 0.51
        if not 0 < q < 1:
            continue
        r = 55 + speed * (1 - (1 - q) ** 2)
        p = polar(a, r, z + lift * 4 * q * (1 - q))
        puff(
            fx,
            p,
            width * (0.5 + q),
            width * 0.72,
            COAL if i % 3 else SOIL,
            0.78 * sat(q * 9) * (1 - q),
            phase,
        )
        if q < 0.4:
            puff(fx, p, width * 0.73, width * 0.51, COPPER, 0.41 * (1 - q / 0.4), phase)
    # Lift small uneven clumps of heated earth between the primary jets.
    for i in range(94):
        a = rng.uniform(-2.32, 2.32)
        age = t - rng.uniform(0.013, 0.109)
        distance = rng.uniform(66, 269)
        height = rng.uniform(31, 157) * (0.78 + 0.39 * cos(a))
        phase = rng.random()
        q = age / rng.uniform(0.17, 0.39)
        if not 0 < q < 1:
            continue
        r = distance * (1 - (1 - q) ** 3)
        h = z + height * (1 - (1 - q) ** 2)
        size = (16 + phase * 32) * (0.5 + q)
        pos = polar(a, r, h)
        alpha = sat(q * 6) * (1 - q)
        puff(fx, pos, size, size * 1.32, COAL, alpha, phase)
        inner = polar(a, r - 7, h - size * 0.46)
        puff(fx, inner, size * 0.91, size, COPPER, alpha * 0.53 * sat((0.76 - q) * 2), phase)
        if i % 3 and q < 0.52:
            # Small, short-lived hot core. Keep the cooling front dark.
            puff(fx, inner, size * 0.36, size * 0.62, HOT, alpha * 0.27 * (1 - q / 0.52), phase)
    # Angle, outward travel, elevation, half width, ignition delay.
    jets = (
        (-0.51, 256, 305, 69, 0.019),
        (0.53, 234, 201, 71, 0.035),
        (1.35, 303, 126, 61, 0.014),
        (-1.26, 248, 118, 48, 0.042),
        (1.73, 212, 86, 39, 0.033),
        (-2.06, 224, 58, 35, 0.023),
        (2.39, 210, 39, 27, 0.036),
        (-2.94, 155, 23, 17, 0.017),
    )
    for i, (a, reach, height, width, delay) in enumerate(jets):
        age = t - delay
        plume(fx, a, reach, height, width, age, i, z)
        debris(fx, a, height, age, i, z)
        x, y, _ = polar(a, reach, 0)
        ground = fx.ground(x, y)
        q = (age - 0.09) / 0.73
        if ground is None or not 0 < q < 1:
            continue
        alpha = sat(q * 10) * (1 - q)
        fx.card(
            (x, y, ground + 4), polar(a, 150, 0), polar(a + 1.57, 74, 0), COAL, 0.55 * alpha, "dust", i / 8
        )
        for j in range(4):
            p = polar(a + (j - 1.5) * 0.14, reach + q * (113 + 31 * j), ground + 17 + q * 41)
            puff(fx, p, 63 + q * 45, 35 + q * 33, SOIL, 0.58 * alpha, (i + j) % 8 / 8)
