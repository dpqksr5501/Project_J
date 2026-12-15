"""Join opt-in native TaskTrace records to Unreal Insights and the validated combat cohort."""
import argparse
import bisect
import csv
import hashlib
import json
import math
import runpy
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path


def stats(values):
    v = sorted(values)
    return dict(n=len(v), mean=statistics.mean(v), p95=v[math.ceil(len(v)*.95)-1], max=v[-1]) if v else None


def union_ms(intervals):
    end = total = 0.
    for a, b in sorted(intervals):
        total += max(0., b-max(a, end))
        end = max(b, end)
    return total*1000


def read_graph(path, frames):
    prereq, tags, work = defaultdict(list), defaultdict(list), defaultdict(list)
    scheduled = {}
    starts, waiting = defaultdict(list), defaultdict(list)
    tasks, waits, names, threads = {}, defaultdict(list), {}, {}
    with path.open(encoding='utf8') as stream:
        if next(stream).strip() != 'event\ttime_s\tthread\tpayload':
            raise ValueError('Unexpected task export')
        for line in stream:
            e, clock, tid, *args = line.rstrip('\r\n').split('\t')
            at, th = float(clock), int(tid)
            if e == 'E':
                prereq[int(args[1])].append(int(args[0]))
            elif e == 'W':
                waiting[th].append((at, list(map(int, args))))
            elif e == 'R':
                if waiting[th]:
                    a, targets = waiting[th].pop()
                    waits[th].append((a, at, targets))
            elif e in ('V', 'M'):
                current = starts[th][-1] if starts[th] else None
                if e == 'V':
                    work[int(args[0])].append((at, current))
                elif int(args[0]) in frames:
                    tags[int(args[0])].append((at, th, int(args[1]), int(args[2]), current))
            else:
                task = int(args[0])
                if e == 'L':
                    names[task] = sys.intern(args[1])
                elif e == 'Q':
                    scheduled[task] = (th, starts[th][-1] if starts[th] else None)
                elif e == 'S':
                    threads[task] = th
                    starts[th].append(task)
                elif e == 'F':
                    # The short capture starts inside live tasks. Do not guess their caller.
                    if starts[th] and starts[th].pop() != task:
                        starts[th].clear()
                elif e != 'C':
                    raise ValueError('Unknown task event')
                tasks.setdefault(task, {})[e] = at
    for samples in work.values():
        samples.sort()
    return prereq, tags, work, tasks, waits, names, threads, scheduled


def match_pairs(frames, gt, prereq, tags, work, tasks, threads):
    pairs = {}
    used = set()
    roster = None
    for frame in frames:
        marks = tags[frame]
        keys = {(mesh, role) for _, _, mesh, role, _ in marks}
        if (Counter(x[3] for x in marks) != {1: 1, 2: 199, 3: 32} or
                len({x[2] for x in marks}) != 232 or (roster is not None and keys != roster)):
            raise ValueError(f'Unstable role or mesh coverage at {frame}')
        roster = keys
        for at, th, mesh, role, done in marks:
            if th != gt or done is None or done in pairs:
                raise ValueError(f'Invalid completion at {frame}')
            b = tasks[done]
            samples = work[mesh]
            index = bisect.bisect_right(samples, (at, math.inf)) - 1
            if index < 0:
                raise ValueError(f'Missing worker marker for {mesh} at {frame}')
            when, worker = samples[index]
            if worker is None or worker in used or threads[worker] == gt or prereq[done] not in ([], [worker]):
                raise ValueError(f'Ambiguous worker for {mesh} at {frame}')
            a = tasks[worker]
            if (not (a['L'] <= a['Q'] <= a['S'] <= when <= a['F'] <= b['S'] <= at <= b['F'])
                    or not b['L'] <= b['Q'] <= b['S'] or (not prereq[done] and a['F'] > b['Q'])):
                raise ValueError(f'Invalid task order at {frame}, {worker}/{done}')
            used.add(worker)
            pairs[done] = (frame, role, mesh, worker)
    return pairs


