"""MainWorld group combat, XP and independent spawn-slot lifecycle in an isolated local PIE."""
import json
import math
import os
import sys
import time
import traceback
from pathlib import Path

import unreal as u
sys.path.insert(0, str(Path(__file__).parent))
from PlayerLocomotionRegression import local_inputs


levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level("/Game/World/MainWorld/Maps/L_MainWorld")
path = Path(os.environ["PROJECT_J_HUNT_PACK_REPORT"])
assert not path.exists()
path.parent.mkdir(parents=True, exist_ok=True)
effect = u.load_asset("/Game/GEs/GE_TestDamege").generated_class()
health = u.get_default_object(effect).get_editor_property("modifiers")[0].get_editor_property("attribute")
toggle = u.load_asset("/Game/Input/Actions/IA_ToggleCombat")
attack = u.load_asset("/Game/Input/Actions/IA_Attack_LMB")
move = u.load_asset("/Game/Input/Actions/IA_Move")
coop = os.environ.get("PROJECT_J_HUNT_PACK_COOP") == "1"
cost = u.load_asset("/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GE_GroundPulse_Cost")
mana = u.get_default_object(cost.generated_class()).get_editor_property("modifiers")[0].get_editor_property("attribute")
ability = u.AbilitySystemLibrary
names = [f"Hunt_{kind}_{i:02d}" for kind in ("Stickman", "StoneGolem") for i in range(1, 4)]
report = dict(passed=False, stages=[], casts=[], simultaneous_attackers=[])
stage = "arrive"
start = time.monotonic()
since = last = 0
slots = {}
pack = {}
attacked = set()
cast_at = None
next_swing = next_skill = 0.
original_pack = {}
stagger_case = os.environ.get("PROJECT_J_HUNT_STAGGER_PROBE") == "1"
burst_case = os.environ.get("PROJECT_J_HUNT_BURST") == "1"
leash_case = os.environ.get("PROJECT_J_HUNT_LONG_LEASH") == "1"
death_case = os.environ.get("PROJECT_J_HUNT_PLAYER_DEATH") == "1"
burst_sites = []
leash_mob = None


def hp(actor):
    value, found = ability.get_float_attribute(actor, health)
    assert found
    return value


def advance(name, t):
    global stage, since
    stage, since = name, t
    report["stages"].append([name, round(t, 2)])
    u.log(f"HUNT_PACK {name} {t:.2f}")


def center(ids):
    positions = [slots[i].get_actor_location() for i in ids]
    return sum(positions, u.Vector()) / len(positions)


def place(pawn, point):
    hit = u.SystemLibrary.line_trace_single_for_objects(pawn.get_world(), point + u.Vector(0,0,5000),
        point - u.Vector(0,0,15000), [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1], False, [],
        u.DrawDebugTrace.NONE, True)
    dest = hit.to_tuple()[4] + u.Vector(0,0,150) if hit and hit.to_tuple()[0] else point + u.Vector(0,0,950)
    assert pawn.teleport(dest, pawn.get_actor_rotation()), dest.to_tuple()


