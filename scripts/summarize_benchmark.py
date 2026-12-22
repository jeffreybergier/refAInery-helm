#!/usr/bin/env python3
"""Summarize the synthetic MESS journey; exclude deliberate idle gaps from cadence."""
import math
from pathlib import Path
import re
import sys


def percentiles(values):
    values = sorted(values)
    if not values:
        return 'no samples'
    return '/'.join(f'{values[math.ceil(len(values) * p) - 1]:.2f}'
                    for p in (0.50, 0.95, 0.99)) + f' ms (n={len(values)})'


def summarize(path):
    log = Path(path).read_text()
    frames = [line.split()[2:] for line in log.splitlines() if line.startswith('bench: frame ')]
    end = re.search(r'^bench: end screen=(\d+) samples=(\d+) idle_draws=(\d+)$', log, re.M)
    if not end or not frames or len(frames) != int(end[2]):
        raise SystemExit(f'{path}: incomplete benchmark')
    print(path)
    series = {name: [] for name in ('frame CPU', 'present interval', 'input to present', 'window fetch')}
    fetches = misses = 0
    last_step = -10
    for row in frames:
        step, cpu, interval, response, sql, fetch_count, miss_count = map(float, row)
        series['frame CPU'].append(cpu)
        if interval and step - last_step <= 2:
            series['present interval'].append(interval)
        if response:
            series['input to present'].append(response)
        if fetch_count:
            series['window fetch'].append(sql)
        fetches += int(fetch_count)
        misses += int(miss_count)
        last_step = step
    for name, values in series.items():
        print(f'  {name} p50/p95/p99: {percentiles(values)}')
    print(f'  presented={len(frames)} window queries={fetches} text bakes={misses} idle draws={end[3]}')
    if end[1] != '1' or end[3] != '0' or not fetches or not series['input to present']:
        raise SystemExit(f'{path}: workload did not return to the idle MESS list')


if __name__ == '__main__':
    if len(sys.argv) < 2:
        raise SystemExit('usage: summarize_benchmark.py LOG [LOG ...]')
    for log_path in sys.argv[1:]:
        summarize(log_path)
