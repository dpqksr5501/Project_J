"""왼쪽 칼끝에서 풀린 검격이 표적 앞에서 한 번 압축되고 오른쪽으로 흩어진다.

011240 20.6–21.6의 앞서가는 날만 취하고 몸을 감싸는 회전은 뺀다.
124854 13.2의 접점 집중을 따르되 비행체는 만들지 않는다.
"""

from math import cos, exp, sin, pi
from random import Random


# In this comparison all inputs, seeds, timing and pigments stay fixed.
SEPARATE = globals().get("LAYOUT") == "parallel"
ARC = globals().get("LAYOUT") == "arc"
# This particular forward cut. Shape in the ground plane is independent of elevation.
HALF_SPAN = 350.0
TIP_SETBACK = 140.0
HALF_ANGLE = 1.32
TIP_COMPRESSION = 0.19
# Keep the sweep wide but its cross-section shallow in plan. In local space the
# filaments lie on a slight bank, independent of the active camera.
DEPTH_FACTOR = 0.24
BANK = 0.15

INK = (0.016, 0.009, 0.078)
IRIS = (0.34, 0.12, 0.91)
BLUE = (0.12, 0.35, 0.97)
ICE = (3.9, 6.3, 9.9)
LILAC = (3.3, 1.71, 6.4)

# Depth, elevation, release delay, time across, number of filaments
FOLDS = (
    (76, 32, 0.004, 0.185, 6),
    (29, 9, 0.000, 0.164, 11),
    (-4, -2, 0.024, 0.145, 8),
    (-49, -31, 0.038, 0.159, 7),
    (-93, -39, 0.061, 0.132, 4),
)


def ramp(x):
    x = min(1.0, max(0.0, x))
    return x * x * (3 - 2 * x)


def spine(u, t, fold):
    depth, height, delay, duration, _ = fold
    side = 2 * u - 1
    launch = ramp((t - delay * 0.36) / 0.082)
    open_out = ramp((t - 0.105) / 0.28)
    # The left end grows from the sword, the right end lifts as it unravels.
    spread = launch * (0.77 + 0.38 * side**2 + 0.55 * open_out)
    x = 54 + launch * (290 - 172 * side**2) + depth * spread + 34 * open_out
    y = (-116 + 42 * u) * (1 - launch) + 350 * side * launch
    z = 99 + 17 * side + height * spread + launch * (18 * sin(6 * u - 0.5) + 51 * u**5)
    # A common waist and two lifted wings. The layers peel apart at different rates.
    phase = depth * 0.029
    if SEPARATE:
        z += launch * (0.23 * depth + 5 * sin(6 * u + phase) + 14 * side)
        y += launch * (depth * 0.23 - 28 * side * abs(phase))
    else:
        z += launch * (side * 54 * sin(phase + 1.9) + 17 * sin(7 * u + phase + t * 5) - 0.36 * height)
    if ARC:
        # Retain the crossing paths of the original cut. Bow only their shared plan
        # and let the individual fronts pass one another around the contact.
        angle = HALF_ANGLE * side
        bend = (1 - cos(angle)) / (1 - cos(HALF_ANGLE))
        # Keep curvature through the middle while preserving the apex and both tips.
        setback = TIP_SETBACK * bend * (0.90 + 0.10 * bend)
        twist = 32 * sin(6.1 * u + phase + t * 3) * sin(pi * u)
        front = 54 + launch * (290 - setback) + 25 * open_out
        layer = launch * twist + 0.78 * depth * spread
        x = front + DEPTH_FACTOR * layer
        y = (-116 + 42 * u) * (1 - launch) + launch * (HALF_SPAN + depth * 0.12) * sin(angle) / sin(HALF_ANGLE)
        # Leave the waist and local filaments intact. Ease only the outer third.
        z += (105 - z) * TIP_COMPRESSION * ramp((abs(side) - 0.34) / 0.66)
        z += BANK * layer * sin(pi * u)
    return x, y, z


def side_bias(seed, u):
    return (u - 0.5) * (seed - 0.5) * 89.0


