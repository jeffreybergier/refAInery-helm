#!/usr/bin/env python3
"""Compare two kuromame directories of raw run-*.log traces.

All times are app-side, never display scanout. rec_benchmark.summarize
validates each trace and rejects undetected injected stalls, so surviving
controls are verified; they are then excluded from the table. A tap that
directly follows another tap is the deliberate second half of a double tap:
it is flagged and kept out of the steady-gap view.
"""
import argparse
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rec_benchmark

BUDGET_MS = 1000 / 60  # app-side frame budget, not a scanout claim
IPA_LINE = 'build/ios-bench/HELMbench.ipa'
SIDES = ('first_med', 'first_spread', 'ready_med', 'worst_gap', 'p95', 'p99',
         'steady_max', 'interior', 'possible', 'skipped', 'distance',
         'peak_update', 'peak_draw', 'peak_present', 'sql', 'bakes', 'misses')


def device_identity(directory):
    try:
        lines = [line.strip() for line in (directory / 'target.txt').read_text().splitlines()]
    except OSError:
        raise ValueError(f'{directory}: missing target.txt')
    try:
        ipa = next(i for i, line in enumerate(lines) if line.endswith(IPA_LINE))
    except StopIteration:
        raise ValueError(f'{directory}: target.txt has no ipa record')
    rest = [line for line in lines[ipa + 1:] if line]
    version = None
    for index, line in enumerate(rest):
        if line == '<key>ProductVersion</key>' and index + 1 < len(rest):
            version = rest[index + 1].removeprefix('<string>').removesuffix('</string>')
            break
    if len(rest) < 2 or version is None:
        raise ValueError(f'{directory}: target.txt has no device record')
    return rest[0], rest[1], version


def run_key(run):
    # timer_ns is a per-run measured clock cost, not a run condition.
    return run['renderer'], run['vsync'], run['width'], run['height'], run.get('fixture')


def action_sequence(runs):
    return [(a['name'], a['kind'], a['control_ms']) for a in runs[0]['actions']]


def load_dir(directory):
    directory = Path(directory)
    paths = sorted(directory.glob('run-*.log'), key=lambda path: int(path.stem.split('-')[1]))
    if not paths:
        raise ValueError(f'{directory}: no run-*.log traces')
    runs = [rec_benchmark.summarize(path.read_text()) for path in paths]
    if any(run_key(run) != run_key(runs[0]) for run in runs[1:]):
        raise ValueError(f'{directory}: runs disagree on renderer, size or fixture')
    if any(action_sequence([run]) != action_sequence(runs) for run in runs[1:]):
        raise ValueError(f'{directory}: runs disagree on action order')
    return runs, device_identity(directory)


def double_tap_names(runs):
    actions = runs[0]['actions']
    return [a['name'] for i, a in enumerate(actions)
            if a['kind'] == 'tap' and i and actions[i - 1]['kind'] == 'tap']


def actions_for(runs, name):
    return [next(a for a in run['actions'] if a['name'] == name) for run in runs]


def med(values):
    values = [value for value in values if value is not None]
    return round(statistics.median(values), 3) if values else None


def spread(values):
    values = [value for value in values if value is not None]
    return round(max(values) - min(values), 3) if values else None


