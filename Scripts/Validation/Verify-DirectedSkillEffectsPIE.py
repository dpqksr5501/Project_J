"""MainWorld regression for directed cosmetic cues and the GAS-owned buff follower."""
import json
import math
import os
import runpy
from pathlib import Path
import sys
import time
import traceback

import unreal as u

VALIDATION_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(VALIDATION_DIR))
from PlayerLocomotionRegression import local_inputs

report = dict(passed=False, attacks={}, buffs={})
output = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
test_map = os.environ.get("PROJECT_J_DIRECTED_MAP", "/Game/World/MainWorld/Maps/L_MainWorld")
assert levels.load_level(test_map)
settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
options = dict(PlayNetMode="PIE_Standalone", PlayNumberOfClients=1, RunUnderOneProcess=True)
original = u.ToolsetLibrary.get_object_properties(settings, list(options))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(options))
started = time.monotonic()


def run(w, pawn, pc):
    # Three successive moving buffs can reach the blockout wall at the default spawn.
    if test_map == "/Game/ThirdPerson/Lvl_ThirdPerson":
        from PlayerLocomotionRegression import prepare_open_floor
        restore = prepare_open_floor(w, pawn)
        try:
            yield from verify_cues(w, pawn, pc)
        finally:
            restore()
    else:
        yield from verify_cues(w, pawn, pc)


def check_body_contacts(montage, socket):
    """Check the actual playing montage, including its non-weapon damage path."""
    events = u.AnimationLibrary.get_animation_notify_events(montage)
    hit, = [state for event in events if isinstance(
        state := event.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_MeleeHit)]
    assert str(hit.get_editor_property("socket_name")) == socket, montage
    contacts = [notify for event in events if isinstance(
        notify := event.get_editor_property("notify"), u.Project_JAnimNotify_EffectContact)]
    assert sorted(c.get_editor_property("sample_index") for c in contacts) == [0, 1], montage
    attack = contacts[0].get_editor_property("attack")
    assert attack and attack.get_editor_property("montage") == montage, montage
    path = attack.get_editor_property("melee_trajectory")
    assert path.get_editor_property("enabled") and path.get_editor_property("source_stamp"), montage
    assert path.get_editor_property("source_montage") == montage and not path.get_editor_property("use_blade_tip_offset"), montage
    assert str(path.get_editor_property("socket_name")) == socket and path.get_editor_property("keys"), montage
    elbow = socket == "lowerarm_r"
    for contact in contacts:
        assert contact.get_editor_property("attack") == attack and contact.get_editor_property("strokes"), montage
        assert str(contact.get_editor_property("mesh_socket")) == ("None" if elbow else "foot_r"), montage
        assert contact.get_editor_property("actor_space") == contact.get_editor_property("keep_release_frame") == elbow, montage
    return dict(socket=socket, contact_count=len(contacts))


