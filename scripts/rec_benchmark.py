#!/usr/bin/env python3
"""Compare native HELM traces. All times are app-side, not display scanout."""
import argparse
import json
import math
from pathlib import Path


def stats(values):
    values = sorted(values)
    if not values:
        return None
    return {key: round(values[math.ceil(len(values) * p) - 1], 3)
            for key, p in [('p50', .50), ('p95', .95), ('p99', .99), ('max', 1)]}


def action(name, phases, stall, frames, hz):
    if not frames or phases < 0 or stall < 0:
        raise ValueError(f'{name}: invalid action')
    elapsed, update, draw, present, slide, pos, sql, bakes = zip(*frames, strict=True)
    intervals = [(b - a) * 1000 / hz for a, b in zip(elapsed, elapsed[1:])]
    if (elapsed[0] <= 0 or any(t <= 0 for t in intervals) or slide[-1] or
            min(update + draw + present + slide + sql + bakes) < 0 or max(slide) > phases):
        raise ValueError(f'{name}: bad timing or incomplete slide')
    result = dict(name=name, frames=len(frames), control_ms=stall, first_ms=round(elapsed[0]*1000/hz, 3),
                  finish_ms=round(elapsed[-1]*1000/hz, 3), interval_ms=stats(intervals),
                  over_budget=sum(t > 1000/60 for t in intervals),
                  estimated_misses=sum(max(0, math.floor(t*60/1000 + .5)-1) for t in intervals),
                  sql=sum(sql), bakes=sum(bakes))
    for key, values in [('update', update), ('draw', draw), ('present', present)]:
        result[key + '_ms'] = stats(t*1000/hz for t in values)
    if phases:
        interior = len(set(slide) - {0, phases})
        moved = next(t for t, s in zip(elapsed, slide) if s < phases)
        result.update(interior=interior, possible=phases-1, skipped=not interior,
                      first_motion_ms=round(moved*1000/hz, 3))
        if stall and (moved*1000/hz < stall-1 or interior):
            raise ValueError(f'{name}: injected stall not detected')
    else:
        result['distance'] = max(pos) - min(pos)
        if not result['distance']:
            raise ValueError(f'{name}: list did not move')
        if stall and max(intervals) < stall-1:
            raise ValueError(f'{name}: injected scroll stall not detected')
    return result


def summarize(log):
    lines = [s.split()[1:] for s in log.splitlines() if s.startswith('perf: ')]
    for line in lines:
        if line and line[0] == 'error':
            raise ValueError(' '.join(line))
    if not lines or not all(lines) or lines[0][0] != 'begin' or lines[-1][0] != 'end':
        raise ValueError('incomplete benchmark')
    _, hz, renderer, vsync, width, height, size, timer_ns = lines[0]
    hz = int(hz)
    if hz <= 0:
        raise ValueError('invalid timer')
    actions, frames = [], []
    current = None
    for tag, *values in lines[1:]:
        if tag == 'frame' and current:
            frames.append(tuple(map(int, values)))
            continue
        if current:
            actions.append(action(*current, frames, hz))
            frames = []
        if tag == 'end':
            break
        if tag != 'action':
            raise ValueError('unexpected trace record')
        name, phases, stall = values
        current = name, int(phases), int(stall)
    if (lines[-1] != ['end', str(len(actions)), str(sum(a['frames'] for a in actions))] or
            sum(row[0] == 'end' for row in lines) != 1 or not any(a.get('control_ms') for a in actions)):
        raise ValueError('incomplete benchmark or missing control')
    return dict(renderer=renderer, vsync=bool(int(vsync)), width=int(width), height=int(height),
                episodes=int(size), timer_ns=int(timer_ns), actions=actions)


def report(path, data):
    print(f"{path} {data['renderer']} vsync={data['vsync']} {data['width']}x{data['height']} "
          f"episodes={data['episodes']} clock={data['timer_ns']}ns/call")
    print('action             first   end    gap p95/p99/max   >16.67/miss  peak update/draw/present   SQL bakes  slide or travel')
    for a in data['actions']:
        gap = a['interval_ms']
        gaps = '/'.join(f'{gap[k]:.1f}' for k in ('p95', 'p99', 'max')) if gap else '-'
        peak = '/'.join(f"{a[k+'_ms']['max']:.1f}" for k in ('update', 'draw', 'present'))
        motion = (f"{a['distance']}px" if 'distance' in a else
                  f"{a['interior']}/{a['possible']} first motion {a['first_motion_ms']:.1f}ms" +
                  (' SKIPPED' if a['skipped'] else ''))
        if a['control_ms']:
            motion += f" (injected {a['control_ms']}ms)"
        print(f"{a['name']:17} {a['first_ms']:5.1f} {a['finish_ms']:6.1f} {gaps:>18} "
              f"{a['over_budget']:5}/{a['estimated_misses']:<5} {peak:>23} {a['sql']:5} {a['bakes']:5}  {motion}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args()
    try:
        results = {str(path): summarize(path.read_text()) for path in args.logs}
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    if args.json:
        print(json.dumps(results, indent=2))
    else:
        for log, data in results.items():
            report(log, data)
