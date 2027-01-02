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


DEEP_HEAD = 4
DEEP_ENDPOINTS = DEEP_HEAD | 8
DEEP_MARKS = DEEP_ENDPOINTS | 3
DEEP_MIN_ROWS = 12


def deep_scroll(name, spec, frames):
    aim, minimum, required = spec
    if not aim or minimum < 0 or not 0 <= required <= DEEP_MARKS:
        raise ValueError(f'{name}: invalid deep-scroll target')
    direction = 1 if aim > 0 else -1
    origin = frames[0][9]
    changes = refills = missing = streak = peak = marks = 0
    previous_window = frames[0][11]
    for _, _, _, _, _, _, _, _, state, first, end, window, absent, markers in frames:
        if not (0 <= first <= end and (absent or first < end) and absent == (state == 0)
                and 0 <= markers <= DEEP_MARKS and (not absent or not markers)):
            raise ValueError(f'{name}: invalid viewport sample')
        changes += window != previous_window
        refills += direction * (window - previous_window) > 0
        previous_window = window
        missing += absent
        streak = streak + 1 if absent else 0
        peak = max(peak, streak)
        marks |= markers
    endpoints = required & DEEP_ENDPOINTS
    if (direction * (first - (abs(aim) - 1)) < 0 or direction * (first - origin) < DEEP_MIN_ROWS or
            refills < minimum or (marks & required) != required or (markers & endpoints) != endpoints or
            (endpoints & DEEP_HEAD and frames[-1][5] != 0)):
        raise ValueError(f'{name}: insufficient deep-scroll travel, refills or Markdown coverage')
    return dict(viewport_rows=[min(f[9] for f in frames), max(f[10] for f in frames)],
                start_row=origin, settled_row=first, window_changes=changes,
                directional_window_changes=refills, markdown_markers=marks,
                missing_content_frames=missing, longest_missing_streak=peak)


def action(name, phases, stall, kind, spec, frames, hz):
    has_state = kind is not None
    kind = kind if has_state else 'slide' if phases else 'drag'
    if (not frames or phases < 0 or stall < 0 or (kind == 'slide') != bool(phases) or
            kind not in ('tap', 'slide', 'drag', 'deep') or (kind in ('tap', 'deep') and stall)):
        raise ValueError(f'{name}: invalid action')
    expected_fields = 14 if kind == 'deep' else 9 if has_state else 8
    if any(len(f) != expected_fields for f in frames):
        raise ValueError(f'{name}: unexpected frame fields')
    elapsed, update, draw, present, slide, pos, sql, bakes, *states = zip(*(f[:9] for f in frames), strict=True)
    intervals = [(b - a) * 1000 / hz for a, b in zip(elapsed, elapsed[1:])]
    if (elapsed[0] <= 0 or any(t <= 0 for t in intervals) or slide[-1] or
            min(update + draw + present + slide + sql + bakes) < 0 or max(slide) > phases):
        raise ValueError(f'{name}: bad timing or incomplete slide')
    result = dict(name=name, kind=kind, frames=len(frames), control_ms=stall,
                  first_ms=round(elapsed[0]*1000/hz, 3), finish_ms=round(elapsed[-1]*1000/hz, 3),
                  sql=sum(sql), bakes=sum(bakes))
    result['all_interval_ms'] = stats(intervals)
    if has_state:
        state, = states
        if state[-1] != 2 or any(s not in (0, 1) for s in state[:-1]):
            raise ValueError(f'{name}: missing or premature settle')
        first_ready = next(i for i, s in enumerate(state) if s)
        result['ready_ms'] = round(elapsed[first_ready]*1000/hz, 3)
        if kind == 'slide':
            # An entering pane can pass its content check while most of it is
            # still clipped or veiled. Report the first ready full-pane frame too.
            full = next(t for t, remaining, s in zip(elapsed, slide, state) if not remaining and s)
            result['unclipped_ready_ms'] = round(full*1000/hz, 3)
        if kind == 'tap':
            # Report the input-to-first-present wait and all gaps before/into
            # readiness separately from the historical post-ready cadence.
            result['release_to_ready_max_ms'] = round(max([elapsed[0]*1000/hz] + intervals[:first_ready]), 3)
            intervals = intervals[first_ready:]
    elif states:
        raise ValueError(f'{name}: unexpected frame fields')
    result.update(interval_ms=stats(intervals), over_budget=sum(t > 1000/60 for t in intervals),
                  estimated_misses=sum(max(0, math.floor(t*60/1000 + .5)-1) for t in intervals))
    for key, values in [('update', update), ('draw', draw), ('present', present)]:
        result[key + '_ms'] = stats(t*1000/hz for t in values)
    if phases:
        interior = len(set(slide) - {0, phases})
        moved = next(t for t, s in zip(elapsed, slide) if s < phases)
        result.update(interior=interior, possible=phases-1, skipped=not interior,
                      first_motion_ms=round(moved*1000/hz, 3))
        if stall and (moved*1000/hz < stall-1 or interior):
            raise ValueError(f'{name}: injected stall not detected')
    elif kind in ('drag', 'deep'):
        result['distance'] = max(pos) - min(pos)
        if not result['distance']:
            raise ValueError(f'{name}: scroll did not move')
        if stall and (not intervals or max(intervals) < stall-1):
            raise ValueError(f'{name}: injected scroll stall not detected')
        if kind == 'deep':
            result.update(deep_spec=spec, **deep_scroll(name, spec, frames))
    return result


