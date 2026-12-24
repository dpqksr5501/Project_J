"""Standalone, unsaved PIE look development. See README for the supported command."""

import json
import math
import os
from pathlib import Path
import random
import runpy
import sys
import unreal as u

args = u.SystemLibrary.get_command_line().lower().split()
if not all(flag in args for flag in ("-renderoffscreen", "-unattended", "-noautosave")):
    raise RuntimeError("Run in a fresh, offscreen UnrealEditor-Cmd process only")
here = Path(__file__).resolve().parent
project = here.parents[2]
tmp = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"]).resolve().parent
folder = tmp / "reel"
folder.mkdir(parents=True, exist_ok=False)
preview = os.environ["PJ_VFX_CASE"]
overhead = preview == "arc-top"
layout = "arc" if overhead else preview
case = "spell" if layout in ("parallel", "arc") else layout
scenes = {
    "reference": [("basic", "LMB", 205), ("rush", "Shift+G", 122)],
    "spell": [("spell", "LMB", 120)],
    "land": [("land", "W+R", 146)],
}[case]
sys.path.insert(0, str(project / "Scripts/Authoring"))
from GreatswordRoutes import arc, line

sys.path.insert(0, str(here))
if case != "reference":
    from Drawing import Drawing

SHADER = (here / ("Greatsword.hlsl" if case == "reference" else "Drawing.hlsl")).read_text(encoding="utf-8")
if case != "reference":
    draw = runpy.run_path(
        str(here / ("Spellblade.py" if case == "spell" else "Landing.py")), init_globals={"LAYOUT": layout}
    )["draw"]

ed = u.MaterialEditingLibrary
kit = {}
cinders, dust, impact = 0.79, 0.86, 1.0


def trial_shapes(art):
    if art == "G01":
        return arc(7.8, 138.0)
    if art == "G25":
        return arc(8.05, 164.0)
    if art == "G26":
        return line(0.0, 10.35, 3.15)
    if art == "G08":
        return line(0.0, 0.35, 4.75)
    raise ValueError(art)


def range_notifies():
    library = u.AnimationLibrary
    found = {}
    for art in ("G01", "G25", "G26", "G08"):
        mont = u.load_asset("/Game/Anim_Assets/Great_Sword/Animations/Sword/Montage/Arts/AM_GS_" + art)
        notes = [evt.get_editor_property("notify") for evt in library.get_animation_notify_events(mont)]
        notes = [n for n in notes if isinstance(n, u.Project_JAnimNotify_EffectContact)]
        assert notes, art
        found[art] = [(n, list(n.get_editor_property("strokes"))) for n in notes]
    return found


def set_range(expanded):
    if "saved_notifies" not in kit:
        kit["saved_notifies"] = range_notifies()
    for art, entries in kit["saved_notifies"].items():
        for notify, original in entries:
            if expanded:
                strokes = []
                for x, y, ex, ey, r in trial_shapes(art):
                    st = u.Project_JEffectStroke()
                    put(st, "start", u.Vector(100 * x, 100 * y, -6))
                    put(st, "end", u.Vector(100 * ex, 100 * ey, -6))
                    put(st, "radius", 100 * r)
                    strokes.append(st)
            else:
                strokes = original
            put(notify, "strokes", strokes)
            assert len(notify.get_editor_property("strokes")) == len(original)
    note("Authority contact range " + ("expanded" if expanded else "baseline"))


def put(o, k, v):
    o.set_editor_property(k, v)


def note(msg):
    with (tmp / "capture-status.txt").open("a", encoding="utf8") as f:
        f.write(str(msg) + "\n")


