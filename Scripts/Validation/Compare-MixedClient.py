"""Compare replicated mixed-observer A/B pairs. Report trade-offs, never auto-adopt a setting."""
import argparse
import csv
import json
import re
import runpy
import statistics
from collections import Counter
from pathlib import Path

summarize = runpy.run_path(str(Path(__file__).with_name('Summarize-MoverCrowd.py')))['summarize']
PER_RUN = {'run', 'port', 'scratchRoot', 'serverUserDirectory', 'clientUserDirectories'}
COMBINED = 'renderedAnimationPair'


def contrast(manifest, axis):
    """Permit only the predeclared pair of policies when explicitly requested."""
    if axis != COMBINED:
        return manifest
    result = manifest.copy()
    pair = (result.pop('renderedEvaluationPriority'), result.pop('renderedGroundPrediction'))
    if COMBINED in result or pair not in (('Engine', 1), ('Normal', 2)):
        raise ValueError('Expected Engine/1 or Normal/2')
    result[COMBINED] = pair
    return result


def comparable(manifests, axis):
    manifests = [contrast(m, axis) for m in manifests]
    if len(manifests) < 4 or len(manifests) % 2:
        raise ValueError('Supply at least two complete pairs')
    ref = manifests[0]
    if axis in PER_RUN or (not axis.startswith('rendered') and axis != 'serverEngagementPriority') or axis not in ref:
        raise ValueError('Expected a single recorded rendered option')
    if any(axis not in m for m in manifests):
        raise ValueError('Missing contrast setting')
    a, b = ref[axis], manifests[1][axis]
    if a == b or not ref.get('sourceProvenance', {}).get('binaries'):
        raise ValueError('Missing contrast or runtime provenance')
    order = []
    for index in range(0, len(manifests), 2):
        pair = tuple(m[axis] for m in manifests[index:index+2])
        if pair not in ((a, b), (b, a)):
            raise ValueError('Each pair must contain both variants')
        order.append(pair == (a, b))
    if all(order):
        raise ValueError('Reverse the order at least once')
    if len(set(m['run'] for m in manifests)) != len(manifests):
        raise ValueError('Duplicate run')
    for m in manifests:
        for key in (set(m) | set(ref)) - PER_RUN - {axis}:
            if key not in ref or key not in m or m[key] != ref[key]:
                raise ValueError(f"Unmatched {key} in {m['run']}")
    return a, b


def effective_ground_policy(lines, requested):
    observed = set()
    pattern = re.compile(r'ProjectJ\.Mover\.PreparedGroundPrediction\s*=\s*"(\d+)"\s+LastSetBy:\s*(\w+)')
    for line in lines:
        match = pattern.search(line)
        if match:
            observed.add((int(match[1]), match[2]))
    if len(observed) != 1:
        raise ValueError('Missing or ambiguous applied ground policy')
    value, source = observed.pop()
    if requested == -1:
        if source not in ('SystemSettingsIni', 'Constructor'):
            raise ValueError('Expected the project or compiled default')
    elif (value, source) != (requested, 'Console'):
        raise ValueError('Requested ground policy did not take effect')
    return value