TRACE_VARIANTS = {'v16': 'prepared', 'v15': 'heavy', 'v14': 'artwork', 'v13': 'artwork', 'v12': 'large', 'v11': 'large', 'v10': 'replay', 'v2': 'standard', 'v3': 'deep', 'v4': 'extras', 'v5': 'extras-player',
                  'v6': 'extras', 'v7': 'extras-player', 'v8': 'extras', 'v9': 'extras-player'}
CURRENT_VERSIONS = {'prepared': 'v16', 'heavy': 'v15', 'artwork': 'v14', 'large': 'v12', 'replay': 'v10', 'standard': 'v2', 'deep': 'v3', 'extras': 'v8', 'extras-player': 'v9'}
EXTRAS_CHECKPOINTS = ('floor-all', 'floor-combined-detail', 'floor-run-detail', 'floor-job-detail',
                      'bunk-prev-month', 'bunk-next-month', 'bunk-select-month',
                      'news-all', 'news-unread', 'news-history')
VIDEO_CHECKPOINTS = ('player-youtube-open', 'player-youtube-hide', 'player-youtube-show', 'player-youtube-pause')
PLAYER_TAIL = ('player-youtube-done', 'player-podcast-open', 'player-podcast-pause',
               'player-podcast-rate-menu', 'player-podcast-rate', 'player-podcast-resume', 'player-podcast-done')
EXPANDED_PLAYER = (VIDEO_CHECKPOINTS +
                   ('player-scale-fill', 'player-scale-fit', 'player-audio-only', 'player-show-video') +
                   PLAYER_TAIL + ('player-now-playing', 'player-now-playing-done'))
PHOTO_LEG = ('extras-mess', 'photo-chats', 'photo-small-chat', 'photo-small-open',
             'photo-small-done', 'photo-small-back', 'photo-large-chat', 'photo-large-open',
             'photo-large-done', 'photo-large-back', 'photo-back-to-mess', 'extras-mail-accounts')
COVERAGE_CHECKPOINTS = {
    'v5': VIDEO_CHECKPOINTS + PLAYER_TAIL,
    'v6': EXTRAS_CHECKPOINTS,
    'v7': EXTRAS_CHECKPOINTS + EXPANDED_PLAYER,
    'v8': EXTRAS_CHECKPOINTS + PHOTO_LEG,
    'v9': EXTRAS_CHECKPOINTS + PHOTO_LEG + EXPANDED_PLAYER,
}
COVERAGE_COUNTS = {'v16': 61, 'v15': 61, 'v14': 61, 'v13': 61, 'v12': 61, 'v11': 55, 'v10': 53, 'v2': 113, 'v3': 53, 'v4': 91, 'v5': 110, 'v6': 116, 'v7': 144, 'v8': 126, 'v9': 154}