def ribbon(fx, t, fold, start, end, speed, offset, slope, width, color, strength, seed, mode):
    _, _, delay, duration, _ = fold
    age = t - delay
    span = duration / speed
    front = age / span + 0.16 * ramp(age / 0.083)
    lo = max(start, (age - 0.22) / span)
    hi = min(end, front)
    if hi - lo < 0.008:
        return
    rows = []
    count = max(5, int(40 * (hi - lo)))
    for i in range(count + 1):
        a = i / count
        u = lo + a * (hi - lo)
        local = age - u * span + 0.016
        fade = (1 - ramp((local - 0.044) / 0.176)) * ramp((t + 0.005) / 0.041)
        x, y, z = spine(u, t, fold)
        dispersion = 0.48 if SEPARATE else 1.0
        z += dispersion * (offset + slope * (u - 0.5)) * (0.68 + 3 * local)
        if mode == "thread":
            z += dispersion * ((8 + 13 * seed) * sin(u * 5.8 + seed * 7.0 + t * 4.0) + side_bias(seed, u))
        grain = offset * 1.3 + 12 * sin(6 * u + seed * 5)
        x += grain * (0.38 if ARC else 1.0)
        w = width * (0.025 + 0.975 * sin(pi * a) ** 0.73)
        if mode == "body":
            fade *= 0.56 + 0.42 * sin(u * 14 + seed * 7 - t * 6) ** 2
        # Roll the cross section so adjacent layers occupy different depths.
        roll = 1.2 * sin(5 * u + seed * 3)
        if ARC:
            roll *= 0.36 if mode == "body" else 0.72
        rows.append(
            [
                (
                    (x + d * w * roll, y, z + d * w),
                    a,
                    0.5 + d * 0.5,
                    color,
                    strength * fade * ramp(a * 7) * ramp((1 - a) * 12),
                )
                for d in (-1, 0, 1)
            ]
        )
    fx.strip(rows, mode, seed)


def shard(fx, origin, age, lifetime, velocity, size, color):
    if not 0 <= age < lifetime:
        return
    vx, vy, vz = velocity
    drag = (1 - exp(-5 * age)) * 0.2
    x, y, z = origin
    x += vx * drag
    y += vy * drag
    z += vz * drag - 345 * age**2
    if z < 1:
        return
    fade = 1 - ramp(age / lifetime)
    length = 0.025 * fade + 0.006
    w = size * (0.38 + 0.62 * abs(sin(21 * age + size * 4)))
    fx.tri(
        (x - vx * length, y - vy * length, z - (vz - 690 * age) * length),
        (x, y - w, z + w),
        (x + w, y + w, z - w),
        color,
        0.9 * fade,
    )
    if size > 1.6:
        fx.card((x, y, z), (0, w * 4, 0), (0, 0, w * 3), color, 0.22 * fade)


