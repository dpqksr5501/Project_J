"""Compare matched editor socket runs without conflating pose and render LODs."""
import argparse
import csv
import json
import runpy
import statistics
from collections import Counter
from pathlib import Path

summarize = runpy.run_path(str(Path(__file__).with_name('Summarize-MoverCrowd.py')))['summarize']


validate_pose_routes = runpy.run_path(str(Path(__file__).with_name('Validate-SpellbladePoseRoutes.py')))['validate']


def rows(file):
    with file.open(encoding='utf-8-sig', newline='') as stream:
        return list(csv.DictReader(stream))


def read_json(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def delivery(root, observer):
    slot = read_json(root / 'Server/iris-selected-phase4-start.json')['observer_slot']
    ticks = [r for r in rows(root / 'Server/delivery-flush.csv') if int(r['slot']) == slot]
    positions = {r['server_ms']: i for i, r in enumerate(ticks)}
    result = {}
    decoded = rows(observer / 'delivery-decode.csv')
    for phase in ('4', '5'):
        previous, gaps, times = {}, [], []
        for record in decoded:
            if record['phase'] != phase:
                continue
            tick, serial, actor = positions[record['server_ms']], int(record['serial']), record['actor_id']
            times.append(tick)
            if actor in previous and serial == previous[actor][0] + 1:
                gaps.append(tick - previous[actor][1])
            previous[actor] = (serial, tick)
        packets = Counter(int(ticks[i]['last_packet']) - int(ticks[i-1]['last_packet'])
                          for i in range(min(times)+1, max(times)+1))
        result[phase] = dict(consecutive=len(gaps), eight_or_more=sum(g >= 8 for g in gaps),
                             longest=max(gaps), packet_number_deltas=dict(packets))
    return result


def compare(root):
    if read_json(root / 'verification.json').get('passed') is not True:
        raise ValueError(f'{root}: failed benchmark')
    report = summarize(root, events=True)
    manifest = read_json(root / 'manifest.json')
    trial = manifest.get('poseOwnerTrial', 'Original')
    observer = root / 'Client1/Rendered'
    if trial == 'Body':
        # Archived Body trials also used a test mesh before adoption.
        topology = manifest.get('poseTopology', 'Modular')
        owners, _ = validate_pose_routes(observer / 'pose_routes.csv',
                                         require_production_mesh=topology != 'Modular', topology=topology)
    else:
        # Only the historical comparison reader accepts the old ten-part captures.
        if trial not in {'Original', 'Minimal', 'HeadLOD', 'Wardrobe', 'Cloak', 'Soft'}:
            raise ValueError(f'{root}: unknown recorded pose trial {trial!r}')
        topology = rows(observer / 'pose_routes.csv')
        owners = [r for r in topology if r['component'] == 'CharacterMesh0']
        if (len({r['actor'] for r in owners}) != 200 or len(owners) != 200 or
                any(r['hidden_in_game'] != '1' or
                    r['main_retarget_nodes'] != '0' or r['post_retarget_nodes'] != '0' or
                    not r['post_class'].endswith('ABP_Spellblade_Body_C') for r in owners)):
            raise ValueError(f'{root}: incorrect pose owners')
        if Counter(r['actor'] for r in topology if r['modular'] == '1') != {r['actor']: 10 for r in owners}:
            raise ValueError(f'{root}: incomplete modular roster')
    active = [r for r in rows(observer / 'frames.csv') if r['phase'] != '1']
    if not active or any(r['local_max_render_lod'] != '0' or r['local_body_lod'] != '0' or
                         r['local_secondary_policy_disabled'] != '0' for r in active):
        raise ValueError(f'{root}: local quality changed')
    if report['pose_freshness_all_samples']['fresh_remote_edges'] != {'takeoff':199, 'landing':199}:
        raise ValueError(f'{root}: missing fresh remote poses')
    full = report['phases']['jump_land']['event_scopes']['full']['metrics']
    if ((manifest.get('visibleLeaderPolicy') or manifest.get('visibleCadenceTrial')) and
            full.get('ProjectJVisibleCadenceDeferred', {}).get('total', 0) <= 0):
        raise ValueError(f'{root}: visible source cadence was not active during jump')
    phases = {k: report['phases'][k] for k in ('move_pivot', 'jump_land')}
    move, jump = phases['move_pivot'], phases['jump_land']
    attack = report['mixed_combat']
    client_log = (root/'Client1.log').read_text(encoding='utf-8-sig', errors='replace')
    server_log = (root/'Server.log').read_text(encoding='utf-8-sig', errors='replace')
    attackers = manifest.get('attackers', 200)
    simultaneous = [r for r in active if r['phase'] == '5' and int(r['montages']) == attackers]
    start, end = attack['first_frame'], attack['last_frame']
    # Observer order need not match server inputs. The evaluation timestamp
    # proves progress even if the sampled frame itself was not an update.
    poses = [r for r in rows(observer / 'pose_age.csv') if r['phase'] == '5'
             and start <= int(r['frame']) <= end and int(r['pose_age_frames']) >= 0]
    evaluated = {r['actor'] for r in poses if int(r['frame']) - int(r['pose_age_frames']) >= start}
    if len(evaluated) != 200:
        raise ValueError(f'{root}: only {len(evaluated)} actors evaluated during partial combat')
    overlap = [int(r['combat_overlap']) for r in simultaneous]
    if manifest.get('renderedCrowdWork') == 479 and (max(overlap) == 0 or max(overlap) >= attackers - 1):
        raise ValueError(f'{root}: requested early and late dispatch not both observed')
    def med(key):
        return statistics.median(int(r[key]) for r in active)
    return dict(
        attackers=attackers, evaluated_during_wave=len(evaluated),
        overlap_peak=max(overlap), client_warnings=client_log.count(': Warning:'),
        pose_ms=report['pose_freshness_all_samples']['by_state_and_tier'],
        run=root.name, trial=trial, iris_cap=manifest.get('irisPacketsPerFullSendRequested'),
        remote_population=manifest.get('renderedRemotePosePopulation'),
        hold_option=manifest.get('renderedHoldPose'),
        pose_holds_peak=max(int(r['remote_pose_holds']) for r in active),
        remote_visual_peak=max(int(r['remote_visual_pose_requests']) for r in active),
        authored_policy=manifest.get('visibleLeaderPolicy', False),
        visible_budget=manifest.get('bodyVisualBudgetTrial', False),
        visible_cadence=manifest.get('visibleCadenceTrial', False),
        late_visual=manifest.get('bodyLateTrial', False),
        allocator_throttle=manifest.get('budgetStateChangeThrottleInFrames') or 'default',
        source=sorted({r['asset'] for r in owners}), parts=med('modular_parts'),
        render_lods=[med(f'render_lod{i}_parts') for i in range(4 if 'render_lod3_parts' in active[0] else 3)],
        sources_at_lod0=med('body_lod0'), parked=med('cloth_execution_parked_parts'),
        cloth_creations=client_log.count('Recreating Clothing Actors'),
        server_material_warnings=server_log.count('LogMaterial: Warning:'),
        server_governor=server_log.count('LogProjectJServerGovernor: Warning:'),
        entry=report['connection_window'], move=move['frame_ms'], gpu=move['gpu_ms'],
        jump_windows={w: dict(**v['frame_ms'], max_ms=v['max_ms']) for w,v in jump['event_windows'].items()},
        jump_max_ms=[jump['event_windows'][w]['max_ms'] for w in ('launch', 'landing_window')],
        jump_full_evaluations=sum(r['phase']=='4' and int(r['locomotion_evaluated']) == 200 for r in active),
        air_totals={k: v['total'] for k, v in full.items() if 'ProjectJ' in k},
        fresh=report['pose_freshness_all_samples']['fresh_remote_edges'], mixed=attack,
        server=report['attack_server_window']['server_phase_frame_ms'],
        age_over_250=[report['remote_receipts'][k] for k in ('actors_over_250ms','attack_actors_over_250ms')],
        intervals={k: v['consecutive_over250'] for k, v in report['local_delivery_timing'].items()},
        delivery=delivery(root, observer))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runs', nargs='+', type=Path)
    print(json.dumps([compare(d) for d in parser.parse_args().runs], indent=2))