# Current acceptance contracts, not a list of every C action. Historical v2
# also used shorter journeys, so never infer current coverage from its header.
CURRENT_JOURNEYS = {
    'v2': ((('youtube-playlist-scroll', 'drag'), ('floor-markdown', 'tap'), ('floor-markdown-warm', 'tap'),
            ('floor-pi-session', 'slide'), ('mess-thread-scroll', 'drag'), ('mail-reader-scroll', 'drag'),
            ('bunk-agenda-scroll', 'drag'), ('news-article-scroll', 'drag'), ('youtube-rec-job-detail', 'slide')),
           (('sync-status', 'tap'), ('sync-done', 'tap'))),
    'v3': ((('stress-episodes-out', 'deep'), ('stress-playlist-out', 'deep'), ('floor-markdown', 'tap'),
            ('stress-markdown-end', 'deep'), ('stress-markdown-top', 'deep'), ('stress-chat-reverse', 'deep'),
            ('stress-goals-back', 'deep')),
           (('floor-sessions-scroll', 'drag'), ('floor-home', 'slide'))),
    'v8': ((('podcast-scroll-to-shows', 'drag'), ('mail-thread-next', 'tap')),
           (('home-use-cleanroom', 'tap'), ('home-use-after-hours', 'tap'))),
    'v9': ((('podcast-scroll-to-shows', 'drag'), ('mail-thread-next', 'tap'),
            ('home-use-cleanroom', 'tap'), ('home-use-after-hours', 'tap'), ('player-youtube-open', 'tap')),
           (('player-now-playing', 'tap'), ('player-now-playing-done', 'tap'))),
}


CURRENT_JOURNEYS['v10'] = CURRENT_JOURNEYS['v3']
CURRENT_JOURNEYS['v11'] = (
    (('up-next', 'slide'), ('podcast-all-episodes', 'slide'), ('scroll-all', 'drag'), *CURRENT_JOURNEYS['v3'][0]),
    CURRENT_JOURNEYS['v3'][1])


CURRENT_JOURNEYS['v16'] = CURRENT_JOURNEYS['v15'] = CURRENT_JOURNEYS['v14'] = CURRENT_JOURNEYS['v13'] = CURRENT_JOURNEYS['v12'] = (
    (('up-next', 'slide'), ('stress-queue-out', 'deep'), ('stress-queue-back', 'deep'),
     ('podcast-all-episodes', 'slide'), ('scroll-all', 'drag'), ('stress-episodes-out', 'deep'),
     ('stress-playlist-out', 'deep'), ('floor-markdown', 'tap'), ('stress-markdown-end', 'deep'),
     ('stress-markdown-top', 'deep'), ('stress-chat-reverse', 'deep'), ('floor-agents', 'tap'),
     ('floor-select-participant', 'slide'), ('floor-worker-scroll', 'drag'), ('stress-goals-back', 'deep'),
     ('floor-pi-session', 'slide'), ('floor-pi-scroll', 'drag')), CURRENT_JOURNEYS['v3'][1])


def require_action_count(version, actions):
    count = COVERAGE_COUNTS[version]
    # Historical traces went straight to the list. New traces enter and
    # leave a collection; require both extra transitions in order.
    pair = (('extras-managed', 'extras-floor-menu') if TRACE_VARIANTS[version].startswith('extras')
            else ('floor-menu', 'floor-menu-back'))
    menu = [(a['name'], a['kind']) for a in actions if a['name'] in pair]
    if menu:
        if menu != [(name, 'slide') for name in pair]:
            raise ValueError(f'{version}: incomplete FLOOR collection navigation')
        count += 2
    # View replaces the direct unread toggle on newer extras traces.
    show = [(a['name'], a['kind']) for a in actions if a['name'] in ('floor-show-unread', 'floor-show-all')]
    if show:
        if not TRACE_VARIANTS[version].startswith('extras') or show != [('floor-show-unread', 'tap'), ('floor-show-all', 'tap')]:
            raise ValueError(f'{version}: incomplete FLOOR View navigation')
        count += 2
    if len(actions) != count:
        raise ValueError(f'{version}: expected {count} actions, got {len(actions)}')


def check_current_journey(run):
    version, actions = run['version'], run['actions']
    require_action_count(version, actions)
    checkpoints, tail = CURRENT_JOURNEYS[version]
    steps = tuple((a['name'], a['kind']) for a in actions)
    names = {name for name, _ in checkpoints}
    if steps[0] != ('rec', 'slide') or tuple(step for step in steps if step[0] in names) != checkpoints:
        raise ValueError(f'{version}: missing, unordered or wrong-kind current journey checkpoints')
    if tail[-1][0] == 'floor-home' and ('floor-menu-back', 'slide') in steps:
        tail = (tail[0], ('floor-menu-back', 'slide'), tail[-1])
    if steps[-len(tail):] != tail:
        raise ValueError(f'{version}: expected tail ' + ', '.join(name for name, _ in tail))