def draw(fx, t, hit):
    if not 0 <= t < 1.1:
        return

    for k, fold in enumerate(FOLDS):
        rng = Random(283 + k)
        tint = BLUE if k in (1, 2) else IRIS
        hot = ICE if k in (1, 2, 3) else LILAC
        if t < 0.5:
            ribbon(fx, t, fold, 0.01, 0.99, 1, -4, 8, 36, INK, 0.78, 0.18 * k, "body")
            for j in range(9):
                u = rng.uniform(0, 0.89)
                ribbon(
                    fx,
                    t,
                    fold,
                    u,
                    min(1, u + rng.uniform(0.09, 0.42)),
                    rng.uniform(0.91, 1.08),
                    rng.uniform(-18, 16),
                    rng.uniform(-13, 16),
                    rng.uniform(7, 21),
                    tint,
                    rng.uniform(0.19, 0.45),
                    rng.random(),
                    "body",
                )
            for j in range(fold[-1]):
                lead = j == 0
                u = 0.012 * k if lead else rng.uniform(0, 0.79)
                end = 1 - 0.021 * k if lead else min(1, u + rng.uniform(0.24, 0.71))
                args = (
                    fx,
                    t,
                    fold,
                    u,
                    end,
                    1.12 if lead else rng.uniform(0.77, 1.19),
                    0 if lead else rng.uniform(-17, 17),
                    rng.uniform(-36, 36),
                )
                seed = rng.random()
                if lead:
                    ribbon(*args, 7, tint, 0.52, seed, "body")
                ribbon(
                    *args,
                    2.28 if lead else rng.uniform(0.79, 1.97),
                    hot if j % 3 != 2 else tint,
                    0.95 if lead else 0.76,
                    seed,
                    "thread",
                )

        # Flakes inherit the shear of the crest, then separate under drag.
        rng = Random(370 + k)
        for i in range(16):
            s = rng.uniform(0.11, 0.85)
            born = fold[2] + s * fold[3] * 0.81 + rng.uniform(0.003, 0.054)
            dt = t - born
            span = rng.uniform(0.118, 0.31)
            seed = rng.random()
            speed = rng.uniform(405, 1160)
            climb = rng.uniform(-325, 470)
            lift = rng.uniform(-30, 30)
            width = rng.uniform(0.59, 2.32)
            if dt < 0 or dt > span:
                continue
            x, y, z = spine(s, born, fold)
            rows = []
            for j in range(8):
                u = j / 7
                tick = max(0.0, dt - (1 - u) * (0.041 + 0.048 * seed))
                travel = speed * tick / (1.0 + 2.5 * tick)
                px = x + travel * (0.91 - 1.78 * s) + 28 * seed
                py = y + travel
                pz = z + lift + tick * climb - 275 * tick * tick
                alpha = (1 - ramp(dt / span)) * ramp(dt / 0.044)
                w = width * sin(pi * u) ** 0.6
                rows.append([((px, py, pz + v * w), u, 0.5 + 0.5 * v, hot, alpha) for v in (-1, 0, 1)])
            fx.strip(rows, "thread", seed)
        rng = Random(190 + k)
        for _ in range(35):
            u = rng.triangular(0.02, 0.96, 0.52)
            birth = fold[2] + u * fold[3] * 0.83 + rng.uniform(0.009, 0.078)
            origin = spine(u, birth, fold)
            velocity = (
                rng.uniform(-100, 250) - 280 * (u - 0.5),
                rng.uniform(140, 740),
                rng.uniform(-290, 370),
            )
            shard(
                fx,
                origin,
                t - birth,
                rng.uniform(0.12, 0.45),
                velocity,
                rng.uniform(0.53, 2.31),
                rng.choice((ICE, LILAC, BLUE, hot)),
            )

    # Only the lower wake stirs the surface. No projected mark in open air.
    for i, (x, y) in enumerate(((170, -212), (244, -103), (237, 82), (153, 249))):
        age = t - 0.13 - 0.023 * i
        if 0 < age < 0.34:
            floor = fx.ground(x, y)
            if floor is not None and -16 < floor < 22:
                alpha = ramp(age / 0.06) * (1 - ramp(age / 0.34))
                fx.card(
                    (x, y + 106 * age, floor + 9 + 46 * age),
                    (7, 50 + 100 * age, 0),
                    (0, 0, 15 + 60 * age),
                    (0.21, 0.17, 0.19),
                    0.39 * alpha,
                    "dust",
                    0.3 * i,
                )

    if hit is None:
        return
    age, point = hit
    if 0 <= age < 0.104:
        glow = 1 - ramp(age / 0.104)
        fx.card(point, (0, 66, 11), (0, -5, 36), BLUE, 0.64 * glow)
        fx.card(point, (0, 47, 9), (0, -2, 9), (9, 9, 10), glow)
        fx.card(point, (0, 8, 36), (0, 5, -1), ICE, glow)
    rng = Random(317)
    for _ in range(51):
        velocity = rng.uniform(-420, 340), rng.uniform(-570, 850), rng.uniform(-460, 550)
        shard(
            fx,
            point,
            age,
            rng.uniform(0.08, 0.38),
            velocity,
            rng.uniform(1, 3.7),
            rng.choice((ICE, LILAC, (7, 7, 9))),
        )