def verify_cues(w, pawn, pc):
    anim = pawn.get_mesh().get_anim_instance()
    inputs = local_inputs(w)
    now = lambda: u.GameplayStatics.get_time_seconds(w)

    def press(name, direction=u.Vector(1, 0, 0)):
        action = u.load_asset("/Game/Input/Actions/IA_" + name)
        assert action, name
        inputs.inject_input_vector_for_action(action, direction, [], [])

    def active(name):
        return [component for component in u.ObjectIterator(u.NiagaraComponent)
                if component.get_world() == w and component.is_active() and component.get_asset()
                and component.get_asset().get_name() == name]

    def wait(seconds, sample=None):
        until = now() + seconds
        while now() < until:
            yield
            if sample:
                sample()

    def observe_impact(attack, socket, result):
        # The pressure mesh is released in world space and can outlive its notify.
        # Sample the whole attack, including the existing screenshot waits and fade.
        expected = "SM_Lunar_" + attack
        result.update(mesh=expected, visible_frames=0)

        def sample():
            montage = anim.get_current_active_montage()
            if montage and montage.get_name().endswith("_" + attack) and "socket" not in result:
                result.update(check_body_contacts(montage, socket))
            assert not active("NS_CombatTrail"), (attack, "weapon ribbon")
            meshes = [c for c in pawn.get_components_by_class(u.StaticMeshComponent)
                      if c.is_visible() and c.static_mesh and
                      c.static_mesh.get_name().startswith(("SM_Arc", "SM_Eclipse_", "SM_Lunar_", "SM_GS_"))]
            if meshes:
                assert [c.static_mesh.get_name() for c in meshes] == [expected], (attack, meshes)
                assert not meshes[0].get_attach_parent() and meshes[0].get_collision_enabled() == u.CollisionEnabled.NO_COLLISION
                result["visible_frames"] += 1
            return bool(meshes)

        return sample

    def capture(name):
        file = output.with_name(f"{output.stem}-{name}.png").as_posix()
        u.SystemLibrary.execute_console_command(w, f'shot -nosuffix filename="{file}"', pc)

    # Independent MainWorld cases previously accumulated over 30 m of dash
    # displacement. The next ground test aimed into a building. Preserve every
    # input and contact check within a case, including the two camera angles.
    entry_location, entry_rotation = pawn.get_actor_location(), pawn.get_actor_rotation()
    entry_aim = u.Rotator(pitch=-27, yaw=entry_rotation.yaw)
    pc.set_control_rotation(entry_aim)

    def stage_case(name):
        if test_map == "/Game/World/MainWorld/Maps/L_MainWorld":
            assert pawn.teleport(entry_location, entry_rotation), ("Test spawn blocked", name)
            pc.set_control_rotation(entry_aim)
            yield from wait(.55)
        report.setdefault("case_origins", {})[name] = pawn.get_actor_location().to_tuple()

    if not pawn.is_combat_mode_active():
        press("ToggleCombat")
    yield from wait(3.)
    assert pawn.is_combat_mode_active()
    only = os.environ.get("PROJECT_J_DIRECTED_ONLY")
    ground = runpy.run_path(str(VALIDATION_DIR.parent / "Authoring/EclipseImpact.py"))["GROUND"]
    if only != "Caps":
        weapon = pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
        deadline = now()+45.
        while not weapon.get_weapon_socket_transform("WeaponGroundProbe_Tip"):
            assert now()<deadline, ("Drawn weapon socket unavailable", pawn.get_current_weapon_presentation_profile(),
                                    weapon.get_spawned_weapon())
            yield
        press("Attack_LMB")
        began = now()
        observed = set()
        while now() - began < 3.:
            montage = anim.get_current_active_montage()
            if montage:
                observed.add(montage.get_name())
            arcs = [mesh for mesh in pawn.get_components_by_class(u.StaticMeshComponent)
                    if mesh.is_visible() and mesh.static_mesh and mesh.static_mesh.get_name() == "SM_Eclipse_Light01_0_lead"]
            if arcs:
                assert arcs[0].get_material(0).get_name() == "MI_Eclipse_edge" and not arcs[0].get_attach_parent()
                yield from wait(.13)
                capture("Basic")
                break
            yield
        else:
            raise AssertionError(("No detached basic slash", sorted(observed)))
        yield from wait(2.)
    if not only or only == "Caps":
        yield from stage_case("Caps")
        def key_edge(name, down):
            u.SystemLibrary.execute_console_command(w, f"Input.{('+' if down else '-')}key {name}", pc)

        def tap(name):
            key_edge(name, True)
            yield from wait(.065)
            key_edge(name, False)

        observed = {}
        report["attacks"]["Caps"] = observed
        # Exercise the physical chord, the montage window and the next node on every link.
        for start, chain, follow, keep_caps in (
                ("E", ("Bash1","Bash2","Bash3","Bash4"), "E", True),
                ("E", ("Bash1","Bash2","Bash3","Bash4"), "E", False),
                ("E", ("Bash1","Bash2","Bash3","Bash4"), "LeftMouseButton", False),
                ("Q", ("Twin1","Twin2"), "Q", True),
                ("Q", ("Twin1","Twin2"), "Q", False),
                ("Q", ("Twin1","Twin2"), "RightMouseButton", False)):
            seen = []
            observed[start+"-"+follow+("-held" if keep_caps else "-released")] = seen
            key_edge("CapsLock", True)
            yield from wait(.10)
            yield from tap(start)
            if not keep_caps:
                key_edge("CapsLock", False)
            for i, node in enumerate(chain):
                deadline = now() + 2.4
                while now() < deadline:
                    montage = anim.get_current_active_montage()
                    if montage and montage.get_name().endswith("_"+node):
                        break
                    yield
                else:
                    raise AssertionError((start, follow, node, seen, montage))
                seen.append(node)
                if i+1 < len(chain):
                    windows = [e for e in u.AnimationLibrary.get_animation_notify_events(montage)
                               if isinstance(e.get_editor_property("notify_state_class"), u.Project_JAnimNotifyState_ComboWindow)]
                    window, = windows
                    opening = u.AnimationLibrary.get_anim_notify_event_trigger_time(window)
                    while anim.montage_get_position(montage) < opening+.035:
                        assert anim.get_current_active_montage() == montage, (follow, node, opening)
                        yield
                    yield from tap(follow)
            if keep_caps:
                key_edge("CapsLock", False)
            yield from wait(3.)
    if not only or only == "CtrlClick":
        yield from stage_case("CtrlClick")
        def raw_key(name, down):
            operation = "+" if down else "-"
            u.SystemLibrary.execute_console_command(w, f"Input.{operation}key {name}", pc)

        observed = []
        for side in ("LeftControl", "RightControl"):
            raw_key(side, True)
            yield from wait(.13)
            raw_key("LeftMouseButton", True)
            yield from wait(.05)
            raw_key("LeftMouseButton", False)
            raw_key(side, False)
            began = now()
            while now() - began < 3.:
                arcs = [mesh for mesh in pawn.get_components_by_class(u.StaticMeshComponent)
                        if mesh.is_visible() and mesh.static_mesh and mesh.static_mesh.get_name() == "SM_Eclipse_RightAttack_0_rift"]
                if arcs:
                    assert len(arcs) == 1 and not arcs[0].get_attach_parent()
                    observed.append(side)
                    if side == "LeftControl":
                        yield from wait(.12)
                        capture("CtrlClick")
                    break
                yield
            assert side in observed, ("Ctrl+LMB did not start the secondary sword combo", side)
            yield from wait(2.)
        raw_key("LeftMouseButton", True)
        yield from wait(.05)
        raw_key("LeftMouseButton", False)
        began = now()
        while now() - began < 2.:
            if any(mesh.is_visible() and mesh.static_mesh and mesh.static_mesh.get_name() == "SM_Eclipse_Light01_0_lead"
                   for mesh in pawn.get_components_by_class(u.StaticMeshComponent)):
                break
            yield
        else:
            raise AssertionError("Ctrl release did not restore normal LMB")
        report["attacks"]["CtrlClick"] = dict(controls=observed, ordinary_lmb_after_release=True)
        yield from wait(2.)

    if not only or only == "Release":
        yield from stage_case("Release")
        authoring = VALIDATION_DIR.parent / "Authoring"
        sys.path.insert(0, str(authoring))
        from EclipseBrush import BREADTH, style_for
        from ForwardSlashAssets import cutting_strips, STROKE_SECTIONS as sections

        guide = json.loads((authoring/"BladeArcGuides.json").read_text())["ChargeRelease"][0]
        _, motif = style_for("ChargeRelease", None)
        points = cutting_strips("Ember", guide, 3, breadth=BREADTH[motif])

        def projected_gap(stroke):
            matrix = stroke.get_world_transform()
            def screen(band, segment, across):
                xyz = points[3*((sections+1)*band+segment)+across][2]
                p = u.MathLibrary.transform_location(matrix,u.Vector(*xyz))
                xy = u.GameplayStatics.project_world_to_screen(pc,p,False)
                assert xy is not None, (band, segment)
                return xy.x,xy.y
            mid = sections//2
            head, tail = screen(1,mid+8,1), screen(1,mid-8,1)
            dx,dy = head[0]-tail[0], head[1]-tail[1]
            length = math.hypot(dx,dy)
            assert length > 1.
            spans = sorted(sorted((dx*y-dy*x)/length for x,y in
                                  (screen(band,mid,0),screen(band,mid,2)))
                           for band in range(3))
            gap = min(spans[i+1][0]-spans[i][1] for i in range(2))
            assert gap >= 5., spans
            return round(gap, 1)

        great_profile = u.load_asset("/Game/DataAssetSets/Presentation/SkillEffects/WeaponSlashes/DA_AP_Cut_R")
        great_mesh, = [cue.get_editor_property("world_burst_mesh") for cue in great_profile.get_editor_property("cues")
                       if cue.get_editor_property("world_burst_mesh")]
        assert great_mesh.get_name() == "SM_ArcR" and great_mesh.get_num_sections(0) == 1
        assert great_mesh.get_num_triangles(0) == 512, great_mesh.get_num_triangles(0)
        press("Skill_R")
        began = now()
        while now() - began < 5.:
            release = [mesh for mesh in pawn.get_components_by_class(u.StaticMeshComponent)
                       if mesh.is_visible() and mesh.static_mesh and mesh.static_mesh.get_name() == "SM_Eclipse_ChargeRelease_0_rift"]
            if release:
                stroke, = release
                mesh = stroke.static_mesh
                assert 512 < mesh.get_num_triangles(0) <= 1024 and mesh.get_num_sections(0) == 1, mesh.get_num_triangles(0)
                assert not stroke.get_attach_parent() and stroke.get_collision_enabled() == u.CollisionEnabled.NO_COLLISION
                pose = stroke.get_world_transform().export_text()
                yield from wait(.12)
                assert stroke.is_visible() and stroke.get_world_transform().export_text() == pose
                gap = projected_gap(stroke)
                # Two full-resolution screenshots can stall the renderer longer than the remaining fade.
                # Slow only the second camera inspection; the initial input and first view run in real time.
                u.GameplayStatics.set_global_time_dilation(w,.35)
                capture("Release")
                # Keep the camera fixed until the screenshot frame has been drawn.
                yield from wait(.035)
                camera = pc.get_control_rotation()
                pc.set_control_rotation(u.Rotator(pitch=-58, yaw=camera.yaw))
                yield from wait(.14)
                assert stroke.is_visible() and stroke.get_world_transform().export_text() == pose
                steep_gap = projected_gap(stroke)
                capture("ReleaseSteep")
                yield from wait(.05)
                pc.set_control_rotation(camera)
                u.GameplayStatics.set_global_time_dilation(w,1.)
                report["attacks"]["Release"] = dict(asset=mesh.get_name(), triangles=mesh.get_num_triangles(0), sections=1,
                                                    projected_gap_pixels=gap, steep_gap_pixels=steep_gap)
                break
            yield
        assert "Release" in report["attacks"], "R did not spawn the triple crescent"
        yield from wait(2.)

    for key, actions, payload, max_range in (
        ("AirLight", ("Jump", "Attack_LMB"), "Attack1", 555),
        ("AirHeavy", ("Jump", "Attack_RMB"), "Spellblade/Eclipse/NS_EclipseFault", 555),
        ("QuickFollow", ("Skill_Q", "Attack_LMB"), "Spellblade/Eclipse/NS_EclipseRend", 70),
        ("Finisher", ("Skill_T",), "Spellblade/Eclipse/NS_EclipseCrown", 505),
        ("Kick", ("Interact",), "Hit1", 105),
        ("Elbow", ("Skill_G",), "Attack2", 105),
    ):
        if only and only != key:
            continue
        yield from stage_case(key)
        if key == "AirHeavy":
            yaw = pc.get_control_rotation().yaw + 70
            pc.set_control_rotation(u.Rotator(pitch=-25, yaw=yaw))
            yield from wait(.4)
        impact = {}
        body = {"Kick": ("Kick", "ball_r"), "Elbow": ("ShortDash", "lowerarm_r")}.get(key)
        sample = observe_impact(*body, impact) if body else None
        press(actions[0])
        if len(actions) == 2:
            yield from wait(.22 if key.startswith("Air") else .32)
            # An early Q tap may precede the buffer window. Repeat only until
            # the requested follow-up begins.
            press(actions[1])
        began = now()
        seen = []
        recorded = None
        expected = payload if "/" in payload else "Shared/SkillDetails/Systems/NS_Free_Magic_" + payload
        system_name = expected.split("/")[-1]
        saw_release = False
        while now() - began < 5:
            if sample:
                sample()
            montage = anim.get_current_active_montage()
            if montage is not None and montage.get_name() not in seen:
                seen.append(montage.get_name())
            if key == "QuickFollow" and not any("QuickFollow" in name for name in seen) and now() - began < .60:
                press(actions[1])
            if key == "Finisher" and active("NS_EclipseSurge"):
                saw_release = True
            fx = active(system_name)
            if fx:
                assert len(fx) == 1, key
                assert fx[0].get_asset().get_path_name().split(".")[0]=="/Game/Effects/ProjectJ/Combat/"+expected,key
                extra = {}
                if key == "Kick":
                    parent = fx[0].get_attach_parent()
                    assert parent and parent.get_owner() == pawn and str(fx[0].get_attach_socket_name()) == "foot_r"
                    assert parent.does_socket_exist("foot_r")
                    origin, forward = pawn.get_actor_location(), pawn.get_actor_forward_vector()
                    extra["feet_forward_cm"] = {
                        foot: round(u.MathLibrary.dot_vector_vector(parent.get_socket_location(foot)-origin, forward), 2)
                        for foot in ("foot_r", "foot_l")}
                else:
                    assert fx[0].get_attach_parent() is None, key
                location = fx[0].get_world_location()
                delta = location - pawn.get_actor_location()
                horizontal = math.hypot(delta.x, delta.y)
                scale = fx[0].get_world_scale().x
                assert scale >= (.45 if key in ("Kick","Elbow") else .69), (key, scale)
                assert horizontal < max_range + 80, (key, horizontal)
                if key == "Finisher":
                    assert 400 < horizontal < 580, horizontal
                    assert saw_release and not active("NS_Free_Magic_Area2")
                if key in ground:
                    impact = ground[key]
                    world_scale = fx[0].get_world_scale().to_tuple()
                    assert system_name == 'NS_Eclipse' + impact.shape, (key, system_name, impact)
                    assert all(abs(v - impact.scale) < .01 for v in world_scale), (key, world_scale, impact.scale)
                    extra["world_scale_xyz"] = world_scale
                if key == "QuickFollow":
                    assert -62 < delta.z < -35, (key, delta.z)
                    assert any("QuickFollow" in n for n in seen), (key,seen)
                if key == "Elbow":
                    forward = u.MathLibrary.dot_vector_vector(delta, pawn.get_actor_forward_vector())
                    extra.update(forward_cm=round(forward,1), above_capsule_center_cm=round(delta.z,1))
                    effect_forward = fx[0].get_forward_vector()
                    assert 65. < forward < 115. and -20. < delta.z < 1., extra
                    assert u.MathLibrary.dot_vector_vector(effect_forward,pawn.get_actor_forward_vector()) > .95, effect_forward
                    extra["elbow_z_relative_to_effect_cm"] = {
                        side: round(pawn.get_mesh().get_socket_location("lowerarm_"+side).z-location.z,1)
                        for side in ("l","r") if pawn.get_mesh().does_socket_exist("lowerarm_"+side)}
                if key in ("AirLight", "Finisher"):
                    assert not active("NS_CombatTrail"), key
                    assert not any(c.is_visible() and c.static_mesh and c.static_mesh.get_name().startswith(("SM_Arc","SM_Eclipse_"))
                                   for c in pawn.get_components_by_class(u.StaticMeshComponent)), key
                if key.startswith("Air"):
                    camera_yaw = pc.player_camera_manager.get_camera_rotation().yaw
                    error = abs((fx[0].get_world_rotation().yaw - camera_yaw + 180) % 360 - 180)
                    assert error < 7., (key, camera_yaw, fx[0].get_world_rotation())
                recorded = dict(asset=payload, range_cm=round(horizontal,1), position=location.to_tuple(),
                                scale=round(scale,2), rotation=fx[0].get_world_rotation().to_tuple(), montages=seen,
                                **extra)
                break
            yield
        report["attacks"][key] = recorded or dict(montages=seen)
        assert recorded, (key, seen)
        if key == "QuickFollow":
            yield from wait(.10)
            capture("QuickFollowNear")
            yield from wait(.18)
            capture("QuickFollowMiddle")
            yield from wait(.19)
            capture("QuickFollowFar")
        elif key == "Elbow":
            yield from wait(.095, sample)
            capture("ElbowOnset")
            yield from wait(.22, sample)
            capture(key)
        else:
            yield from wait(.15 if key in ("AirHeavy","Finisher") else .35, sample)
            capture(key)
        yield from wait(3., sample)
        if sample:
            recorded["body_impact"] = impact
            assert not sample(), (key, "pressure mesh did not retire")
            assert impact["visible_frames"] and "socket" in impact, (key, impact, seen)
        if key == "Finisher":
            deadline = now() + 4.
            while active(system_name):
                assert now() < deadline, "Ground finisher did not retire"
                yield

    if only:
        assert only in report["attacks"], only
        report["passed"] = True
        return

    for key in ("X", "C", "Z"):
        yield from stage_case(key)
        name = "NS_SpellbladeBuffSlash"
        press("Skill_" + key)
        began = now()
        while not active(name) and now() - began < 8:
            yield
        fx = active(name)
        assert len(fx) == 1 and fx[0].get_attach_parent().get_owner() == pawn, (key, fx)
        began = now()
        baseline = (fx[0].get_world_location() - pawn.get_actor_location()).length()
        origin = pawn.get_actor_location()
        while now() - began < 1.25:
            press("Move", u.Vector(0,1,0))
            assert len(active(name)) == 1
            yield
        if key == "X":
            capture("MovingBuff")
        travelled = (pawn.get_actor_location() - origin).length()
        error = abs((fx[0].get_world_location() - pawn.get_actor_location()).length() - baseline)
        assert travelled > 50 and error < 2, (key, travelled, error)
        while active(name) and now() - began < 7.5:
            yield
        duration = now() - began
        assert 5.6 <= duration < 6.5 and not active(name), (key, duration)
        report["buffs"][key] = dict(seconds=round(duration,2), move_cm=round(travelled,1), attachment_error_cm=round(error,2))
        yield from wait(.45)
    report["passed"] = True


def finish():
    output.write_text(json.dumps(report, indent=2), encoding="utf-8")
    u.unregister_slate_post_tick_callback(callback)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings, original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


runner = None


def tick(delta):
    global runner
    try:
        assert time.monotonic() - started < (2400 if report.get("mode")=="presentation" else 215), "PIE timeout"
        if runner is None:
            worlds = u.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            world = worlds[0]
            pc = u.GameplayStatics.get_player_controller(world, 0)
            pawn = u.GameplayStatics.get_player_pawn(world, 0)
            if not pawn or not pc or u.GameplayStatics.get_time_seconds(world) < 7:
                return
            runner = run(world, pawn, pc)
        next(runner)
    except StopIteration:
        finish()
    except Exception:
        report["error"] = traceback.format_exc()
        finish()


callback = u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
