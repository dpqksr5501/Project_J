"""Player-camera recordings of saved combat assets. No cue, notify or effect overrides."""
import json
import os
from pathlib import Path
import runpy
import unreal as u

here = Path(__file__).resolve().parent
tmp = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"]).resolve().parent
folder = tmp / "reel"
folder.mkdir(parents=True, exist_ok=False)
case = os.environ["PJ_VFX_CASE"]
scenes = {
    "allgreat": [], "allspell": [],
    "impacts": [
        ("shoulder", "F", 98), ("slope", "Shift+E", 151), ("maul", "T", 165),
        ("chain", "E", 210), ("overhead", "Shift+LMB", 126),
        ("landing", "Caps+Q", 170), ("rift", "R", 134),
    ],
    "heavy": [
        ("spin", "E", 120), ("up", "RMB", 112), ("rift", "R", 134),
        ("triple", "S+E", 128), ("wave", "W+RMB", 142),
        ("ring", "Caps+R", 142), ("break", "Shift+R", 158),
        ("earth", "Shift+RMB", 158),
    ],
    "arcane": [
        ("quick", "Q", 96), ("flurry", "E", 100), ("charge", "R", 148),
        ("palm", "F", 90), ("veil", "A+Q", 82), ("pierce", "W+F", 106),
        ("gush", "Caps+V", 134), ("nova", "Shift+T", 166), ("mend", "X", 136),
    ],
    "air": [("down", "V", 128), ("airHeavy", "RMB", 126), ("airLight", "LMB", 108),
            ("hammer", "Caps+V", 200), ("novaTarget", "Shift+T", 162)],
    "branches": [
        ("Orbit", "Shift+Q", 118), ("FlankR", "D+F", 112),
        ("HalfMoon", "S+RMB", 112), ("Sweep", "Shift+F", 169),
        ("Dusk", "S+R", 128), ("KickMoon", "F", 153),
        ("Vault", "E", 203), ("Split", "Caps+E", 174), ("Gyre", "Caps+Q", 169),
    ],
    "balance": [
        ("flurry", "E", 100), ("twin", "Caps+Q", 126), ("phantom", "Shift+E", 143),
        ("weaveL", "A+E", 134), ("weaveR", "D+E", 134), ("undertow", "Q", 238),
    ],
    "close": [("kickNear", "F", 82), ("novaTarget", "Shift+T", 162), ("four", "E", 286)],
    "great": [("basic", "LMB", 186), ("rush", "Shift+G", 125)],
    "spell": [("spell", "LMB", 110), ("spellCombo", "LMB", 185), ("right", "RMB", 128)],
    "land": [("land", "W+R", 146)],
}[case]
followups = {
    "hammer": ["R"], "chain": ["E"], "slope": ["E"],
    "Sweep": ["LMB"], "KickMoon": ["RMB"], "Vault": ["E", "F"],
    "Split": ["RMB"], "Gyre": ["F"], "undertow": ["LMB", "E"],
}
expected_montages = {
    "shoulder": ["AM_GS_G05"],
    "slope": ["AM_GS_G18", "AM_GS_G47"],
    "maul": ["AM_GS_G07"],
    "chain": ["AM_GS_G04", "AM_GS_G29"],
    "overhead": ["AM_GS_G19"],
    "landing": ["AM_GS_G67"],
    "rift": ["AM_GS_G06"],
    "down": ["AM_Spellblade_Longblade_GroundSkill"],
    "airHeavy": ["AM_Spellblade_Longblade_AirHeavy"],
    "airLight": ["AM_Spellblade_Longblade_AirLight"],
    "hammer": ["AM_SB_GroundGush", "AM_SB_Hammer"],
    "novaTarget": ["AM_SB_Nightfall"],
}
kit = {}


def note(message):
    u.log("RuntimeVFX " + str(message))


def new_actor(world, cls, at):
    game = u.get_default_object(u.GameplayStatics)
    tm = u.Transform(location=at)
    obj = game.call_method(
        "BeginDeferredActorSpawnFromClass",
        (world, cls, tm, u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN),
    )
    return game.call_method("FinishSpawningActor", (obj, tm))