def build_row(name, kind, runs_a, runs_b, double_taps):
    def side(runs):
        acts = actions_for(runs, name)
        row = dict(first_med=med([a['first_ms'] for a in acts]),
                   first_spread=spread([a['first_ms'] for a in acts]),
                   ready_med=med([a.get('ready_ms') for a in acts]),
                   worst_gap=max((a['all_interval_ms']['max'] for a in acts if a['all_interval_ms']),
                                 default=None))
        steady = [a['interval_ms'] for a in acts]
        row.update(p95=med([s and s['p95'] for s in steady]),
                   p99=med([s and s['p99'] for s in steady]),
                   steady_max=med([s and s['max'] for s in steady]))
        row.update({f'peak_{stage}': max(a[stage + '_ms']['max'] for a in acts)
                    for stage in ('update', 'draw', 'present')})
        row.update(sql=med([a['sql'] for a in acts]), bakes=med([a['bakes'] for a in acts]),
                   misses=med([a['estimated_misses'] for a in acts]))
        if kind == 'slide':
            interiors = [a['interior'] for a in acts]
            row.update(interior=med(interiors), possible=acts[0]['possible'],
                       skipped='yes' if not any(interiors) else '')
        elif kind == 'drag':
            row['distance'] = med([a['distance'] for a in acts])
        return row

    row = dict(name=name, kind=kind, double_tap='yes' if name in double_taps else '')
    row.update({f'a_{key}': value for key, value in side(runs_a).items()})
    row.update({f'b_{key}': value for key, value in side(runs_b).items()})
    return row


def worst_steady(runs, double_taps):
    best = None
    for action in runs[0]['actions']:
        if action['control_ms'] or action['name'] in double_taps:
            continue
        values = [a['interval_ms']['max'] for a in actions_for(runs, action['name']) if a['interval_ms']]
        if values and (best is None or max(values) > best[1]):
            best = (action['name'], round(max(values), 3))
    return {'name': best[0], 'ms': best[1]} if best else None


def build_summary(runs_a, runs_b, identity, double_taps):
    def side(runs):
        losses = [{'over_budget': sum(a['over_budget'] for a in run['actions'] if not a['control_ms']),
                   'misses': sum(a['estimated_misses'] for a in run['actions'] if not a['control_ms'])}
                  for run in runs]
        scrolls = [a['name'] for a in runs[0]['actions'] if a['kind'] == 'drag' and not a['control_ms']]
        slides = [a['name'] for a in runs[0]['actions'] if a['kind'] == 'slide' and not a['control_ms']]

        def met(point, budget):
            return [name for name in scrolls
                    if med([a['interval_ms'][point] for a in actions_for(runs, name)]) <= budget]

        return dict(losses=losses,
                    frames=[sum(a['frames'] for a in run['actions']) for run in runs],
                    scroll={'p95': met('p95', BUDGET_MS), 'p99': met('p99', 2 * BUDGET_MS)},
                    skips=[name for name in slides if not any(a['interior'] for a in actions_for(runs, name))],
                    worst_steady=worst_steady(runs, double_taps))

    summary = dict(identity=identity, double_taps=double_taps,
                   controls=[(a['name'], a['kind'], a['control_ms']) for a in runs_a[0]['actions']
                             if a['control_ms']],
                   caveat='All times are app-side; never display scanout.')
    for name, runs in (('a', runs_a), ('b', runs_b)):
        side_data = side(runs)
        for key, value in side_data.items():
            summary.setdefault(key, {})[name] = value
    return summary


def to_tsv(rows):
    columns = ['name', 'kind', 'double_tap'] + [f'{s}_{f}' for s in 'ab' for f in SIDES]
    lines = ['\t'.join(columns)]
    for row in rows:
        lines.append('\t'.join('' if row.get(column) is None else str(row[column]) for column in columns))
    return '\n'.join(lines) + '\n'


def fmt(value, pattern='{:.1f}'):
    return pattern.format(value) if value is not None else '-'


