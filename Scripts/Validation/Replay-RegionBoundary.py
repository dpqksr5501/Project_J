"""Read-only replay for moving the shared edge of two adjacent region workers.

Input is JSON Lines, one record per equally spaced observation, in map order.
The input never contains account data. No connection, SQL or layout mutation.
"""
import argparse
import json
import math
import re
from itertools import accumulate, chain


def prefix(values, count):
    if (not isinstance(values, list) or len(values) != count or
            any(type(x) is not int or x < 0 for x in values)):
        raise ValueError(f'Expected {count} non-negative integer samples')
    return list(accumulate(values, initial=0))


def grid_costs(record, shape, spawns, current):
    """Score two rectangular regions. A worker always keeps its own spawn.

    For every candidate stripe accumulate total and current first-owner cost.
    Prefix differences then give the symmetric difference for either orientation
    in O(1) per cut, including when that worker owns the high-coordinate side.
    """
    width, height = shape
    size = width * height
    layers = []
    for key in ('work_us', 'occupants', 'move_us'):
        values = record.get(key)
        if (not isinstance(values, list) or len(values) != size or
                any(type(v) is not int or v < 0 for v in values)):
            raise ValueError(f'Expected {size} non-negative integers for {key}')
        layers.append(values)
    edges = record.get('edge_us')
    if not isinstance(edges, dict):
        raise ValueError('Grid samples require x and y edge totals')
    work, occupants, moves = layers
    axis, boundary = current
    first_is_low = spawns[0][axis] < spawns[1][axis]
    costs = {}
    for candidate, extent in enumerate(shape):
        edge = edges.get('xy'[candidate])
        prefix(edge, extent - 1)
        a, b = spawns[0][candidate], spawns[1][candidate]
        if a == b:
            continue
        # Start with no cells on the low side of this proposed cut. As it
        # advances, each newly included cell either begins or ceases to move.
        stripes = [0] * extent
        occupant_delta, charge_delta = [0] * extent, [0] * extent
        moved = charge = 0
        for i in range(size):
            y, x = divmod(i, width)
            bucket = y if candidate else x
            owned = ((y if axis else x) < boundary) == first_is_low
            changed = owned == (a < b)
            stripes[bucket] += work[i]
            if changed:
                moved += occupants[i]
                charge += moves[i]
                occupant_delta[bucket] -= occupants[i]
                charge_delta[bucket] -= moves[i]
            else:
                occupant_delta[bucket] += occupants[i]
                charge_delta[bucket] += moves[i]
        total, low = sum(stripes), 0
        for j in range(max(a, b)):
            low += stripes[j]
            moved += occupant_delta[j]
            charge += charge_delta[j]
            if j >= min(a, b):
                costs[candidate, j+1] = (max(low, total-low) + edge[j], moved, charge)
    return costs