def action_sequence(run):
    return [(a['name'], a['kind'], a['control_ms'], a.get('possible'), a.get('deep_spec'))
            for a in run['actions']]


def check_supplemental(version, actions):
    require_action_count(version, actions)
    names = tuple(a['name'] for a in actions)
    checkpoints = COVERAGE_CHECKPOINTS.get(version, ())
    if tuple(name for name in names if name in checkpoints) != checkpoints:
        label = 'player' if version == 'v5' else version
        raise ValueError(f'missing or unordered {label} checkpoints')
    photos = tuple(name for name in names if name.startswith('photo-'))
    if version in ('v8', 'v9'):
        first = names.index(PHOTO_LEG[0])  # Required by checkpoints above.
        if names[first:first+len(PHOTO_LEG)] != PHOTO_LEG or photos != PHOTO_LEG[1:-1]:
            raise ValueError(f'{version}: invalid photo leg')
    elif photos:
        raise ValueError(f'{version}: unexpected photo actions')


ART_SURFACES = ('queue', 'all', 'catalog', 'playlist')


def artwork_stats(record):
    fields = ['podcast_uploads', 'youtube_uploads', 'errors']
    fields.extend(f'{s}_{k}' for s in ART_SURFACES for k in ('draws', 'attempts'))
    if not record or record[0] != 'artwork' or len(record) != len(fields) + 1:
        raise ValueError('missing artwork measurements')
    stats = dict(zip(fields, map(int, record[1:]), strict=True))
    if (stats['errors'] or stats['podcast_uploads'] <= 24 or stats['youtube_uploads'] <= 64 or
            any(not 0 < stats[f'{s}_draws'] <= stats[f'{s}_attempts'] for s in ART_SURFACES)):
        raise ValueError('incomplete artwork coverage or decode/upload failure')
    return stats


ART_MAIN = ('lock', 'create', 'upload', 'evict', 'drain')


def artwork_profile(lines, art, hz, heavy):
    if len(lines) < 10 or lines[1][0] != 'cache':
        raise ValueError('missing artwork cache size')
    _, size = lines.pop(1)
    art['cache_bytes'] = int(size)
    if not (int(size) >= 400_000_000 if heavy else 0 < int(size) < 400_000_000):
        raise ValueError('wrong artwork cache size')
    costs = art['costs'] = {}
    for op in ('read', 'decode', *ART_MAIN):
        tag, name, count, total, peak = lines.pop(1)
        count, total, peak = map(int, (count, total, peak))
        if (tag, name) != ('cost', op) or count <= 0 or not 0 < peak <= total <= peak * count:
            raise ValueError('invalid artwork cost')
        costs[op] = dict(count=count, mean_ms=round(total*1000/hz/count, 5), max_ms=round(peak*1000/hz, 5))
    uploads = art['podcast_uploads'] + art['youtube_uploads']
    if (costs['read']['count'] != costs['decode']['count'] or costs['read']['count'] < uploads or
            costs['create']['count'] != uploads or costs['upload']['count'] != uploads):
        raise ValueError('inconsistent artwork counts')


def artwork_frames(result, frames, timings, hz):
    # Gaps end at the later presentation. The first sample is input latency,
    # not an inter-frame gap. Keep the exact frame, not independent maxima.
    index = max(range(1, len(frames)), key=lambda i: frames[i][0]-frames[i-1][0], default=0)
    result['worst_gap_frame'] = index
    result['worst_gap_art_ms'] = dict(zip(ART_MAIN, (round(t*1000/hz, 5) for t in timings[index]), strict=True))
    result['peak_art_ms'] = {key: round(max(t)*1000/hz, 5) for key, t in zip(ART_MAIN, zip(*timings), strict=True)}


