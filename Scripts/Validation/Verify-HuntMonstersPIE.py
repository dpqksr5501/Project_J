"""Exercise ordinary monster combat through the local player's Enhanced Input and capture the live viewport."""
import json
import math
import os
from pathlib import Path
import sys
import time
import traceback

import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
report = Path(os.environ["PROJECT_J_HUNT_REPORT"]).resolve()
report.parent.mkdir(parents=True, exist_ok=True)
assert not report.exists()
species = os.getenv("PROJECT_J_HUNT_SPECIES", "Stickman")
remote_hunter = os.getenv("PROJECT_J_HUNT_REMOTE_HUNTER") == "1"
network = remote_hunter or os.getenv("PROJECT_J_HUNT_WITNESS") == "1"
assert species in ("Stickman", "StoneGolem")
growth_type = u.Project_JProgressionComponent
health_ge = u.get_default_object(u.load_asset("/Game/GEs/GE_TestDamege").generated_class())
health = health_ge.get_editor_property("modifiers")[0].get_editor_property("attribute")
attack = u.load_asset("/Game/Input/Actions/IA_Attack_LMB")
combat = u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
move = u.load_asset("/Game/Input/Actions/IA_Move")
pulse = u.load_asset("/Game/Input/Actions/IA_Skill_T")
next_input = 0
release = False
start = time.monotonic()
out = dict(species=species, passed=False, remote_hunter=remote_hunter, montages=[], health_samples=[], captures=[], witness_montages=[])
state = {}


def hp(actor):
    value, found = u.AbilitySystemLibrary.get_float_attribute(actor, health)
    assert found
    return value


def is_live(actor):
    try:
        return u.SystemLibrary.is_valid(actor)
    except TypeError as error:
        # An expired PIE UObject wrapper can be invalidated by GC before nativization.
        if "ObjectInstance is null" not in str(error):
            raise
        return False


def observe_pose(mesh, t, montage):
    if "pose_bone" not in state:
        bones = [str(mesh.get_bone_name(i)) for i in range(mesh.get_num_bones())]
        bone = next((b for b in bones if any(s in b.lower() for s in ("pelvis", "hips", "spine"))), bones[0])
        state["pose_bone"] = bone
        out["pose"] = dict(bone=bone, samples=0, max_step_cm=0., transitions=[])
    pos = mesh.get_socket_transform(state["pose_bone"], u.RelativeTransformSpace.RTS_COMPONENT).translation
    previous = state.get("previous_pose")
    if previous and 0 < t - previous[0] <= .08:
        step = (pos - previous[1]).length()
        result = out["pose"]
        result["samples"] += 1
        result["max_step_cm"] = max(result["max_step_cm"], round(step, 2))
        if montage != previous[2]:
            result["transitions"].append([previous[2], montage, round(step, 2)])
    state["previous_pose"] = t, pos, montage


def picture(world, label):
    if label in out["captures"]:
        return
    target = report.with_name(report.stem + "-" + label + ".png")
    u.SystemLibrary.execute_console_command(world, f'shot showUI -nosuffix filename="{target.as_posix()}"')
    out["captures"].append(label)