def verify_priority(lines, variant):
    pattern = re.compile(r'TaskGraph\.TaskPriorities\.ParallelAnimationEvaluationTask\s*=\s*"(\w+)"\s+LastSetBy:\s*(\w+)')
    transition = re.compile(r'DenseEvaluationPriority active=([01]) value=(\w+)')
    observed, changes = set(), []
    for line in lines:
        if match := pattern.search(line):
            observed.add(match.groups())
        if match := transition.search(line):
            changes.append(match.groups())
    expected = {'Engine': {('hnn', 'Constructor'), ('hnh', 'Constructor')},
                'Dense': {('hnn', 'Constructor'), ('hnh', 'Constructor')},
                'Normal': {('nnh', 'Console')}}
    if len(observed) != 1 or not observed.issubset(expected.get(variant, set())):
        raise ValueError('Missing or inconsistent animation evaluation priority')
    if variant == 'Dense':
        cycle = [('1', 'nnh'), ('0', next(iter(observed))[0])]
        if not changes or changes != cycle * (len(changes) // 2):
            raise ValueError('Missing or unbalanced dense priority activation and restoration')
    elif changes:
        raise ValueError('Unexpected automatic priority change')


def verify_translation(lines, variant, method='Inherit'):
    """Read console replies, never the echoed command line. Keep visibility policy fixed."""
    limit = 'r.RHICmd.ParallelTranslate.MaxCommandsPerTranslate'
    expected = {
        limit: '256' if variant == 'Baseline' else variant,
        'r.RHICmd.ParallelTranslate.Enable': 'true',
        'r.RHICmd.ParallelTranslate.BatchSubmissions': 'false',
        'r.NumBufferedOcclusionQueries': '1', 'r.AllowOcclusionQueries': 'true',
        'r.HZBOcclusion': '0', 'r.RDG.ParallelExecute': '2', 'rhi.UseSubmissionThread': '2'}
    found = set()
    pattern = re.compile(r'^(?:\[[^\]]*\]){2}([\w.]+)\s*=\s*"([^"]+)"\s+LastSetBy:\s*(\w+)\s*$')
    for line in lines:
        match = pattern.match(line)
        if match and match[1] in expected:
            found.add(match.groups())
    override = {limit} if variant != 'Baseline' else set()
    if method == 'HZB' and variant == 'Baseline':
        expected['r.HZBOcclusion'] = '1'
        override.add('r.HZBOcclusion')
    elif method != 'Inherit':
        raise ValueError('Expected a separate HZB comparison')
    required = {(k, v, 'Console' if k in override else 'Constructor')
                for k, v in expected.items()}
    if found != required or variant not in ('Baseline', '64', '1024'):
        raise ValueError(f'Unverified translation or occlusion settings: {found ^ required}')
    return int(expected[limit])


def verify_skeletal_support(lines, variant):
    """Check the startup switch separately from the scalable runtime geometry switch."""
    pattern = re.compile(r'^(?:\[[^\]]*\]){2}r\.RayTracing\.Geometry\.SupportSkeletalMeshes\s*=\s*"(\d+)"\s+LastSetBy:\s*(\w+)\s*$')
    found = {match.groups() for line in lines if (match := pattern.match(line))}
    if variant not in (0, 1) or found != {(str(variant), 'SystemSettingsIni')}:
        raise ValueError('Missing or inconsistent skeletal ray tracing startup override')
    return variant


def describe(root, run, axis):
    manifest = run['manifest']
    variant = effective = contrast(manifest, axis)[axis]
    render_trial = axis in ('renderedTranslateLimit', 'renderedOcclusionMethod')
    skeletal_trial = axis == 'renderedSkeletalRayTracingSupport'
    if skeletal_trial:
        with (root/'Client1.log').open(encoding='utf-8-sig', errors='replace') as log:
            effective = verify_skeletal_support(log, variant)
    if render_trial:
        limit, method = manifest['renderedTranslateLimit'], manifest.get('renderedOcclusionMethod', 'Inherit')
        with (root/'Client1.log').open(encoding='utf-8-sig', errors='replace') as log:
            actual = verify_translation(log, limit, method)
        if axis == 'renderedOcclusionMethod' and limit != 'Baseline':
            raise ValueError('Expected a fixed translation policy')
        effective = method if axis == 'renderedOcclusionMethod' else actual
        if manifest['renderedEvaluationPriority'] != 'Dense':
            raise ValueError('Expected automatic dense evaluation for translation tests')
        with (root/'Client1.log').open(encoding='utf-8-sig', errors='replace') as log:
            verify_priority(log, 'Dense')
    if axis in ('renderedGroundPrediction', COMBINED):
        with (root/'Client1.log').open(encoding='utf-8-sig', errors='replace') as log:
            value = effective_ground_policy(log, manifest['renderedGroundPrediction'])
            effective = (variant[0], value) if axis == COMBINED else value
    if axis in ('renderedEvaluationPriority', COMBINED):
        with (root/'Client1.log').open(encoding='utf-8-sig', errors='replace') as log:
            verify_priority(log, manifest['renderedEvaluationPriority'])
    if (not all(manifest.get(k) for k in ('renderedFullRoster', 'renderedGroundCombat',
            'renderedNoScreenshots', 'renderedMixedCombat', 'renderedClientCSV')) or
            any(manifest.get(k) for k in ('trace', 'renderedTaskTrace', 'renderedEvaluationOwners'))
            or run['verification'].get('renderedValidation', {}).get('clientTraceBytes') or (root/'Client1.utrace').exists()):
        raise ValueError('Expected a full untraced mixed observer')
    mixed = run['mixed_combat']
    profile = mixed['profile']
    scopes, window = profile['scopes'], profile['mixed']
    policy = manifest.get('renderedEvaluationPriority')
    observed = scopes.get('ProjectJDenseEvaluationPriority')
    if policy == 'Dense' or (policy == 'Engine' and observed is not None):
        required = int(policy == 'Dense')
        if not observed or observed['minimum'] != required or observed['maximum'] != required:
            raise ValueError('Dense priority was not stable throughout the mixed workload')
    frames = Counter(mixed['frame_ids'])
    with (root/'Client1/Rendered/frames.csv').open(encoding='utf-8-sig') as f:
        rows = [r for r in csv.DictReader(f) if int(r['trajectory_interval_end_frame']) in frames]
    if not rows or Counter(int(row['trajectory_interval_end_frame']) for row in rows) != frames or max(frames.values()) != 1:
        raise ValueError('Incomplete frame evidence')
    counts = {k: sorted({int(row[k]) for row in rows}) for k in (
        'direct_bodies', 'retarget_bodies', 'rendered_actors', 'gameplay_pose_requests',
        'remote_visual_pose_requests', 'remote_pose_holds', 'local_body_lod', 'nanite_parts',
        'cloth_parts', 'weapon_visible', 'body_lod0', 'cloth_simulations', 'cloth_reduced_parts',
        'local_cloth_execution_authoring_mismatches', 'local_max_render_lod', 'compact_mismatches')}
    if counts['local_cloth_execution_authoring_mismatches'] != [0] or counts['compact_mismatches'] != [0]:
        raise ValueError('Mixed frames contain authoring or pose mismatches')
    costs = {k: scopes[k]['mean'] for k in ('AnimationParallelEvaluation/NumberOfTasks',
        'Animation/AllWorkers/WorkerThreadTickTime', 'Exclusive/GameThread/Animation',
        'GameThread/ProjectJLeaderTickPose', 'GameThread/ProjectJLeaderCompletion',
        'RHI/DrawCalls', 'PhysicalUsedMB', 'GPUMem/LocalUsedMB', 'GameThread/ProjectJModularBounds',
        'ProjectJBoundsNativeFirst') if k in scopes}
    durations = [float(row['trajectory_gt_ms_interval']) for row in rows]
    if render_trial or skeletal_trial:
        tasks = scopes['AnimationParallelEvaluation/NumberOfTasks']
        if tasks['minimum'] != 232 or tasks['maximum'] != 232:
            raise ValueError('Mixed evaluation count changed')
        if render_trial or manifest.get('renderedTranslateLimit', 'Inherit') != 'Inherit':
            for phase in ('move_pivot', 'jump_land', 'attack'):
                for k, sample in run['phases'][phase]['render_sync'].items():
                    costs.update({f'{phase}.{k}.{s}': sample[s] for s in ('mean', 'p95', 'maximum')})
        for k in ('Exclusive/RenderThread/EventWait/Visibility', 'RenderThreadIdle/GPUQuery',
                  'Exclusive/RenderThread/InitViews_Scene', 'Exclusive/RenderThread/EventWait'):
            if k in scopes:
                costs.update({k+'.'+s: scopes[k][s] for s in ('mean', 'p95', 'maximum')})
    calls = [int(row['trajectory_gt_calls_interval']) for row in rows]
    if axis in ('renderedGroundPrediction', COMBINED) and any(n != int(row['direct_bodies']) for n, row in zip(calls, rows)):
        raise ValueError('Expected one trajectory query per body for this ground comparison')
    costs['trajectory_gt_ms'] = statistics.mean(durations)
    costs['trajectory_gt_median_ms'] = statistics.median(durations)
    if sum(calls):
        costs['trajectory_gt_us_per_call'] = 1000 * sum(durations) / sum(calls)
    values = {'move': run['phases']['move_pivot']['distribution']['steady']['frame_delta_ms'],
              **{k: v['frame_delta_ms'] for k, v in run['phases']['jump_land']['distribution'].items()},
              **{k: window[k] for k in ('frame_delta_ms', 'gt_ms', 'render_ms', 'gpu_ms', 'rhi_ms')},
              'recovery': profile['after_last_montage']['frame_delta_ms'],
              'server': run['attack_server_window']['server_phase_frame_ms'],
              'age': run['remote_receipts']['attack_max_age_ms']}
    for label, dist in values.items():
        costs.update({label + '.' + stat: dist[stat] for stat in ('mean', 'p95', 'p99', 'maximum')})
    if axis == 'serverEngagementPriority':
        if variant not in (0, 1) or run['engagement']['active_actors'] != 200:
            raise ValueError('Expected a verified 200-actor CombatActive wave')
        for band in ('near', 'far', 'peer'):
            group = run['engagement'][band]
            for metric in ('input_to_montage_ms', 'attack_max_age_ms', 'decode_ms'):
                if group[metric]:
                    for stat in ('mean', 'p95'):
                        costs[f'{band}.{metric}.{stat}'] = group[metric][stat]
    return dict(run=manifest['run'], variant=variant, effective=effective, counts=counts,
                frames=len(frames), trajectory_calls=sum(calls),
                over_60=window['over_60hz']['count'], over_30=window['over_30hz']['count'],
                age_over_250=run['remote_receipts']['attack_actors_over_250ms'], metrics=costs)


def compare(roots, axis):
    reports = [summarize(p, events=True) for p in roots]
    a, b = comparable([r['manifest'] for r in reports], axis)
    cases = [describe(p, r, axis) for p, r in zip(roots, reports, strict=True)]
    if len({r['effective'] for r in cases}) != 2 or len({(r['variant'], r['effective']) for r in cases}) != 2:
        raise ValueError('Two consistent applied variants are required')
    if any(case['counts'] != cases[0]['counts'] for case in cases):
        raise ValueError('Mixed visibility, pose, LOD, clothing or equipment populations differ')
    pairs = [sorted(cases[i:i+2], key=lambda r: r['variant'] != a) for i in range(0, len(cases), 2)]
    deltas = {}
    for key in sorted(set.intersection(*(set(row['metrics']) for row in cases))):
        differences = [y['metrics'][key]-x['metrics'][key] for x, y in pairs]
        deltas[key] = dict(b_minus_a=differences, median=statistics.median(differences))
    return dict(axis=axis, baseline=a, candidate=b, runs=cases, differences=deltas)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--axis', required=True)
    parser.add_argument('roots', type=Path, nargs='+')
    args = parser.parse_args()
    print(json.dumps(compare(args.roots, args.axis), indent=2, allow_nan=False))
