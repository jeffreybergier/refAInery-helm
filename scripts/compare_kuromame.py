#!/usr/bin/env python3
"""Compare saved kuromame captures (A and B). Write app-side metrics as TSV."""
import argparse
import csv
import statistics
import sys
from pathlib import Path

import rec_benchmark

FIELDS = (
    'first_med_ms', 'first_spread_ms', 'ready_med_ms', 'unclipped_ready_med_ms', 'pre_ready_wait_max_ms',
    'settle_med_ms', 'all_gap_max_ms', 'cadence_p95_med_ms', 'cadence_p99_med_ms',
    'cadence_gap_max_ms', 'cadence_gap_action',
    'peak_update_ms', 'peak_draw_ms', 'peak_present_ms', 'sql_med', 'bakes_med',
    'distance_med', 'interior_med', 'partial_skips', 'complete_skips',
    'frames', 'over_budget', 'estimated_misses',
)
DEEP_FIELDS = ('missing_content_frames_med', 'missing_content_frames', 'longest_missing_streak')
COLUMNS = ('scope', 'name', 'kind', 'possible') + tuple(f'{side}_{f}' for side in 'ab' for f in FIELDS)
DEEP_COLUMNS = COLUMNS + tuple(f'{side}_{f}' for side in 'ab' for f in DEEP_FIELDS)


def device_identity(directory):
    lines = (directory / 'target.txt').read_text().splitlines()
    lines = [line.strip() for line in lines if line.strip()]
    ipa_paths = tuple(f'build/ios-bench{suffix}/HELMbench.ipa'
                      for suffix in ('', '-deep', '-large', '-artwork', '-heavy', '-prepared', '-replay', '-extras', '-extras-player'))
    ipa = next((i for i, line in enumerate(lines)
                if len(parts := line.split(maxsplit=1)) == 2 and
                any(parts[1] == path or parts[1].endswith('/' + path) for path in ipa_paths)), None)
    device = lines[ipa + 1:] if ipa is not None else []
    version = next((value for key, value in zip(device, device[1:]) if key == '<key>ProductVersion</key>'), '')
    if len(device) < 2 or not (version.startswith('<string>') and version.endswith('</string>')):
        raise ValueError(f'{directory}: target.txt has no device record')
    return device[0], device[1], version.removeprefix('<string>').removesuffix('</string>')


def run_key(run):
    # timer_ns is measured clock overhead, not a run condition.
    return tuple(run.get(k) for k in ('renderer', 'vsync', 'width', 'height', 'episodes', 'fixture', 'version'))


def load_dir(directory):
    paths = sorted(directory.glob('run-*.log'), key=lambda path: int(path.stem.removeprefix('run-')))
    if not paths:
        raise ValueError(f'{directory}: no run-*.log traces')
    runs = {}
    for path in paths:
        try:
            runs[path.stem] = rec_benchmark.summarize(path.read_text())
        except ValueError as error:
            raise ValueError(f'{path}: {error}') from error
    return runs


def median(values):
    values = [v for v in values if v is not None]
    return round(statistics.median(values), 3) if values else None


def skip_counts(slides):
    return dict(partial_skips=sum(0 < a['interior'] < a['possible'] for a in slides),
                complete_skips=sum(a['interior'] == 0 < a['possible'] for a in slides))


def action_metrics(actions):
    first = [a['first_ms'] for a in actions]
    cadence = [a['interval_ms'] for a in actions if a['interval_ms'] is not None]
    result = dict(first_med_ms=median(first), first_spread_ms=round(max(first) - min(first), 3),
                  ready_med_ms=median(a.get('ready_ms') for a in actions),
                  settle_med_ms=median(a['finish_ms'] for a in actions),
                  pre_ready_wait_max_ms=max((a['release_to_ready_max_ms'] for a in actions
                                             if 'release_to_ready_max_ms' in a), default=None),
                  all_gap_max_ms=max((a['all_interval_ms']['max'] for a in actions
                                      if a['all_interval_ms'] is not None), default=None),
                  cadence_p95_med_ms=median(g['p95'] for g in cadence),
                  cadence_p99_med_ms=median(g['p99'] for g in cadence),
                  cadence_gap_max_ms=max((g['max'] for g in cadence), default=None),
                  sql_med=median(a['sql'] for a in actions), bakes_med=median(a['bakes'] for a in actions))
    for stage in ('update', 'draw', 'present'):
        result[f'peak_{stage}_ms'] = max(a[f'{stage}_ms']['max'] for a in actions)
    if actions[0]['kind'] == 'slide':
        result.update(unclipped_ready_med_ms=median(a.get('unclipped_ready_ms') for a in actions),
                      interior_med=median(a['interior'] for a in actions), **skip_counts(actions))
    elif actions[0]['kind'] in ('drag', 'deep'):
        result['distance_med'] = median(a['distance'] for a in actions)
    if actions[0]['kind'] == 'deep':
        result.update(missing_content_frames_med=median(a['missing_content_frames'] for a in actions),
                      longest_missing_streak=max(a['longest_missing_streak'] for a in actions))
    return result