def replay(records, split, spawns, budget, *, hold=3, cooldown=5, gain=10, max_moves=16,
           grid=None, axis='x', live=False):
    """Costs use integer microseconds per window. A move is charged immediately."""
    if (any(type(v) is not int for v in (split, budget, hold, cooldown, gain, max_moves, *spawns))
            or not (budget > 0 and hold > 0 and cooldown > 0 and 0 < gain < 100 and max_moves >= 0)):
        raise ValueError('Invalid limits')
    if live and (grid is None or max_moves != 0):
        raise ValueError('Live proposals require a grid and zero occupant moves')
    if grid is None:
        if axis != 'x' or len(spawns) != 2 or not 0 <= spawns[0] < split <= spawns[1]:
            raise ValueError('Invalid strip boundary or spawns')
        initial = split
    else:
        if (len(grid) != 2 or any(type(n) is not int or not 1 <= n <= 4096 for n in grid)
                or grid[0]*grid[1] > 262144 or axis not in ('x','y') or len(spawns) != 4
                or any(not 0 <= v < grid[i % 2] for i, v in enumerate(spawns))):
            raise ValueError('Invalid grid dimensions, axis or spawn coordinates')
        spawns = (spawns[:2], spawns[2:])
        dimension = 'xy'.index(axis)
        a, b = (point[dimension] for point in spawns)
        if not min(a,b) < split <= max(a,b):
            raise ValueError('The initial boundary must separate the spawn cells')
        initial = (dimension, split)

    def describe(cut):
        return cut if grid is None else dict(axis='xy'[cut[0]], cut=cut[1])

    width = None
    current = initial
    preferred, consecutive, next_change = None, 0, 0
    events = []
    baseline, proposed = [], []
    for step, record in enumerate(records):
        if not isinstance(record, dict) or not isinstance(record.get('work_us'), list):
            raise ValueError(f'Invalid sample {step}')
        if grid is not None:
            costs = grid_costs(record, grid, spawns, current)
        else:
            if width is None:
                width = len(record['work_us'])
                if not 2 <= width <= 4096 or width <= spawns[1]:
                    raise ValueError('Spawn cells must be inside the two-region strip')
            work = prefix(record['work_us'], width)
            edges = record.get('edge_us')
            prefix(edges, width - 1)
            occupants = prefix(record.get('occupants'), width)
            relocation = prefix(record.get('move_us'), width)
            costs = {i: (max(work[i], work[-1]-work[i]) + edges[i-1],
                         abs(occupants[i]-occupants[current]), abs(relocation[i]-relocation[current]))
                     for i in range(spawns[0]+1, spawns[1]+1)}

        def score(cut):
            steady, _, charge = costs[cut]
            return steady + charge

        def rank(cut):
            if grid is None:
                return score(cut), abs(cut-current), cut
            return score(cut), cut != current, costs[cut][1], cut[0] != current[0], cut

        base = costs[current][0]
        baseline.append(costs[initial][0])
        proposed.append(base)
        best = min((i for i, (_, moved, _) in costs.items() if moved <= max_moves
                    and (not live or i[0] == initial[0])), key=rank)
        if (step < next_change or base <= budget or best == current or
                score(best) * 100 > base * (100 - gain)):
            preferred, consecutive = None, 0
            continue
        consecutive = consecutive + 1 if preferred == best else 1
        preferred = best
        if consecutive >= hold:
            proposed[-1] = score(best)
            events.append(dict(step=step, old=describe(current), new=describe(best),
                               occupants=costs[best][1], before_us=base, with_move_us=proposed[-1]))
            current = best
            preferred, consecutive, next_change = None, 0, step + 1 + cooldown
    if not baseline:
        raise ValueError('No samples')

    def summary(costs):
        return dict(p95_us=sorted(costs)[math.ceil(.95 * len(costs)) - 1],
                    max_us=max(costs), over_budget=sum(c > budget for c in costs))

    return dict(samples=len(baseline), initial_cut=describe(initial), final_cut=describe(current),
                fixed=summary(baseline), simulated=summary(proposed), simulated_moves=events)


def preview_parameters(layout, result, grid, spawns, max_moves):
    """Translate one simulation step into migration 026 preview parameters only."""
    if not grid or not isinstance(layout, list) or len(layout) != 2:
        raise ValueError('Expected two region rows ordered like the two grid spawns')
    a, b = layout
    for row in layout:
        if (not isinstance(row, dict) or not isinstance(row.get('zone_id'), str)
                or not re.fullmatch('[A-Za-z0-9_]{1,64}', row['zone_id'])
                or any(type(row.get(k)) is not int or not -(2**31) <= row[k] < 2**31
                       for k in ('channel_id','min_x','min_y','max_x','max_y','spawn_x','spawn_y'))):
            raise ValueError('Invalid preview layout row')
    if a['zone_id'] != b['zone_id'] or a['channel_id'] == b['channel_id']:
        raise ValueError('Expected distinct channels in the same zone')
    initial = result['initial_cut']
    origin, size = {}, {}
    for dim, axis in enumerate('xy'):
        lo, hi, spawn = 'min_'+axis, 'max_'+axis, 'spawn_'+axis
        origin[axis] = min(a[lo], b[lo])
        limit = max(a[hi], b[hi])
        size[axis], rem = divmod(limit-origin[axis], grid[dim])
        if rem or size[axis] <= 0:
            raise ValueError('Grid is not aligned to whole centimeters')
        cut = origin[axis] + initial['cut'] * size[axis]
        for i, row in enumerate(layout):
            if (row[spawn]-origin[axis]) // size[axis] != spawns[2*i+dim]:
                raise ValueError('Replay spawn cell differs from region spawn')
            interval = (origin[axis], limit)
            if axis == initial['axis']:
                interval = (origin[axis], cut) if row[spawn] < cut else (cut, limit)
            if (row[lo], row[hi]) != interval:
                raise ValueError('Initial boundary differs from current layout')
    # Further simulated moves depend on a layout that is not yet committed.
    # A transient proposal from an old window must not become an admin request.
    events = result['simulated_moves']
    if len(events) != 1 or events[0]['step'] != result['samples'] - 1:
        return None
    axis = result['final_cut']['axis']
    return dict(p_zone=a['zone_id'], p_a=a['channel_id'], p_b=b['channel_id'], p_axis=axis,
                p_cut=origin[axis] + result['final_cut']['cut'] * size[axis], p_max_moves=max_moves)


