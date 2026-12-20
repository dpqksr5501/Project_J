"""Drive actual owner RPCs in listen PIE. Check server, owner, observer and every LOD."""
import json
import os
from pathlib import Path
import re
import sys
import time
import traceback
import unreal as u

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'Scripts/Authoring'))
from CalistaOutfit import STARTING, ITEMS, REGIONS, slot

result = Path(os.environ.get('PROJECT_J_HUNT_PACK_REPORT', root / 'Saved/CalistaEquipmentPIE.json'))
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Lvl_ThirdPerson')
settings = u.load_object(None, '/Script/UnrealEd.Default__LevelEditorPlaySettings')
setup = dict(PlayNetMode='PIE_ListenServer', PlayNumberOfClients=3, RunUnderOneProcess=True, bLaunchSeparateServer=False)
original = u.ToolsetLibrary.get_object_properties(settings, list(setup))
assert u.ToolsetLibrary.set_object_properties(settings, json.dumps(setup))
report = dict(passed=False, checks=[], replies=[], clients=2)
start = time.monotonic()
routine = None
slots = {key: getattr(u.Project_JEquipmentSlot, key.upper()) for key in (*STARTING, 'Weapon')}
owner_slot = {k: v[0] for k, v in ITEMS.items()}
owner_slot['Starter'] = 'Weapon'
game = u.GameplayStatics


def definition(obj):
    return str(obj.get_editor_property('item_id')).split('.')[-1] if obj else ''


def bag(inv):
    return {definition(row.item_def): row for row in inv.get_item_instances()
            if row.item_def and definition(row.item_def) in owner_slot}


def visible(expected):
    covered = {region for key in expected.values() if key in ITEMS for region in ITEMS[key][2]}
    styles = {owner_slot[key] for key in expected.values()}
    return {key for key, (_, garment, shared) in REGIONS.items()
            if key not in covered and (not garment or garment in styles)
            and not (shared and set(shared) <= covered)}


def snapshot(pawn):
    state = pawn.player_state
    mgr = state.get_component_by_class(u.Project_JEquipmentManagerComponent)
    inv = state.get_component_by_class(u.Project_JInventoryComponent)
    runtime = pawn.get_component_by_class(u.Project_JEquipmentRuntimeComponent)
    body = pawn.get_mesh()
    assert mgr and inv and runtime and body and body.get_num_lods() == 4
    part = pawn.get_component_by_class(u.Project_JAvatarAppearanceComponent)
    assert part and not part.is_component_tick_enabled()
    indices = {name: body.get_material_index(slot(name)) for name in REGIONS}
    assert min(indices.values()) >= 0 and len(set(indices.values())) == len(indices)
    return mgr, inv, runtime, body, body.get_anim_instance(), body.get_skeletal_mesh_asset(), indices