def finish(error=None):
    if error:
        out["error"] = error
    report.write_text(json.dumps(out, indent=2), encoding="utf-8")
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    if network:
        play_start.set_actor_location(start_location, False, True)
    u.ToolsetLibrary.set_object_properties(settings, previous)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global next_input, release
    try:
        if time.monotonic() - start > 210:
            raise TimeoutError(str({k:str(v) for k,v in state.items()}))
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds) != (2 if network else 1):
            return
        world = next((w for w in worlds if u.SystemLibrary.is_server(w)), None)
        if not world:
            return
        pawn = u.GameplayStatics.get_player_pawn(world, 0)
        if not pawn or not pawn.is_locally_controlled():
            return
        t = u.GameplayStatics.get_time_seconds(world)
        if t < 1.0:
            return
        pc = u.GameplayStatics.get_player_controller(world, 0)
        growth = pc.player_state.get_component_by_class(growth_type)
        input_world = world
        areas = u.GameplayStatics.get_all_actors_of_class(world, u.Project_JWorldEncounter)
        area = next((a for a in areas if str(a.get_editor_property("encounter_id")) == f"Hunt_{species}_01"), None)
        if not area:
            out["encounters_seen"] = [str(a.get_editor_property("encounter_id")) for a in areas]
            return
        point = area.get_actor_location()
        if network:
            client = next(w for w in worlds if w != world)
            witness = next((p for p in u.GameplayStatics.get_all_actors_of_class(world, u.Project_JPlayerCharacter)
                            if p != pawn and p.is_player_controlled()), None)
            client_pc = u.GameplayStatics.get_player_controller(client, 0)
            client_pawn = u.GameplayStatics.get_player_pawn(client, 0)
            if not witness or not client_pc or not client_pc.player_state or not client_pawn or t < 3:
                return
            witness_growth = client_pc.player_state.get_component_by_class(growth_type)
            if remote_hunter:
                witness_growth, growth = growth, witness_growth
                pc, pawn, input_world = client_pc, client_pawn, client
            if "witness_xp_before" not in out:
                out["witness_xp_before"] = witness_growth.get_experience()
            if not remote_hunter:
                client_pc.set_control_rotation(u.MathLibrary.find_look_at_rotation(client_pawn.get_actor_location(), point))
            if "name" in state:
                replicas = u.GameplayStatics.get_all_actors_of_class(client, u.Project_JHuntMonster)
                copies = [m for m in replicas if m.get_class() == state["mob_class"]]
                other = next((m for m in copies if m.get_name() == state["name"]), None)
                if not other and len(copies) == 1:
                    other = copies[0]
                if other and other.get_mesh().get_anim_instance():
                    active = other.get_mesh().get_anim_instance().get_current_active_montage()
                    if active and active.get_name() not in out["witness_montages"]:
                        out["witness_montages"].append(active.get_name())
                if int(t)//5 != state.get("client_sample"):
                    state["client_sample"] = int(t)//5
                    observation = dict(t=round(t), ids=[r.get_name() for r in replicas],
                        server_distance=round((witness.get_actor_location()-point).length()),
                        observer_distance=round((client_pawn.get_actor_location()-point).length()),
                        active=other.get_name() if other else None,
                        has_anim=bool(other and other.get_mesh().get_anim_instance()))
                    out.setdefault("observer_samples", []).append(observation)
                    u.log(f"HUNT_OBSERVER {observation}")
        if "started" not in state:
            if not remote_hunter:
                pawn.teleport(point + u.Vector(-2000,0,250), u.Rotator())
            state["started"] = t
            if species == "StoneGolem" and not remote_hunter and growth.get_experience() == 0:
                out["seeded_xp"] = growth.get_next_level_experience() - 10
                assert growth.grant_experience(out["seeded_xp"])
            out.update(player_hp_before=hp(pawn), xp_before=growth.get_experience(), next_level=growth.get_next_level_experience(),
                       level_before=pawn.get_character_level())
        mob = area.get_active_npc()
        if int(t) // 5 != state.get("sample"):
            state["sample"] = int(t) // 5
            out["last_observation"] = dict(t=round(t,2), pawn=pawn.get_actor_location().to_tuple(),
                phase=str(area.get_editor_property("phase")), revision=area.get_editor_property("spawn_revision"),
                monster=mob.get_actor_location().to_tuple() if mob else None)
            if mob:
                action = mob.get_component_by_class(u.Project_JNPCActionComponent)
                out["last_observation"].update(action=str(action.get_action_state()), target=str(action.get_intent_target()),
                    hp=hp(mob), player_hp=hp(pawn), player_yaw=pawn.get_actor_rotation().yaw)
            u.log(f"HUNT_PIE {out['last_observation']}")
        if "spawn" not in state:
            if not mob:
                return
            if "outside" not in state:
                state["outside"] = t
            if t - state["outside"] < 2.:
                return
            action = mob.get_component_by_class(u.Project_JNPCActionComponent)
            out["runtime_tuning"] = dict(attack_range=action.get_editor_property("attack_range"),
                attack_interval=action.get_editor_property("attack_interval"), sight=mob.get_component_by_class(u.Project_JTargetScoringComponent).get_editor_property("range"))
            out["outside_detection"] = not action.get_intent_target()
            assert out["outside_detection"]
            if not remote_hunter:
                pawn.teleport(mob.get_actor_location() + u.Vector(-550,0,40), u.Rotator())
            state["spawn"] = area.get_editor_property("spawn_revision")
            state["mob"] = mob
            state["name"] = mob.get_name()
            state["mob_class"] = mob.get_class()
            out["mob_hp_before"] = hp(mob)
        if species == "StoneGolem" and len(out.get("appearances", {})) < 3:
            appearances = {}
            for candidate in areas:
                golem = candidate.get_active_npc()
                if golem and "StoneGolem" in str(candidate.get_editor_property("encounter_id")):
                    appearances[golem.get_class().get_name()] = [m.get_skeletal_mesh_asset().get_name()
                        for m in golem.get_components_by_class(u.SkeletalMeshComponent) if m.get_skeletal_mesh_asset()]
            out["appearances"] = appearances
        original = state["mob"]
        if is_live(original):
            mesh = original.get_mesh()
            anim = mesh.get_anim_instance()
            montage = anim.get_current_active_montage() if anim else None
            name = montage.get_name() if montage else ""
            observe_pose(mesh, t, name)
            if name and name not in out["montages"]:
                out["montages"].append(name)
            value = hp(original)
            if not out["health_samples"] or value != out["health_samples"][-1]:
                out["health_samples"].append(value)
            if "_Attack" in name and "attack" not in out["captures"]:
                picture(world, "attack")
            if value <= 0:
                if "died" not in state:
                    state["died"] = t
                if "_Death" in name and t-state["died"] > montage.get_play_length() * .65:
                    picture(world, "death")
            elif "died" not in state:
                out["player_hp_min"] = min(out.get("player_hp_min", hp(pawn)), hp(pawn))
                target = original.get_actor_location()
                delta = target - pawn.get_actor_location()
                facing = u.MathLibrary.find_look_at_rotation(pawn.get_actor_location(), target)
                pc.set_control_rotation(u.Rotator(roll=0,pitch=-8,yaw=facing.yaw))
                inputs = local_inputs(input_world)
                if hp(pawn) <= 0:
                    raise AssertionError(f"Player defeated during encounter: {out}")
                if not pawn.is_combat_mode_active():
                    inputs.inject_input_vector_for_action(combat, u.Vector(1,0,0), [], [])
                else:
                    if delta.length() > 158 or abs(u.MathLibrary.normalized_delta_rotator(facing,pawn.get_actor_rotation()).yaw) > 20:
                        inputs.inject_input_vector_for_action(move, u.Vector(0,1,0), [], [])
                    elif delta.length() < 119 and out["player_hp_min"] < out["player_hp_before"]:
                        inputs.inject_input_vector_for_action(move, u.Vector(0,-.6,0), [], [])
                    if t < next_input or (out["player_hp_min"] == out["player_hp_before"] and t-state["started"] < 18):
                        return
                    if t > state["outside"] + 12 and t >= state.get("next_pulse", 0):
                        state.setdefault("pulse_ready", t + 2.8)
                        if t < state["pulse_ready"]:
                            return
                        inputs.inject_input_vector_for_action(pulse, u.Vector(1,0,0), [], [])
                        del state["pulse_ready"]
                        state["next_pulse"] = t + 7.
                        next_input = t + .8
                        release = False
                        return
                    else:
                        inputs.inject_input_vector_for_action(attack, u.Vector(0 if release else 1,0,0), [], [])
                    next_input = t + (.35 if release else .17)
                    release = not release
        if area.get_editor_property("spawn_revision") > state["spawn"] and mob:
            out.update(respawn_hp=hp(mob), xp_after=growth.get_experience(),
                       respawn_revision=area.get_editor_property("spawn_revision"), level_after=pawn.get_character_level())
            reward = mob.get_editor_property("kill_experience")
            assert 0 in out["health_samples"] and out["respawn_hp"] == out["mob_hp_before"], out
            assert out["player_hp_min"] < out["player_hp_before"], out
            assert out["xp_after"] == (out["xp_before"] + reward) % out["next_level"], out
            assert out["level_after"] == out["level_before"] + int(out["xp_before"] + reward >= out["next_level"]), out
            assert any("_Death" in name for name in out["montages"]), out
            assert any("_Hit" in name for name in out["montages"]), out
            if species == "StoneGolem":
                looks = out["appearances"]
                assert len(looks) == 3 and len({tuple(sorted(parts)) for parts in looks.values()}) == 3, looks
            if network:
                out["witness_xp_after"] = witness_growth.get_experience()
                assert out["witness_xp_before"] == out["witness_xp_after"], out
                assert any("_Death" in name for name in out["witness_montages"]), out
            if network and not remote_hunter:
                if "return_mob" not in state:
                    state["return_mob"] = mob
                    pawn.teleport(point + u.Vector(-800, 0, 180), u.Rotator())
                    return
                assert mob == state["return_mob"], "The returning monster was replaced"
                offset = mob.get_actor_location() - point
                distance = math.hypot(offset.x, offset.y)
                action = mob.get_component_by_class(u.Project_JNPCActionComponent)
                if "retreat" not in state:
                    if distance > 300 and action.get_intent_target() == pawn:
                        state["retreat"] = t
                        out["pursuit_cm"] = round(distance)
                        pawn.teleport(point + u.Vector(-3800, 0, 200), u.Rotator())
                    return
                if t < state["retreat"] + 5. or distance > 155 or action.get_intent_target():
                    return
                out["return_distance_cm"] = round(distance)
            out["passed"] = True
            finish()
    except Exception:
        finish(traceback.format_exc())


settings = u.load_object(None, '/Script/UnrealEd.Default__LevelEditorPlaySettings')
if network:
    # Place the two local QA logins in the same streaming cell before Mover creates either
    # network simulation. A raw actor teleport on a remote pawn can be rolled back.
    edit_world = u.EditorLevelLibrary.get_editor_world()
    play_start, = u.GameplayStatics.get_all_actors_of_class(edit_world, u.PlayerStart)
    start_location = play_start.get_actor_location()
    site = next(a for a in u.GameplayStatics.get_all_actors_of_class(edit_world, u.Project_JWorldEncounter)
                if str(a.get_editor_property("encounter_id")) == f"Hunt_{species}_01")
    play_start.set_actor_location(site.get_actor_location() + u.Vector(-1800, -250, 300), False, True)
previous = u.ToolsetLibrary.get_object_properties(settings, ['PlayNetMode','PlayNumberOfClients','RunUnderOneProcess','bLaunchSeparateServer'])
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(dict(PlayNetMode='PIE_ListenServer' if network else 'PIE_Standalone',
    PlayNumberOfClients=2 if network else 1, RunUnderOneProcess=True, bLaunchSeparateServer=False)))
u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