def place_target(world, pawn, tag):
    old = kit.get("target")
    if old:
        old.destroy_actor()
    cls = u.load_asset("/Game/ThirdPerson/Training/BP_TrainingDummy").generated_class()
    distance = {"hammer": 1850, "shoulder": 445, "slope": 799, "landing": 2250, "maul": 586, "basic": 360, "rush": 1300, "wave": 910, "ring": 980,
                "pierce": 760, "gush": 1330, "earth": 700, "palm": 178,
                "kickNear": 109, "novaTarget": 780, "four": 255,
                "Orbit": 1100, "Sweep": 1720, "Dusk": 158, "KickMoon": 170,
                "Vault": 231, "Gyre": 570, "twin": 570, "phantom": 1610, "undertow": 245}.get(tag, 285)
    loc = pawn.get_actor_location() + u.Vector(distance, 70 if tag == "rush" else 20, -5)
    if tag in ("weaveL", "weaveR"):
        loc = pawn.get_actor_location() + u.Vector(160, -1020 if tag == "weaveL" else 1020, -5)
    if tag == "FlankR":
        loc = pawn.get_actor_location() + u.Vector(165, 760, -5)
    a = new_actor(world, cls, loc)
    a.set_actor_rotation(u.Rotator(yaw=180), False)
    kit["target"] = a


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