def run(server, owner, observer, avatars):
    records = [snapshot(p) for p in avatars]
    mgr, inv, *_ = records[1]
    end = lambda: game.get_time_seconds(server)
    for opt, command in [('ComboLag','PktLag'), ('ComboLoss','PktLoss')]:
        found = re.search(r'-' + opt + r'=(\d+)', u.SystemLibrary.get_command_line())
        amount = int(found.group(1)) if found else 0
        assert 0 <= amount <= (250 if command == 'PktLag' else 10)
        report[command] = amount
        if amount:
            for world in (server, owner, observer):
                u.SystemLibrary.execute_console_command(world, f'NetEmulation.{command} {amount}')
    starter = {**{k: k for k in STARTING}, 'Weapon': 'Starter'}
    all_items = bag(inv)
    assert set(all_items) == set(starter.values()) | {'HalfMantle'}, list(all_items)
    assert set(bag(records[0][1])) == set(all_items)
    spare = all_items['HalfMantle']
    assert not spare.is_locked and not spare.is_equipped and spare.bag_order == 6
    assert spare.item_def.get_editor_property('equipment_slot') == slots['Back']
    identity = {k: v.instance_id.export_text() for k, v in all_items.items()}
    assert len(set(identity.values())) == len(identity) == 7
    replies = {}

    def on_reply(request_id, answer):
        status = 'ok' if answer.succeeded else str(answer.failure)
        replies[request_id.export_text()] = status
        report['replies'].append(status)

    def check(expected):
        view = visible(expected)
        assert ('Jacket' in view) != ('BaseTop' in view)
        assert ('Trousers' in view) != ('BaseBottom' in view)
        for idx, (manager, inventory, runtime, mesh, anim, asset, indices) in enumerate(records):
            assert mesh.get_anim_instance() == anim and mesh.get_skeletal_mesh_asset() == asset
            assert avatars[idx].get_mesh() == mesh
            if idx == 2:
                assert not inventory.get_item_instances(), 'observer received private inventory'
                assert not any(manager.get_equipped_item_instance(s) for s in slots.values()), 'private slots leaked'
            else:
                carried = bag(inventory)
                assert {k: v.instance_id.export_text() for k, v in carried.items()} == identity
                for key, row in carried.items():
                    assert row.stack_count == 1 and row.bag_order == all_items[key].bag_order
                    assert row.is_locked == row.is_equipped, (key, idx)
                wearing = {k for k, v in carried.items() if v.is_equipped}
                if wearing != set(expected.values()):
                    return ['inventory', idx, sorted(wearing)]
                for name, s in slots.items():
                    row = manager.get_equipped_item_instance(s)
                    if (row.instance_id.export_text() if row else None) != identity.get(expected.get(name)):
                        return ['private', idx, name]
            if idx == 1:
                post = mesh.get_post_process_instance()
                assert post and post.get_editor_property('enable_secondary_motion'), 'local hair gate disabled'
                if post.get_editor_property('enable_garment_motion') != ('Back' in expected):
                    return ['garment_motion', idx]
            presented = {k: definition(obj) for k, s in slots.items() if (obj := runtime.get_presented_item_in_slot(s))}
            if presented != expected:
                return ['presented', idx, presented]
            for lod in range(4):
                seen = {k for k, mat in indices.items() if mesh.is_material_section_shown(mat, lod)}
                if view != seen:
                    return ['sections', idx, lod, sorted(view - seen), sorted(seen - view)]
        return None

    expected = dict(starter)

    def settle(label, request=None):
        begin = end()
        while True:
            reason = check(expected)
            if not reason and (not request or request in replies):
                break
            assert end() - begin < 6., (label, reason, replies.get(request), expected)
            yield
        report['checks'].append(dict(action=label, outfit=sorted(expected.values()),
                                     visible=sorted(visible(expected)), seconds=round(end() - begin, 3)))
        result.write_text(json.dumps(report, indent=2))

    def change(key, remove, stale=False):
        place = owner_slot[key]
        serial = mgr.new_request_id()
        request = serial.export_text()
        assert request not in replies
        mgr.request_equipment_change(serial, all_items[key].instance_id, slots[place], remove)
        if not stale:
            if remove:
                assert expected.pop(place) == key
            else:
                expected[place] = key
        yield from settle(('stale ' if stale else 'remove ' if remove else 'put ') + key, request)
        assert ('INVALID_REQUEST' in replies[request] if stale else replies[request] == 'ok'), replies[request]

    mgr.on_request_completed.add_callable_unique(on_reply)
    try:
        yield from settle('spawn')
        yield from change('HalfMantle', False)
        yield from change('Back', True, stale=True)
        yield from change('HalfMantle', True)
        yield from change('Back', False)
        # Gray code visits all 32 loadouts with one authoritative change per step.
        for i in range(1, 33):
            before = (i-1) ^ ((i-1) >> 1)
            after = (i % 32) ^ ((i % 32) >> 1)
            bit = before ^ after
            key = STARTING[bit.bit_length()-1]
            yield from change(key, bool(after & bit))
        assert expected == starter and len({tuple(c['outfit']) for c in report['checks'][-32:]}) == 32
        for _ in range(30):
            yield
        assert check(starter) is None
        report.update(passed=True, levels=4, loadouts=32, stable_instance_ids=len(identity))
    finally:
        mgr.on_request_completed.remove_callable(on_reply)


def ready():
    worlds = u.EditorLevelLibrary.get_pie_worlds(False)
    if len(worlds) != 3:
        return None
    server = next(w for w in worlds if u.SystemLibrary.is_server(w))
    owner, observer = [w for w in worlds if w != server]
    if game.get_time_seconds(server) < 6:
        return None
    client = game.get_player_pawn(owner, 0)
    if not client or not client.player_state:
        return None
    avatars = []
    for w in [server, owner, observer]:
        found = [p for p in game.get_all_actors_of_class(w, u.Project_JPlayerCharacter)
                 if p.player_state and p.player_state.player_id == client.player_state.player_id]
        if len(found) != 1:
            return None
        avatars.append(found[0])
    assert avatars[1] == client and not avatars[2].is_locally_controlled()
    return run(server, owner, observer, avatars)


def finish():
    result.write_text(json.dumps(report, indent=2))
    u.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    u.ToolsetLibrary.set_object_properties(settings, original)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(_):
    global routine
    try:
        assert time.monotonic() - start < 180., 'PIE synchronization timeout'
        if routine is None:
            routine = ready()
        if routine is not None:
            next(routine)
    except StopIteration:
        finish()
    except Exception:
        report['error'] = traceback.format_exc()
        finish()


handle = u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