def read_lanes(path, lanes, gt, tags, render_fences=None):
    """ExportTimingEvents uses preorder. Subtract direct children, not all descendants."""
    marks = sorted((row[0], frame) for frame, rows in tags.items() for row in rows)
    frame_times, current, stacks = {}, {}, defaultdict(list)
    totals = defaultdict(Counter)
    sleeps = defaultdict(list)
    with path.open(encoding='utf-8-sig') as stream:
        if next(stream).strip() != 'ThreadId,TimerName,StartTime,EndTime,Depth':
            raise ValueError('Unexpected Insights columns')
        for line in stream:
            ident, body = line.split(',', 1)
            th = int(ident)
            if th not in lanes:
                continue
            name, start, end, depth = body.rsplit(',', 3)
            a, b, d = float(start), float(end), int(depth)
            if b < marks[0][0] - .15 or a > marks[-1][0] + .15:
                continue
            if th == gt and name == 'Frame':
                first = bisect.bisect_left(marks, (a, -1))
                last = bisect.bisect_right(marks, (b, math.inf))
                if last > first:
                    frame = marks[first][1]
                    if last-first != 232 or marks[last-1][1] != frame or frame in frame_times:
                        raise ValueError('Completion crosses GT frame boundary')
                    frame_times[frame] = (a, b)
                current[th] = b if last > first else -1
            if th == gt and a >= current.get(th, -1):
                continue
            stack = stacks[th]
            while stack and stack[-1][0] >= d:
                stack.pop()
            if th == gt and (name == 'Frame' or stack):
                if stack:
                    totals[th][stack[-1][1]] -= b-a
                totals[th][name] += b-a
            if name in ('WaitForTasks', 'FTaskBase::WaitImpl_StateChangeEvent_WaitFor'):
                sleeps[th].append((a, b, name, tuple(entry[1] for entry in stack[-5:])))
            # GT may process tasks inside this scope. Track elapsed time separately from CPU idle.
            if (render_fences is not None and th == gt and name == 'GameThreadWaitForTask'
                    and any(t == 'Sync_RenderingThread' for _, t in stack)):
                render_fences.append((a, b))
            stack.append((d, name))
    if set(frame_times) != set(tags):
        raise ValueError('Missing GT frame in Insights')
    return frame_times, sleeps, totals[gt]

def overlaps(jobs, intervals):
    """Intersect with sorted, merged intervals on one CPU lane. Jobs may nest."""
    merged = []
    for a, b in sorted(intervals):
        if b < a:
            raise ValueError('Negative wait interval')
        if merged and merged[-1][1] >= a:
            merged[-1] = (merged[-1][0], max(b, merged[-1][1]))
        else:
            merged.append((a, b))
    ends = [b for _, b in merged]
    for start, finish, task in jobs:
        index = bisect.bisect_right(ends, start)
        duration = 0.
        while index < len(merged) and merged[index][0] < finish:
            a, b = merged[index]
            duration += min(b, finish) - max(a, start)
            index += 1
        if duration > 0.:
            yield task, duration * 1000


def worker_waits(path, workers, tasks, threads, waits, windows, names):
    spans, jobs = defaultdict(list), defaultdict(list)
    for worker in workers:
        jobs[threads[worker]].append((tasks[worker]['S'], tasks[worker]['F'], worker))
    min_start = min(min(a for a, _ in windows.values()), min(tasks[w]['S'] for w in workers))
    max_end = max(max(b for _, b in windows.values()), max(tasks[w]['F'] for w in workers))
    syncs, types = [], Counter()
    with path.open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            tid, name = int(row['ThreadId']), row['TimerName']
            a, b = float(row['StartTime']), float(row['EndTime'])
            if b <= min_start or a >= max_end:
                continue
            spans[tid].append((a, b, name))
            types[name] += 1
            if name == 'SyncPoint_Wait':
                syncs.append((a, b, tid))
    if not types:
        raise ValueError('Missing worker CPU wait markers')
    result = dict(timer_counts=dict(types))
    for name, source in [('cpu', spans), ('task_trace', waits)]:
        durations = [pair for th, tasks_on_lane in jobs.items()
                     for pair in overlaps(tasks_on_lane, ((s, e) for s, e, *_ in source.get(th, [])))]
        result[name] = dict(evaluations=len(durations), ms=stats([t for _, t in durations]),
                            longest=max(durations, key=lambda pair: pair[1], default=None))
    result['sync_per_gt_ms'] = stats([union_ms((max(lo, a), min(hi, b)) for a, b, _ in syncs if a < hi and b > lo)
                                      for lo, hi in windows.values()])
    result['longest_sync'] = max(syncs, key=lambda span: span[1]-span[0], default=None)
    if result['longest_sync']:
        start, finish, tid = result['longest_sync']
        result['enclosing_timers'] = [name for a, b, name in spans[tid] if a <= start and finish <= b]
        result['enclosing_tasks'] = [
            dict(task=key, name=names.get(key), timings=tasks[key])
            for key, lane in threads.items() if lane == tid and tasks[key]['S'] <= start
            and finish <= tasks[key].get('F', -1)]
    return result