def film_catalog(world, pawn, pc, anim, cmd, wait, origin):
    """Isolated, saved presentation playback. Never activates GAS or assigns damage."""
    import math

    def facing():
        return [round(x, 2) for x in (pawn.get_actor_rotation().yaw, pc.get_control_rotation().yaw,
                pc.player_camera_manager.get_camera_rotation().yaw, pawn.get_mesh().get_world_rotation().yaw)]

    catalog = film_assets
    owner=pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
    report["mode"]="presentation"
    report["fps"]=30
    # First-use editor redraws can consume shot requests. Prime every presentation before recording.
    passes = (False, True)
    for record, tag, row in ((save, k, v) for save in passes for k, v in catalog.items()):
        attack=row["loaded"]
        m=attack.get_editor_property("montage")
        assert m.get_path_name()==row["montage"]
        rate=attack.get_editor_property("play_rate")
        length=m.get_play_length()/(rate*m.get_editor_property("rate_scale"))
        anim.montage_stop(0.)
        owner.end_attack_presentation()
        pawn.teleport(origin+u.Vector(0,0,12),u.Rotator(yaw=0))
        pc.set_control_rotation(u.Rotator(yaw=0,pitch=-15))
        yield from wait(.36)
        # Teleport alone leaves the movement simulation's previous heading intact.
        # Align through ordinary locomotion, then release before the montage starts.
        cmd("Input.+key W")
        try:
            yield from wait(.45)
        finally:
            cmd("Input.-key W")
        yield from wait(.35)
        heading = facing()
        if record:
            assert max(abs(angle) for angle in heading[:3]) < 2, (tag, heading)
        owner.begin_attack_presentation(attack.get_editor_property("attack_tag"))
        assert anim.montage_play(m,rate)>0,tag
        frames=math.ceil((length+.37)*30)
        if not record:
            # Prime the viewport capture path as well as the montage.
            cmd('shot -nosuffix filename="' + (tmp / "warmup.png").as_posix() + '"')
            yield from wait(frames / 30)
            continue
        seen=set()
        peak=0.
        max_delta = 0.0
        for j in range(frames):
            actor, _, camera, _mesh = facing()
            max_delta = max(max_delta, abs((actor - camera + 180) % 360 - 180))
            assert pc.get_view_target()==pawn
            peak=max(peak,anim.montage_get_position(m))
            for c in pawn.get_components_by_class(u.StaticMeshComponent):
                if c.is_visible() and c.static_mesh and c.static_mesh.get_name() in row["assets"]:
                    seen.add(c.static_mesh.get_name())
            for c in pawn.get_components_by_class(u.NiagaraComponent):
                if c.is_active() and c.get_asset() and c.get_asset().get_name() in row["assets"]:
                    seen.add(c.get_asset().get_name())
            cmd('shot -nosuffix filename="'+(folder/(tag+'_%04d.png'%j)).as_posix()+'"')
            yield
        report["attacks"][tag]=dict(heading=heading, max_yaw_error=max_delta, frames=frames,seconds=length,peak=peak,seen=sorted(seen),montage=m.get_name())
        note((tag,frames,peak,sorted(seen)))
    owner.end_attack_presentation()
    yield from wait(.4)
    report["passed"]=True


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

    pawn = previous
    if case not in ("allspell", "spell", "arcane", "close", "balance", "air", "branches"):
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
    yield from wait(0.7)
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
    cmd("showhud")
    cmd("log LogProjectJEffectContact verbose")
    view_target = pawn
    report["preview"] = case
    assert pc.get_view_target() == pawn
    boom = pawn.get_component_by_class(u.SpringArmComponent)
    report["camera"] = [pawn.get_name(), boom.get_editor_property("target_arm_length"), pc.player_camera_manager.get_fov_angle()]
    note(report["camera"])
    origin = pawn.get_actor_location()
    if case in ("allgreat","allspell"):
        yield from film_catalog(world,pawn,pc,anim,cmd,wait,origin)
        return
    for tag, button, n in scenes:
        if case in ("heavy", "arcane", "close", "balance", "air", "branches", "impacts"):
            old = kit.pop("target", None)
            if old:
                old.destroy_actor()
            pawn.teleport(origin + u.Vector(0,0,12), u.Rotator(yaw=0))
            yield from wait(.55)
        dummy = tag not in ("land", "veil", "mend")
        sequence = []
        pc.set_control_rotation(u.Rotator(yaw=0, pitch=-15))
        yield from wait(0.25)
        if dummy:
            place_target(world, pawn, tag)
        if tag in ("down", "airHeavy", "airLight"):
            key("SpaceBar", True)
            yield from wait(.06)
            key("SpaceBar", False)
            yield from wait(.16)
        split = button.split("+")
        for k in split:
            key(k, True)
            yield
        tapped = set()
        release = 37 if tag == "charge" else 3
        for j in range(n):
            if j == release:
                for k in reversed(split):
                    key(k, False)
            assert pc.get_view_target() == view_target
            m = anim.get_current_active_montage()
            at = anim.montage_get_position(m) if m else 0
            if m and (not sequence or sequence[-1][1] != name()):
                sequence.append((j, name()))
            combo = (tag == "basic" and name() in ("AM_GS_G01", "AM_GS_G25")) or (
                tag == "spellCombo" and m and len(tapped) < 2
            ) or (
                tag == "four" and m and len(tapped) < 3
            ) or (
                m and len(tapped) < len(followups.get(tag, ()))
            )
            if combo and name() not in tapped:
                wins = [
                    ev
                    for ev in u.AnimationLibrary.get_animation_notify_events(m)
                    if isinstance(
                        ev.get_editor_property("notify_state_class"),
                        u.Project_JAnimNotifyState_ComboWindow,
                    )
                ]
                if wins and at >= u.AnimationLibrary.get_anim_notify_event_trigger_time(wins[0]) - 0.13:
                    if tag in followups:
                        split = [followups[tag][len(tapped)]]
                    key(split[0], True)
                    tapped.add(name())
                    release = j + 3

            if j % 2 == 0:
                cmd(
                    'shot -nosuffix filename="'
                    + (folder / (tag + ("%04d" % j) + ".png")).as_posix()
                    + '"'
                )
            yield
        hits = (
            kit["target"].get_editor_property("strike_stats").get_editor_property("hit_count")
            if dummy
            else None
        )
        report["attacks"][tag] = dict(hits=hits, frames=n, sequence=sequence)
        note(report["attacks"][tag])
        assert sequence, tag
        if case in ("impacts", "air"):
            assert [clip for _,clip in sequence] == expected_montages[tag], (tag, sequence)
        if case == "branches":
            assert any(clip == "AM_SB_"+tag for _,clip in sequence), (tag, sequence)
        if tag in ("basic", "rush", "spell", "spellCombo", "right"):
            assert hits > 0, tag
        yield from wait(3.2 if case in ("heavy", "arcane", "close", "balance", "air", "branches", "impacts") else 4.5)
    report["passed"] = True


# A matching bake report opts a series of captures into cold reload validation.
if tmp.name.endswith("-" + case):
    saved = tmp.with_name(tmp.name.removesuffix("-" + case) + "-bake") / "report.json"
    if saved.is_file():
        checker = runpy.run_path(str(here.parents[1] / "Authoring" / "Build-CombatSurfaces.py"))
        checker["verify_saved"](json.loads(saved.read_text(encoding="utf8")))

if case in ("allgreat","allspell"):
    source=runpy.run_path(str(here.parents[1]/"Authoring"/"Build-CombatSurfaces.py"))
    film_assets=source["catalog"]()[case[3:]]
    selected = os.environ.get("PJ_VFX_RETAKE", "")
    if selected:
        film_assets = {tag: film_assets[tag] for tag in selected.split(",")}
    for item in film_assets.values():
        item["loaded"]=u.load_asset(item["attack"])
        assert item["loaded"], item["attack"]

os.environ["PROJECT_J_DIRECTED_MAP"] = "/Game/World/MainWorld/Maps/L_MainWorld"
base = runpy.run_path(str(here.parent / "Verify-DirectedSkillEffectsPIE.py"))
report = base["report"]
base["tick"].__globals__["run"] = run