def material():
    rec = json.loads((here / "Materials.json").read_text())
    tex = [u.load_asset(r) for r in rec]
    assert all(tex), rec
    note("Texture sources " + str([(r, t.get_name()) for r, t in zip(rec, tex)]))
    mat = u.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_PreviewBladeSilk", "/Game/__SwordLookdevPreview", u.Material, u.MaterialFactoryNew()
    )
    assert mat
    put(mat, "blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
    put(mat, "two_sided", True)
    put(mat, "shading_model", u.MaterialShadingModel.MSM_UNLIT)
    node = ed.create_material_expression(mat, u.MaterialExpressionCustom, -220, 0)
    put(node, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT4)
    put(node, "code", SHADER)
    sources = []
    for name, cls in [
        ("Exposure", u.MaterialExpressionEyeAdaptation),
        ("UV", u.MaterialExpressionTextureCoordinate),
        ("VC", u.MaterialExpressionVertexColor),
        ("Clock", u.MaterialExpressionTime),
        ("Brush", u.MaterialExpressionTextureObject),
        ("Grain", u.MaterialExpressionTextureObject),
        ("Vapor", u.MaterialExpressionTextureObject),
        ("BloomMask", u.MaterialExpressionTextureObject),
    ]:
        n = ed.create_material_expression(mat, cls, -600, len(sources) * 150)
        p = u.CustomInput()
        put(p, "input_name", name)
        if cls == u.MaterialExpressionTextureObject:
            put(n, "texture", tex[("Brush", "Grain", "Vapor", "BloomMask").index(name)])
        sources.append((name, n, p))
    put(node, "inputs", [s[2] for s in sources])
    # A vertex colour's default output is RGB; append its alpha explicitly.
    for name, n, p in sources:
        if name == "VC":
            app = ed.create_material_expression(mat, u.MaterialExpressionAppendVector, -420, 110)
            assert ed.connect_material_expressions(n, "", app, "A") and ed.connect_material_expressions(
                n, "A", app, "B"
            )
            n = app
        assert ed.connect_material_expressions(n, "", node, name), name
    for emissive, prop in [
        (True, u.MaterialProperty.MP_EMISSIVE_COLOR),
        (False, u.MaterialProperty.MP_OPACITY),
    ]:
        m = ed.create_material_expression(
            mat, u.MaterialExpressionComponentMask, 90, 0 if emissive else 170
        )
        for k in "rgb":
            put(m, k, emissive)
        put(m, "a", not emissive)
        assert ed.connect_material_expressions(node, "", m, "Input")
        assert ed.connect_material_property(m, "", prop)
    errs = ed.recompile_material(mat)
    assert not errs, errs
    kit["material"] = mat
    kit["textures"] = tex
    note("Material compiled")


def new_actor(world, cls, at):
    game = u.get_default_object(u.GameplayStatics)
    tm = u.Transform(location=at)
    obj = game.call_method(
        "BeginDeferredActorSpawnFromClass",
        (world, cls, tm, u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN),
    )
    return game.call_method("FinishSpawningActor", (obj, tm))


def setup(world, pawn):
    origin = pawn.get_actor_location()
    actor = new_actor(world, u.Actor.static_class(), origin)
    comp = actor.call_method(
        "AddComponentByClass", (u.ProceduralMeshComponent.static_class(), False, u.Transform(), False)
    )
    assert comp
    comp.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    comp.set_cast_shadow(False)
    comp.set_material(0, kit["material"])
    actor.set_actor_location(origin, False, True)
    glow = new_actor(world, u.PointLight.static_class(), origin)
    lc = glow.get_component_by_class(u.PointLightComponent)
    lc.set_mobility(u.ComponentMobility.MOVABLE)
    lc.set_editor_property("cast_shadows", False)
    lc.set_attenuation_radius(220)
    lc.set_intensity(0.0)
    lc.set_light_color(u.LinearColor(1.0, 0.19, 0.047, 1.0))
    kit.update(
        comp=comp,
        actor=actor,
        origin=origin,
        light=glow,
        lc=lc,
        hist=[],
        streaks=[],
        tick=0,
        last_tag="",
        last_mont="",
        stats={},
        amp=0.0,
    )
    note("Live mesh " + str(comp.create_mesh_section_linear_color.__doc__).split("\n")[0])


def sat(x):
    return min(1.0, max(0.0, x))


def update(tag, j, world, pawn, m, at):
    now = u.GameplayStatics.get_time_seconds(world)
    name = m.get_name() if m else ""
    if j == 0:
        kit.update(
            pool=[],
            issued=set(),
            landed=0,
            probes=0,
            events=[],
            flecks=[],
            contacts=[],
            last_hit=0,
            done=set(),
            rng=random.Random(97),
        )
    rng = kit["rng"]
    events = kit["events"]
    sparks = kit["flecks"]
    origin = kit["origin"]
    if m and name not in kit["done"]:
        contacts = [
            u.AnimationLibrary.get_anim_notify_event_trigger_time(e)
            for e in u.AnimationLibrary.get_animation_notify_events(m)
            if isinstance(e.get_editor_property("notify"), u.Project_JAnimNotify_EffectContact)
        ]
        if not contacts:
            contacts = [
                u.AnimationLibrary.get_anim_notify_event_trigger_time(e)
                for e in u.AnimationLibrary.get_animation_notify_events(m)
                if isinstance(
                    e.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_MeleeHit
                )
            ]
        if contacts and at >= min(contacts):
            kit["done"].add(name)
            typ = (
                0 if name.endswith("01") else 1 if name.endswith("25") else 2 if name.endswith("26") else 3
            )
            f = pawn.get_actor_forward_vector()
            right = pawn.get_actor_right_vector()
            loc = pawn.get_actor_location() - origin
            if typ != 3:
                events.append((now, loc, f, right, typ))
            kit["stats"][name] = kit["stats"].get(name, 0) + 1
            note("release %s frame %d notify %.3f" % (name, j, min(contacts)))

    if tag == "rush":
        position = pawn.get_actor_location() - origin
        if j == 0:
            kit.update(start=position, prev=position, step=position, peak=0.0, stable=0, arrived=False)
        step = (position - kit["prev"]).length()
        kit["peak"] = max(step, kit["peak"])
        kit["prev"] = position
        forward = pawn.get_actor_forward_vector()
        side = pawn.get_actor_right_vector()
        if not kit["arrived"] and (position - kit["step"]).length() > 215:
            kit["step"] = position
            events.append((now, position, forward, side, 3))
        if not kit["arrived"] and (position - kit["start"]).length() > 320 and kit["peak"] > 8:
            kit["stable"] = kit["stable"] + 1 if step < max(3.0, kit["peak"] * 0.14) else 0
            if kit["stable"] >= 2:
                kit["arrived"] = True
                events.append((now, position, forward, side, 4))
                note(
                    "Arrival at frame %d; travelled %.0f cm; peak step %.1f; end step %.1f"
                    % (j, (position - kit["start"]).length(), kit["peak"], step)
                )
    hits = kit["target"].get_editor_property("strike_stats").get_editor_property("hit_count")
    if hits > kit["last_hit"]:
        pt = kit["target"].get_actor_location() - origin + u.Vector(0, 0, 24)
        kit["hit_art"] = name
        kit.setdefault("beat_at_hit", {})[now] = name
        kit["contacts"].append(
            (now, pt, pawn.get_actor_forward_vector(), pawn.get_actor_right_vector(), hits)
        )
        for i in range(37):
            vel = u.Vector(rng.uniform(-185, 260), rng.uniform(-335, 335), rng.uniform(-95, 260))
            sparks.append(
                (
                    now,
                    pt + u.Vector(rng.uniform(-9, 9), rng.uniform(-9, 9), rng.uniform(-12, 12)),
                    vel,
                    rng.uniform(0.12, 0.45),
                    rng.uniform(0.55, 1.7),
                )
            )
    kit["last_hit"] = hits
    events[:] = [e for e in events if now - e[0] < 0.76]
    sparks[:] = [e for e in sparks if now - e[0] < e[3]]
    vs = []
    uv = []
    cs = []
    ix = []
    up = u.Vector(0, 0, 1)
    pi = math.pi
    cos = math.cos
    sin = math.sin

    def vert(pos, t, v, lane, seed, age, alpha):
        vs.append(pos)
        uv.append(u.Vector2D(t, lane + 0.003 + 0.994 * v))
        cs.append(u.LinearColor(seed, age, 0, sat(alpha)))

    def join(start, k, n):
        for h in range(n):
            i = start + k * (n + 1) + h
            ix.extend((i - n - 1, i, i + 1, i - n - 1, i + 1, i - n))

    def card(center, axis1, axis2, lane, seed, age, alpha):
        start = len(vs)
        for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            vert(center + axis1 * x + axis2 * y, (x + 1) * 0.5, (y + 1) * 0.5, lane, seed, age, alpha)
        ix.extend((start, start + 1, start + 2, start, start + 2, start + 3))

    pool = kit["pool"]

    def support(pos):
        kit["probes"] += 1
        pt = origin + pos
        q = u.SystemLibrary.line_trace_single_for_objects(
            world,
            pt + up * 55,
            pt - up * 207,
            [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
            False,
            [pawn, kit["target"]],
            u.DrawDebugTrace.NONE,
            True,
        )
        if not q:
            return None
        hit = q.to_tuple()
        if not hit[0] or hit[6].z < 0.57:
            return None
        p = hit[4] - origin
        if not -14.0 < pos.z - p.z < 186.0:
            return None
        kit["landed"] += 1
        return p

    def surface_reaction(pos, wind, cross, birth, force, r):
        if not dust or force < 0.15:
            return
        p = support(pos)
        if p is None:
            return
        force = force * sat((194.0 - (pos.z - p.z)) / 116.0) * dust
        if force < 0.09:
            return
        for i in range(10):
            delay = r.uniform(0, 0.088)
            off = wind * r.uniform(-27, 34) + cross * r.uniform(-31, 31) + up * r.uniform(5, 19)
            vel = wind * r.uniform(191, 498) + cross * r.uniform(-117, 117) + up * r.uniform(27, 125)
            pool.append(
                (
                    21,
                    birth + delay,
                    p + off,
                    vel,
                    r.uniform(0.32, 0.58),
                    r.uniform(37, 94),
                    r.random(),
                    force,
                )
            )
        for i in range(int(21 * force)):
            vel = wind * r.uniform(70, 430) + cross * r.uniform(-173, 173) + up * r.uniform(166, 535)
            pool.append(
                (
                    23,
                    birth + r.uniform(0, 0.069),
                    p + up * 4 + cross * r.uniform(-24, 24),
                    vel,
                    r.uniform(0.28, 0.61),
                    r.uniform(2.4, 7.3),
                    r.random(),
                    force,
                )
            )

    def ignite(pos, direction, cross, birth, weight, r):
        for _ in range(int(34 * weight)):
            vel = direction * r.uniform(197, 990) + cross * r.uniform(-417, 417) + up * r.uniform(-246, 501)
            start = pos + up * r.uniform(-29, 31) + cross * r.uniform(-32, 32)
            pool.append(
                (
                    22,
                    birth + r.uniform(0.002, 0.081),
                    start,
                    vel,
                    r.uniform(0.19, 0.52),
                    r.uniform(1.6, 5.4),
                    r.random(),
                    weight,
                )
            )

    intensity = 0.0
    for born, loc, f, right, typ in events:
        t = now - born
        # Transverse opening, rising reverse hook, fan through depth, path wake, brake.
        duration = (0.48, 0.36, 0.61, 0.21, 0.46)[typ]
        if t >= duration + 0.045:
            continue
        prog = t / duration
        spread = (0.145, 0.11, 0.185, 0.064, 0.125)[typ]
        head = sat((t + 0.014) / spread)
        power = (1.22, 0.91, 1.10, 0.63, 0.92)[typ]
        sgn = -1 if typ == 1 else 1
        span = 1.1

        # Separate the spatial field from its local travelling light and timed breakup.
        def field(s, k, phase):
            s = sat(s)
            bow = sin(pi * s)
            rev = 1 if typ == 1 else -1
            if typ >= 3:
                side = 1 if k % 2 else -1
                if typ == 3:
                    return (
                        loc
                        + f * (-282 + 412 * s)
                        + right * (side * (42 + 232 * (1 - s) ** 1.65))
                        + up * (-72 + 76 * s + 26 * bow)
                    )
                dep = 38 + 278 * s - 91 * s * s
                lat = side * (39 + 344 * s)
                z = -67 + bow * (62 + phase * 47) + s * (46 if k < 2 else 131)
            else:
                # Two successive rolling fronts. An open spiral lifts into a vertical helix on the final hit.
                theta = (s - 0.48) * (3.37 if typ == 0 else 3.06) + 0.36 * phase - 0.41 * k
                radius = (664 if typ != 1 else 558) - k * 121 + 78 * phase
                dep = radius * cos(theta) + 26
                lat = rev * radius * 0.945 * sin(theta)
                z = (
                    -28
                    + (0.5 - s) * (-138 if typ == 0 else 311)
                    + bow * 43
                    + 46 * sin(theta * 2.2 + phase * 1.3 + k * 2.0)
                )
                if typ == 2:
                    theta = 4.32 * s + 0.6 * phase + k * 2.095
                    dep = 129 + 901 * s
                    rad = 0.96 * (111 + 263 * bow) * (1.0 - 0.43 * s)
                    lat = rad * cos(theta)
                    z = -35 + 176 * s + 0.79 * rad * sin(theta)
            return loc + f * dep + right * lat + up * z

        def point(s, branch=0):
            return field(s, branch, 0.28)

        countpath = 3 if typ < 3 else 2
        spread = (0.147, 0.121, 0.172)[typ] if typ < 3 else spread
        if (born, typ) not in kit["issued"]:
            kit["issued"].add((born, typ))
            rng2 = random.Random(6079 + len(kit["issued"]) * 743)
            if typ < 3:
                for m, s0 in enumerate((0.18, 0.33, 0.49, 0.63, 0.78, 0.88)):
                    path = m % countpath
                    tip = field(s0, path, 0.08)
                    delta = field(s0 + 0.016, path, 0.12) - field(s0 - 0.016, path, 0.12)
                    along = delta / max(1.0, delta.length())
                    when = born + s0 * spread + path * 0.037
                    ignite(
                        tip,
                        along,
                        right,
                        when,
                        (0.77 if typ == 2 else 0.46 if typ == 1 else 0.85) * cinders,
                        rng2,
                    )
                    if typ < 2 and m in (0, 1, 2, 3, 4):
                        flat = u.Vector(along.x, along.y, 0.0)
                        flat = flat / max(0.01, flat.length())
                        surface_reaction(tip, flat, f, when + 0.012, 0.66 if typ == 0 else 0.39, rng2)
                if typ == 2:
                    for h in (-1, 1):
                        for ratio in (0.26, 0.46, 0.62, 0.76):
                            pos = loc + f * (129 + 901 * ratio) + right * (h * (45 + ratio * 92)) - up * 50
                            surface_reaction(
                                pos, right * h + f * 0.58, f, born + 0.03 + ratio * spread, 1.16, rng2
                            )
            elif typ == 4:
                for h in (-1, 1):
                    for x in range(4):
                        p = loc + right * (h * (54 + x * 63)) + f * (31 + x * 30) - up * 47
                        surface_reaction(p, right * h + f * 0.65, f, born + x * 0.025, 0.90, rng2)
                    ignite(
                        loc + right * h * 128 + f * 116, right * h, f, born + 0.071, 0.91 * cinders, rng2
                    )
        branches = range(countpath)
        for k in branches:
            offset = 0.037 * k if typ < 3 else 0.0
            if t <= offset:
                continue
            layers = (19, 18, 20, 20, 20) if typ != 3 else (19, 18, 20)
            for part, lane in enumerate(layers):
                start = len(vs)
                width = (192.0, 101.0, 8.65, 3.95, 2.95)[part] * power
                if k:
                    width *= 0.76
                if typ >= 3:
                    width *= 0.54
                N = 42 if typ != 3 else 14
                n = 10 if part <= 1 else 3
                seed = 0.14 * k + 0.063 * part
                for q in range(N + 1):
                    s = q / N
                    env = sin(pi * s) ** 0.64
                    arrival = s
                    dt = t - arrival * spread - offset - 0.008 * part
                    age = sat(dt / max(0.08, duration - 0.72 * spread - offset))
                    strength = (
                        sat((dt + 0.015) / 0.044)
                        * sat((1.0 - age) * 2.1)
                        * sat((duration + 0.024 - t) / 0.11)
                    )
                    center = field(s, k, age)
                    tangent = field(s + 0.003, k, age) - field(s - 0.003, k, age)
                    tangent = tangent / max(0.001, tangent.length())
                    normal = u.Vector(-tangent.y, tangent.x, 0)
                    normal = normal / max(0.001, normal.length())
                    twist = 2.55 * s + 1.8 * k + age * 1.31
                    axis = up * (0.93 + 0.38 * sin(twist)) + normal * (1.06 * cos(twist))
                    if part == 0:
                        center += up * (age * 57 - 21) + normal * (age * 28)
                    elif part >= 2:
                        center += up * (
                            (part - 3) * 53 + 27 * sin(7 * s + k + part) + age * (part - 3) * 63
                        ) * env + normal * ((part - 3) * 74 * env)
                    w = width * env * (0.71 + 0.29 * sin(9 * s + 2 * k)) * (1.0 + age * 0.38)
                    for h in range(n + 1):
                        v = h / n
                        pt = center + axis * ((v - 0.5) * w * 1.7) + normal * (w * 0.33 * sin(pi * v))
                        vert(pt, s, v, lane, seed, age, strength * env**0.48 * (0.84 if part == 0 else 1.0))
                    if q:
                        join(start, q, n)
        kit["light"].set_actor_location(origin + point(head), False, True)
        intensity = max(intensity, 13700 * sat((0.23 - t) / 0.22))
        # A handful of gold cinders separate from the crest with a tangential initial velocity.
        for k in range((72, 57, 97, 5, 44)[typ]):
            r = random.Random(7631 + typ * 197 + k)
            s = r.uniform(0.12, 0.94)
            branch = k % len(branches)
            dt = t - s * spread - r.uniform(0.025, 0.118)
            life = r.uniform(0.19, 0.39)
            if not 0 < dt < life:
                continue
            age = dt / life
            ray = point(s + 0.007, branch) - point(s - 0.007, branch)
            ray = ray / max(0.01, ray.length())
            vel = ray * r.uniform(98, 578) + up * r.uniform(-74, 422) + right * r.uniform(-216, 216)
            pos = (
                point(s, branch)
                + vel * (dt / (1.0 + dt * 1.6))
                - up * (dt * dt * 253)
                + f * r.uniform(-43, 21)
            )
            w = r.uniform(0.85, 3.4) * (1.0 - 0.54 * age)
            card(
                pos,
                ray * (w * 1.72) + right * w * 0.6,
                up * w,
                4,
                r.random(),
                age,
                sat(dt * 40) * sat(1.45 - age * 1.45),
            )
        # Tears of incandescent material detach from two moving sections of the crest.
        for k in range((62, 49, 68, 9, 32)[typ]):
            r = random.Random(61031 + typ * 317 + k)
            branch = k % 2
            anchor = r.choice((0.39, 0.70, 0.82) if typ == 1 else (0.32, 0.69, 0.79)) + r.uniform(
                -0.075, 0.075
            )
            birth = anchor * spread + r.uniform(0.028, 0.106)
            dt = t - birth
            life = r.uniform(0.15, 0.42)
            if not 0 < dt < life:
                continue
            age = dt / life
            base = point(anchor, branch)
            tangent = point(anchor + 0.007, branch) - point(anchor - 0.007, branch)
            tangent = tangent / max(0.001, tangent.length())
            side = u.Vector(-tangent.y, tangent.x, 0)
            side = side / max(0.001, side.length())
            base += f * r.uniform(-29, 32) + up * r.uniform(-24, 27) + right * r.uniform(-19, 19)
            speed = r.uniform(440, 1360)
            fan = r.uniform(-510, 540)
            climb = r.uniform(-315, 535)
            vel = tangent * speed + side * fan + up * climb
            curve = r.uniform(-470, 560)
            sag = r.uniform(235, 580)

            def adv(st):
                return (
                    base + vel * (st / (1.0 + 1.22 * st)) + side * (curve * st * st) - up * (sag * st * st)
                )

            # Let the confirmed strike read clearly where the two layers meet.
            weight = 0.82
            for hit_time, hit_pos, _, _, _ in kit["contacts"]:
                elapsed = now - hit_time
                if elapsed < 0.16:
                    separation = sat((base - hit_pos).length() / 164.0)
                    weight = min(weight, 0.32 + 0.50 * max(separation, sat(elapsed / 0.16)))
            seed = r.random()
            if k % 3 != 0:
                start = len(vs)
                steps = 7
                length = min(dt, r.uniform(0.028, 0.125))
                width = r.uniform(1.1, 4.2) * (1.0 - age * 0.73)
                cross = up + side * r.uniform(-0.7, 0.72)
                for h in range(steps + 1):
                    z = h / steps
                    pos = adv(dt - length * (1.0 - z))
                    w = width * (0.1 + 0.9 * sin(pi * z) ** 0.65)
                    for sign in (-1, 1):
                        vert(
                            pos + cross * (sign * w),
                            z,
                            0.3 if sign < 0 else 0.7,
                            7,
                            seed,
                            age,
                            weight * sin(pi * z) ** 0.38 * sat((1.0 - age) * 2.2),
                        )
                    if h:
                        i = len(vs) - 2
                        ix.extend((i - 2, i - 1, i, i, i - 1, i + 1))
            else:
                pos = adv(dt)
                spin = seed * 6.28 + age * 5.0
                w = r.uniform(2.4, 7.2) * (1.0 - 0.43 * age)
                length = r.uniform(7.0, 23.0)
                broad = side * cos(spin) + up * sin(spin)
                ridge = up * cos(spin) - side * sin(spin)
                start = len(vs)
                for pp, z, v in (
                    (pos + tangent * length, 1.0, 0.15),
                    (pos + broad * w, 0.48, 0.52),
                    (pos - tangent * length, 0.0, 0.88),
                    (pos - broad * w, 0.48, 0.47),
                    (pos + ridge * w * 0.73, 0.55, 0.16),
                ):
                    vert(pp, z, v, 8, seed, age, weight * sat((1.0 - age) * 2.1))
                for a, b in ((0, 1), (1, 2), (2, 3), (3, 0)):
                    ix.extend((start + a, start + b, start + 4))
        # Disconnected filaments accelerate off selected portions of the front.
        for k in range((30, 26, 46, 10, 42)[typ]):
            rnd = random.Random(9123 + k + typ * 83)
            s0 = rnd.choice((0.24, 0.47, 0.71, 0.90)) + rnd.uniform(-0.065, 0.065)
            birth = 0.13 * s0 + rnd.uniform(0.005, 0.085)
            dt = t - birth
            life = rnd.uniform(0.12, 0.36)
            if not 0 < dt < life:
                continue
            st = dt / life
            start = len(vs)
            steps = 7
            drift = rnd.uniform(48, 185)
            lift = rnd.uniform(-95, 170)
            extent = rnd.uniform(0.012, 0.078)
            for h in range(steps + 1):
                z = h / steps
                s = s0 + extent * (z - 0.44) + 0.08 * st
                pt = (
                    point(s, k % 2)
                    + right * (sgn * st * drift)
                    + up * (st * lift + 11 * sin(z * pi))
                    + f * (dt * 78)
                )
                w = sin(pi * z) ** 0.62 * rnd.uniform(1.0, 4.5) * (1.0 - st)
                for side in (-1, 1):
                    vert(
                        pt + up * (side * w), z, 0.3 if side < 0 else 0.65, 2, 0.5, st, sin(pi * st) ** 0.55
                    )
                if h:
                    n = len(vs) - 2
                    ix.extend((n - 2, n - 1, n, n, n - 1, n + 1))
        # Torn, hooked curls emerge only when the passing crest releases each bank.
        for k in range((12, 9, 17, 3, 14)[typ]):
            r = random.Random(8631 + k + 391 * typ)
            branch = k % 2
            anchor = r.choice((0.36, 0.52, 0.83)) + r.uniform(-0.1, 0.10)
            dt = t - spread * anchor - r.uniform(0.005, 0.052)
            life = r.uniform(0.15, 0.34)
            if not 0 < dt < life:
                continue
            age = dt / life
            steps = 9
            start = len(vs)
            drift = r.uniform(-48, 100)
            lift = r.uniform(-73, 132)
            arc = r.uniform(-44, 48)
            depth = r.uniform(-40, 105)
            length = r.uniform(0.033, 0.132)
            width = r.uniform(1.5, 5.3)
            jitter = r.uniform(-12, 15)
            for i in range(steps + 1):
                z = i / steps
                s = sat(anchor + length * (z - 0.4) + age * 0.12)
                off = sin(pi * z)
                mid = (
                    point(s, branch)
                    + right * ((drift * age + jitter) * z)
                    + f * ((depth * age + arc * off) * z)
                    + up * (lift * age * z + off * (arc + 14 * sin(z * 8 + k)) + jitter)
                )
                w = width * (off**0.78) * (1.0 - age)
                for sign in (-1, 1):
                    vert(
                        mid + up * w * sign + right * (sign * w * 0.33),
                        z,
                        0.21 if sign < 0 else 0.79,
                        2,
                        k / 40,
                        age,
                        0.68 * (1.0 - age) * min(1.0, age * 9),
                    )
                if i:
                    n = len(vs) - 2
                    ix.extend((n - 2, n - 1, n, n, n - 1, n + 1))

        # Fast spray from two pockets of shear. Broad fans of fine debris lag the thick body.
        for k in range((136, 106, 169, 18, 120)[typ]):
            r = random.Random(73017 + k + 2131 * typ)
            anchor = r.choice((0.39, 0.73, 0.80)) + r.uniform(-0.058, 0.058)
            dt = t - spread * anchor - r.uniform(-0.014, 0.081)
            life = r.uniform(0.105, 0.39)
            if not 0.0 < dt < life:
                continue
            age = dt / life
            branch = k % 2
            base = point(anchor, branch)
            tangent = point(anchor + 0.015, branch) - point(anchor - 0.015, branch)
            tangent = tangent / max(0.001, tangent.length())
            vel = (
                tangent * r.uniform(295, 930)
                + right * r.uniform(-150, 180)
                + up * r.uniform(-275, 380)
                + f * r.uniform(-235, 235)
            )
            pos = (
                base
                + right * r.uniform(-20, 20)
                + up * r.uniform(-28, 28)
                + f * r.uniform(-12, 12)
                + vel * (dt / (1.0 + 1.35 * dt))
                - up * (240 * dt * dt)
            )
            side = up + right * r.uniform(-0.71, 0.71)
            size = r.uniform(0.65, 2.1) * (1.0 - 0.60 * age)
            delta = vel * r.uniform(0.012, 0.037) * (1.0 - age)
            idx = len(vs)
            for pt, u0, v0 in (
                (pos + delta, 1.0, 0.49),
                (pos + side * size, 0.66, 0.01),
                (pos - delta * 0.48, 0.0, 0.50),
                (pos - side * size, 0.66, 0.99),
            ):
                vert(pt, u0, v0, 4, (k % 31) / 31, age, min(1.0, (1.0 - age) * 1.60))
            ix.extend((idx, idx + 1, idx + 2, idx, idx + 2, idx + 3))
        # Chips launch in locally divergent fans. Only a few catch the light at a time.
        for k in range((107, 84, 160, 30, 126)[typ]):
            rnd = random.Random(82137 + k + typ * 431)
            s0 = rnd.choice((0.20, 0.43, 0.52, 0.78)) + rnd.uniform(-0.075, 0.075)
            dt = t - 0.12 * s0 - rnd.uniform(-0.008, 0.105)
            life = rnd.uniform(0.12, 0.38)
            if not 0.0 < dt < life:
                continue
            age = dt / life
            lateral = rnd.uniform(-320, 420)
            height = rnd.uniform(-220, 350)
            depth = rnd.uniform(-250, 240)
            v = right * lateral + up * height + f * depth
            chip = (
                point(s0, k % 2)
                + right * rnd.uniform(-15, 15)
                + up * rnd.uniform(-20, 22)
                + v * dt
                - up * (223 * dt * dt)
            )
            axis = right * lateral + up * (height - 446 * dt)
            axis = axis / max(axis.length(), 1.0)
            side = right * (-axis.z) + up * (axis.x * right.x + axis.y * right.y + axis.z * right.z)
            w = rnd.uniform(0.64, 2.4) * (1.0 - 0.52 * age)
            length = w * rnd.uniform(2.2, 7.5)
            idx = len(vs)
            for pos, z, y in (
                (chip + axis * length, 1.0, 0.50),
                (chip + side * w, 0.64, 0.04),
                (chip - axis * length, 0.0, 0.50),
                (chip - side * w, 0.65, 0.96),
            ):
                vert(pos, z, y, 4, 0.5, age, (1.0 - age) ** 0.52)
            ix.extend((idx, idx + 1, idx + 2, idx, idx + 2, idx + 3))

    for birth, spot, forward, side, count in kit["contacts"]:
        elapsed = now - birth
        heavy = kit.get("beat_at_hit", {}).get(birth) == "AM_GS_G26"
        key = ("impact", birth)
        if key not in kit["issued"]:
            kit["issued"].add(key)
            rn = random.Random(829 * count + 98)
            for sg in (-1, 1):
                ignite(
                    spot,
                    side * sg + up * (sg * 0.32),
                    forward,
                    birth,
                    0.68 * (1.18 if heavy else 0.84) * impact,
                    rn,
                )
                surface_reaction(
                    spot - up * 39, side * sg, forward, birth + 0.015, 1.48 if heavy else 0.44, rn
                )
        # Short tangential fragments curve away from the contact, leaving the centre clear.
        if 0 < elapsed < 0.47:
            for m in range(43 if heavy else 21):
                rn = random.Random(3719 + count * 177 + m)
                dt = elapsed - rn.uniform(0.015, 0.096)
                life = rn.uniform(0.16, 0.38)
                if not 0.0 < dt < life:
                    continue
                a = dt / life
                sign = 1 if m % 2 else -1
                direction = side * sign + up * (
                    (-0.51 if count % 2 == 0 else 0.39) * sign + rn.uniform(-0.44, 0.44)
                )
                v = direction * rn.uniform(570, 1640) + forward * rn.uniform(-580, 270)
                curve = up * rn.uniform(-1060, 1280) + side * rn.uniform(-550, 550)
                base = spot + direction * rn.uniform(14.0, 43.0) - forward * 31.0

                def arcpos(t):
                    return base + v * ((1.0 - math.exp(-4.1 * t)) / 4.1) + curve * t * t

                length = min(dt, rn.uniform(0.043, 0.116))
                w = rn.uniform(1.45, 4.1) * (1.0 - a * 0.71)
                seed = rn.random()
                start = len(vs)
                for i in range(9):
                    x = i / 8
                    pp = arcpos(dt - length * (1.0 - x))
                    thick = w * (0.14 + 0.86 * sin(pi * x) ** 0.65)
                    for h in range(3):
                        vert(
                            pp + (up - side * (direction.z * sign)) * ((h - 1) * thick),
                            x,
                            h * 0.5,
                            22,
                            seed,
                            a,
                            0.91 * sat(dt / 0.047) * sat((1.0 - a) * 1.8) * sin(pi * x) ** 0.51,
                        )
                    if i:
                        join(start, i, 2)
        if 0 <= elapsed < 0.16:
            u0 = elapsed / 0.16
            side_slope = -0.4 if kit["beat_at_hit"][birth] == "AM_GS_G25" else 0.33
            hot = spot - forward * 30
            card(
                hot,
                side * (115 if heavy else 78),
                up * (97 if heavy else 69),
                14,
                0.52,
                u0,
                (1.0 - u0) ** 1.8,
            )
            card(
                hot,
                (side + up * side_slope) * (235 if heavy else 159),
                up * 19,
                14,
                0.35,
                u0,
                (1.0 - u0) ** 2,
            )
        # Only a confirmed hit launches the diagonal, three-dimensional spray.
        if 0.0 < elapsed < 0.47:
            for k in range(104 if heavy else 78):
                r = random.Random(719 + k + count * 237)
                fan = r.choice((-1, 1))
                dt = elapsed - r.uniform(0, 0.046)
                life = r.uniform(0.13, 0.405)
                if not 0 < dt < life:
                    continue
                a = dt / life
                slope = 0.65 if count % 2 else -0.78
                direction = (
                    side * (fan * r.uniform(0.56, 1.0))
                    + up * (fan * slope + r.uniform(-0.71, 0.76))
                    + forward * r.uniform(-0.85, 1.0)
                )
                direction = direction / max(0.001, direction.length())
                vel = direction * r.uniform(480, 1350) * (1.13 if count == 3 else 1.0)
                startpt = (
                    spot + side * r.uniform(-11, 11) + up * r.uniform(-12, 11) + forward * r.uniform(-9, 11)
                )
                width = r.uniform(1.38, 5.15) * (1.0 - a * 0.68)
                lenT = min(dt, r.uniform(0.030, 0.128))
                start = len(vs)
                cross = (up * direction.y - side * direction.z) + forward * r.uniform(-0.30, 0.35)
                cross = cross / max(0.001, cross.length())
                for h in range(7):
                    z = h / 6
                    tt = dt - lenT * (1.0 - z)
                    pos = startpt + vel * (tt / (1.0 + 2.12 * tt)) - up * (330 * tt * tt)
                    w = width * sin(pi * z) ** 0.7
                    for sg in (-1, 1):
                        vert(
                            pos + cross * (sg * w),
                            z,
                            0.035 if sg < 0 else 0.965,
                            9,
                            (k % 13) / 13,
                            a,
                            sat((1.0 - a) * 2.3),
                        )
                    if h:
                        ii = len(vs) - 2
                        ix.extend((ii - 2, ii - 1, ii, ii, ii - 1, ii + 1))
            for k in range(29):
                r = random.Random(965 + k + count * 151)
                dt = elapsed - r.uniform(0.009, 0.050)
                life = r.uniform(0.16, 0.37)
                if not 0 < dt < life:
                    continue
                a = dt / life
                sg = r.choice((-1, 1))
                angle = r.uniform(-1.1, 1.1) + (0.32 if count % 2 else -0.44)
                direction = (
                    side * (sg * cos(angle)) + up * (sg * sin(angle)) + forward * r.uniform(-0.41, 0.67)
                )
                speed = r.uniform(320, 790)
                large = heavy and k % 4 == 0
                travel = (
                    (speed * 1.7 * (1.0 - math.exp(-6.0 * dt)) / 6.0)
                    if large
                    else speed * dt / (1.0 + dt * 2.0)
                )
                center = spot + direction * travel - up * (364 * dt * dt)
                cross = side * (-sin(angle)) + up * cos(angle)
                w = r.uniform(1.6, 4.9) * (1.0 - 0.5 * a)
                lng = r.uniform(5.4, 15.0) * (1.0 - 0.33 * a)
                start = len(vs)
                if large:
                    w *= 2.9
                    lng *= 2.15
                for pt, z, v in (
                    (center + direction * lng, 1.0, 0.35),
                    (center + cross * w, 0.56, 0.07),
                    (center - direction * lng, 0.0, 0.40),
                    (center - cross * w, 0.48, 0.91),
                    (center + forward * w, 0.52, 0.48),
                ):
                    vert(pt, z, v, 9, (k % 19) / 19, a, sat((1.0 - a) * 2.3))
                for i, j in ((0, 1), (1, 2), (2, 3), (3, 0)):
                    ix.extend((start + i, start + j, start + 4))
        age = elapsed / 0.30
        if not 0 <= age < 1:
            continue
        for k in range(3):
            w = (61 + 54 * age) * (1 if k == 0 else 0.45)
            mid = spot + u.Vector(0, (k - 1) * 9, (k - 1) * 6)
            start = len(vs)
            for dx, dy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                vert(
                    mid + u.Vector(0, dx * w + dy * w * 0.27, dy * w * 0.70 + dx * w * 0.22),
                    (dx + 1) * 0.5,
                    (dy + 1) * 0.5,
                    6,
                    k * 0.26,
                    age,
                    (1.0 - age) ** 1.4,
                )
            ix.extend((start, start + 1, start + 2, start, start + 2, start + 3))
    for birth, pt, vel, life, size in sparks:
        dt = now - birth
        age = dt / life
        head = pt + vel * ((1.0 - math.exp(-3 * dt)) / 3) + up * (-245 * dt * dt)
        tangent = vel / max(1.0, vel.length())
        w = u.Vector(0, -tangent.z, tangent.y) * size * 1.35
        idx = len(vs)
        for pos, s, v in [
            (head + tangent * size, 1, 0.5),
            (head + w, 0.75, 0.03),
            (head - tangent * (4 + vel.length() * 0.035) * (1 - age), 0, 0.5),
            (head - w, 0.75, 0.97),
        ]:
            vert(pos, s, v, 4, 0.5, age, (1 - age) ** 0.6)
        ix.extend((idx, idx + 1, idx + 2, idx, idx + 2, idx + 3))
    pool[:] = [item for item in pool if now - item[1] < item[4]]
    cam = kit["pc"].player_camera_manager.get_camera_location() - origin
    for lane, when, base, vel, life, size, seed, amount in pool:
        dt = now - when
        if dt <= 0:
            continue
        a = dt / life
        drag = 3.8 if lane == 21 else 2.23 if lane == 22 else 1.15
        grav = 0.0 if lane == 21 else 406.0 if lane == 22 else 850.0
        p = base + vel * ((1.0 - math.exp(-drag * dt)) / drag) - up * (grav * dt * dt)
        sight = cam - p
        sight = sight / max(1.0, sight.length())
        axis = u.Vector(-sight.y, sight.x, 0.0)
        axis = axis / max(0.01, axis.length())
        fade = sat(dt / 0.042) * sat((1.0 - a) * 1.84)
        if lane == 21:
            radius = size * (0.48 + 1.14 * a)
            card(
                p,
                axis * radius * 1.61,
                (up + axis * (seed - 0.5) * 0.6) * radius * 0.79,
                21,
                seed,
                a,
                0.59 * amount * fade * (1.0 - a) ** 0.56,
            )
        elif lane == 22:
            trail = vel * math.exp(-drag * dt) - up * (2 * grav * dt)
            across = axis * trail.z - up * (axis.x * trail.x + axis.y * trail.y)
            across = across / max(0.1, across.length())
            alpha = fade * sat(0.77 + amount * 0.35)
            card(
                p,
                trail * min(dt * 0.49, 0.010 + 0.028 * seed),
                across * size * (1.0 - 0.6 * a),
                22,
                seed,
                a,
                alpha,
            )
            if seed > 0.70:
                card(p, axis * size * 2.54, up * size * 2.54, 24, seed, a, 0.73 * alpha * (1.0 - a))
        else:
            if p.z < base.z - 3.0:
                continue
            spin = seed * 6.28 + a * (4.0 + seed * 12.0)
            long = (up * cos(spin) + axis * sin(spin)) * size * (1.0 + seed)
            short = (up * sin(spin) - axis * cos(spin)) * size * 0.62
            start = len(vs)
            for delta, x, y in (
                (long, 0.92, 0.6),
                (short, 0.48, 0.93),
                (long * (-0.84), 0.09, 0.49),
                (short * (-1.0), 0.63, 0.14),
                (sight * size, 0.53, 0.42),
            ):
                vert(p + delta, x, y, 23, seed, a, fade)
            for n in range(4):
                ix.extend((start + n, start + (n + 1) % 4, start + 4))
    lanes = {int(item.y) for item in uv}
    metrics = kit.setdefault("visible_lanes", {})
    for lane in lanes:
        metrics[lane] = metrics.get(lane, 0) + 1
    counter = kit.setdefault("mix_frames", {}).setdefault(tag, [0, 0, 0])
    has_spray = bool({7, 8} & lanes)
    has_contact = bool({9, 10} & lanes)
    counter[0] += has_spray
    counter[1] += has_contact
    counter[2] += has_spray and has_contact
    kit["lc"].set_intensity(intensity)
    comp = kit["comp"]
    if not vs:
        comp.clear_all_mesh_sections()
        return
    comp.create_mesh_section_linear_color(0, vs, ix, [], uv, [], [], [], cs, [], False)


def place_target(world, pawn, tag):
    old = kit.get("target")
    if old:
        old.destroy_actor()
    cls = u.load_asset("/Game/ThirdPerson/Training/BP_TrainingDummy").generated_class()
    loc = pawn.get_actor_location() + u.Vector(
        {"basic": 580, "spell": 340, "rush": 1300}[tag], 70 if tag == "rush" else 20, -5
    )
    a = new_actor(world, cls, loc)
    a.set_actor_rotation(u.Rotator(yaw=180), False)
    kit["target"] = a
    groundhit = u.SystemLibrary.line_trace_single_for_objects(
        world,
        loc + u.Vector(0, 0, 160),
        loc - u.Vector(0, 0, 360),
        [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
        False,
        [pawn, a],
        u.DrawDebugTrace.NONE,
        True,
    )
    kit["surface_pt"] = (
        groundhit.to_tuple()[4] - kit["origin"] if groundhit and groundhit.to_tuple()[0] else None
    )


def trial(world, pawn, m, at, j):
    now = u.GameplayStatics.get_time_seconds(world)
    if m and "fx" not in kit:
        notes = u.AnimationLibrary.get_animation_notify_events(m)
        release = [
            u.AnimationLibrary.get_anim_notify_event_trigger_time(e)
            for e in notes
            if isinstance(e.get_editor_property("notify"), u.Project_JAnimNotify_EffectContact)
            or isinstance(e.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_MeleeHit)
        ]
        if m.get_name() not in kit["stats"]:
            kit["stats"][m.get_name()] = release
            note((m.get_name(), release))
        if release and at >= min(release):
            fx = Drawing(world, pawn, kit)
            if case == "land":
                # Contact window can open while the leap still travels.
                step = (fx.origin - kit.get("last_feet", fx.origin)).length()
                kit["last_feet"] = fx.origin
                ground = fx.ground(0, 0)
                note(("landing check", j, ground, step))
                if ground is None or abs(ground) > 35 or step > 18:
                    return
            kit["fx"] = fx
            kit["birth"] = now
            report["release"] = j
            note(("release", j, at))
    if "fx" not in kit:
        return
    effect = kit["fx"]
    t = now - kit["birth"]
    if t > 1.1:
        kit["comp"].clear_all_mesh_sections()
        return
    effect.render(draw, t, now)


def level_start(world, pawn, center):
    """Choose a nearly level, unobstructed 28 m leap without changing the map."""

    def surface(pos):
        trace = u.SystemLibrary.line_trace_single_for_objects(
            world,
            pos + u.Vector(0, 0, 1200),
            pos - u.Vector(0, 0, 2400),
            [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
            False,
            [pawn],
            u.DrawDebugTrace.NONE,
            True,
        )
        result = trace.to_tuple() if trace else None
        if result and result[0] and result[6].z > 0.96:
            return result[4]

    candidates = []
    for dy in (0, -600, 600, -1200, 1200, -1800, 1800, -2400, 2400):
        for dx in (0, -700, 700, -1400, 1400, -2100, 2100):
            start = center + u.Vector(dx, dy, 0)
            pts = [surface(start + u.Vector(x, 0, 0)) for x in (0, 700, 1400, 2100, 2800)]
            if any(p is None for p in pts):
                continue
            delta = [p.z - pts[0].z for p in pts]
            # Avoid clipping the ground midway and crossing a drop at the end.
            score = abs(delta[-1] - 2.0) + 0.10 * max(map(abs, delta))
            candidates.append((score, pts[0], delta))
    score, start, delta = min(candidates, key=lambda item: item[0])
    note(("course", start, delta))
    return start + u.Vector(0, 0, 115)


def run(world, previous, pc):
    now = lambda: u.GameplayStatics.get_time_seconds(world)

    def cmd(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def wait(t):
        end = now() + t
        while now() < end:
            yield

    def key(k, down):
        k = {
            "Shift": "LeftShift",
            "Caps": "CapsLock",
            "LMB": "LeftMouseButton",
            "RMB": "RightMouseButton",
        }.get(k, k)
        cmd("Input." + ("+" if down else "-") + "key " + k)

    def tap(keys):
        split = keys.split("+")
        for k in split:
            key(k, True)
            yield
        yield from wait(0.05)
        for k in reversed(split):
            key(k, False)

    pawn = previous
    if case != "spell":
        cls = u.load_asset("/Game/Character_BPs/GreatSword/BP_Greatsword").generated_class()
        # The PIE PlayerState survives possession. Retire the previous class's equipment
        # before it can request Calista's weapon_stow_r on the Dark Knight body.
        equipment = pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
        for item in list(equipment.get_all_equipped_items()):
            equipment.unequip_item(item)
        assert not equipment.get_all_equipped_items()
        cmd("summon " + cls.get_path_name())
        (pawn,) = [p for p in u.GameplayStatics.get_all_actors_of_class(world, cls) if p != previous]
        pc.possess(pawn)
        previous.set_actor_hidden_in_game(True)
        previous.set_actor_enable_collision(False)
        equipment.equip_item(
            u.load_asset("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip")
        )
        weapon = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
        yield from wait(2.5)
        deadline = now() + 14
        while not weapon.get_spawned_weapon() and now() < deadline:
            yield
        assert weapon.get_spawned_weapon(), "Equipment did not become ready"
    pc.set_ignore_look_input(True)
    areas = u.GameplayStatics.get_all_actors_of_class(world, u.Project_JWorldEncounter)
    site = next(a for a in areas if str(a.get_editor_property("encounter_id")) == "Hunt_Stickman_01")
    p0 = site.get_actor_location() + u.Vector(-2750, -540, 260)
    pawn.teleport(p0, u.Rotator(yaw=0))
    yield from wait(2.2)
    trace = u.SystemLibrary.line_trace_single_for_objects(
        world,
        p0 + u.Vector(0, 0, 5000),
        p0 - u.Vector(0, 0, 15000),
        [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
        False,
        [pawn],
        u.DrawDebugTrace.NONE,
        True,
    )
    if trace and trace.to_tuple()[0]:
        pawn.teleport(trace.to_tuple()[4] + u.Vector(0, 0, 115), u.Rotator(yaw=0))
    if case == "land":
        pawn.teleport(level_start(world, pawn, pawn.get_actor_location()), u.Rotator(yaw=0))
        cmd("log LogProjectJEffectContact verbose")
    yield from wait(0.7)
    for switch_name in ["SurfaceDetail", "PoseEcho", "TravelPhase", "EnergyDetail"]:
        cmd("ProjectJ.Combat." + switch_name + " 0")
    pc.set_control_rotation(u.Rotator(yaw=0, pitch=-17))
    anim = pawn.get_mesh().get_anim_instance()

    def name():
        m = anim.get_current_active_montage()
        return m.get_name() if m else ""

    yield from wait(0.55)
    if not pawn.is_combat_mode_active():
        base["local_inputs"](world).inject_input_vector_for_action(
            u.load_asset("/Game/Input/Actions/IA_ToggleCombat"), u.Vector(1, 0, 0), [], []
        )
    yield from wait(3.0)
    assert pawn.is_combat_mode_active()
    report["mesh"] = pawn.get_mesh().get_skeletal_mesh_asset().get_name()
    cmd("r.MotionBlurQuality 0")
    cmd("showhud")
    cmd("ShowFlag.Particles 0")
    cmd("ShowFlag.Niagara 0")

    setup(world, pawn)
    kit["pc"] = pc
    view_target = pawn
    if overhead:
        # Keep the controller's attack heading unchanged. Only the diagnostic viewpoint moves.
        view_target = new_actor(world, u.CameraActor.static_class(), pawn.get_actor_location() + u.Vector(205, 0, 1260))
        view_target.set_actor_rotation(u.Rotator(pitch=-90, yaw=0), False)
        view_target.get_component_by_class(u.CameraComponent).set_field_of_view(51.0)
    pc.set_view_target_with_blend(view_target, 0.0)
    report["preview"] = preview
    boom = pawn.get_component_by_class(u.SpringArmComponent)
    report["camera"] = [
        view_target.get_name(),
        None if overhead else boom.get_editor_property("target_arm_length"),
        51.0 if overhead else pc.player_camera_manager.get_fov_angle(),
    ]
    note(report["camera"])
    muted = []
    try:
        for prof in u.ObjectIterator(u.Project_JAttackPresentationProfile):
            if not prof.get_name().startswith("Default__"):
                cues = list(prof.get_editor_property("cues"))
                if cues:
                    muted.append((prof, cues))
                    prof.set_editor_property("cues", [])
        if case == "reference":
            set_range(True)
        yield from wait(0.5)
        for tag, button, n in scenes:
            pc.set_control_rotation(u.Rotator(yaw=0, pitch=-15))
            yield from wait(0.25)
            if tag != "land":
                place_target(world, pawn, tag)
            split = button.split("+")
            for k in split:
                key(k, True)
                yield
            tapped = set()
            release = 3
            for j in range(n):
                if j == release:
                    for k in reversed(split):
                        key(k, False)
                assert pc.get_view_target() == view_target
                m = anim.get_current_active_montage()
                at = anim.montage_get_position(m) if m else 0
                if tag == "basic" and name() in ("AM_GS_G01", "AM_GS_G25") and name() not in tapped:
                    wins = [
                        ev
                        for ev in u.AnimationLibrary.get_animation_notify_events(m)
                        if isinstance(
                            ev.get_editor_property("notify_state_class"),
                            u.Project_JAnimNotifyState_ComboWindow,
                        )
                    ]
                    if wins and at >= u.AnimationLibrary.get_anim_notify_event_trigger_time(wins[0]) - 0.13:
                        key("LMB", True)
                        tapped.add(name())
                        release = j + 3

                if case == "reference":
                    update(tag, j, world, pawn, m, at)
                else:
                    trial(world, pawn, m, at, j)
                if j % 2 == 0:
                    cmd(
                        'shot -nosuffix filename="'
                        + (folder / (tag + ("%04d" % j) + ".png")).as_posix()
                        + '"'
                    )
                yield
            hits = (
                kit["target"].get_editor_property("strike_stats").get_editor_property("hit_count")
                if tag != "land"
                else None
            )
            report["attacks"][tag] = dict(hits=hits, frames=n, stats=dict(kit["stats"]))
            note(report["attacks"][tag])
            if case != "reference":
                assert "fx" in kit and kit["fx"].peak > 0, "No geometry released"
                report["peak_vertices"] = kit["fx"].peak
            else:
                assert hits == (3 if tag == "basic" else 1), hits
                if tag == "rush":
                    assert kit.get("arrived")
                note(("ground", kit["landed"], kit["probes"]))
            yield from wait(4.5)
    finally:
        if "saved_notifies" in kit:
            set_range(False)
        for prof, cues in muted:
            prof.set_editor_property("cues", cues)
    report["passed"] = True


material()
os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/World/MainWorld/Maps/L_MainWorld"
base = runpy.run_path(str(here.parent / "Verify-DirectedSkillEffectsPIE.py"))
report = base["report"]
base["tick"].__globals__["run"] = run