def next_started(thread, end, tasks, threads, names, scheduled, prereq):
    following = [(task['S'], tid) for tid, task in tasks.items()
                 if threads.get(tid) == thread and task['S'] >= end]
    if not following:
        return None
    start, tid = min(following)
    queued_on, caller = scheduled.get(tid, (None, None))
    return dict(task=tid, name=names.get(tid), after_ms=(start-end)*1000, timings=tasks[tid],
                scheduled_on=queued_on, in_task=caller, in_task_name=names.get(caller),
                caller_prerequisites=prereq.get(caller, []))


def render_sync(folder, windows, lanes, sleeps, render_fences):
    """Measure only overlap on the Insights clock. A time overlap is not a GPU fence identity."""
    with (folder/'Threads.csv').open(encoding='utf-8-sig') as f:
        gfx, = [int(r['Id']) for r in csv.DictReader(f)
                if r['Group'] == 'GPU' and r['Name'].endswith('-Graphics0')]
    rt, = [k for k, name in lanes.items() if name.startswith('RenderThread')]
    rhi, = [k for k, name in lanes.items() if name.startswith('RHIThread')]
    gpu = []
    with (folder/'Graphics.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            if int(r['ThreadId']) == gfx and r['TimerName'] == 'ViewOcclusionTests':
                a, b = float(r['StartTime']), float(r['EndTime'])
                if math.isfinite(a) and math.isfinite(b) and a < b:
                    gpu.append((a, b))
    if not gpu or not any(a < hi and b > lo for lo, hi in windows.values() for a, b in gpu):
        raise ValueError('No graphics queue occlusion scopes in combat')
    outer = 'GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack'
    inner = 'RHIGetRenderQueryResult_GPU_Wait'
    parents, query = {}, []
    with (folder/'WorkerWaits.csv').open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            th, name = int(row['ThreadId']), row['TimerName']
            a, b, d = float(row['StartTime']), float(row['EndTime']), int(row['Depth'])
            if name in (outer, inner):
                parents[th, name] = a, b, d
            elif name == 'SyncPoint_Wait' and (th, outer) in parents and (th, inner) in parents:
                x, y, i = parents[th, outer]
                u, v, j = parents[th, inner]
                if x <= u <= a < b <= v <= y and i < j < d and math.isfinite(b):
                    query.append((a, b))
    visible = [(a, b) for a, b, _, parent in sleeps[rt] if 'WaitForVisibilityTasks' in parent]
    world = [(a, b) for a, b, _, parent in sleeps[rt] if 'WorldTick' in parent]
    idle = [(a, b) for a, b, _, _ in sleeps[rhi]]

    def cut(spans, bounds):
        return [(max(a, x), min(b, y)) for a, b in spans for x, y in bounds if a < y and b > x]

    results = defaultdict(list)
    for interval in windows.values():
        w = cut(query, [interval])
        blocking = cut(w, visible)
        world_wait = cut(world, [interval])
        triple = cut(blocking, idle)
        for name, spans in [('query_wait', w), ('rt_visibility_wait', cut(visible, [interval])),
                            ('rt_world_tick', world_wait), ('rhi_and_rt_world_tick', cut(world_wait, idle)),
                            ('gt_render_fence_scope', cut(render_fences, [interval])),
                            ('gt_fence_and_rhi_and_rt_and_query', cut(triple, render_fences)),
                            ('rt_and_query', blocking), ('rhi_and_rt_and_query', triple),
                            ('gpu_view_tests', cut(gpu, [interval])), ('gpu_tests_during_query', cut(w, gpu))]:
            results[name].append(union_ms(spans))
    return dict(waits=sum(bool(cut([pair], windows.values())) for pair in query),
                frames_with_wait=sum(v > 0 for v in results['query_wait']),
                ms={k: stats(v) for k, v in results.items()})


def analyze(root, include_worker_waits=False):
    summary = runpy.run_path(str(Path(__file__).with_name('Summarize-MoverCrowd.py')))['summarize'](root, events=True)
    if not all(summary['manifest'].get(k) for k in ('renderedEvaluationOwners', 'renderedTaskTrace')):
        raise ValueError('Expected opt-in task tracing')
    frames = summary['mixed_combat']['frame_ids']
    folder = root/'CombatInsights'
    checks = {Path(d['Path']).name: d['Hash'] for d in json.loads((folder/'Hashes.json').read_text(encoding='utf-8-sig'))}
    for path in (root/'Client1.utrace', root/'CombatTasks.tsv', folder/'Lanes.csv', folder/'Threads.csv', folder/'Timers.csv'):
        with path.open('rb') as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest().upper() != checks[path.name]:
                raise ValueError(f'Modified export {path}')
    if include_worker_waits:
        supplement = json.loads((folder/'WorkerWaits.json').read_text(encoding='utf-8-sig'))
        recorded = {Path(row['Path']).name: row['Hash'] for row in supplement}
        with (folder/'WorkerWaits.csv').open('rb') as f:
            if (recorded['Client1.utrace'] != checks['Client1.utrace'] or
                    recorded['WorkerWaits.csv'] != hashlib.file_digest(f, 'sha256').hexdigest().upper()):
                raise ValueError('Unmatched worker wait export')
    with (folder/'Threads.csv').open(encoding='utf-8-sig') as f:
        lanes = {int(r['Id']): r['Name'] for r in csv.DictReader(f)
                 if r['Name'].startswith(('GameThread', 'RenderThread', 'RHIThread'))}
    gt, = [i for i, n in lanes.items() if n == 'GameThread']
    if len(lanes) != 3:
        raise ValueError(f'Expected GT/RT/RHI lanes, got {lanes}')
    prereq, tags, work, tasks, waits, names, threads, scheduled = read_graph(root/'CombatTasks.tsv', frames)
    pairs = match_pairs(frames, gt, prereq, tags, work, tasks, threads)
    render_fences = []
    windows, sleeps, totals = read_lanes(folder/'Lanes.csv', lanes, gt, tags, render_fences)
    metrics, longest, by_frame = defaultdict(list), {}, defaultdict(list)
    workers = {entry[3] for entry in pairs.values()}
    for done, (frame, role, mesh, worker) in pairs.items():
        a, b = tasks[worker], tasks[done]
        by_frame[frame].append((done, worker))
        for label, delta in [('worker_queue',a['S']-a['Q']), ('worker_run',a['F']-a['S']),
                             ('gt_ready_queue',b['S']-b['Q']), ('gt_run',b['F']-b['S'])]:
            metrics[label].append(delta*1000)
        metrics[('owner', 'proxy', 'npc')[role-1]+'_run'].append((a['F']-a['S'])*1000)
        if a['F']-a['S'] > longest.get('seconds', -1):
            longest = dict(seconds=a['F']-a['S'], frame=frame, role=role, mesh=mesh, worker=worker, thread=threads[worker],
                           completion=done, eval_times=a, completion_times=b, edge=bool(prereq[done]))
    trace_waits = {}
    for th, lane in lanes.items():
        cpu, chains = [], []
        for frame in frames:
            lo, hi = windows[frame]
            activity = [(max(lo,s), min(hi,e), name, parent) for s,e,name,parent in sleeps[th] if s<hi and e>lo]
            cpu.extend(activity)
            metrics[lane+'_cpu_wait'].append(union_ms((s,e) for s,e,_,_ in activity))
            overlaps = []
            for a, b, targets in waits[th]:
                if a >= hi or b <= lo:
                    continue
                start, end = max(a, lo), min(b, hi)
                overlaps.append((start,end))
                seen, todo = set(), targets.copy()
                while todo:
                    x = todo.pop()
                    if x not in seen:
                        seen.add(x)
                        todo.extend(prereq.get(x, ()))
                found = [task for task in targets if 'C' in tasks.get(task,{})]
                latest = max(found, key=lambda k: tasks[k]['C'], default=None)
                chains.append(dict(frame=frame, start=a, finish=b, overlap_ms=(end-start)*1000, targets=len(targets),
                                   completed_targets=len(found), latest=latest, latest_lane=threads.get(latest),
                                   latest_name=names.get(latest), timings=tasks.get(latest),
                                   animations=sum(i in pairs for i in seen), evaluations=sum(i in workers for i in seen)))
            metrics[lane+'_native_wait'].append(union_ms(overlaps))
        if not cpu:
            raise ValueError(f'No CPU waits recorded for {lane}')
        trace_waits[lane] = dict(segments=len(chains), with_anim_completion=sum(x['animations']>0 for x in chains),
                                 with_evaluation=sum(x['evaluations']>0 for x in chains),
                                 longest_anim=max((x for x in chains if x['animations'] or x['evaluations']),
                                                  key=lambda x:x['overlap_ms'], default=None),
                                 longest=max(chains, key=lambda x:x['overlap_ms'], default=None),
                                 longest_cpu=max(cpu, key=lambda x:x[1]-x[0]))
        # The CPU segment above is clipped at GT frame boundaries. Only use the
        # actual, unclipped interval to find the next start on this exact lane.
        lo, hi, *_ = trace_waits[lane]['longest_cpu']
        raw = max((s for s in sleeps[th] if s[0] <= lo and s[1] >= hi), key=lambda s: s[1]-s[0])
        trace_waits[lane]['unclipped_cpu'] = raw
        trace_waits[lane]['next_start'] = next_started(th, raw[1], tasks, threads, names, scheduled, prereq)
    if include_worker_waits:
        trace_waits['workers'] = worker_waits(folder/'WorkerWaits.csv', workers, tasks, threads, waits, windows, names)
        if summary['manifest'].get('renderedGpuTrace'):
            with (folder/'Graphics.csv').open('rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest().upper() != checks.get('Graphics.csv'):
                    raise ValueError('Modified graphics export')
            trace_waits['render_sync'] = render_sync(folder, windows, lanes, sleeps, render_fences)
    for frame, jobs in by_frame.items():
        metrics['worker_run_sum'].append(1000*sum(tasks[w]['F']-tasks[w]['S'] for _,w in jobs))
        metrics['gt_run_sum'].append(1000*sum(tasks[d]['F']-tasks[d]['S'] for d,_ in jobs))
        metrics['worker_span'].append(1000*(max(tasks[w]['F'] for _,w in jobs)-min(tasks[w]['S'] for _,w in jobs)))
        metrics['gt_frame'].append(1000*(windows[frame][1]-windows[frame][0]))
    return dict(run=root.name, frames=frames, pairs=len(pairs), edges=sum(bool(prereq[d]) for d in pairs),
                worker_threads=dict(Counter(threads[x[3]] for x in pairs.values())),
                ms={k:stats(v) for k,v in metrics.items()}, longest_worker=longest, waits=trace_waits,
                gt_exclusive_ms={k:s*1000/len(frames) for k,s in totals.most_common(24)})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--worker-waits', action='store_true')
    options = parser.parse_args()
    text = json.dumps(analyze(options.root, options.worker_waits), indent=2, allow_nan=False)
    if options.output:
        with options.output.open('x', encoding='utf8') as f:
            f.write(text+'\n')
    else:
        print(text)