def summarize(log, expected_variant=None, *, expected_version=None):
    lines = [s.split()[1:] for s in log.splitlines() if s.startswith('perf: ')]
    for line in lines:
        if line and line[0] == 'error':
            raise ValueError(' '.join(line))
    if not lines or not all(lines) or lines[0][0] != 'begin' or lines[-1][0] != 'end':
        raise ValueError('incomplete benchmark')
    _, hz, renderer, vsync, width, height, size, timer_ns, *version = lines[0]
    fixture = {}
    trace_version = version[0] if version else 'v1'
    variant = TRACE_VARIANTS.get(trace_version) if version else 'legacy'
    if variant is None:
        raise ValueError('unknown trace version')
    if expected_version and trace_version != expected_version:
        raise ValueError(f'expected {expected_version} benchmark, got {trace_version}')
    if expected_variant and variant != expected_variant:
        raise ValueError(f'expected {expected_variant} benchmark, got {variant}')
    deep = variant in ('deep', 'replay', 'large', 'artwork', 'heavy', 'prepared')
    art = artwork_stats(lines.pop(1)) if variant in ('artwork', 'heavy', 'prepared') else None
    if variant == 'prepared':
        tag, count, stored, misses = lines.pop(1)
        if tag != 'variants' or int(count) != 6157 or int(stored) <= 0 or int(misses):
            raise ValueError('incomplete prepared artwork')
        art.update(variants=int(count), variant_bytes=int(stored), unprepared_reads=int(misses))
    if version:
        dimensions = ('goals', 'sessions', 'messages', 'playlists', 'videos')
        fixture = dict(zip(dimensions, map(int, version[1:]), strict=True))
        if trace_version in ('v12', 'v13', 'v14', 'v15', 'v16') and (int(size), *fixture.values()) != (32768, 1024, 2144, 26385, 64, 1024):
            raise ValueError('incomplete large fixture')
        if trace_version == 'v11' and (int(size), fixture['playlists'], fixture['videos']) != (16384, 16, 512):
            raise ValueError('incomplete large REC fixture')
        if variant == 'replay' and fixture['messages'] != 24933:
            raise ValueError('incomplete FLOOR replay')
        if min(fixture.values()) <= 0:
            raise ValueError('empty fixture')
    hz = int(hz)
    if hz <= 0:
        raise ValueError('invalid timer')
    profiled = trace_version in ('v14', 'v15', 'v16')
    if profiled:
        artwork_profile(lines, art, hz, variant in ('heavy', 'prepared'))
    actions, frames, timings = [], [], []
    current = None
    for tag, *values in lines[1:]:
        if tag == 'frame' and current:
            if profiled:
                costs = tuple(map(int, values[:len(ART_MAIN)]))
                if len(costs) != len(ART_MAIN) or min(costs) < 0:
                    raise ValueError('invalid frame artwork timings')
                timings.append(costs)
                values = values[len(ART_MAIN):]
            frames.append(tuple(map(int, values)))
            continue
        if current:
            actions.append(action(*current, frames, hz))
            if profiled:
                artwork_frames(actions[-1], frames, timings, hz)
            frames, timings = [], []
        if tag == 'end':
            break
        if tag != 'action':
            raise ValueError('unexpected trace record')
        stress = deep and values[3:4] == ['deep']
        if len(values) != (7 if stress else 4 if version else 3) or (not deep and values[3:4] == ['deep']):
            raise ValueError('unexpected action fields')
        name, phases, stall, *fields = values
        current = name, int(phases), int(stall), fields[0] if fields else None, tuple(map(int, fields[1:]))
    controls = {a['name']: (a['kind'], a['control_ms']) for a in actions if a['control_ms']}
    names = {a['name'] for a in actions}
    if (lines[-1] != ['end', str(len(actions)), str(sum(a['frames'] for a in actions))] or
            sum(row[0] == 'end' for row in lines) != 1 or len(names) != len(actions) or not controls or
            (version and (controls.get('control-scroll') != ('drag', 100) or
                          controls.get('control-back') != ('slide', 220)))):
        raise ValueError('incomplete benchmark or missing control')
    result = dict(renderer=renderer, vsync=bool(int(vsync)), width=int(width), height=int(height),
                  episodes=int(size), timer_ns=int(timer_ns), version=trace_version, actions=actions)
    if art:
        result['artwork'] = art
    if version:
        result['fixture'] = fixture
    if variant in ('extras', 'extras-player'):
        result['variant'] = variant
        check_supplemental(trace_version, actions)
    if deep:
        legs = [a for a in actions if a['kind'] == 'deep']
        if not legs:
            raise ValueError('missing deep-scroll actions')
        result.update(variant=variant, missing_content_frames=sum(a['missing_content_frames'] for a in legs))
    return result