def run_metrics(run):
    actions = [a for a in run['actions'] if not a['control_ms']]
    result = {key: sum(a[key] for a in actions) for key in ('frames', 'over_budget', 'estimated_misses')}
    worst = max((a for a in actions if a['interval_ms'] is not None),
                key=lambda a: a['interval_ms']['max'], default=None)
    if worst is not None:
        result.update(cadence_gap_action=worst['name'], cadence_gap_max_ms=worst['interval_ms']['max'])
    result.update(skip_counts([a for a in actions if a['kind'] == 'slide']))
    deep = [a for a in actions if a['kind'] == 'deep']
    if deep:
        result.update(missing_content_frames=sum(a['missing_content_frames'] for a in deep),
                      longest_missing_streak=max(a['longest_missing_streak'] for a in deep))
    return result


def row(scope, name, a, b, **info):
    return dict(scope=scope, name=name, **info,
                **{f'a_{key}': value for key, value in a.items()},
                **{f'b_{key}': value for key, value in b.items()})


def compare_dirs(dir_a, dir_b, *, artwork=False):
    dir_a, dir_b = Path(dir_a), Path(dir_b)
    identity = device_identity(dir_a)
    if identity != device_identity(dir_b):
        raise ValueError(f'device mismatch between {dir_a} and {dir_b}')
    runs_a, runs_b = load_dir(dir_a), load_dir(dir_b)
    if len(runs_a) != len(runs_b):
        raise ValueError(f'run counts differ: {len(runs_a)} vs {len(runs_b)}')
    if runs_a.keys() != runs_b.keys():
        raise ValueError('run filenames differ between directories')
    first = next(iter(runs_a.values()))
    sequence = rec_benchmark.action_sequence(first)
    before, after = first['version'], next(iter(runs_b.values()))['version']
    if artwork and (before, after) not in (('v12', 'v13'), ('v12', 'v14'), ('v14', 'v15'), ('v15', 'v16')):
        raise ValueError('--artwork requires v12 → v13/v14 or v14 → v15 or v15 → v16')
    for directory, runs, version in ((dir_a, runs_a, before), (dir_b, runs_b, after)):
        expected = run_key(first)
        if artwork:
            expected = run_key(dict(first, version=version))
        for name, run in runs.items():
            if artwork:
                if run['version'] != version:
                    raise ValueError('--artwork requires one version per directory')
                rec_benchmark.check_current_journey(run)
            if run_key(run) != expected:
                raise ValueError(f'{directory}/{name}.log: renderer, vsync, size, episodes, fixture or trace version differ')
            if rec_benchmark.action_sequence(run) != sequence:
                raise ValueError(f'{directory}/{name}.log: action order, kind, controls, phases or deep targets differ')

    rows = []
    for i, (name, kind, stall, possible, _) in enumerate(sequence):
        if not stall:
            rows.append(row('action', name,
                            action_metrics([r['actions'][i] for r in runs_a.values()]),
                            action_metrics([r['actions'][i] for r in runs_b.values()]),
                            kind=kind, possible=possible))
    rows.extend(row('run', name, run_metrics(run), run_metrics(runs_b[name])) for name, run in runs_a.items())
    controls = [f'{name} ({stall} ms)' for name, _, stall, _, _ in sequence if stall]
    return rows, identity, controls


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--artwork', action='store_true', help='compare matched v12 → v13/v14, v14 → v15 or v15 → v16 artwork runs')
    parser.add_argument('dir_a', type=Path)
    parser.add_argument('dir_b', type=Path)
    args = parser.parse_args(argv)
    try:
        rows, (name, model, version), controls = compare_dirs(args.dir_a, args.dir_b, artwork=args.artwork)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{parser.prog}: {error}\n')
    print(f'{name} {model} iOS {version}. Times are app-side, not display scanout.\n'
          f'Validated controls excluded: {", ".join(controls)}.', file=sys.stderr)
    columns = DEEP_COLUMNS if any(r.get('kind') == 'deep' for r in rows) else COLUMNS
    writer = csv.DictWriter(sys.stdout, fieldnames=columns, delimiter='\t', lineterminator='\n')
    writer.writeheader()
    writer.writerows(rows)


if __name__ == '__main__':
    main()