def finish(error=None):
    if error:
        report.update(error=error, failed_at=stage)
    path.write_text(json.dumps(report, indent=2), encoding="utf-8")
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    if coop:
        play_start.set_actor_location(old_start, False, True)
    u.ToolsetLibrary.set_object_properties(settings, original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def damage_until(source, monster, limit):
    target = ability.get_ability_system_component(monster)
    for _ in range(32):
        before = hp(monster)
        if before <= limit:
            return
        source.apply_gameplay_effect_to_target(effect, target, 1., source.make_effect_context())
        assert hp(monster) < before, ("damage rejected", before, monster.get_name())
    raise AssertionError("damage did not reach the requested threshold")


def stagger_probe(pawn, active, t):
    key = names[3]
    if stage == "arrive":
        place(pawn, slots[key].get_actor_location() + u.Vector(-1700, 0, 0))
        advance("observe_stagger", t)
    elif stage == "observe_stagger" and key in active:
        mob = active[key]
        anim = mob.get_mesh().get_anim_instance()
        if not anim:
            return
        assert not anim.get_current_active_montage() and hp(mob) == 85
        source = ability.get_ability_system_component(pawn)
        target = ability.get_ability_system_component(mob)
        weak = u.load_asset("/Game/NPCs/Hunting/Stickman/GE_Stickman_Contact").generated_class()
        source.apply_gameplay_effect_to_target(weak, target, 1., source.make_effect_context())
        report["hp_after_light"] = hp(mob)
        assert not anim.get_current_active_montage(), "sub-threshold damage staggered a fresh golem"
        source.apply_gameplay_effect_to_target(effect, target, 1., source.make_effect_context())
        report["hp_after_immediate_heavy"] = hp(mob)
        montage = anim.get_current_active_montage()
        report["immediate_hit_montage"] = montage.get_name() if montage else None
        assert report["immediate_hit_montage"] == "AM_StoneGolem_Hit", "Eligible heavy hit lost stagger after preceding light contact"
        advance("immune_heavy", t)
    elif stage == "immune_heavy" and t-since >= .2:
        mob = active[key]
        anim = mob.get_mesh().get_anim_instance()
        montage = mob.get_editor_property("hit_montage")
        before = anim.montage_get_position(montage)
        assert before > 0 and anim.montage_is_playing(montage)
        source = ability.get_ability_system_component(pawn)
        source.apply_gameplay_effect_to_target(effect, ability.get_ability_system_component(mob), 1., source.make_effect_context())
        after = anim.montage_get_position(montage)
        report["immune_montage_positions"] = [before, after]
        assert after >= before and hp(mob) == 62, "damage during immunity must not restart the hit montage"
        advance("isolated_heavy", t)
    elif stage == "isolated_heavy" and t-since >= 3:
        mob = active[key]
        source = ability.get_ability_system_component(pawn)
        source.apply_gameplay_effect_to_target(effect, ability.get_ability_system_component(mob), 1., source.make_effect_context())
        montage = mob.get_mesh().get_anim_instance().get_current_active_montage()
        report["isolated_hit_montage"] = montage.get_name() if montage else None
        report["hp_after_isolated_heavy"] = hp(mob)
        assert [report[k] for k in ("hp_after_light", "hp_after_immediate_heavy", "hp_after_isolated_heavy")] == [82,72,52]
        assert report["isolated_hit_montage"] == "AM_StoneGolem_Hit", report
        report["passed"] = True
        finish()


def spawn_burst(world, pawn, growth, t):
    total = 24
    if stage == "arrive":
        anchor = center(names[:3]) + u.Vector(-2150, -650, 0)
        place(pawn, anchor)
        burst_sites.extend(a for a in u.GameplayStatics.get_all_actors_of_class(world, u.Project_JWorldEncounter)
                           if str(a.get_editor_property("encounter_id")).startswith("QA_Hunt_Burst_"))
        assert len(burst_sites) == total
        report["waves"] = []
        advance("burst_first", t)
        return
    active = [site.get_active_npc() for site in burst_sites if site.get_active_npc()]
    if len(active) != total or any(hp(m) <= 0 for m in active):
        return
    assert len({m.get_name() for m in active}) == total and all(hp(m) > 0 for m in active)
    wave = len(report["waves"]) + 1
    assert all(site.get_editor_property("spawn_revision") == wave for site in burst_sites)
    report["waves"].append(dict(wave=wave, alive=len(active), elapsed=round(t-since,2)))
    if wave == 3:
        assert [pawn.get_character_level(), growth.get_experience()] == [6,180]
        report.update(passed=True, final_level_xp=[6,180])
        finish()
        return
    source = ability.get_ability_system_component(pawn)
    for mob in active:
        damage_until(source, mob, 0)
    result = [pawn.get_character_level(), growth.get_experience()]
    assert result == ([4,240] if wave == 1 else [6,180]), result
    report["waves"][-1]["after_kill_level_xp"] = result
    advance("burst_next", t)


def long_leash(pawn, active, t):
    global leash_mob
    key = names[0]
    home = slots[key].get_actor_location()
    if stage == "arrive":
        place(pawn, home + u.Vector(0,-650,0))
        advance("drag", t)
        return
    mob = active.get(key)
    if not mob and leash_mob is None:
        return
    if leash_mob is None:
        leash_mob = mob
        report["return_path"] = []
    assert mob == leash_mob and mob, ("spawn retired during return", report.get("return_path"))
    pos = mob.get_actor_location()
    delta = pos - home
    distance = round(math.hypot(delta.x, delta.y))
    if stage == "drag":
        if (pos - pawn.get_actor_location()).length() < 600:
            place(pawn, pos + u.Vector(0,-1000,0))
        if mob.get_component_by_class(u.Project_JThreatComponent).get_editor_property("is_evading"):
            report["leash_distance_cm"] = distance
            assert distance >= 3200, distance
            advance("return_same_actor", t)
    elif stage == "return_same_actor":
        samples = report["return_path"]
        if not samples or int(t-since) > samples[-1][0]:
            samples.append([int(t-since), distance])
        if distance <= 155 and not mob.get_component_by_class(u.Project_JThreatComponent).get_editor_property("is_evading"):
            report.update(passed=True, returned_after_s=round(t-since,2))
            finish()


def player_death(world, pawn, pc, growth, active, t):
    if stage == "arrive":
        place(pawn, center(names[:3]))
        advance("wait_for_pack", t)
    elif stage == "wait_for_pack" and all(k in active for k in names[:3]):
        original_pack.update({k: active[k] for k in names[:3]})
        damage_until(ability.get_ability_system_component(pawn), original_pack[names[0]], 35)
        advance("let_pack_attack", t)
    elif stage == "let_pack_attack":
        marks = [m for m in original_pack.values()
                 if m.get_component_by_class(u.Project_JNPCActionComponent).get_intent_target() == pawn]
        if len(marks) == 3 and hp(pawn) < 85 and not report.get("capture"):
            dest = path.with_suffix(".png")
            u.SystemLibrary.execute_console_command(world, f'shot showUI -nosuffix filename="{dest.as_posix()}"', pc)
            report["capture"] = dest.name
        if hp(pawn) <= 0:
            report["xp_on_death"] = growth.get_experience()
            assert growth.get_experience() == 0
            advance("drop_dead_target", t)
    elif stage == "drop_dead_target":
        assert all(active.get(k) == m for k,m in original_pack.items()), "living mobs replaced on player death"
        if all(not m.get_component_by_class(u.Project_JNPCActionComponent).get_intent_target() and hp(m) == 45
               for m in original_pack.values()):
            assert growth.get_experience() == 0
            report.update(passed=True, recovered_after_s=round(t-since,2), survivor_count=3)
            finish()


def party_round(world, client, pawn, pc, growth, active, t):
    global next_swing, next_skill
    witness = u.GameplayStatics.get_player_pawn(client, 0)
    witness_pc = u.GameplayStatics.get_player_controller(client, 0)
    if not witness or not witness_pc or not witness_pc.player_state:
        return
    observer = witness_pc.player_state.get_component_by_class(u.Project_JProgressionComponent)
    ids = names[:3]
    if stage == "arrive" and all(k in active for k in ids):
        if not pawn.is_combat_mode_active():
            # Release the toggle between attempts while the local input context finishes loading.
            if t >= next_swing:
                local_inputs(world).inject_input_vector_for_action(toggle, u.Vector(1,0,0), [], [])
                next_swing = t + .6
            return
        assert growth.get_experience() == observer.get_experience() == 0
        original_pack.update({k: active[k] for k in ids})
        report["full_hp_start"] = {k: hp(m) for k,m in original_pack.items()}
        assert list(report["full_hp_start"].values()) == [45,45,45]
        place(pawn, center(ids))
        advance("full_health_pull", t)
    elif stage == "full_health_pull":
        targeting = [m for m in original_pack.values()
                     if m.get_component_by_class(u.Project_JNPCActionComponent).get_intent_target() == pawn]
        report["pull"] = dict(targeting=len(targeting), player_hp=hp(pawn), player_z=pawn.get_actor_location().z)
        assert hp(pawn) > 0, report["pull"]
        if len(targeting) == 3:
            advance("fight", t)
    elif stage == "fight":
        living = [m for m in original_pack.values() if u.SystemLibrary.is_valid(m) and hp(m) > 0]
        kills = 3 - len(living)
        assert growth.get_experience() == kills * 25, (kills, growth.get_experience())
        report["full_hp_fight"] = dict(remaining=[hp(m) for m in living], hunter_hp=hp(pawn), xp=growth.get_experience())
        if not living:
            assert observer.get_experience() == 0
            report["spectator_xp"] = observer.get_experience()
            place(pawn, center(ids) + u.Vector(-1800, -700, 0))
            advance("shared_target", t)
            return
        assert hp(pawn) > 0, report["full_hp_fight"]
        target = min(living, key=lambda m: (m.get_actor_location()-pawn.get_actor_location()).length())
        delta = target.get_actor_location() - pawn.get_actor_location()
        rotation = u.MathLibrary.find_look_at_rotation(pawn.get_actor_location(), target.get_actor_location())
        pc.set_control_rotation(u.Rotator(roll=0,pitch=-8,yaw=rotation.yaw))
        inputs = local_inputs(world)
        if delta.length() > 150 or abs(u.MathLibrary.normalized_delta_rotator(rotation, pawn.get_actor_rotation()).yaw) > 18:
            inputs.inject_input_vector_for_action(move, u.Vector(0,1,0), [], [])
        elif delta.length() < 115:
            inputs.inject_input_vector_for_action(move, u.Vector(0,-.6,0), [], [])
        if t >= next_skill:
            ui = pc.get_component_by_class(u.Project_JPlayerUIComponent)
            ui.press_skill(5)
            ui.release_skill(5)
            next_skill = t + 6.
        if t >= next_swing:
            inputs.inject_input_vector_for_action(attack, u.Vector(1,0,0), [], [])
            next_swing = t + .38
    elif stage == "shared_target" and all(k in active for k in ids):
        mob = active[ids[0]]
        assert hp(mob) == 45 and growth.get_experience() == 75 and observer.get_experience() == 0
        peer, = [p for p in u.GameplayStatics.get_all_actors_of_class(world, u.Project_JPlayerCharacter)
                 if p != pawn and p.is_player_controlled()]
        # Control hit order on a new spawn, using real server-owned ASCs. Repeat the first player's hit.
        first = ability.get_ability_system_component(pawn)
        second = ability.get_ability_system_component(peer)
        damage_until(first, mob, 25)
        damage_until(second, mob, 0)
        second.apply_gameplay_effect_to_target(effect, ability.get_ability_system_component(mob), 1., second.make_effect_context())
        assert pawn.get_character_level() == 2 and growth.get_experience() == 0
        advance("replicate_assist", t)
    elif stage == "replicate_assist" and observer.get_experience() == 25 and t-since > 2:
        assert pawn.get_character_level() == 2 and growth.get_experience() == 0
        report.update(passed=True, shared_host_level_xp=[2,0], shared_peer_xp=observer.get_experience())
        finish()


def tick(_dt):
    global pack, cast_at, last
    try:
        assert time.monotonic() - start < 200, ("timeout", stage, report.get("last"))
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if len(worlds) != (2 if coop else 1):
            return
        world = next(w for w in worlds if u.SystemLibrary.is_server(w))
        pawn = u.GameplayStatics.get_player_pawn(world, 0)
        t = u.GameplayStatics.get_time_seconds(world)
        if not pawn or t < 2:
            return
        pc = u.GameplayStatics.get_player_controller(world, 0)
        growth = pc.player_state.get_component_by_class(u.Project_JProgressionComponent)
        if not pawn.is_combat_mode_active() and stage in ("warm_six", "respawn_six", "pull_three", "pulse"):
            local_inputs(world).inject_input_vector_for_action(toggle, u.Vector(1,0,0), [], [])
        if not slots:
            for slot in u.GameplayStatics.get_all_actors_of_class(world, u.Project_JWorldEncounter):
                key = str(slot.get_editor_property("encounter_id"))
                if key in names:
                    assert key not in slots, key
                    slots[key] = slot
            assert sorted(slots) == sorted(names), list(slots)
        active = {key: slot.get_active_npc() for key, slot in slots.items() if slot.get_active_npc()}
        revisions = {key: slots[key].get_editor_property("spawn_revision") for key in names}
        if t-last > 1:
            report["last"] = dict(t=round(t, 1), active=list(active), revisions=revisions, player_hp=hp(pawn), xp=growth.get_experience())
            last = t
        if coop:
            party_round(world, next(w for w in worlds if w != world), pawn, pc, growth, active, t)
            return
        if stagger_case:
            stagger_probe(pawn, active, t)
            return
        if burst_case:
            spawn_burst(world, pawn, growth, t)
            return
        if leash_case:
            long_leash(pawn, active, t)
            return
        if death_case:
            player_death(world, pawn, pc, growth, active, t)
            return
        midpoint = center(names)
        direction = center(names[:3]) - midpoint
        toward_sticks = direction / direction.length()
        near_sticks = midpoint + toward_sticks * 550
        near_stones = midpoint - toward_sticks * 550
        if stage == "arrive":
            assert growth.get_experience() == 0 and pawn.get_character_level() == 1
            report["arrival_cm"] = list(pawn.get_actor_location().to_tuple())
            place(pawn, near_sticks)
            advance("warm_sticks", t)
        elif stage == "warm_sticks" and all(key in active for key in names[:3]):
            place(pawn, near_stones)
            advance("warm_six", t)
        elif stage == "warm_six" and len(active) == 6:
            report["first_wave"] = {k: v.get_name() for k, v in active.items()}
            assert len(set(report["first_wave"].values())) == 6 and set(revisions.values()) == {1}
            source = ability.get_ability_system_component(pawn)
            for key, mob in active.items():
                damage_until(source, mob, 0)
                assert hp(mob) == 0
                # A repeated contact against an already-dead actor must be reward-neutral.
                source.apply_gameplay_effect_to_target(effect, ability.get_ability_system_component(mob), 1., source.make_effect_context())
            report["six_kill_level_xp"] = [pawn.get_character_level(), growth.get_experience()]
            assert report["six_kill_level_xp"] == [2, 110], report["six_kill_level_xp"]
            advance("respawn_six", t)
        elif stage == "respawn_six":
            if all(revisions[k] == 2 for k in names[3:]) and not all(revisions[k] == 2 for k in names[:3]):
                if (pawn.get_actor_location() - near_sticks).length() > 400:
                    place(pawn, near_sticks)
            if len(active) == 6 and set(revisions.values()) == {2}:
                report["second_wave"] = {k: v.get_name() for k, v in active.items()}
                assert all(report["first_wave"][k] != active[k].get_name() and
                           hp(active[k]) == (45 if "Stickman" in k else 85) for k in names)
                pack = {k: active[k] for k in names[:3]}
                place(pawn, center(names[:3]))
                advance("pull_three", t)
        elif stage == "pull_three":
            intents = []
            for k, mob in pack.items():
                action = mob.get_component_by_class(u.Project_JNPCActionComponent)
                if action.get_intent_target() == pawn:
                    intents.append(k)
                anim = mob.get_mesh().get_anim_instance()
                m = anim.get_current_active_montage() if anim else None
                if m and "_Attack" in m.get_name():
                    attacked.add(k)
            report["last_pull"] = dict(intents=intents, attacks=sorted(attacked),
                distances=[round((m.get_actor_location()-pawn.get_actor_location()).length()) for m in pack.values()])
            assert hp(pawn) > 0, report["last_pull"]
            if len(intents) == 3 and len(attacked) == 3 and hp(pawn) < 100 and pawn.is_combat_mode_active():
                report["simultaneous_attackers"] = sorted(intents)
                report["player_hp_after_pull"] = hp(pawn)
                source = ability.get_ability_system_component(pawn)
                for mob in pack.values():
                    damage_until(source, mob, 5)
                assert growth.get_experience() == 110 and all(hp(m) == 5 for m in pack.values())
                advance("pulse", t)
        elif stage == "pulse":
            if cast_at is None:
                centroid = sum((m.get_actor_location() for m in pack.values()), u.Vector()) / 3
                forward = pawn.get_actor_forward_vector()
                assert pawn.teleport(centroid - forward * 365 + u.Vector(0,0,12), pawn.get_actor_rotation())
                pc.set_control_rotation(pawn.get_actor_rotation())
                report["mana_before_cast"] = ability.get_float_attribute(pawn, mana)[0]
                pc.get_component_by_class(u.Project_JPlayerUIComponent).press_skill(5)
                cast_at = t
            elif t-cast_at > .12:
                pc.get_component_by_class(u.Project_JPlayerUIComponent).release_skill(5)
                remaining = {k: hp(m) if u.SystemLibrary.is_valid(m) else 0 for k,m in pack.items()}
                if not any(remaining.values()) or t-cast_at > 3:
                    report["casts"].append(dict(remaining=remaining, xp=growth.get_experience(), combat=pawn.is_combat_mode_active(),
                                                mana_after=ability.get_float_attribute(pawn, mana)[0]))
                    assert not any(remaining.values()), report["casts"]
                    assert growth.get_experience() == 185 and pawn.get_character_level() == 2
                    place(pawn, u.Vector(*report["arrival_cm"]))
                    advance("vacate", t)
        elif stage == "vacate" and t-since > 32:
            assert not active and growth.get_experience() == 185, list(active)
            assert not u.GameplayStatics.get_all_actors_of_class(world, u.Project_JHuntMonster), "orphaned hunt actor"
            place(pawn, near_sticks)
            advance("reenter", t)
        elif stage == "reenter" and all(revisions[k] >= 3 for k in names[:3]):
            place(pawn, near_stones)
            advance("verify_population", t)
        elif stage == "verify_population" and len(active) == 6:
            assert set(revisions.values()) == {3}, revisions
            assert len(u.GameplayStatics.get_all_actors_of_class(world, u.Project_JHuntMonster)) == 6
            assert growth.get_experience() == 185
            report.update(passed=True, final_revisions=revisions, final_xp=growth.get_experience())
            finish()
    except Exception:
        finish(traceback.format_exc())


settings = u.load_object(None, "/Script/UnrealEd.Default__LevelEditorPlaySettings")
if burst_case:
    # Only the private test editor's in-memory level is modified. Never save these slots.
    editor_world = u.EditorLevelLibrary.get_editor_world()
    owners = u.GameplayStatics.get_all_actors_of_class(editor_world, u.Project_JWorldEncounter)
    anchors = [a.get_actor_location() for a in owners if str(a.get_editor_property("encounter_id")) in names[:3]]
    assert len(anchors) == 3 and not any(str(a.get_editor_property("encounter_id")).startswith("QA_Hunt_Burst_") for a in owners)
    anchor = sum(anchors, u.Vector())/3 + u.Vector(-2150,-650,0)
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    for i in range(24):
        kind = "Stickman" if i % 2 == 0 else "StoneGolem"
        folder = f"/Game/NPCs/Hunting/{kind}"
        angle = i * 2 * math.pi / 24
        site = actors.spawn_actor_from_class(u.Project_JWorldEncounter,
            anchor + u.Vector(math.cos(angle)*2550, math.sin(angle)*2550, 0))
        for prop, value in dict(encounter_id=f"QA_Hunt_Burst_{i:02d}", npc_class=u.EditorAssetLibrary.load_blueprint_class(f"{folder}/BP_{kind}"),
                combat_definition=u.load_asset(f"{folder}/DA_{kind}_Combat"), combat_team_id=1,
                activation_radius=4800., respawn_seconds=3.).items():
            site.set_editor_property(prop, value)
if coop:
    edit_world = u.EditorLevelLibrary.get_editor_world()
    play_start, = u.GameplayStatics.get_all_actors_of_class(edit_world, u.PlayerStart)
    old_start = play_start.get_actor_location()
    site = next(a for a in u.GameplayStatics.get_all_actors_of_class(edit_world, u.Project_JWorldEncounter)
                if str(a.get_editor_property("encounter_id")) == names[0])
    play_start.set_actor_location(site.get_actor_location() + u.Vector(-1800, -250, 300), False, True)
overrides = dict(PlayNetMode="PIE_ListenServer" if coop else "PIE_Standalone",
                 PlayNumberOfClients=2 if coop else 1, RunUnderOneProcess=True, bLaunchSeparateServer=False)
original = u.ToolsetLibrary.get_object_properties(settings, list(overrides))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(overrides))
u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
levels.editor_request_begin_play()