def report(path, data):
    print(f"{path} {data['renderer']} vsync={data['vsync']} {data['width']}x{data['height']} "
          f"episodes={data['episodes']} clock={data['timer_ns']}ns/call")
    if 'fixture' in data:
        print('fixture: ' + ' '.join(f'{key}={n}' for key, n in data['fixture'].items()))
    if data.get('variant') in ('extras', 'extras-player'):
        print(f"{data['variant']} {data['version']}: {len(data['actions'])} actions")
    if 'artwork' in data:
        print('artwork: ' + ' '.join(f'{k}={v}' for k, v in data['artwork'].items() if k != 'costs'))
        for name, cost in data['artwork'].get('costs', {}).items():
            print(f"  {name}: {cost['count']} calls, mean {cost['mean_ms']} ms, max {cost['max_ms']} ms")
    if data.get('variant') in ('deep', 'replay', 'large', 'artwork', 'heavy', 'prepared'):
        print(f"deep scroll: {data['missing_content_frames']} presented frames with missing viewport content")
    print('action                       first   ready     end    gap p95/p99/max   >16.67/miss  all max  to-ready max  peak update/draw/present   SQL bakes  slide or travel')
    for a in data['actions']:
        gap = a['interval_ms']
        gaps = '/'.join(f'{gap[k]:.1f}' for k in ('p95', 'p99', 'max')) if gap else '-'
        peak = '/'.join(f"{a[k+'_ms']['max']:.1f}" for k in ('update', 'draw', 'present'))
        motion = '-'
        if a['kind'] == 'drag':
            motion = f"{a['distance']}px"
        elif a['kind'] == 'deep':
            lo, hi = a['viewport_rows']
            motion = (f"{a['distance']}px rows=[{lo},{hi}) {a['start_row']}->{a['settled_row']} "
                      f"window-changes={a['window_changes']} ({a['directional_window_changes']} with travel) "
                      f"missing={a['missing_content_frames']} max-streak={a['longest_missing_streak']} "
                      f"md=0x{a['markdown_markers']:x}")
        elif a['kind'] == 'slide':
            motion = (f"{a['interior']}/{a['possible']} first motion {a['first_motion_ms']:.1f}ms" +
                      (' SKIPPED' if a['skipped'] else ''))
        if a['control_ms']:
            motion += f" (injected {a['control_ms']}ms)"
        ready = f"{a['ready_ms']:.1f}" if 'ready_ms' in a else '-'
        all_gaps = a['all_interval_ms']
        all_max = f"{all_gaps['max']:.1f}" if all_gaps else '-'
        to_ready = f"{a['release_to_ready_max_ms']:.1f}" if 'release_to_ready_max_ms' in a else '-'
        print(f"{a['name']:25} {a['first_ms']:8.1f} {ready:>7} {a['finish_ms']:7.1f} {gaps:>18} "
              f"{a['over_budget']:5}/{a['estimated_misses']:<5} {all_max:>8} {to_ready:>13} "
              f"{peak:>23} {a['sql']:5} {a['bakes']:5}  {motion}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--json', action='store_true')
    parser.add_argument('--expect-variant', choices=CURRENT_VERSIONS)
    version = parser.add_mutually_exclusive_group()
    version.add_argument('--expect-version', choices=('v1', *TRACE_VARIANTS))
    version.add_argument('--expect-current', action='store_true',
                         help='require complete, matching current journeys for --expect-variant')
    args = parser.parse_args()
    if args.expect_current and not args.expect_variant:
        parser.error('--expect-current requires --expect-variant')
    expected_version = CURRENT_VERSIONS[args.expect_variant] if args.expect_current else args.expect_version
    results = {}
    reference = None
    for path in args.logs:
        try:
            run = summarize(path.read_text(), args.expect_variant, expected_version=expected_version)
            if args.expect_current:
                check_current_journey(run)
                sequence = action_sequence(run)
                if reference is None:
                    reference = sequence
                elif sequence != reference:
                    raise ValueError(f'action declarations differ from {args.logs[0]}')
            results[str(path)] = run
        except (OSError, ValueError) as error:
            raise SystemExit(f'{path}: {error}') from error
    if args.json:
        print(json.dumps(results, indent=2))
    else:
        for log, data in results.items():
            report(log, data)