def to_md(rows, summary):
    device, model, version = summary['identity']
    controls = ', '.join(f'{name}({kind},{stall}ms)' for name, kind, stall in summary['controls'])
    lines = ['# kuromame comparison', '',
             f'device: {device} {model} iOS {version}',
             f'frames per run: a {"/".join(map(str, summary["frames"]["a"]))} | '
             f'b {"/".join(map(str, summary["frames"]["b"]))}',
             f'controls verified and excluded: {controls}',
             f'double taps (kept out of the steady view): {", ".join(summary["double_taps"]) or "none"}',
             '', 'action kind first(A→B) ready(A→B) worstgap(A→B) motion(A→B) peak(A→B) spread(A→B) flags']
    for row in rows:
        if row['kind'] == 'slide':
            motion = []
            for s in 'ab':
                value = f"{row[f'{s}_interior']}/{row[f'{s}_possible']}"
                motion.append(value + (' skip' if row[f'{s}_skipped'] else ''))
        elif row['kind'] == 'drag':
            motion = [f"{fmt(row[f'{s}_p95'])}/{fmt(row[f'{s}_p99'])}" for s in 'ab']
        else:
            motion = [fmt(row[f'{s}_steady_max']) for s in 'ab']
        peak = ['/'.join(fmt(row[f'{s}_peak_{stage}']) for stage in ('update', 'draw', 'present'))
                for s in 'ab']
        flags = 'double-tap' if row['double_tap'] else ''
        lines.append(' '.join([
            row['name'], row['kind'],
            f"{fmt(row['a_first_med'])}→{fmt(row['b_first_med'])}",
            f"{fmt(row['a_ready_med'])}→{fmt(row['b_ready_med'])}",
            f"{fmt(row['a_worst_gap'])}→{fmt(row['b_worst_gap'])}",
            '→'.join(motion), '→'.join(peak),
            f"{fmt(row['a_first_spread'])}→{fmt(row['b_first_spread'])}", flags]))
    lines += ['', 'losses per run (non-control over-budget/misses):']
    for s in 'ab':
        lines += [f'  {s} run-{i}: {loss["over_budget"]}/{loss["misses"]}'
                  for i, loss in enumerate(summary['losses'][s], 1)]
    lines += ['', f'scroll targets met (median p95 ≤ {BUDGET_MS:.2f} ms, p99 ≤ {2 * BUDGET_MS:.2f} ms):']
    for s in 'ab':
        scroll = summary['scroll'][s]
        lines.append(f'  {s} p95: {", ".join(scroll["p95"]) or "none"} | '
                     f'p99: {", ".join(scroll["p99"]) or "none"}')
    lines += ['', 'skipped slides: ' + '; '.join(
        f'{s}: {", ".join(summary["skips"][s]) or "none"}' for s in 'ab'),
        'worst steady gap: ' + '; '.join(
            f'{s}: {summary["worst_steady"][s]["name"]} {summary["worst_steady"][s]["ms"]} ms'
            if summary['worst_steady'][s] else f'{s}: none' for s in 'ab'),
        '', summary['caveat']]
    return '\n'.join(lines)


def compare_dirs(dir_a, dir_b):
    runs_a, identity_a = load_dir(dir_a)
    runs_b, identity_b = load_dir(dir_b)
    if identity_a != identity_b:
        raise ValueError(f'device mismatch: {identity_a} vs {identity_b}')
    if len(runs_a) != len(runs_b):
        raise ValueError(f'run counts differ: {len(runs_a)} vs {len(runs_b)}')
    if action_sequence(runs_a) != action_sequence(runs_b):
        raise ValueError('action order or controls differ between directories')
    if run_key(runs_a[0]) != run_key(runs_b[0]):
        raise ValueError('renderer, size or fixture differ between directories')
    double_taps = double_tap_names(runs_a)
    rows = [build_row(a['name'], a['kind'], runs_a, runs_b, double_taps)
            for a in runs_a[0]['actions'] if not a['control_ms']]
    return rows, build_summary(runs_a, runs_b, identity_a, double_taps)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dir_a', type=Path)
    parser.add_argument('dir_b', type=Path)
    parser.add_argument('--tsv', type=Path, help='write the reproducible TSV table here')
    parser.add_argument('--md', type=Path, help='also write the markdown report here')
    args = parser.parse_args(argv)
    try:
        rows, summary = compare_dirs(args.dir_a, args.dir_b)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    report = to_md(rows, summary)
    print(report)
    if args.tsv:
        args.tsv.write_text(to_tsv(rows))
    if args.md:
        args.md.write_text(report + '\n')


if __name__ == '__main__':
    main()