def live_parameters(layout, result, grid, spawns, *, recovery_limit=0, pressure=None):
    """Produce arguments for an administrator, never execute a server command."""
    if type(recovery_limit) is not int or not 0 <= recovery_limit <= 64:
        raise ValueError('Invalid offline recovery limit')
    if pressure is not None:
        threshold, gap, seconds = pressure
        if (any(type(v) is not int for v in pressure) or
                not 1 <= gap <= threshold <= 60_000_000 or not 30 <= seconds <= 900):
            raise ValueError('Invalid live pressure trigger')
    preview = preview_parameters(layout, result, grid, spawns, 0)
    if not preview:
        return None
    axis, cut = preview['p_axis'], preview['p_cut']
    if axis != result['initial_cut']['axis'] or result['simulated_moves'][0]['occupants'] != 0:
        return None
    for row in layout:
        gen = row.get('layout_generation')
        if type(gen) is not int or not 0 <= gen < 2**63 - 1 or row['channel_id'] <= 0:
            raise ValueError('Expected a positive worker channel and its current layout generation')
    donor, receiver = sorted(layout, key=lambda r: not (r['min_'+axis] < cut < r['max_'+axis]))
    if not donor['min_'+axis] < cut < donor['max_'+axis]:
        return None
    params = dict(p_zone=preview['p_zone'], p_donor=donor['channel_id'], p_receiver=receiver['channel_id'],
                  p_axis=axis, p_cut=cut, p_donor_generation=donor['layout_generation'],
                  p_receiver_generation=receiver['layout_generation'])
    if recovery_limit or pressure is not None:
        params['p_recovery_limit'] = recovery_limit
    if pressure is not None:
        params.update(p_threshold_us=threshold, p_gap_us=gap, p_seconds=seconds)
    return params


