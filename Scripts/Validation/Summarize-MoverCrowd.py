"""Summarize validated real-RHI Mover crowd runs; frame time is never a sum of CPU scopes."""
import argparse
import csv
import hashlib
import io
import json
import math
from pathlib import Path
import re
import statistics


def stats(values):
    values = sorted(values)
    if not values or any(not math.isfinite(x) for x in values):
        raise ValueError('Missing or non-finite measured samples')
    return dict(samples=len(values), mean=statistics.mean(values), p50=statistics.median(values),
                minimum=values[0], maximum=values[-1],
                p95=values[math.ceil(.95*len(values))-1], p99=values[math.ceil(.99*len(values))-1])


JUMP_WINDOWS = {'full': (0, math.inf), 'launch': (0, .75), 'landing_window': (1, 1.75)}


def jump_frame_costs(group, captures):
    """Keep the full jump and two event windows separate from steady locomotion."""
    windows = JUMP_WINDOWS
    result = {}
    # Preserve holes. A captured frame between two spikes breaks their streak.
    timed = [(i, float(r['phase_game_s']), r) for i, r in enumerate(group) if i not in captures]
    if any(not math.isfinite(t) or t < 0 for _, t, _ in timed):
        raise ValueError('Invalid jump phase time')
    for name, (start, end) in windows.items():
        selected = [(i, r) for i, t, r in timed if start <= t < end]
        if not selected:
            result[name] = None
            continue
        deltas = []
        longest = streak = over = 0
        duration = longest_ms = excess = 0.
        previous = -2
        calls = intervals = 0
        trajectory_ms = peak = 0.
        for i, row in selected:
            dt = float(row['frame_delta_ms'])
            if dt < 0 or not math.isfinite(dt):
                raise ValueError('Invalid jump frame time')
            deltas.append(dt)
            if i != previous + 1 or dt <= 1000 / 30:
                streak, duration = 0, 0.
            if dt > 1000 / 30:
                over += 1
                excess += dt - 1000 / 30
                streak += 1
                duration += dt
                longest = max(longest, streak)
                longest_ms = max(longest_ms, duration)
            previous = i
            if 'trajectory_interval_end_frame' not in row or row.get('trajectory_metrics_enabled') == '0':
                continue
            # The first observation may cover several engine frames. Keep its
            # frame time, but never charge a multi-frame counter as one tick.
            if int(row['trajectory_interval_end_frame']) - int(row['trajectory_interval_start_frame']) != 1:
                continue
            n = int(row['trajectory_gt_calls_interval']) - int(row['trajectory_local_calls_interval'])
            ms = float(row['trajectory_gt_ms_interval']) - float(row['trajectory_local_ms_interval'])
            if n < 0 or not math.isfinite(ms) or ms < 0:
                raise ValueError('Invalid remote jump trajectory delta')
            intervals += 1
            calls += n
            trajectory_ms += ms
            peak = max(peak, ms)
        result[name] = dict(frame_ms=stats(deltas), max_ms=max(deltas), over_30fps=over, excess_ms=excess,
                            longest_streak=longest, longest_streak_ms=longest_ms,
                            remote_trajectory=dict(intervals=intervals, calls=calls, peak_ms=peak,
                                                   us_per_call=1000*trajectory_ms/calls if calls else None)
                            if intervals else None)
    return result


def pose_freshness(path, count, frames=(), *, require_air_edges=False):
    takeoff = {}
    landed = set()
    # Match actual wall sampling times by engine frame. A frame outside the
    # recording has no known age in ms; never substitute a target FPS.
    clocks = {}
    last_key, last_time = -1, -1.
    for item in frames:
        if 'trajectory_interval_end_frame' not in item:
            break
        key, time = int(item['trajectory_interval_end_frame']), float(item['elapsed_s'])
        if key <= last_key or not math.isfinite(time) or time < last_time:
            raise ValueError(f'Invalid frame clock in {path.parent} at {key}')
        clocks[key] = (time, int(item['phase']), int(item['montages']))
        last_key, last_time = key, time
    # A single stalled actor can disappear entirely from the overall p99.
    # Include transitions and capture frames, which are relevant to starvation.
    by_tier = {}
    by_state = {}
    coverage = set()
    with path.open(encoding='utf-8-sig', newline='') as stream:
        for row in csv.DictReader(stream):
            phase, actor, frame, tier, age = (int(row[key]) for key in
                ('phase', 'actor', 'frame', 'observer_distance_tier', 'pose_age_frames'))
            if not (2 <= phase <= 6 and 0 <= actor < count and frame >= 0 and -1 <= tier <= 3 and -1 <= age <= frame):
                raise ValueError(f'Invalid pose sample in {path} at frame {frame}')
            coverage.add((phase, actor))
            # The scripted network wave has one takeoff and one landing per proxy.
            # Actor zero is the observer. Check completion, not just dispatch.
            if require_air_edges and phase == 4 and actor:
                mode = row.get('physical_air')
                change_age = row.get('physical_mode_edge_age_frames', '')
                if (not change_age.isdecimal() or mode not in ('0', '1') or
                        mode != row.get('evaluated_air') or age < 0):
                    raise ValueError(f'Invalid air pose for actor {actor} at frame {frame}')
                if int(change_age) == 0:
                    if age:
                        raise ValueError(f'Stale first air pose for actor {actor} at frame {frame}')
                    if mode == '1' and actor not in takeoff:
                        takeoff[actor] = frame
                    elif mode == '0' and takeoff.get(actor, frame) < frame and actor not in landed:
                        landed.add(actor)
                    else:
                        raise ValueError(f'Unexpected air edge for actor {actor} at frame {frame}')
            bucket = by_tier.setdefault(tier, dict(ages=[], unevaluated=0, worst=None))
            clock = clocks.get(frame)
            if clocks and (not clock or clock[1] != phase):
                raise ValueError(f'Unmatched pose sample in {path} at frame {frame}')
            if clock:
                state = f'phase_{phase}' if phase != 5 else ('attack_playing' if clock[2] else 'attack_idle')
                group = by_state.setdefault(state, {}).setdefault(tier, dict(
                    age_ms=[], missing_origin=0, unevaluated=0, air_mismatches=0, worst=None))
            if age == -1:
                bucket['unevaluated'] += 1
                if clock:
                    group['unevaluated'] += 1
                continue
            if clock:
                group['air_mismatches'] += int(row['physical_air']) != int(row['evaluated_air'])
                origin = clocks.get(frame-age)
                if origin:
                    duration = round(1000*(clock[0]-origin[0]), 3)
                    group['age_ms'].append(duration)
                    if not group['worst'] or duration > group['worst']['age_ms']:
                        group['worst'] = dict(age_ms=duration, actor=actor, frame=frame, age_frames=age)
                else:
                    group['missing_origin'] += 1
            bucket['ages'].append(age)
            if not bucket['worst'] or age > bucket['worst']['age_frames']:
                bucket['worst'] = dict(age_frames=age, actor=actor, frame=frame, phase=phase)
    if len(coverage) != count * 5:
        raise ValueError(f'Missing actor or phase in {path}')
    for bucket in by_tier.values():
        ages = bucket.pop('ages')
        bucket['age_frames'] = stats(ages) if ages else None
    for state in by_state.values():
        for group in state.values():
            group['age_ms'] = stats(group['age_ms']) if group['age_ms'] else None
    result = dict(by_observer_distance_tier=by_tier, by_state_and_tier=by_state,
                  sha256=hashlib.sha256(path.read_bytes()).hexdigest())
    if require_air_edges:
        if len(landed) != count-1:
            raise ValueError(f'Missing remote air edges in {path}')
        result['fresh_remote_edges'] = dict(takeoff=len(takeoff), landing=len(landed))
    return result


