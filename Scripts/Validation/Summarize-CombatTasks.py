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
                elif e == 'S':
                    threads[task] = th
                    starts[th].append(task)
                elif e == 'F':
                    # The short capture starts inside live tasks. Do not guess their caller.
                    if starts[th] and starts[th].pop() != task:
                        starts[th].clear()
                elif e not in ('C', 'Q'):
                    raise ValueError('Unknown task event')
                tasks.setdefault(task, {})[e] = at
    for samples in work.values():
        samples.sort()
    return prereq, tags, work, tasks, waits, names, threads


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


def read_lanes(path, lanes, gt, tags):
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
            stack.append((d, name))
    if set(frame_times) != set(tags):
        raise ValueError('Missing GT frame in Insights')
    return frame_times, sleeps, totals[gt]

def analyze(root):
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
    with (folder/'Threads.csv').open(encoding='utf-8-sig') as f:
        lanes = {int(r['Id']): r['Name'] for r in csv.DictReader(f)
                 if r['Name'].startswith(('GameThread', 'RenderThread', 'RHIThread'))}
    gt, = [i for i, n in lanes.items() if n == 'GameThread']
    if len(lanes) != 3:
        raise ValueError(f'Expected GT/RT/RHI lanes, got {lanes}')
    prereq, tags, work, tasks, waits, names, threads = read_graph(root/'CombatTasks.tsv', frames)
    pairs = match_pairs(frames, gt, prereq, tags, work, tasks, threads)
    windows, sleeps, totals = read_lanes(folder/'Lanes.csv', lanes, gt, tags)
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
        graph, cpu, chains = [], [], []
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
                graph.append((start,end))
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
    options = parser.parse_args()
    text = json.dumps(analyze(options.root), indent=2, allow_nan=False)
    if options.output:
        with options.output.open('x', encoding='utf8') as f:
            f.write(text+'\n')
    else:
        print(text)