def self_test():
    hot = dict(work_us=[80, 60, 10, 10], edge_us=[0, 0, 0], occupants=[1]*4, move_us=[1]*4)
    reverse = dict(hot, work_us=[10, 10, 60, 80])

    def run(rows, **options):
        return replay(rows, 2, (0, 3), 100, **options)

    assert not run([hot]*2 + [reverse]*2)['simulated_moves']
    result = run([hot]*5)
    assert result['simulated_moves'] == [dict(step=2, old=2, new=1, occupants=1, before_us=140, with_move_us=81)]
    assert result['simulated']['over_budget'] == 2 and result['fixed']['over_budget'] == 5
    for blocked in (dict(hot, move_us=[100]*4), dict(hot, edge_us=[90, 0, 0])):
        assert not run([blocked]*4)['simulated_moves']
    assert not run([hot]*4, max_moves=0)['simulated_moves']
    assert not replay([hot]*4, 2, (1, 2), 100)['simulated_moves']
    moves = run(chain([hot]*3, [reverse]*8))['simulated_moves']
    assert [m['step'] for m in moves] == [2, 10] and moves[-1]['new'] == 3
    for invalid in ([], [hot, dict(hot, work_us=[1, 2])], [dict(hot, occupants=[-1]*4)]):
        try:
            run(invalid)
        except ValueError:
            continue
        raise AssertionError('Invalid replay input accepted')
    square = dict(work_us=[80, 10, 80, 10], edge_us={'x':[0], 'y':[0]},
                  occupants=[2, 3, 5, 7], move_us=[1, 2, 3, 4])
    def grid_run(sample, **options):
        return replay([sample]*4, 1, (0,0,1,1), 100, grid=(2,2), **options)
    assert grid_run(square)['simulated_moves'] == [
        dict(step=2, old=dict(axis='x', cut=1), new=dict(axis='y', cut=1),
             occupants=8, before_us=160, with_move_us=95)]
    assert not grid_run(square, max_moves=7)['simulated_moves']
    assert not grid_run(dict(square, edge_us={'x':[0], 'y':[80]}))['simulated_moves']
    layout = [dict(zone_id='Entry',channel_id=11,min_x=-500,max_x=0,min_y=100,max_y=1500,spawn_x=-1,spawn_y=799),
              dict(zone_id='Entry',channel_id=12,min_x=0,max_x=500,min_y=100,max_y=1500,spawn_x=0,spawn_y=800)]
    def preview(rows, report):
        return preview_parameters(rows, report, (2,2), (0,0,1,1), 16)
    latest = grid_run(square, hold=4)
    assert preview(layout, latest) == dict(p_zone='Entry',p_a=11,p_b=12,p_axis='y',p_cut=800,p_max_moves=16)
    assert preview(layout, grid_run(square)) is None
    assert preview(layout, grid_run(square,max_moves=7)) is None
    assert live_parameters(layout, latest, (2,2), (0,0,1,1)) is None
    def live_case(axis, high_load, occupied=0, frames=3, **options):
        rows = [dict(zone_id='Entry', channel_id=i+1, layout_generation=11+i,
                     min_x=-400, max_x=400, min_y=-400, max_y=400,
                     spawn_x=-300+i*600, spawn_y=-300+i*600) for i in range(2)]
        rows[0]['max_'+axis] = rows[1]['min_'+axis] = 0
        grid = (4,1) if axis == 'x' else (1,4)
        spawns = (0,0,3,0) if axis == 'x' else (0,0,0,3)
        sample = dict(reverse if high_load else hot, occupants=[1,occupied,occupied,1],
                      edge_us={'x':[], 'y':[], axis:[0,0,0]})
        result = replay([sample]*frames, 2, spawns, 100, grid=grid, axis=axis, max_moves=0, live=True)
        return live_parameters(rows, result, grid, spawns, **options)
    for axis in 'xy':
        for high in (False, True):
            assert live_case(axis, high) == dict(p_zone='Entry', p_donor=1+high, p_receiver=2-high,
                p_axis=axis, p_cut=200 if high else -200, p_donor_generation=11+high, p_receiver_generation=12-high)
            assert live_case(axis, high, occupied=1) is None
            assert live_case(axis, high, frames=4) is None
            gated = live_case(axis, high, recovery_limit=3, pressure=(33000,5000,90))
            assert gated == dict(live_case(axis,high), p_recovery_limit=3, p_threshold_us=33000,
                                 p_gap_us=5000, p_seconds=90)
            assert live_case(axis, high, occupied=1, recovery_limit=64) is None
    for opts in (dict(recovery_limit=65), dict(pressure=(50,51,60)), dict(pressure=(50,10,901))):
        try:
            live_case('x', False, **opts)
        except ValueError:
            continue
        raise AssertionError('Unsafe pressure or recovery limit accepted')
    for invalid in (dict(min_x=-1),dict(spawn_y=799),dict(max_y=1501),dict(zone_id='Other'),dict(channel_id=11)):
        try:
            preview([layout[0], dict(layout[1], **invalid)], latest)
        except ValueError:
            continue
        raise AssertionError('Stale or incompatible layout accepted')
    # Exhaust all orientations and spawn pairs in a small asymmetric grid
    # against a separate cell-by-cell ownership oracle.
    shape = (4,3)
    points = [(x,y) for y in range(3) for x in range(4)]
    sample = dict(work_us=[i*i+1 for i in range(12)], occupants=list(range(12)),
                  move_us=[i+9 for i in range(12)], edge_us={'x':[0,3,4], 'y':[5,1]})
    for a in points:
        for b in points:
            sides = {}
            for dim, extent in enumerate(shape):
                for cut in range(1, extent):
                    if (a[dim]<cut) != (b[dim]<cut):
                        sides[dim,cut] = {i for i,p in enumerate(points) if (p[dim]<cut) == (a[dim]<cut)}
            for old, before in sides.items():
                actual = grid_costs(sample, shape, (a,b), old)
                assert actual.keys() == sides.keys()
                for new, after in sides.items():
                    work = sum(sample['work_us'][i] for i in after)
                    edge = sample['edge_us']['xy'[new[0]]][new[1]-1]
                    moved = before ^ after
                    assert actual[new] == (max(work, sum(sample['work_us'])-work)+edge,
                                           sum(sample['occupants'][i] for i in moved),
                                           sum(sample['move_us'][i] for i in moved))
    for invalid in (dict(square, move_us=[1]*3), dict(square, edge_us={'x':[1]}),
                    dict(square, work_us=[1,True,1,1])):
        try:
            grid_run(invalid)
        except ValueError:
            continue
        raise AssertionError('Invalid grid sample accepted')
    print('Strip and grid region replay checks passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('samples', nargs='?')
    parser.add_argument('--self-test', action='store_true')
    parser.add_argument('--split', type=int)
    parser.add_argument('--spawns', type=int, nargs='+', help='A B for strips or Ax Ay Bx By for grids')
    parser.add_argument('--grid', type=int, nargs=2, metavar=('WIDTH','HEIGHT'))
    parser.add_argument('--axis', choices=('x','y'), default='x', help='Initial split axis')
    parser.add_argument('--budget-us', type=int)
    parser.add_argument('--hold', type=int, default=3)
    parser.add_argument('--cooldown', type=int, default=5)
    parser.add_argument('--gain-percent', type=int, default=10)
    parser.add_argument('--max-moves', type=int, default=16)
    parser.add_argument('--layout', help='Two current pj_world_regions rows in spawn order for read-only preview parameters')
    parser.add_argument('--live-proposal', action='store_true',
                        help='Read-only 028 arguments for a same-axis empty strip. Requires --layout --grid --max-moves 0')
    parser.add_argument('--recovery-limit', type=int, default=0,
                        help='Maximum offline recovery records to reassign (0..64). Never permits live occupants.')
    parser.add_argument('--pressure-trigger', type=int, nargs=3, metavar=('P95_US','GAP_US','TTL_S'),
                        help='Prepare 030 one-shot pressure gate arguments instead of an immediate proposal')
    args = parser.parse_args()
    if args.self_test:
        if not __debug__:
            parser.error('Run self-tests without -O')
        self_test()
        return
    if None in (args.samples, args.split, args.spawns, args.budget_us):
        parser.error('Specify samples, --split, --spawns and --budget-us')
    if (args.recovery_limit or args.pressure_trigger) and not args.live_proposal:
        parser.error('Recovery and pressure options require --live-proposal')
    if args.live_proposal and (not args.layout or not args.grid or args.max_moves):
        parser.error('Live proposals require --layout --grid and --max-moves 0')
    with open(args.samples, encoding='utf-8-sig') as stream:
        result = replay((json.loads(line) for line in stream), args.split, args.spawns,
                        args.budget_us, hold=args.hold, cooldown=args.cooldown,
                        gain=args.gain_percent, max_moves=args.max_moves,
                        grid=args.grid, axis=args.axis, live=args.live_proposal)
    if args.layout:
        with open(args.layout, encoding='utf-8-sig') as stream:
            layout = json.load(stream)
            if args.live_proposal:
                result['live_parameters'] = live_parameters(layout, result, args.grid, args.spawns,
                    recovery_limit=args.recovery_limit, pressure=args.pressure_trigger)
                result['live_function'] = ('pj_arm_live_region_cut' if args.pressure_trigger else
                                           'pj_begin_live_region_cut') if result['live_parameters'] else None
            else:
                result['preview_parameters'] = preview_parameters(layout, result, args.grid, args.spawns, args.max_moves)
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