def cloth_schedule(path, frames, count):
    """Match each recorded delta to its preceding complete game tick in an Insights GT export."""
    tick = 'FEngineLoop::Tick'
    launch = 'FSkeletalMeshComponentClothTickFunction_ExecuteTick'
    finish = 'STAT_EndParallelClothTask'
    wait = 'WaitUntilTasksComplete'
    flush = 'UWorld_SendAllEndOfFrameUpdates'
    ticks, events = [], []
    with path.open(encoding='utf-8-sig', newline='') as stream:
        for event in csv.DictReader(stream):
            name = event['TimerName']
            if name not in (tick, launch, finish, wait, flush):
                continue
            a, b = float(event['StartTime']), float(event['EndTime'])
            if not (math.isfinite(a) and math.isfinite(b) and 0 <= a <= b):
                raise ValueError(f'Invalid GT timing in {path}')
            if name == tick:
                ticks.append((a, b))
            else:
                events.append((a, b, name, int(event['Depth'])))
    ticks.sort()
    if len(ticks) != len(frames)+1:
        raise ValueError('Expected one complete tick per sample and the final exit tick')
    events.sort()
    results, errors = [], []
    cursor = 0
    # Require active neighbors on each side. This excludes the dispatch, readback
    # and blend-out edges where game ticks and reported deltas may straddle phases.
    captures = {i+j for i, r in enumerate(frames) if int(r['capture_requested']) for j in range(3)}
    def active(i):
        row = frames[i]
        return (i not in captures and int(row['phase']) == 5 and int(row['montages']) == count
                and int(row['rendered_actors']) == count)
    for i, row in enumerate(frames):
        start, end = ticks[i]
        delta = (ticks[i+1][0]-start)*1000
        error = abs(float(row['frame_delta_ms'])-delta)
        if not math.isfinite(error) or error > .5 or end > ticks[i+1][0] or start >= end:
            raise ValueError(f'Unmatched tick at frame {i}')
        errors.append(error)
        if i < 2 or not all(active(j) for j in range(i-2, i+1)):
            continue
        scopes = {key: [] for key in (launch, finish, wait, flush)}
        while cursor < len(events) and events[cursor][0] < end:
            a, b, name, depth = events[cursor]
            cursor += 1
            if a >= start:
                if b > end:
                    raise ValueError('GT event extends past end of tick')
                scopes[name].append((a, b, depth))
        if any(len(scopes[n]) != 1 for n in (launch, finish, flush)):
            raise ValueError('Requires one native cloth dispatch, end task and world flush per active tick')
        a, b, _ = scopes[launch][0]
        c, d, parent = scopes[finish][0]
        e, f, _ = scopes[flush][0]
        if not b <= c <= d <= e:
            raise ValueError('Unexpected native cloth schedule')
        # A wait may be absent when a task finishes early. Ignore unrelated waits.
        # Count only outermost task waits inside this cloth completion.
        elapsed, last = 0., c
        for x, y, level in scopes[wait]:
            if c <= x and y <= d and level > parent:
                elapsed += max(0., y-max(x, last))
                last = max(last, y)
        results.append(dict(tick=end-start, dispatch_offset=a-start, completion_offset=c-start,
                            completion_duration=d-c, nested_wait=elapsed, world_flush=f-e))
    if not results:
        raise ValueError('No complete simultaneous cloth ticks')
    return dict(samples=len(results), delta_error_ms=stats(errors),
                milliseconds={key: stats([r[key]*1000 for r in results]) for key in results[0]},
                sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def observer_events(root, rows, passed, expected_attackers=200):
    """Keep failure evidence outside the successful frame-time distribution."""
    attack = [r for r in rows if r['phase'] == '5']
    if not attack:
        raise ValueError('No attack phase for observer diagnosis')
    times = [float(r['phase_game_s']) for r in attack]
    if (not all(math.isfinite(t) and t >= 0 for t in times)
            or any(b < a for a, b in zip(times, times[1:]))):
        raise ValueError('Invalid attack phase clock')
    counts = [int(r['montages']) for r in attack]
    if any(c < 0 or c > 200 for c in counts):
        raise ValueError('Invalid attack population')
    # Older builds do not report this signal. An absent column is not zero.
    air = None
    if 'non_grounded_attack_montages' in attack[0]:
        air = [int(r['non_grounded_attack_montages']) for r in attack]
        if any(n < 0 or n > c for c, n in zip(counts, air)):
            raise ValueError('Invalid airborne population')
    log = root / 'Client1.log'
    compiles, first = [], None
    compile_re = re.compile(r'LogNiagara: Compiling System NiagaraSystem (\S+) took ([\d.]+) sec \(time since issued\)')
    airborne_re = re.compile(r'PROJECT_J_FIRST_AIRBORNE_ATTACK actor=(\d+) role=(\d+) phase_s=([\d.]+) '
                             r'mode=(\w+) frame=(-?\d+) sim_ms=([-\d.]+) z=([-\d.]+) vz=([-\d.]+)')
    with log.open(encoding='utf-8-sig', errors='replace') as stream:
        for line in stream:
            if match := compile_re.search(line):
                compiles.append(dict(system=match[1], since_issued_ms=round(float(match[2])*1000, 3),
                                     log_stamp=line.split('LogNiagara:', 1)[0].strip()))
            if match := airborne_re.search(line):
                if first is not None:
                    raise ValueError('Duplicate first airborne marker')
                first = dict(actor=int(match[1]), role=int(match[2]), phase_s=float(match[3]), mode=match[4],
                             sim_frame=int(match[5]), sim_ms=float(match[6]), z_cm=float(match[7]),
                             vz_cm_s=float(match[8]), log_stamp=line.split('LogTemp:', 1)[0].strip())
    i = next((i for i, n in enumerate(air or []) if n), None)
    if first is not None and (i is None or abs(first['phase_s']-times[i]) > .00001
                              or first['actor'] >= 200 or first['role'] not in (1, 2)):
        raise ValueError('Airborne marker disagrees with observer frames')
    return dict(run=root.name, diagnostic_only=True, original_passed=passed,
                attack_peak=max(counts), first_full_s=next((t for t,c in zip(times,counts) if c == expected_attackers), None),
                airborne_frames=None if air is None else sum(n > 0 for n in air),
                first_airborne_s=None if i is None else times[i], first_airborne=first,
                niagara_compile_log=compiles)


def remote_receipts(path, roster, *, max_remote_age_ms=None, attackers=200):
    """One bounded aggregate per SP, with equal actor weighting and no RTT claims."""
    with roster.open(encoding='utf-8-sig', newline='') as f:
        roles = list(csv.DictReader(f))
    expected = {int(r['actor_id']) for r in roles if r['role'] == '1' and r['local'] == '0'}
    if (len(roles) != 200 or len({int(r['actor_id']) for r in roles}) != 200 or
            sum(r['role'] == '2' and r['local'] == '1' and int(r['actor_id']) > 0 for r in roles) != 1):
        raise ValueError('Invalid observer roster')
    with path.open(encoding='utf-8-sig', newline='') as f:
        entries = list(csv.DictReader(f))
    if len(entries) != 199 or len(expected) != 199 or min(expected) <= 0 or {
            int(r['actor_id']) for r in entries} != expected:
        raise ValueError('Incomplete or duplicate remote receipt cohort')
    ages, gaps, starts = [], [], []
    stale = pending = skipped = unobserved = 0
    for r in entries:
        n, observed, distinct, coalesced, over, ended = (int(r[k]) for k in
            ('total', 'observed', 'distinct', 'coalesced', 'over250', 'ended_stale'))
        age, gap, onset = (float(r[k]) for k in ('max_age_ms', 'max_gap_ms', 'first_montage_s'))
        if (r['stable'] != '1' or r['role'] != '1' or not 2 <= distinct <= observed <= n
                or not 0 <= over <= observed or ended not in (0,1) or ended > over or coalesced < 0
                or (age > 250.000001 and not over) or (age < 250. and over)
                or not all(math.isfinite(x) and x >= 0 for x in (age, gap))
                or not math.isfinite(onset) or (onset < 0 and onset != -1)):
            raise ValueError('Invalid remote receipt evidence')
        ages.append(age)
        gaps.append(gap)
        if onset >= 0:
            starts.append(onset * 1000)
        stale += over > 0
        pending += ended
        skipped += coalesced
        unobserved += n - observed
    if type(attackers) is not int or not 2 <= attackers <= 200 or len(starts) != attackers - 1:
        raise ValueError('Expected one local and the requested number of remote attackers')
    result = dict(actors=199, remote_attackers=len(starts), actor_max_age_ms=stats(ages), actor_max_gap_ms=stats(gaps),
                actors_over_250ms=stale, actors_stale_at_end=pending, pre_receipt_samples=unobserved,
                coalesced_serials=skipped, first_montage_ms=stats(starts), onset_spread_ms=max(starts)-min(starts))
    combat = ('attack_samples', 'attack_changes', 'onset_age_ms', 'attack_max_age_ms')
    if any(k in entries[0] for k in combat):
        onset_age, max_age, changes, samples = [], [], [], []
        for r in entries:
            if any(not r.get(k) for k in combat):
                raise ValueError('Incomplete combat receipt')
            n, changed = int(r['attack_samples']), int(r['attack_changes'])
            first, peak = float(r['onset_age_ms']), float(r['attack_max_age_ms'])
            if float(r['first_montage_s']) == -1:
                if (n, changed, first, peak) != (0, 0, -1., 0.):
                    raise ValueError('Combat receipt for a non-attacker')
                continue
            if not (0 <= changed < n and 0 <= first <= peak and math.isfinite(peak)):
                raise ValueError('Invalid combat receipt')
            onset_age.append(first)
            max_age.append(peak)
            samples.append(n)
            changes.append(changed)
        result.update(attack_onset_age_ms=stats(onset_age), attack_max_age_ms=stats(max_age),
                      attack_actors_over_ms={str(k): sum(t > k for t in max_age) for k in (200, 225, 240, 250)},
                      attack_samples=stats(samples), attack_decode_changes=stats(changes),
                      # Distinguish late onset from peaks observed later. A
                      # sampled maximum depends on observer frame cadence.
                      attack_onset_over_250ms=sum(t > 250 for t in onset_age),
                      attack_actors_over_250ms=sum(t > 250 for t in max_age),
                      attack_actors_over_250ms_plus_60hz_frame=sum(t > 250 + 1000 / 60 for t in max_age),
                      attack_actors_over_250ms_plus_30hz_frame=sum(t > 250 + 1000 / 30 for t in max_age),
                      attack_actors_over_300ms=sum(t > 300 for t in max_age))
    if max_remote_age_ms is not None:
        if 'attack_samples' not in result:
            raise ValueError('Remote age check requires combat receipts')
        # Check each remote independently. One stalled actor can be invisible in p99.
        # At 250 ms use the unrounded jump counter emitted by the observer.
        jumped = stale if max_remote_age_ms == 250 else sum(t > max_remote_age_ms for t in ages)
        attacked = sum(t > max_remote_age_ms for t in max_age)
        result['remote_age_check'] = dict(limit_ms=max_remote_age_ms,
            jump_peak_ms=max(ages), jump_actors_over_limit=jumped,
            attack_peak_ms=max(max_age), attack_actors_over_limit=attacked,
            passed=not (jumped or attacked))
    return result


def aligned_csv(path, window, *, before=False):
    """Require a unique contiguous sequence, even for the first observation."""
    from collections import deque
    with path.open(encoding='utf-8-sig', newline='') as stream:
        # UE appends columns while recording. The final header precedes the metadata row.
        tail = deque(csv.reader(stream), maxlen=2)
    if len(tail) != 2 or tail[0].count('GameThreadTime') != 1 or tail[0].count('FrameTime') != 1:
        raise ValueError('Missing final UE CSV header')
    header = tail[0]
    gt, dt = (header.index(k) for k in ('GameThreadTime', 'FrameTime'))
    prefix = []
    target = [(float(r['gt_ms']), float(r['frame_delta_ms'])) for r in window]
    if len(target) < 3:
        raise ValueError('Insufficient frames for client CSV alignment')
    def same(row, expected):
        return (len(row) > max(gt, dt) and abs(float(row[gt]) - expected[0]) <= .0002
                and abs(float(row[dt]) - expected[1]) <= .25)
    match = None
    recent = deque(maxlen=len(target))
    with path.open(encoding='utf-8-sig', newline='') as stream:
        reader = csv.reader(stream)
        next(reader)
        for row in reader:
            if row == header or (row and row[0] == '[Metadata]'):
                break
            if before and match is None and len(recent) == len(target):
                previous = recent[0]
                prefix.append((float(previous[dt]), float(previous[gt]), previous[0]))
            recent.append(row)
            if len(recent) != len(target) or not all(same(r, pair) for r, pair in zip(recent, target)):
                continue
            if match is not None:
                raise ValueError('Ambiguous client CSV alignment')
            match = list(recent)
    if not match:
        raise ValueError('Client CSV does not match the observer sequence')
    return header, match, prefix


def connection_window(path, rows):
    """Before the observer, the first profiler sample includes startup outside the world."""
    _, _, prefix = aligned_csv(path, rows[:8], before=True)
    if len(prefix) <= 1:
        return None
    samples = prefix[1:]
    if any(not math.isfinite(x) or x < 0 for row in prefix for x in row[:2]):
        raise ValueError('Invalid connection timings')
    def events(name):
        return [i for i, row in enumerate(prefix) if any(x.partition('##')[0] == name for x in row[2].split(';'))]
    return dict(samples=len(samples), max_frame_ms=max(r[0] for r in samples), max_gt_ms=max(r[1] for r in samples),
                startup_sample_frame_ms=prefix[0][0], startup_sample_gt_ms=prefix[0][1],
                excess_ms=sum(max(0., r[0]-1000/30) for r in samples),
                requests=events('ProjectJ_SharedPlayerRequest'), ready=events('ProjectJ_SharedPlayerReady'),
                unavailable=events('ProjectJ_SharedPlayerUnavailable'))


def mixer_peak_samples(header, rows):
    """UE issues Set counters on multiple threads. Do not sum or pick an arbitrary column."""
    indices = [i for i, name in enumerate(header) if name == 'Audio/NumActiveSources']
    if not indices:
        raise ValueError('Missing active source counters')
    peaks = []
    for row in rows:
        if any(i >= len(row) or not row[i].isascii() or not row[i].isdigit() for i in indices):
            raise ValueError('Missing or invalid active source sample')
        peaks.append(max(int(row[i]) for i in indices))
    return peaks


def client_csv_samples(path, group, measured, fields):
    eligible = {id(row) for row in measured}
    indices = [i for i, row in enumerate(group) if id(row) in eligible]
    first, last = indices[0], indices[-1]
    # Include adjacent frames for an unambiguous join even for short overlaps.
    start = max(0, first - 2)
    window = group[start:last + 1]
    header, matched, _ = aligned_csv(path, window)
    columns = {k: header.index(k) for k in fields if header.count(k) == 1}
    if not columns:
        raise ValueError('CSV lacks client timing scopes')
    match = [matched[i - start] for i in indices]
    samples = {k: [float(row[n]) for row in match] for k, n in columns.items()
               if all(n < len(row) and row[n] != '' for row in match)}
    if 'Audio/PeakSourceSample' in fields and 'Audio/NumActiveSources' in header:
        samples['Audio/PeakSourceSample'] = mixer_peak_samples(header, match)
    return samples


def attack_cpu_scopes(path, group, measured):
    fields = ('Exclusive/GameThread/Animation', 'Exclusive/GameThread/EndOfFrameUpdates',
              'Exclusive/GameThread/WorldTickMisc', 'Exclusive/GameThread/NetworkIncoming',
              'Exclusive/GameThread/ProjectJRenderedCrowdObserver', 'Animation/GameThread/NativeUpdate',
              'Animation/AllWorkers/Cloth', 'Animation/AllWorkers/RigidBodyEval',
              'GameThread/ProjectJLeaderTickPose', 'GameThread/ProjectJLeaderRefresh', 'GameThread/ProjectJLeaderCompletion',
              'AnimationParallelEvaluation/TotalTaskTime', 'AnimationParallelEvaluation/MaxTaskTime')
    return {key: stats(values) for key, values in client_csv_samples(path, group, measured, fields).items()}


def peak_neighborhood(group, indices, captures, columns):
    """Frame delta spans a boundary. Keep adjacent work visible without assigning it to the peak."""
    peak = max(indices, key=lambda i: float(group[i]['frame_delta_ms']))
    frame = int(group[peak]['trajectory_interval_end_frame'])
    samples = []
    for i in range(max(0, peak - 1), min(peak + 2, len(group))):
        row = group[i]
        current = int(row['trajectory_interval_end_frame'])
        if i in captures or current - frame != i - peak:
            continue
        timing = {k: float(row[k]) for k in ('frame_delta_ms', 'gt_ms', 'render_ms', 'rhi_ms', 'gpu_ms')}
        scopes = {key: values[i] for key, values in columns.items()}
        if any(not math.isfinite(v) or v < 0 for v in (*timing.values(), *scopes.values())):
            raise ValueError('Invalid peak neighborhood sample')
        samples.append(dict(frame=current, offset=i-peak, in_window=i in indices,
                            montages=int(row['montages']), **timing, scopes=scopes))
    return samples


def event_scopes(path, group, captures, phase, *, include_peaks=False):
    """Attribute waits to their enclosing group. This does not identify the blocking task."""
    fields = ('Exclusive/GameThread/AsyncLoading', 'Animation/AllWorkers/Cloth',
              'AnimationParallelEvaluation/TotalTaskTime', 'Animation/AllWorkers/RigidBodyEval',
              'GameThread/ProjectJLeaderTickPose', 'ProjectJAirUpdateOnly', 'ProjectJAirRecovery',
              'ProjectJSecondCombatClock', 'ProjectJFallWorker', 'ProjectJFallGT',
              'ProjectJAirEntry', 'ProjectJAirReselectAttempt', 'ProjectJAirReselectBlend', 'ProjectJAirCompleted', 'ProjectJVisibleCadenceDeferred',
              *(f'Exclusive/GameThread/EventWait/{k}' for k in
                ('PrePhysics', 'StartPhysics', 'EndPhysics', 'PostPhysics', 'Cloth')))
    # Include capture holes in alignment, exclude them from the statistics.
    if include_peaks:
        fields += ('Exclusive/GameThread/Animation', 'Exclusive/GameThread/EventWait',
                   'Exclusive/GameThread/NetworkIncoming', 'Exclusive/GameThread/EndOfFrameUpdates',
                   'Exclusive/RenderThread/EventWait', 'GameThread/ProjectJLeaderCompletion',
                   'AnimationParallelEvaluation/NumberOfTasks', 'AnimationParallelEvaluation/MaxTaskTime',
                   'PSO/PSOMisses', 'GC/Count')
    columns = client_csv_samples(path, group, group, fields)
    windows = JUMP_WINDOWS if phase == 4 else {'full': (0, math.inf), 'entry': (0, .55)}
    result = {}
    times = [float(row['phase_game_s']) for row in group]
    if not columns or any(not math.isfinite(t) or t < 0 for t in times):
        raise ValueError('Missing event scope evidence')
    selections = {name: [i for i, t in enumerate(times) if i not in captures and start <= t < end]
                  for name, (start, end) in windows.items()}
    if include_peaks and phase == 5:
        # Even an excluded screenshot can be the final active montage.
        last = max((i for i, r in enumerate(group) if int(r['montages'])), default=None)
        selections['after_last_montage'] = [] if last is None else [i for i in selections['full'] if i > last]
    for name, indices in selections.items():
        if not indices:
            result[name] = None
            continue
        def describe(values):
            samples = [float(values[i]) for i in indices]
            if any(not math.isfinite(v) or v < 0 for v in samples):
                raise ValueError('Invalid event scope')
            return dict(peak=max(samples), total=sum(samples))
        # Each total is for a single scope over time. Nested and parallel
        # durations cannot be added to each other to estimate wall time.
        metrics = {key: describe(values) for key, values in columns.items()}
        metrics['frame_ms'] = describe([r['frame_delta_ms'] for r in group])
        metrics['locomotion_evaluated'] = describe([r['locomotion_evaluated'] for r in group])
        result[name] = dict(samples=len(indices), metrics=metrics)
        if include_peaks:
            result[name]['peak_context'] = peak_neighborhood(group, indices, captures, columns)
    return result


def screen_policy(root, manifest):
    requested = manifest.get('renderedScreenBudgetRequested', -1)
    if type(requested) is not int or requested not in (-1, 0, 1):
        raise ValueError('Invalid remote screen policy request')
    if requested == -1:
        return None  # Older captures and runs with no explicit override.
    if manifest.get('renderedGroundCombat') is not True or manifest.get('renderedClientCSV') is not True:
        raise ValueError('A screen comparison requires a profiled ground attack')
    log = root/'Client1.log'
    if not log.is_file():
        raise ValueError('Missing observer screen policy log')
    # An echoed command line is not proof that the observer applied it.
    marker = re.compile(r'^(?:\[[^\]]*\]){2}ProjectJ\.AnimationBudget\.RemoteScreenBudget\s*=\s*"(-?\d+)"\s+LastSetBy:\s*(\w+)\s*$')
    with log.open(encoding='utf-8-sig', errors='replace') as stream:
        observed = {m.groups() for line in stream if 'RemoteScreenBudget' in line and (m := marker.match(line))}
    if observed != {(str(requested), 'Console')}:
        raise ValueError('Missing or conflicting observer screen policy evidence')
    return requested


def frame_distribution(rows):
    """Keep omitted frames as holes, including any loss of simultaneous visibility."""
    result = {key: stats(float(r[key]) for r in rows)
              for key in ('frame_delta_ms', 'gt_ms', 'render_ms', 'rhi_ms', 'gpu_ms')}
    for hz in (60, 30):
        count = longest = streak = 0
        previous = None
        for row in rows:
            frame = int(row['trajectory_interval_end_frame'])
            if previous is not None and frame <= previous:
                raise ValueError('Out-of-order frame sample')
            if previous is None or frame != previous + 1:
                streak = 0
            previous = frame
            over = float(row['frame_delta_ms']) > 1000 / hz
            streak = streak + 1 if over else 0
            count += over
            longest = max(streak, longest)
        result[f'over_{hz}hz'] = dict(count=count, fraction=count / len(rows), longest=longest)
    return result


def mixed_profile(path, attack, selected):
    """Join by the complete phase. Never treat a range between two matches as all mixed."""
    fields = ('AnimationParallelEvaluation/NumberOfTasks', 'AnimationParallelEvaluation/MaxTaskTime',
              'Animation/AllWorkers/WorkerThreadTickTime', 'Animation/GameThread/NativeUpdate',
              'Exclusive/GameThread/Animation', 'GameThread/ProjectJLeaderTickPose',
              'GameThread/ProjectJLeaderCompletion', 'GameThread/ProjectJLeaderRefresh',
              'Exclusive/GameThread/NetworkIncoming', 'Exclusive/GameThread/Physics',
              'Exclusive/GameThread/EventWait', 'Exclusive/GameThread/ProjectJRenderedCrowdObserver', 'Exclusive/RenderThread/EventWait',
              'RenderThreadIdle/Total', 'RenderThreadIdle/CriticalPath', 'RHI/DrawCalls',
              'Exclusive/RenderThread/EventWait/Visibility', 'RenderThreadIdle/GPUQuery',
              'Exclusive/RenderThread/InitViews_Scene', 'RHIThreadTime',
              'PhysicalUsedMB', 'GPUMem/LocalUsedMB', 'PSO/PSOMisses', 'PSO/PSOComputeMisses',
              'Audio/PeakSourceSample',
              'GameThread/ProjectJModularBounds', 'ProjectJBoundsNativeFirst', 'ProjectJDenseEvaluationPriority',
              'ProjectJPoseQueries', 'ProjectJPoseQueryMs',
              'Animation/AllWorkers/Cloth', 'Exclusive/GameThread/Effects', 'Exclusive/GameThread/UI',
              'Exclusive/GameThread/GarbageCollection', 'Exclusive/GameThread/RenderAssetStreaming',
              'Exclusive/GameThread/WorldTickMisc', 'Exclusive/GameThread/WorldPreActorTick',
              'Exclusive/GameThread/TickActors', 'Exclusive/GameThread/EndOfFrameUpdates',
              'ProjectJOwnerCompletion', 'ProjectJProxyCompletion', 'ProjectJNPCCompletion',
              'ProjectJOtherCompletion', 'ProjectJProxyPostProcessEnabled',
              *(f'Exclusive/GameThread/EventWait/{k}' for k in
                ('PrePhysics', 'StartPhysics', 'EndPhysics', 'PostPhysics', 'Cloth', 'EndOfFrameUpdates')))
    columns = client_csv_samples(path, attack, attack, fields)
    if not all(k in columns for k in fields[:7]):
        raise ValueError('Missing or ambiguous mixed animation scopes')
    picked = {id(row) for row in selected}
    indices = [i for i, row in enumerate(attack) if id(row) in picked]
    peak = max(range(len(attack)), key=lambda i: float(attack[i]['frame_delta_ms']))
    last = max(i for i, r in enumerate(attack) if int(r['montages']))
    recovery = attack[last + 1:]
    return dict(scopes={key: stats(values[i] for i in indices) for key, values in columns.items()},
                peak_attack_frame=dict(frame=int(attack[peak]['trajectory_interval_end_frame']),
                                       montages=int(attack[peak]['montages']), mixed=peak in indices,
                                       scopes={k: v[peak] for k, v in columns.items()}),
                peak_context=[dict(frame=int(attack[i]['trajectory_interval_end_frame']),
                                   frame_ms=float(attack[i]['frame_delta_ms']), rt_ms=float(attack[i]['render_ms']),
                                   scopes={k: v[i] for k, v in columns.items()})
                              for i in range(max(0, peak - 1), min(len(attack), peak + 2))],
                full_attack=frame_distribution(attack), mixed=frame_distribution(selected),
                after_last_montage=frame_distribution(recovery) if recovery else None)


def mixed_network_combat(frames_root, frames, attackers=200, *, profile=None):
    """Match simultaneous work on the observer's engine frame, including onset."""
    def read(name):
        with (frames_root/name).open(encoding='utf-8-sig', newline='') as stream:
            return list(csv.DictReader(stream))
    fx = [r for r in read('fx-resource.csv') if r['phase'] == '5']
    view = read('mixed-view.csv')
    attack = [r for r in frames if r['phase'] == '5']
    selected = []
    previous = -1
    for row, camera, effects in zip(attack, view, fx, strict=True):
        frame = int(camera['frame'])
        if (frame <= previous or any(int(i) != frame for i in (effects['frame'], effects['observed_frame'],
                row['trajectory_interval_end_frame'])) or camera['phase_game_s'] != row['phase_game_s']
                or effects['view_match'] != '1' or row['capture_requested'] != '0'):
            raise ValueError('Unmatched mixed network frame or camera')
        previous = frame
        if (camera['players'] == row['rendered_actors'] == '200' and row['montages'] == effects['player_montages'] == str(attackers)
                and camera['npcs'] == effects['npc_montages'] == '32'
                and effects['leases'] == effects['components'] == effects['distinct'] == '132'
                and int(effects['active']) >= 128):
            selected.append(row)
    if not selected:
        raise ValueError('No simultaneous visible 200-player, 32-NPC and 128-active-FX frames')
    result = dict(frames=len(selected), frame_ids=[int(r['trajectory_interval_end_frame']) for r in selected],
                frame_ms=stats(float(r['frame_delta_ms']) for r in selected),
                gt_ms=stats(float(r['gt_ms']) for r in selected), gpu_ms=stats(float(r['gpu_ms']) for r in selected),
                over_30fps=sum(float(r['frame_delta_ms']) > 1000/30 for r in selected),
                first_frame=int(selected[0]['trajectory_interval_end_frame']),
                last_frame=int(selected[-1]['trajectory_interval_end_frame']))
    if profile:
        result['profile'] = mixed_profile(profile, attack, selected)
        # Count actual work on the same simultaneous frames, not just CVar requests.
        result['work'] = {
            key: stats(int(row[key]) for row in selected)
            for key in ('remote_interpolation_requests', 'locomotion_evaluated', 'remote_pose_holds',
                        'compact_candidates', 'compact_slots', 'compact_forecasts', 'compact_audits',
                        'compact_mismatches', 'compact_local', 'trajectory_gt_calls_interval',
                        'nanite_parts', 'direct_bodies', 'cloth_simulations')
            if key in selected[0]
        }
    return result


def summarize(root, *, schedule=False, diagnose_observer=False, events=False):
    manifest = json.loads((root/'manifest.json').read_text(encoding='utf-8-sig'))
    verification = json.loads((root/'verification.json').read_text(encoding='utf-8-sig'))
    network = manifest.get('renderedCrowd') is True
    if network:
        check = verification.get('renderedValidation') or {}
        observer_fps = manifest.get('renderedObserverFPS', 0)
        if (type(observer_fps) is not int or observer_fps not in (0, 30, 60) or
                check.get('observerFPS', 0) != observer_fps):
            raise ValueError('Observer frame cap disagrees with run verification')
        if (schedule or (not diagnose_observer and (verification.get('passed') is not True or check.get('passed') is not True))
                or check.get('actors') != 200 or check.get('connections') != 2
                or verification.get('serverNetworkMode') != 'DedicatedServer'
                or not all(verification.get(k) is True for k in ('serverModeVerified', 'runtimeBinaryUnchanged'))
                or not all(check.get(k) is True for k in ('sourceUnchanged', 'assetsUnchanged'))
                or manifest.get('clientCount') != 2 or manifest.get('renderedPopulation') != 200):
            raise ValueError('Requires a verified 2-socket dedicated-server observer run')
        frames_root = root / 'Client1' / 'Rendered'
        count = 200
    else:
        if diagnose_observer:
            raise ValueError('Diagnosis requires a dedicated-server observer')
        frames_root = root
        count = manifest['actors']
    if events and (not network or manifest.get('renderedClientCSV') is not True):
        raise ValueError('Event scopes require a network client CSV')
    ground = manifest.get('renderedGroundCombat' if network else 'groundCombat', False)
    if not network and (not verification['success'] or not manifest['movement'] or type(count) is not int or not 1 <= count <= 200):
        raise ValueError('Requires a verified moving Mover crowd of 1–200 avatars: '+str(root))
    with (frames_root/'frames.csv').open(encoding='utf-8-sig', newline='') as stream:
        rows = list(csv.DictReader(stream))
    if network and len(rows) != check.get('frames'):
        raise ValueError('Observer frame count changed')
    work = manifest.get('renderedCrowdWork', -1) if network else -1
    # Read historical bit 1024 experiments. Current runner permits only the retained bits.
    for flag, proof in (('renderedAsyncLoading', 'asyncLoadingThread'), ('renderedAsyncPostLoad', 'asyncPostLoad')):
        if network and manifest.get(flag, False) and check.get(proof) is not True:
            raise ValueError('Missing client loading mode evidence')
    if type(work) is not int or not -1 <= work <= 2047 or (network and check.get('crowdWork', -1) != work):
        raise ValueError('Crowd work request disagrees with observer verification')
    previous_time = -1.0
    for row in rows:
        now = float(row['elapsed_s'])
        if (not math.isfinite(now) or now <= previous_time or not math.isfinite(float(row['frame_delta_ms']))
                or float(row['frame_delta_ms']) <= 0 or row['capture_requested'] not in ('0', '1')):
            raise ValueError('Invalid frame time or capture state')
        previous_time = now
        if network and (tuple(row[k] for k in ('network_observer', 'autonomous_actors', 'simulated_actors',
                        'authority_actors', 'local_actors', 'actors', 'trajectory_metrics_enabled'))
                        != ('1', '1', '199', '0', '1', '200', '1')):
            raise ValueError('Missing or inconsistent per-frame observer roles')
        if not network and row.get('network_observer', '0') != '0':
            raise ValueError('Unexpected network data in standalone run')
    if diagnose_observer:
        if not ground:
            raise ValueError('Diagnosis requires a ground attack observer')
        return observer_events(root, rows, verification.get('passed') is True and check.get('passed') is True,
                               manifest.get('attackers', 200))
    attackers = 0 if manifest.get('crowdLocomotion') == 'OTM' else manifest.get('attackers', count)
    if type(attackers) is not int or not 0 <= attackers <= count:
        raise ValueError('Invalid caster count')
    phases = {}
    if events:
        meta = json.loads((root / 'client-csv-validation.json').read_text(encoding='utf-8-sig'))
        profile = Path(meta['capture'])
        if (meta.get('passed') is not True or profile.resolve() !=
                (root / 'Client1User/Saved/Profiling/CSV' / profile.name).resolve() or
                hashlib.sha256(profile.read_bytes()).hexdigest().lower() != meta['sha256'].lower()):
            raise ValueError('Client CSV identity')
    for phase, name in ((2,'idle'),(3,'move_pivot'),(4,'jump_land'),(5,'attack'),(6,'return')):
        group = [r for r in rows if int(r['phase']) == phase]
        if not group:
            raise ValueError(f'Missing phase {name}: {root}')
        first = float(group[0]['elapsed_s'])
        # Screenshot readback can affect the following frame deltas as well.
        captures = {i+j for i, r in enumerate(group) if int(r['capture_requested']) for j in range(3)}
        measured = [r for i, r in enumerate(group) if float(r['elapsed_s']) >= first+1 and i not in captures]
        if phase == 5:
            if not network and manifest.get('crowdLocomotion') != 'OTM' and (attackers != count or manifest.get('attackSpreadMs', 0) or manifest.get('groundCombat')):
                if not group or int(group[-1]['attack_inputs']) != attackers:
                    raise ValueError('Missing attack input evidence')
                if max(int(r['montages']) for r in group) > attackers:
                    raise ValueError('Unexpected montage outside caster cohort')
            # Report the start separately: the ordinary steady-state exclusion
            # would otherwise discard the synchronized onset we are testing.
            onset = [r for i, r in enumerate(group) if i not in captures and float(r['elapsed_s']) < first+1]
            attack_onset = dict(samples=len(onset),
                                frame_ms=stats([float(r['frame_delta_ms']) for r in onset]),
                                gt_ms=stats([float(r['gt_ms']) for r in onset]),
                                peak_montages=max(int(r['montages']) for r in onset))
            # The full measurement window is comparable even for zero or staggered casts.
            attack_window = dict(samples=len(measured),
                                 frame_ms=stats([float(r['frame_delta_ms']) for r in measured]),
                                 gt_ms=stats([float(r['gt_ms']) for r in measured]))
            # A short ground montage may end entirely inside the first second.
            # Retain the original steady sample for R and expose the same active
            # selection, including onset, for both inputs.
            active = [r for i, r in enumerate(group) if i not in captures and int(r['montages']) == attackers]
            if not active:
                raise ValueError(f'No capture-safe frames for requested cohort: {root}')
            attack_active = dict(samples=len(active),
                                 fully_rendered_frames=sum(int(r['rendered_actors']) == count for r in active),
                                 **{key: stats([float(r[key]) for r in active])
                                    for key in ('frame_delta_ms', 'gt_ms', 'gpu_ms')})
            if network:
                # Neither observer-side input dispatch nor all-visible overlap is assumed.
                partial = [r for i,r in enumerate(group) if i not in captures and 0 < int(r['montages']) < attackers]
                attack_active['partial_overlap_frames'] = len(partial)
                attack_active['partial_frame_ms'] = stats(float(r['frame_delta_ms']) for r in partial) if partial else None
                active = [r for r in active if int(r['rendered_actors']) == count]
                if not active:
                    raise ValueError('No capture-safe fully visible simultaneous attack sample')
                # Anchor to the first observed overlap, even if that frame is
                # excluded for readback. Never slide a missed spike into view.
                start = next(float(r['elapsed_s']) for r in group
                             if int(r['montages']) == attackers and int(r['rendered_actors']) == count)
                entry = [r for r in active if float(r['elapsed_s']) < start + .2]
                attack_active['first_overlap_200ms'] = attack_frame_costs(entry) if entry else None
            measured = active if ground or network else [r for r in measured if int(r['montages']) == attackers]
        if not all(int(r['actors']) == count for r in group):
            raise ValueError('Crowd size changed')
        if not measured:
            raise ValueError(f'No qualifying frames in phase {name}: {root}')
        phases[name] = dict(total_frames=len(group), excluded_frames=len(group)-len(measured),
                            fully_rendered_frames=sum(int(r['rendered_actors']) == count for r in measured),
                            rendered_200_frames=sum(int(r['rendered_actors']) == 200 for r in measured),
                            duration_seconds=float(group[-1]['elapsed_s'])-first,
                            measured_span_seconds=float(measured[-1]['elapsed_s'])-float(measured[0]['elapsed_s']),
                            frame_ms=stats([float(r['frame_delta_ms']) for r in measured]),
                            gpu_ms=stats([float(r['gpu_ms']) for r in measured]),
                            gt_ms=stats([float(r['gt_ms']) for r in measured]),
                            render_ms=stats([float(r['render_ms']) for r in measured]),
                            rhi_ms=stats([float(r['rhi_ms']) for r in measured]),
                            prediction30=stats([int(r['prediction30']) for r in measured]))
        frame_times = [float(r['frame_delta_ms']) for r in measured]
        phases[name]['over_60fps_budget'] = sum(t > 1000 / 60 for t in frame_times)
        phases[name]['over_30fps_budget'] = sum(t > 1000 / 30 for t in frame_times)
        if phase == 4 and network and 'phase_game_s' in group[0]:
            phases[name]['event_windows'] = jump_frame_costs(group, captures)
        if events and manifest.get('renderedMixedCombat') and phase in (3, 4):
            windows = {'full': [r for i, r in enumerate(group) if i not in captures]}
            if phase == 3:
                windows['steady'] = measured
            else:
                for label, (start, end) in JUMP_WINDOWS.items():
                    windows[label] = [r for r in windows['full'] if start <= float(r['phase_game_s']) < end]
            phases[name]['distribution'] = {k: frame_distribution(v) for k, v in windows.items() if v}
        if events and phase in (3, 4, 5) and manifest.get('renderedTranslateLimit', 'Inherit') != 'Inherit':
            # A hardware query can stall a worker while HZB can stall the RT itself.
            # Align each entire phase separately, including onset; phase boundaries have gaps.
            if captures:
                raise ValueError('Render synchronization comparisons require no screenshot readbacks')
            fields = ('Exclusive/RenderThread/EventWait/Visibility', 'RenderThreadIdle/GPUQuery')
            timing = client_csv_samples(profile, group, group, fields)
            if not all(k in timing for k in fields):
                raise ValueError('Incomplete GPU query or visibility wait data')
            phases[name]['render_sync'] = {k: stats(v) for k, v in timing.items()}
            phases[name]['render_sync'].update({k: stats(float(r[k]) for r in group)
                                               for k in ('frame_delta_ms', 'render_ms', 'rhi_ms', 'gpu_ms')})
        if network and manifest.get('renderedClientCSV') is True and (phase == 5 or (events and phase == 4)):
            profiles = list((root / 'Client1User/Saved/Profiling/CSV').glob('*.csv'))
            if len(profiles) != 1:
                raise ValueError('Expected one client CSV')
            if phase == 5:
                phases[name]['cpu_scopes_ms'] = attack_cpu_scopes(profiles[0], group, measured)
            if events:
                phases[name]['event_scopes'] = event_scopes(profiles[0], group, captures, phase,
                                                          include_peaks=manifest.get('renderedMixedCombat') is True)
        # Missing instrumentation on older builds is not a zero-work measurement.
        signals = ('attack_inputs', 'gameplay_pose_requests', 'timing_only_requests',
                   'locomotion_evaluated', 'remote_cloth_variants', 'cloth_qualified_native_frame_parts',
                   'skinned_cape_motion_actors', 'cloth_execution_parked_parts')
        work_keys = ('priority_cloth', 'combat_overlap', 'invalid_crowd_owner')
        if work >= 0 or any(k in group[0] for k in work_keys):
            for row in group:
                if not all((row.get(k) or '').isdecimal() for k in work_keys):
                    raise ValueError('Missing crowd scheduling evidence')
                priority, overlap, invalid = (int(row[k]) for k in work_keys)
                # A request does not imply eligibility. Low density or a
                # protected actor can legitimately prevent an optimization.
                if (invalid or priority > 1 or overlap > (count-1 if network else 0)
                        or (work >= 0 and ((priority and not work & 1) or (overlap and not work & 8)))):
                    raise ValueError('Invalid crowd scheduling ownership')
            signals += work_keys
        if 'remote_visual_pose_requests' in measured[0]:
            signals += ('remote_visual_pose_requests',)
        if 'early_visual_pose_requests' in measured[0]:
            signals += ('early_visual_pose_requests',)
        if 'remote_interpolation_requests' in measured[0]:
            signals += ('remote_interpolation_requests',)
        if 'remote_pose_holds' in measured[0]:
            signals += ('remote_pose_holds',)
        clock = network and manifest.get('renderedMontageClock', False)
        if type(clock) is not bool or (clock and (manifest.get('renderedHoldPose') is not True
                or not manifest.get('renderedRemotePosePopulation'))):
            raise ValueError('Invalid montage clock policy')
        if network and manifest.get('poseFromProfile'):
            quality = manifest.get('renderedEffectsQuality')
            if (type(quality) is not int or not 0 <= quality <= 4 or
                    clock != (quality <= 1) or manifest.get('renderedRemotePosePopulation') != (32 if clock else 0)):
                raise ValueError('Invalid effects profile and remote clock pairing')
        if clock or 'remote_montage_ticks' in group[0]:
            for row in group:
                keys = ('remote_montage_ticks', 'remote_pose_holds', 'remote_visual_pose_requests')
                if not all((row.get(k) or '').isdecimal() for k in keys):
                    raise ValueError('Missing remote clock evidence')
                ticks, held, visual = (int(row[k]) for k in keys)
                if ticks > held or held > visual or (ticks and not clock):
                    raise ValueError('Invalid remote clock ownership')
            if (phase == 5 and clock and manifest.get('poseFromProfile') and manifest.get('poseOwnerTrial') == 'Body'
                    and manifest.get('renderedFullRoster') and ground):
                proof = check.get('remotePoseEvidence') or {}
                simultaneous = [r for r in group if int(r['montages']) == attackers]
                held_frames = sum(int(r['remote_pose_holds']) > 0 for r in simultaneous)
                if (proof.get('visibleBodyHold') is not True or proof.get('invalidBodyFrames') != 0
                        or proof.get('clockFrames') != 0 or proof.get('simultaneousFrames') != len(simultaneous)
                        or proof.get('holdFrames') != held_frames or not any(int(r['remote_pose_holds']) for r in measured)):
                    raise ValueError('Missing visible Body hold evidence')
                for row in simultaneous:
                    if (tuple(row.get(k) for k in ('direct_bodies', 'retarget_bodies', 'rendered_actors',
                            'remote_montage_ticks', 'remote_interpolation_requests', 'gameplay_pose_requests',
                            'remote_visual_pose_requests')) != ('200', '0', '200', '0', '0', '1', '199')
                            or not row['locomotion_evaluated'].isdecimal()
                            or int(row['remote_pose_holds']) + int(row['locomotion_evaluated']) != count):
                        raise ValueError('Invalid visible Body evaluation ownership')
            elif phase == 5 and clock and not any(int(r['remote_montage_ticks']) for r in measured):
                raise ValueError('No capture-safe remote clock evidence')
            signals += ('remote_montage_ticks',)
        pose_policy = manifest.get('renderedCrowdAttackPose', 0) if network else 0
        if type(pose_policy) is not int or pose_policy not in (0, 1, 2):
            raise ValueError('Unknown shared attack policy')
        shared = ('pose_candidates', 'pose_samples', 'pose_reuses', 'pose_capacity_fallbacks',
                  'pose_hits', 'pose_diverged', 'pose_compared', 'pose_peak_anchor_mm', 'pose_peak_bone_mm', 'pose_peak_angle_cd')
        if pose_policy or any(k in group[0] for k in shared):
            for row in group:
                if any(not (row.get(k) or '').isdecimal() for k in shared):
                    raise ValueError('Missing shared pose counters')
                candidates, samples, reuses, full, hits, diverged, compared, anchor, peak, angle = (int(row[k]) for k in shared)
                if (samples > 64 or candidates > count or samples + reuses + full > candidates or
                        hits + compared > reuses or diverged > compared or (reuses and not samples) or
                        (hits and (pose_policy != 2 or compared <= diverged)) or (not pose_policy and candidates) or
                        ((pose_policy != 1 or not compared) and (anchor or peak or angle))):
                    raise ValueError('Inconsistent shared pose evaluation')
            signals += shared
            if pose_policy and phase == 5:
                totals = {key: sum(int(r[key]) for r in measured) for key in shared[:7]}
                if not totals['pose_compared' if pose_policy == 1 else 'pose_hits']:
                    raise ValueError('No capture-safe shared pose evidence')
                phases[name]['shared_attack'] = dict(policy=pose_policy, totals=totals,
                    peaks={k: max(int(r[k]) for r in measured) for k in shared[7:]})
        mode = manifest.get('renderedGPUOutfit', 0) if network else 0
        if type(mode) is not int or mode not in (0, 1, 2, 3):
            raise ValueError('Unknown outfit mode')
        gpu_keys = ('gpu_outfit_parts', 'gpu_outfit_clips')
        if mode or any(key in group[0] for key in gpu_keys):
            for row in group:
                if any(not (row.get(key) or '').isdecimal() for key in gpu_keys):
                    raise ValueError('Missing or invalid GPU outfit evidence')
                parts, clips = (int(row[key]) for key in gpu_keys)
                if clips > parts or (clips and mode < 2) or (parts and not mode):
                    raise ValueError('Inconsistent GPU outfit ownership')
            signals += gpu_keys
            costs = ('gpu_skipped_packs', 'gpu_held_inputs', 'gpu_direct_sources', 'gpu_full_sources',
                     'gpu_driven_sources', 'gpu_pose_samples', 'gpu_shared_samples')
            if mode == 3 or any(k in group[0] for k in costs):
                for row in group:
                    if any(not (row.get(k) or '').isdecimal() for k in costs):
                        raise ValueError('Incomplete GPU pose counters')
                    sources, full, driven = (int(row[k]) for k in costs[2:5])
                    if (not driven <= full <= sources <= min(count, int(row['gpu_outfit_clips']))
                            or (sources and mode != 3) or (mode < 2 and any(int(row[k]) for k in costs))):
                        raise ValueError('Inconsistent GPU body handoffs')
                signals += costs
            if phase == 5 and mode:
                live = sum(int(r['gpu_outfit_parts']) > 0 for r in measured)
                direct = sum(int(r['gpu_outfit_clips']) > 0 for r in measured)
                if not live or (mode >= 2 and not direct):
                    raise ValueError('No capture-safe GPU outfit evidence during simultaneous attack')
                report = phases[name]['gpu_outfit'] = dict(mode=mode, instanced_frames=live, direct_clip_frames=direct)
                if costs[0] in group[0]:
                    report['simultaneous_totals'] = {k: sum(int(r[k]) for r in measured) for k in (*gpu_keys, *costs)}
                    report['body_driven_frames'] = sum(int(r['gpu_driven_sources']) > 0 for r in measured)
                    # Direct clips only prove equipment playback. A zero is a meaningful negative result.
                    if mode == 3 and not report['simultaneous_totals']['gpu_direct_sources']:
                        raise ValueError('No source under the coordinated policy')
        if ground and 'non_grounded_attack_montages' in group[0] and any(int(r['non_grounded_attack_montages']) for r in group):
            raise ValueError('Non-grounded attack in a ground-only run')
        if network or manifest.get('trajectoryMetrics'):
            # Counter differences cover the interval up to this sample. The GT
            # timer is delayed, so it is not a denominator for these values.
            phases[name]['trajectory'] = {
                key: stats([float(row[key]) for row in measured]) for key in
                ('trajectory_gt_calls_interval', 'trajectory_gt_ms_interval', 'trajectory_local_ms_interval')
            }
        if 'attack_inputs' in measured[0]:
            phases[name]['observed_counts'] = {
                key: stats([int(row[key]) for row in measured]) for key in signals
                if (key != 'cloth_execution_parked_parts' or manifest.get('locomotionMetrics')) and (not network or key != 'attack_inputs')
            }
        if phase == 5:
            # Preserve the same capture exclusions across the one-second
            # boundary, including partial casts and recovery.
            whole = [r for i, r in enumerate(group) if i not in captures]
            attack_phase = phases[name]['full_phase'] = attack_frame_costs(whole)
            if network and 'receipt_count' in whole[0]:
                observed_remote = [r for r in whole if int(r['receipt_count']) > 0]
                attack_phase['any_remote'] = attack_frame_costs(observed_remote) if observed_remote else None
    phases['attack']['active_including_onset'] = attack_active
    phases['attack']['includes_onset'] = bool(ground or network)
    phases['attack']['window'] = attack_window
    phases['attack']['first_second'] = attack_onset
    result = dict(run=root.name, phases=phases,
                  role='one autonomous, 199 proxies on two sockets' if network else 'standalone',
                  cap_override=manifest.get('renderedFullRoster', False), ground=ground,
                  frames_sha256=hashlib.sha256((frames_root/'frames.csv').read_bytes()).hexdigest(),
                  manifest=manifest, verification=verification)
    if network:
        result['observer_fps_limit'] = observer_fps
        if events:
            result['connection_window'] = connection_window(profiles[0], rows)
        # Legacy runs only logged the requested override. Absence of the
        # switch cannot establish the effective default on the NullRHI peer.
        if 'renderedHeadlessViewsRequested' in manifest or 'headlessViewsObserved' in check:
            requested = manifest.get('renderedHeadlessViewsRequested')
            observed = check.get('headlessViewsObserved')
            if (type(requested) is not bool or check.get('headlessViewsRequested') is not requested
                    or type(observed) is not int or observed != int(requested)):
                raise ValueError('Missing or inconsistent headless view policy')
            result['observed_headless_views'] = observed
        policy = screen_policy(root, manifest)
        if policy is not None:
            result['observed_screen_budget'] = policy
    if network and manifest.get('renderedNoScreenshots') and any(int(r['capture_requested']) for r in rows):
        raise ValueError('Unexpected screenshot in timing run')
    if network and ((frames_root/'remote-receipts.csv').exists() or manifest.get('allRemoteReceipts') is True):
        result['remote_receipts'] = validate_remote_cohort(root)
        flush, decode = root/'Server/delivery-flush.csv', frames_root/'delivery-decode.csv'
        timed = manifest.get('renderedDeliveryTiming') or flush.exists() or decode.exists()
        with (frames_root/'remote-receipts.csv').open(encoding='utf-8-sig', newline='') as f:
            receipts = list(csv.DictReader(f))
        if timed:
            if not flush.is_file() or not decode.is_file():
                raise ValueError('Incomplete delivery timing evidence')
            probes = [json.loads((root/f'Server/iris-selected-phase4-{end}.json').read_text(encoding='utf-8-sig'))
                      for end in ('start', 'end')]
            if any(probes[0][key] != probes[1][key] for key in ('observer_slot', 'observer_pawn_actor_id', 'connection_id')):
                raise ValueError('Delivery timing observer changed')
            cohort = {int(r['actor_id']): (int(r['distinct']), (1 + int(r['attack_changes']) if int(r['attack_samples']) else 0)) for r in receipts}
            result['local_delivery_timing'] = delivery_timing(flush, decode, probes[0]['observer_slot'], cohort)
            if manifest.get('serverEngagementPriority', -1) >= 0:
                if check.get('serverEngagementPriority') != manifest['serverEngagementPriority']:
                    raise ValueError('Unverified server engagement setting')
                result['engagement'] = engagement_timing(root, probes[0], receipts)
                if manifest.get('renderedCloseOwners') and result['engagement']['peer_distance_cm'] > 350:
                    raise ValueError('Owners were outside the melee band when the attack wave began')
            poses = frames_root/'pose_age.csv'
            if poses.is_file():
                with poses.open(encoding='utf-8-sig', newline='') as stream:
                    columns = csv.DictReader(stream).fieldnames or []
                if 'observer_distance_tier' in columns and manifest.get('renderedMixedCombat'):
                    result['attack_age_by_animation_distance'] = distance_receipts(
                        root/'Client1/rendered-roster.csv', poses, frames_root/'remote-receipts.csv')
        if 'attack_observations' in result['remote_receipts'] and (root/'iris-csv-validation.json').exists():
            series = receipt_frames([r for r in rows if r['phase'] == '5'], receipts)
            result['attack_server_window'] = iris_attack_window(root, series)
    if network and manifest.get('renderedMixedCombat'):
        if check.get('mixedCombat') is not True or not ground or not manifest.get('renderedNoScreenshots'):
            raise ValueError('Missing mixed authority or FX retirement evidence')
        result['mixed_combat'] = mixed_network_combat(frames_root, rows, attackers,
                                                     profile=profile if events else None)
        if 'mixedFrames' in check and check['mixedFrames'] != result['mixed_combat']['frames']:
            raise ValueError('Observer and verification disagree about simultaneous mixed frames')
        if manifest.get('renderedCapRecovery') and check.get('capRecovery') is not True:
            raise ValueError('Missing capped admission or subsequent full roster')
        if events and manifest.get('renderedOfflineAudio'):
            sources = result['mixed_combat']['profile']['scopes'].get('Audio/PeakSourceSample')
            if not sources or sources['minimum'] < 0 or sources['maximum'] <= 0:
                raise ValueError('No active mixer source proven in the simultaneous mixed frames')
        if events and manifest.get('renderedEvaluationOwners'):
            scopes = result['mixed_combat']['profile']['scopes']
            if any(name not in scopes for name in ('ProjectJOwnerCompletion', 'ProjectJProxyCompletion',
                                                    'ProjectJNPCCompletion')):
                raise ValueError('Missing player or NPC completion evidence')
    air_trial = network and manifest.get('renderedAirInput', 'Default') != 'Default'
    if manifest.get('locomotionMetrics') or work >= 0 or air_trial:
        result['pose_freshness_all_samples'] = pose_freshness(
            frames_root/'pose_age.csv', count, rows, require_air_edges=air_trial)
    if schedule:
        if not manifest.get('trace') or not manifest.get('standaloneRemoteVariants') or attackers != count:
            raise ValueError('Cloth schedule requires a traced standalone all-caster RemoteVariants run')
        result['cloth_schedule'] = cloth_schedule(root/'Schedule'/'Dispatch.csv', rows, count)
    return result


def receipt_frames(frames, actors):
    # Check both axes of the same observation. A missing observer frame must
    # not masquerade as absence of stalls.
    data = []
    previous = -math.inf
    for r in frames:
        t, peak = float(r['receipt_clock_s']), float(r['receipt_peak_ms'])
        observed, changed, stale = (int(r[k]) for k in ('receipt_count', 'receipt_changes', 'receipt_over250'))
        active = int(r['montages'])
        if not (0 < t and previous < t and math.isfinite(t) and 0 <= peak and math.isfinite(peak)
                and max(0, active-1) <= observed <= min(active, 199) and 0 <= changed <= observed
                and 0 <= stale <= observed and (observed or not peak)
                and (peak <= 250.000001 or stale) and (not stale or peak >= 250.)):
            raise ValueError('Invalid combat frame receipt')
        previous = t
        if observed:
            data.append((t, observed, changed, stale, peak))
    if (not data or sum(r[1] for r in data) != sum(int(r['attack_samples']) for r in actors)
            or sum(r[2] for r in data) != sum(int(r['attack_changes']) for r in actors)
            or abs(max(r[4] for r in data)-max(float(r['attack_max_age_ms']) for r in actors)) > .000001):
        raise ValueError('Combat frame/actor receipt mismatch')
    return data


def distance_receipts(roster, poses, receipts):
    """Match fixture-local sample indices to network IDs. Count each remote once."""
    def rows(path):
        with path.open(encoding='utf-8-sig', newline='') as stream:
            yield from csv.DictReader(stream)
    entries = list(rows(roster))
    ids = {int(row['actor_index']): int(row['actor_id']) for row in entries}
    local = [int(row['actor_index']) for row in entries if row['local'] == '1']
    if (len(local) != 1 or set(ids) != set(range(len(entries))) or len(set(ids.values())) != len(entries)
            or min(ids.values()) <= 0):
        raise ValueError('Ambiguous network roster')
    # BindNetworkPlayers swaps the connection's actual owner to sample zero.
    ids[0], ids[local[0]] = ids[local[0]], ids[0]
    tiers = {actor: set() for index, actor in ids.items() if index}
    for row in rows(poses):
        if row['phase'] != '5':
            continue
        index = int(row['actor'])
        if index == 0:
            continue
        tier = int(row['observer_distance_tier'])
        if index not in ids or tier < 0:
            raise ValueError('Invalid pose sample')
        tiers[ids[index]].add(tier)
    groups = {}
    for row in rows(receipts):
        values = tiers.pop(int(row['actor_id']), None)
        age = float(row['attack_max_age_ms'])
        if not values or not math.isfinite(age) or age < 0:
            raise ValueError('Incomplete remote receipt or distance evidence')
        label = str(next(iter(values))) if len(values) == 1 else 'changed'
        groups.setdefault(label, []).append(age)
    if tiers:
        raise ValueError('Missing remote receipts')
    return {key: dict(stats(values), over250=sum(x > 250 for x in values))
            for key, values in sorted(groups.items())}


def observed_batch_coverage(actors):
    """Unique actors decoded per server batch, including empty interior batches."""
    counts = {}
    for entries in actors.values():
        for index in {entry[5] for entry in entries}:
            counts[index] = counts.get(index, 0) + 1
    if not counts:
        return None
    return stats(counts.get(i, 0) for i in range(min(counts), max(counts) + 1))


def delivery_timing(flush_file, decode_file, slot, cohort):
    """Join same-host, independent SP samples. A batch's last packet needn't carry this actor."""
    batches = {}
    with flush_file.open(encoding='utf-8-sig', newline='') as stream:
        for row in csv.DictReader(stream):
            if int(row['slot']) != slot:
                continue
            time, packet = int(row['server_ms']), int(row['last_packet'])
            flush, sent = float(row['flush_s']), float(row['send_s'])
            if (time in batches or not 0 <= sent <= flush or not math.isfinite(flush)
                    or packet < 0 or time < 0):
                raise ValueError('Invalid or ambiguous server flush')
            batches[time] = (sent, packet, len(batches))
    samples = {4: {}, 5: {}}
    with decode_file.open(encoding='utf-8-sig', newline='') as stream:
        for row in csv.DictReader(stream):
            phase, actor = int(row['phase']), int(row['actor_id'])
            time, serial = int(row['server_ms']), int(row['serial'])
            decoded, sampled = float(row['decode_s']), float(row['sample_s'])
            if phase not in samples or actor not in cohort or time not in batches or serial <= 0:
                raise ValueError('Unmatched SP delivery sample')
            sent, packet, batch_index = batches[time]
            # A tick may send several packets. An early one can decode before
            # the last one is sent. Keep signed offsets; do not call them RTT.
            if not (sent > 0 and 0 < decoded <= sampled and math.isfinite(sampled)):
                raise ValueError('Missing packet clock or invalid observer clock')
            samples[phase].setdefault(actor, []).append(
                (serial, sent, decoded, sampled, int(row['last_packet']) - packet, batch_index))
    result = {}
    for phase, actors in samples.items():
        if set(actors) != {actor for actor, counts in cohort.items() if counts[phase - 4]}:
            raise ValueError('Incomplete SP delivery cohort')
        peaks, offsets, waits, packets = [], [], [], []
        sums = [0., 0., 0.]
        over = [0, 0, 0]
        pairs = skipped = 0
        batch_gaps = {}
        for actor, entries in actors.items():
            if len(entries) != cohort[actor][phase - 4]:
                raise ValueError('SP receipt count does not match changes')
            gaps = []
            for serial, sent, decoded, sampled, distance, _ in entries:
                offsets.append((decoded - sent) * 1000)
                waits.append((sampled - decoded) * 1000)
                packets.append(distance)
            for a, b in zip(entries, entries[1:]):
                if b[0] <= a[0] or any(b[i] < a[i] for i in range(1, 4)):
                    raise ValueError('Out-of-order SP observations')
                if b[0] != a[0] + 1:
                    skipped += 1
                    continue
                step = b[5] - a[5]
                if step < 0:
                    raise ValueError('Reversed server batch order')
                batch_gaps[str(step)] = batch_gaps.get(str(step), 0) + 1
                gap = tuple((b[i] - a[i]) * 1000 for i in range(1, 4))
                for i, interval in enumerate(gap):
                    sums[i] += interval
                    over[i] += interval > 250.
                gaps.append(gap)
            if gaps:
                pairs += len(gaps)
                peaks.append(tuple(map(max, zip(*gaps))))
        keys = ('server_batch', 'decode', 'observation')
        result[str(phase)] = dict(
            actors=len(actors), actors_with_pairs=len(peaks), consecutive_pairs=pairs,
            consecutive_batch_gap_counts=batch_gaps,
            decoded_actors_per_batch=observed_batch_coverage(actors),
            consecutive_mean_ms={key: sums[i] / pairs if pairs else None for i, key in enumerate(keys)},
            consecutive_over250={key: over[i] for i, key in enumerate(keys)},
            skipped_nonconsecutive_pairs=skipped, decode_minus_batch_end_ms=stats(offsets),
            observation_after_decode_ms=stats(waits), observer_minus_batch_packet_id=stats(packets),
            actor_peak_gaps_ms={key: stats([row[i] for row in peaks]) if peaks else None
                                for i, key in enumerate(keys)})
    return result


def engagement_timing(root, observer, receipts):
    """Same-host attack wave. Group by initial distance, not camera LOD or inferred hit."""
    with (root/'Server/engagement.csv').open(encoding='utf-8-sig', newline='') as stream:
        rows = list(csv.DictReader(stream))
    local = int(observer['observer_pawn_actor_id'])
    authority = {int(row['actor_id']): row for row in rows}
    remote = {int(row['actor_id']): row for row in receipts}
    if (len(rows) != 200 or len(remote) != len(receipts) or local in remote
            or set(authority) != set(remote) | {local} or len(authority) != 200
            or [int(row['index']) for row in rows] != list(range(200))):
        raise ValueError('Expected 200 distinct attack participants')
    slot = int(authority[local]['index'])
    if slot not in (0, 1):
        raise ValueError('Observer is not an owner')
    owners = {}
    for number in (1, 2):
        with (root/f'Client{number}.log').open(encoding='utf-8-sig', errors='replace') as log:
            marks = [m.groups() for line in log if (m := re.search(r'ENGAGEMENT_OWNER actor=(\d+) input=([\d.]+)', line))]
        if len(marks) != 1:
            raise ValueError('Missing or ambiguous owner attack input')
        owners[int(marks[0][0])] = float(marks[0][1])
    if set(owners) != {int(row['actor_id']) for row in rows[:2]}:
        raise ValueError('Attack owners changed')
    groups = {}
    for actor, row in remote.items():
        source = authority[actor]
        distance = float(source[f'd{slot}_cm'])
        start = owners.get(actor, float(source['input_s']))
        visible = float(row['first_montage_clock'])
        if not (0 <= distance < math.inf and 0 < start <= visible < math.inf and visible-start < 8):
            raise ValueError('Invalid same-host attack clocks or distance')
        band = 'peer' if actor in owners else 'near' if distance <= 550 else 'far'
        groups.setdefault(band, {})[actor] = ((visible-start)*1000, float(row['attack_max_age_ms']))
    if set(groups) != {'peer', 'near', 'far'}:
        raise ValueError('Missing attack distance group')
    with (root/'Client1/Rendered/delivery-decode.csv').open(encoding='utf-8-sig', newline='') as stream:
        result = engagement_groups(groups, csv.DictReader(stream))
    result['active_actors'] = sum(float(row['active_s']) > 0 for row in rows)
    peer = next(iter(groups['peer']))
    result['peer_distance_cm'] = float(authority[peer][f'd{slot}_cm'])
    result['peer_input_to_active_flush_ms'] = 1000 * (float(authority[peer]['active_s']) - owners[peer])
    result['observer_input_to_active_flush_ms'] = 1000 * (float(authority[local]['active_s']) - owners[local])
    return result


def engagement_groups(groups, samples):
    # delivery_timing has already validated order, actor identities and receipt counts.
    intervals, last = {}, {}
    for row in samples:
        if row['phase'] != '5':
            continue
        actor, serial, decoded = int(row['actor_id']), int(row['serial']), float(row['decode_s'])
        if actor in last and serial == last[actor][0] + 1:
            intervals.setdefault(actor, []).append((decoded-last[actor][1])*1000)
        last[actor] = serial, decoded
    result = {}
    for name, actors in groups.items():
        gaps = [g for actor in actors for g in intervals.get(actor, [])]
        result[name] = dict(actors=len(actors), actors_with_pairs=len(actors.keys() & intervals.keys()),
                            input_to_montage_ms=stats(a[0] for a in actors.values()),
                            attack_max_age_ms=stats(a[1] for a in actors.values()),
                            decode_ms=stats(gaps) if gaps else None, over200=sum(g > 200 for g in gaps))
    return result


def iris_attack_window(root, receipts):
    # Same host and monotonic process clock only. No packet transit estimate.
    meta = json.loads((root / 'iris-csv-validation.json').read_text(encoding='utf-8-sig'))
    path = Path(meta['capture'])
    if not meta['passed'] or hashlib.sha256(path.read_bytes()).hexdigest().lower() != meta['sha256'].lower():
        raise ValueError('Iris CSV identity')
    fields = ('FrameTime', 'Iris/AvgPendingObjectCount', 'Iris/AvgReplicatedRootObjectCount',
              'Iris/AvgDeltaCompressedObjectCount')
    ticks = []
    header = None
    with path.open(encoding='utf-8-sig', newline='') as stream:
        last_marker_row = None
        for row, line in enumerate(csv.reader(stream)):
            if not line:
                continue
            if line[0] == 'EVENTS':
                header = line
                continue
            if 'ProjectJAttackTick=' not in line[0]:
                continue
            # Stage 44 emits one marker per consecutive frame. A missing row
            # must not turn two normal ticks into one apparent server stall.
            match = re.search(r'ProjectJAttackTick=([0-9]+\.[0-9]+)(?=##|$)', line[0])
            if not match or line[0].count('ProjectJAttackTick=') != 1:
                raise ValueError('Invalid server attack marker')
            stamp = float(match[1])
            if not math.isfinite(stamp) or stamp <= 0 or (ticks and stamp <= ticks[-1][0]):
                raise ValueError('Invalid server observation order')
            if last_marker_row is not None and row != last_marker_row + 1:
                raise ValueError('Missing server attack marker')
            last_marker_row = row
            ticks.append((stamp, line))
    if not header or any(header.count(k) != 1 for k in fields):
        raise ValueError('Missing Iris attack counters')
    # Sparse CSV stats are absent when no attempt took that path.
    # These counters include retries. They cannot establish bytes on the socket.
    names = ('SerializerAttemptCount', 'SerializerErrorOrOverflowCount',
             'DeltaAttemptCount', 'SerializerSuccessfulAttemptBits', 'WordDeltaCount',
             'SizeChangeFullCount', 'ResizedWordAttemptCount', 'SerializerWriterOverflowAttemptCount')
    observed = tuple('ProjectJNPBlobDelta/' + name for name in names if 'ProjectJNPBlobDelta/' + name in header)
    # UE emits a custom accumulator per thread group with the same label.
    # Accept the GT + worker pair only when both timing series are present.
    timing = ('ProjectJNPBlobDelta/GameThread/DeltaEncodeCPU', 'ProjectJNPBlobDelta/AllWorkers/DeltaEncodeCPU')
    paired = all(header.count(k) == 1 for k in timing)
    columns = {key: [i for i, label in enumerate(header) if label == key] for key in observed}
    if any(len(group) > (2 if paired else 1) for group in columns.values()):
        raise ValueError('Duplicate NP attempt counter')
    indexes = [header.index(k) for k in fields] + [i for group in columns.values() for i in group]
    # Times in the two fixture processes share a Windows monotonic clock.
    # Retain only ticks observed from the first through last active sample.
    matched = [(t, v) for t, v in ticks if receipts[0][0] <= t <= receipts[-1][0]]
    active = [v for _, v in matched]
    if len(active) < 2 or any(len(v) <= max(indexes) for v in active):
        raise ValueError('No matching server attack window')
    result = {key: stats(float(v[idx] or 0.) for v in active) for key, idx in zip(fields, indexes)}
    # Report monitor cadence separately from the duration of a state unchanged
    # on a proxy. These are neither clock-synchronized packets nor ping samples.
    result['observer_gaps_ms'] = stats(1000. * (b[0] - a[0]) for a, b in zip(receipts, receipts[1:]))
    result['server_marker_gaps_ms'] = stats(1000. * (b[0] - a[0]) for a, b in zip(matched, matched[1:]))
    # Stage 44 includes server work before the first observed remote montage
    # and after the last. Never clip this series to the client's active window.
    gaps = [1000. * (b[0] - a[0]) for a, b in zip(ticks, ticks[1:])]
    worst = max(gaps)
    result['server_phase_marker_gaps_ms'] = dict(
        stats(gaps), maximum=worst, peak_start_index=gaps.index(worst), first_intervals=gaps[:4])
    # GameMode::Tick runs partway through the frame. Work moving across this
    # boundary can stretch the marker interval without stretching FrameTime.
    frame_index = header.index('FrameTime')
    if any(len(row) <= frame_index for _, row in ticks):
        raise ValueError('Truncated server frame time')
    durations = [float(row[frame_index]) for _, row in ticks]
    if min(durations) <= 0:
        raise ValueError('Nonpositive server frame time')
    result['server_phase_frame_ms'] = dict(
        stats(durations), maximum=max(durations), peak_frame_index=durations.index(max(durations)))
    scopes = ('GameThreadTime', 'Exclusive/GameThread/ServerReplicateActors',
              'Exclusive/GameThread/Physics', 'Exclusive/GameThread/HandleRPC',
              'Iris/GameThread/ReplicationSystem_UpdateFiltering', 'Iris/GameThread/ReplicationPollAndCopyTask',
              'Replication/OutPacketsClientMax', 'Replication/OutgoingReliableMessageQueueMaxSize',
              'Iris/AvgPendingObjectCount', 'PhysicalUsedMB')
    result['server_phase_scopes'] = {
        name: stats(float(row[i]) for _, row in ticks)
        for i, name in enumerate(header) if name in scopes and header.count(name) == 1
        and all(len(row) > i and row[i] != '' for _, row in ticks)}
    # Per-frame exclusive waits are different from the time between two
    # markers. Keep every marked server frame, including the last one.
    prefix = 'Exclusive/GameThread/EventWait'
    waits = [(i, name) for i, name in enumerate(header) if name == prefix or name.startswith(prefix + '/')]
    if waits:
        if (len(set(name for _, name in waits)) != len(waits)
                or any(len(row) <= waits[-1][0] for _, row in ticks)):
            raise ValueError('Ambiguous or truncated server wait counters')
        columns_ms = {name: [float(row[i] or 0.) for _, row in ticks] for i, name in waits}
        if any(min(values) < 0 for values in columns_ms.values()):
            raise ValueError('Negative server wait counter')
        totals_ms = [sum(row) for row in zip(*columns_ms.values())]
        result['server_phase_gt_event_wait_ms'] = dict(
            stats(totals_ms), maximum=max(totals_ms), peak_frame_index=totals_ms.index(max(totals_ms)),
            by_scope={name: dict(stats(values), maximum=max(values)) for name, values in columns_ms.items()})
    if observed:
        totals = {}
        for key, group in columns.items():
            counts = [float(v[idx] or 0.) for v in active for idx in group]
            if any(v < 0 or not v.is_integer() for v in counts):
                raise ValueError('Invalid NP attempt counter')
            totals[key.split('/')[-1]] = int(sum(counts))
        result['np_attempt_totals'] = totals
        if {'SerializerAttemptCount', 'SerializerSuccessfulAttemptBits'} <= totals.keys():
            successes = totals['SerializerAttemptCount'] - totals.get('SerializerErrorOrOverflowCount', 0)
            bits = totals['SerializerSuccessfulAttemptBits']
            if successes < 0 or (not successes and bits):
                raise ValueError('Inconsistent NP attempt totals')
            result['np_serializer'] = dict(active_ticks=len(active), successes=successes,
                successes_per_tick=successes / len(active), bits_per_success=bits / successes if successes else None)
    return result


def attack_frame_costs(rows):
    return dict(samples=len(rows), frame_ms=stats(float(r['frame_delta_ms']) for r in rows),
                gt_ms=stats(float(r['gt_ms']) for r in rows), gpu_ms=stats(float(r['gpu_ms']) for r in rows))


def public_motion_probe(path):
    """Loss-free server-side replay. Body bytes exclude headers, owner, ACK and gameplay traffic."""
    phases = {phase: [] for phase in range(1, 7)}
    previous_time, previous_phase = 0., 1
    with path.open(encoding='utf-8-sig', newline='') as f:
        for tick, row in enumerate(csv.DictReader(f)):
            phase, t = int(row['phase']), float(row['clock_s'])
            counters = [int(row[k]) for k in ('airborne_mismatch', 'action_mismatch', 'attacking', 'active_montages')]
            measures = [float(row[k]) for k in ('encode_us', 'quantization_cm', 'held_cm', 'gap_ms')]
            ready = int(row['ready'])
            if (int(row['tick']) != tick or phase not in phases or phase < previous_phase
                    or not math.isfinite(t) or t <= previous_time or int(row['rows']) != 47 or int(row['body_bytes']) != 752
                    or ready != min(24, 12*(tick+1)) + min(175, 35*(tick+1))
                    or any(not 0 <= x <= ready for x in counters)
                    or not all(math.isfinite(x) and x >= 0 for x in measures) or measures[1] > .867):
                raise ValueError(f'Invalid public motion sample at tick {tick}')
            phases[phase].append(row)
            previous_time, previous_phase = t, phase
    result = {}
    for phase, rows in phases.items():
        if len(rows) < 6:
            raise ValueError(f'Incomplete public motion phase {phase}')
        span = float(rows[-1]['clock_s']) - float(rows[0]['clock_s'])
        result[str(phase)] = dict(ticks=len(rows), simulated_body_Bps=(len(rows)-1)*752/span,
            encode_200_us=stats([float(x['encode_us']) for x in rows]),
            **{'max_'+key: max(float(x[key]) for x in rows) for key in (
                'quantization_cm', 'held_cm', 'gap_ms', 'airborne_mismatch', 'action_mismatch', 'attacking', 'active_montages')})
    return result


def validate_remote_cohort(root, *, max_remote_age_ms=None):
    client = root / 'Client1'
    data = client / 'Rendered'
    receipts = data / 'remote-receipts.csv'
    manifest = root / 'manifest.json'
    options = json.loads(manifest.read_text(encoding='utf-8-sig')) if manifest.exists() else {}
    combat = options.get('combatReceipts') is True
    if max_remote_age_ms is not None and not combat:
        raise ValueError('Remote age check requires a run with combatReceipts enabled')
    attackers = options.get('attackers', 200)
    metrics = remote_receipts(receipts, client / 'rendered-roster.csv', max_remote_age_ms=max_remote_age_ms, attackers=attackers)
    if combat:
        if 'attack_samples' not in metrics:
            raise ValueError('Missing combat receipt window')
        with (data / 'frames.csv').open(encoding='utf-8-sig', newline='') as f:
            attack_rows = [r for r in csv.DictReader(f) if r['phase'] == '5']
            attacks = [int(r['montages']) for r in attack_rows]
        with receipts.open(encoding='utf-8-sig', newline='') as f:
            actors = list(csv.DictReader(f))
            counts_by_actor = [int(r['attack_samples']) for r in actors if int(r['attack_samples']) > 0]
        if attack_rows and any(k.startswith('receipt_') for k in attack_rows[0]):
            trace = receipt_frames(attack_rows, actors)
            metrics['attack_stale_frame_count'] = sum(1 for r in trace if r[3])
            metrics['attack_peak_simultaneous_over250'] = max(r[3] for r in trace)
            metrics['attack_observations_over250'] = sum(r[3] for r in trace)
            metrics['attack_observations'] = sum(r[1] for r in trace)
        # The local actor may contribute one montage to any nonempty frame.
        if (not attacks or max(attacks) != attackers or len(counts_by_actor) != attackers - 1 or
                min(counts_by_actor) < attacks.count(attackers) or max(counts_by_actor) > sum(n > 0 for n in attacks)) or not (
                sum(max(0, n - 1) for n in attacks) <= sum(counts_by_actor) <= sum(min(n, attackers - 1) for n in attacks)):
            raise ValueError('Combat receipts disagree with observed montages')
    with (data / 'motion-observer-phase4.csv').open(encoding='utf-8-sig', newline='') as f:
        observers = [r for r in csv.DictReader(f) if r['role'] == '1']
    counts = {int(r['actor_id']): int(r['samples']) for r in observers
              if r['identity_stable'] == '1' and r['phase'] == '4' and r['invalid_samples'] == '0'}
    with receipts.open(encoding='utf-8-sig', newline='') as f:
        totals = {int(r['actor_id']): int(r['total']) for r in csv.DictReader(f)}
    if len(observers) != 199 or counts != totals:
        raise ValueError('Remote receipt cohort disagrees with phase 4 motion observers')
    if options.get('renderedPublicMotionProbe') is True:
        if not combat or options.get('renderedFullRoster') is not True or options.get('renderedGroundCombat') is not True:
            raise ValueError('Public motion comparison requires full ground combat evidence')
        metrics['public_motion_probe'] = public_motion_probe(root / 'Server/public-motion.csv')
    return metrics


def mixed_statistics(run):
    """Keep frame, server-tick and per-actor distributions on their own sample sets."""
    if not (run.get('mixed_combat', {}).get('profile') and run.get('attack_server_window')
            and run.get('remote_receipts', {}).get('attack_max_age_ms')):
        raise ValueError('Expected a mixed client profile with server and remote receipt evidence')
    mixed = run['mixed_combat']
    profile = mixed['profile']
    window = profile['mixed']
    phases = run['phases']
    for name, dist in [('move_steady', phases['move_pivot']['distribution']['steady']),
                       *phases['jump_land']['distribution'].items(),
                       ('mixed', window), ('recovery', profile['after_last_montage'])]:
        if not dist:
            raise ValueError(f'Missing required client window: {name}')
        yield name, 'frame_delta_ms', dist['frame_delta_ms']
    for key in ('gt_ms', 'render_ms', 'rhi_ms', 'gpu_ms'):
        yield 'mixed', key, window[key]
    for key, values in profile['scopes'].items():
        yield 'client_csv', key, values
    for key, values in mixed.get('work', {}).items():
        yield 'mixed_work', key, values
    for key, values in run['remote_receipts'].items():
        if key in ('attack_max_age_ms', 'attack_onset_age_ms', 'first_montage_ms'):
            yield 'remote', key, values
    server = run['attack_server_window']
    yield 'server', 'server_phase_frame_ms', server['server_phase_frame_ms']
    for key, values in server['server_phase_scopes'].items():
        yield 'server_csv', key, values
    timing = run.get('local_delivery_timing', {}).get('5')
    if timing:
        if timing.get('decoded_actors_per_batch'):
            yield 'delivery', 'decoded_actors_per_batch', timing['decoded_actors_per_batch']
        for tier, ages in run.get('attack_age_by_animation_distance', {}).items():
            yield 'remote', f'attack_max_age_ms_distance_{tier}', ages
        for key, values in timing['actor_peak_gaps_ms'].items():
            if values is not None:
                yield 'delivery', key + '_max_gap_ms', values
        for key in ('decode_minus_batch_end_ms', 'observation_after_decode_ms'):
            yield 'delivery', key, timing[key]


def write_mixed_statistics(runs, stream):
    writer = csv.writer(stream, lineterminator='\n')
    columns = ('samples', 'mean', 'minimum', 'maximum', 'p50', 'p95', 'p99')
    writer.writerow(('run', 'window', 'counter', *columns))
    seen = set()
    for run in runs:
        name = run['manifest']['run']
        if name in seen:
            raise ValueError(f'Duplicate run: {name}')
        seen.add(name)
        for window, key, values in mixed_statistics(run):
            writer.writerow((name, window, key, values['samples'],
                             *(format(values[k], '.6f') for k in columns[1:])))


def check_event_limits(runs, limits):
    """CI budgets apply to each verified run, never an average across repetitions."""
    bounds = {}
    for item in limits:
        path, sep, text = item.partition('=')
        if (not sep or path in bounds or path.split('.')[0] not in
                ('phases', 'mixed_combat', 'remote_receipts', 'attack_server_window', 'connection_window')):
            raise ValueError('Expected a distinct measured path and upper bound: ' + item)
        limit = float(text)
        if not math.isfinite(limit) or limit < 0:
            raise ValueError('Invalid upper bound: ' + item)
        bounds[path] = limit
    if not bounds or not runs:
        raise ValueError('Require measured runs and at least one budget')
    failures = []
    for run in runs:
        for path, limit in bounds.items():
            value = run
            for key in path.split('.'):
                if not isinstance(value, dict) or key not in value:
                    raise ValueError(f"{run['run']}: missing measurement {path}")
                value = value[key]
            if type(value) not in (float, int) or not math.isfinite(value) or value < 0:
                raise ValueError(f"{run['run']}: invalid measurement {path}")
            if value > limit:
                failures.append(dict(run=run['run'], metric=path, measured=value, limit=limit))
    return dict(upper_bounds=bounds, failures=failures, passed=not failures)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runs', type=Path, nargs='+')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--mixed-statistics', action='store_true',
                        help='Write per-run mixed combat, movement, client, server and delivery statistics as CSV')
    parser.add_argument('--limit', action='append', metavar='METRIC=MAX',
                        help='Repeatable per-run event budget, e.g. mixed_combat.profile.mixed.frame_delta_ms.p95=25')
    parser.add_argument('--event-scopes', action='store_true',
                        help='Join full jump and attack phases to network client CSV and report per-window waits')
    parser.add_argument('--diagnose-observer', action='store_true',
                        help='Print ground attack events even on failed runs. No performance output.')
    parser.add_argument('--schedule', action='store_true', help='Validate GameThread Schedule/Dispatch.csv against frames.csv')
    parser.add_argument('--receipts-only', action='store_true', help='Verify the remote roster before finalizing the network verdict')
    parser.add_argument('--max-remote-age-ms', type=float,
                        help='With --receipts-only, fail if any observed jump or combat state exceeds this local age')
    args = parser.parse_args()
    if args.mixed_statistics and (not args.event_scopes or not args.output or args.output.suffix.lower() != '.csv'):
        parser.error('--mixed-statistics requires --event-scopes and a CSV output path')
    if args.limit and not args.event_scopes:
        parser.error('--limit requires --event-scopes')
    if args.max_remote_age_ms is not None and (not args.receipts_only or not math.isfinite(args.max_remote_age_ms)
                                               or args.max_remote_age_ms <= 0):
        parser.error('--max-remote-age-ms requires --receipts-only and a finite positive limit')
    if args.receipts_only:
        if args.output or args.schedule or args.event_scopes or args.diagnose_observer or len(args.runs) != 1:
            parser.error('Receipt verification requires a single run without other options.')
        metrics = validate_remote_cohort(args.runs[0], max_remote_age_ms=args.max_remote_age_ms)
        print(json.dumps(metrics, allow_nan=False))
        raise SystemExit(1 if args.max_remote_age_ms is not None and not metrics['remote_age_check']['passed'] else 0)
    if args.diagnose_observer:
        if args.output or args.schedule or args.event_scopes:
            parser.error('Observer diagnosis is read-only and cannot export a performance report.')
        print(json.dumps([summarize(path, diagnose_observer=True) for path in args.runs],
                         ensure_ascii=False, indent=2, allow_nan=False))
        raise SystemExit(0)
    if not args.output:
        parser.error('--output is required for performance reports')
    result = dict(method='p50 median; p95/p99 nearest rank. Separate runs retain their variance. '
                         'Report first attack second separately. Exclude first 1s per phase, screenshot request frame and next 2 frames. '
                         'Network jump event_windows include onset, excluding captures and the next 2 frames. '
                         'GroundCombat, active_including_onset and full_phase include the first second but still exclude captures. '
                         'full_phase includes recovery. Its any_remote subset requires at least one active remote observation. '
                         'Attack uses requested simultaneous montage count. Window includes inactive frames. Role and stress cap are per run. Network attack requires fully rendered simultaneous samples including onset.',
                  runs=[summarize(path, schedule=args.schedule, events=args.event_scopes) for path in args.runs])
    if args.limit:
        try:
            result['budgets'] = check_event_limits(result['runs'], args.limit)
        except ValueError as error:
            parser.error(str(error))
    if args.mixed_statistics:
        stream = io.StringIO()
        try:
            write_mixed_statistics(result['runs'], stream)
        except ValueError as error:
            parser.error(str(error))
        try:
            with args.output.open('x', newline='', encoding='utf-8') as out:
                out.write(stream.getvalue())
        except FileExistsError:
            parser.error('Choose a new CSV output path to preserve prior measurements')
    else:
        args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False)+'\n', encoding='utf-8')
    if args.limit and not result['budgets']['passed']:
        print(json.dumps(result['budgets'], allow_nan=False))
        raise SystemExit(1)
