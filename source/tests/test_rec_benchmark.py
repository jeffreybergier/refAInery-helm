import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import rec_benchmark as bench


# Virtual microsecond clock. Each action starts a new timeline, after a pause.
TRACE = '''perf: begin 1000000 opengles2 1 320 548 6144 125
perf: action podcasts 10 0
perf: frame 33000 23000 6000 4000 9 0 23 4
perf: frame 50000 1000 2000 1000 9 0 0 1
perf: frame 100000 3000 5000 2000 6 0 0 0
perf: frame 170000 1000 3000 1000 0 0 1 0
perf: action drag 0 0
perf: frame 5000 1000 1000 1000 0 0 0 0
perf: frame 21666 1000 1000 1000 0 10 0 0
perf: frame 54999 1000 1000 1000 0 30 0 0
perf: action control 10 220
perf: frame 230000 224000 1000 5000 0 0 2 0
perf: end 3 8'''


SWEEP_TRACE = '''perf: begin 1000000 opengles2 0 320 548 6144 125 v2 384 769 160 32 96
perf: action floor-markdown 0 0 tap
perf: frame 5000 1000 2000 1000 0 0 0 0 0
perf: frame 350000 15000 2000 1000 0 0 9 24 1
perf: frame 502000 1000 2000 1000 0 0 0 0 2
perf: action floor-markdown-scroll 0 0 drag
perf: frame 5000 1000 1000 1000 0 20 0 0 1
perf: frame 400000 1000 1000 1000 0 300 0 0 2
perf: action control-scroll 0 100 drag
perf: frame 5000 1000 1000 1000 0 0 0 0 1
perf: frame 112000 101000 1000 1000 0 20 0 0 2
perf: action control-back 10 220 slide
perf: frame 230000 224000 1000 5000 0 0 2 0 2
perf: end 4 8'''


# v3 deep frames append clipped first/end rows, window origin (or laid rows),
# missing-content flag, and visible Markdown markers. This return leg loses
# content for two presents (one after first readiness) and then recovers.
DEEP_TRACE = SWEEP_TRACE.replace(' v2 ', ' v3 ').replace('perf: end 4 8', '''perf: action stress-chat-return 0 0 deep 81 2 0
perf: frame 5000 1000 1000 1000 0 4000 0 0 1 50 55 57 0 0
perf: frame 21000 1000 1000 1000 0 4900 0 0 0 65 70 57 1 0
perf: frame 38000 1000 1000 1000 0 5000 0 0 0 67 72 75 1 0
perf: frame 55000 1000 1000 1000 0 5200 0 0 1 70 75 75 0 0
perf: frame 72000 1000 1000 1000 0 6200 0 0 2 83 88 90 0 0
perf: end 5 13''')


COVERAGE = ('floor-all', 'floor-combined-detail', 'floor-run-detail', 'floor-job-detail',
            'bunk-prev-month', 'bunk-next-month', 'bunk-select-month',
            'news-all', 'news-unread', 'news-history')
PLAYER = ('player-youtube-open', 'player-youtube-hide', 'player-youtube-show',
          'player-youtube-pause', 'player-youtube-done', 'player-podcast-open',
          'player-podcast-pause', 'player-podcast-rate-menu', 'player-podcast-rate',
          'player-podcast-resume', 'player-podcast-done')
EXPANDED_PLAYER = (COVERAGE + PLAYER[:4] +
                   ('player-scale-fill', 'player-scale-fit', 'player-audio-only', 'player-show-video') +
                   PLAYER[4:] + ('player-now-playing', 'player-now-playing-done'))


PHOTO_STEPS = ('extras-mess', 'photo-chats', 'photo-small-chat', 'photo-small-open',
               'photo-small-done', 'photo-small-back', 'photo-large-chat', 'photo-large-open',
               'photo-large-done', 'photo-large-back', 'photo-back-to-mess', 'extras-mail-accounts')


def supplemental_trace(version, names, total):
    prefix = SWEEP_TRACE.replace(' v2 ', f' {version} ').rsplit('perf: end', 1)[0]
    names = (*names, *(f'other-{i}' for i in range(total - 4 - len(names))))
    actions = ''.join(f'perf: action {name} 0 0 tap\n'
                      'perf: frame 5000 1000 2000 1000 0 0 0 0 2\n' for name in names)
    return prefix + actions + f'perf: end {4+len(names)} {8+len(names)}'


CONTROLS_ONLY = (SWEEP_TRACE.splitlines()[0] + '\nperf: action control-scroll' +
                 SWEEP_TRACE.split('perf: action control-scroll', 1)[1].replace('end 4 8', 'end 2 3'))


def make_journey(version, milestones, total, tail):
    """Build structurally valid samples without encoding the device's whole journey."""
    header, controls = CONTROLS_ONLY.split('\n', 1)
    controls = controls.rsplit('perf: end', 1)[0]
    samples = {
        'tap': [(5000, 0, 0, 2)], 'slide': [(5000, 0, 0, 2)],
        'drag': [(5000, 0, 0, 1), (21000, 0, 30, 2)],
        'deep': [(5000, 0, 0, '1 50 55 57 0 0'), (21000, 0, 30, '2 83 88 90 0 0')],
    }

    def record(name, kind):
        fields = ' 81 1 0' if kind == 'deep' else ''
        return (f'perf: action {name} {10 if kind == "slide" else 0} 0 {kind}{fields}\n' +
                ''.join(f'perf: frame {t} 1000 1000 1000 {s} {p} 0 0 {state}\n'
                        for t, s, p, state in samples[kind]))

    filler = [(f'other-{i}', 'tap') for i in range(total - len(milestones) - len(tail) - 3)]
    trace = (header.replace(' v2 ', f' {version} ') + '\n' + record('rec', 'slide') + controls +
             ''.join(record(*step) for step in (*milestones, *filler, *tail)))
    return trace + f'perf: end {total} {trace.count("perf: frame ")}'


def current_journey(variant):
    if variant == 'prepared':
        return current_journey('heavy').replace('v15', 'v16').replace(
            'perf: cache', 'perf: variants 6157 75000000 0\nperf: cache')
    if variant in ('artwork', 'heavy', 'historical-art'):
        header, body = current_journey('large').split('\n', 1)
        version = {'historical-art': 'v13', 'artwork': 'v14', 'heavy': 'v15'}[variant]
        art = 'perf: artwork 380 232 0 450 510 340 417 8 16 721 850\n'
        if version != 'v13':
            size = 450000000 if variant == 'heavy' else 35000000
            art += f'perf: cache {size}\n' + ''.join(f'perf: cost {k} 612 700 50\n' for k in
                ('read', 'decode', 'lock', 'create', 'upload', 'evict', 'drain'))
            body = body.replace('perf: frame ', 'perf: frame 1 2 3 4 12 ')
        return header.replace(' v12 ', f' {version} ') + '\n' + art + body
    if variant == 'standard':
        return make_journey('v2', (
            ('youtube-playlist-scroll', 'drag'), ('floor-markdown', 'tap'), ('floor-markdown-warm', 'tap'),
            ('floor-pi-session', 'slide'), ('mess-thread-scroll', 'drag'), ('mail-reader-scroll', 'drag'),
            ('bunk-agenda-scroll', 'drag'), ('news-article-scroll', 'drag'), ('youtube-rec-job-detail', 'slide'),
        ), 113, (('sync-status', 'tap'), ('sync-done', 'tap')))
    if variant in ('deep', 'large'):
        large = variant == 'large'
        prefix = (('up-next', 'slide'), ('stress-queue-out', 'deep'), ('stress-queue-back', 'deep'),
                  ('podcast-all-episodes', 'slide'), ('scroll-all', 'drag')) if large else ()
        agents = (('floor-agents', 'tap'), ('floor-select-participant', 'slide'),
                  ('floor-worker-scroll', 'drag')) if large else ()
        pi = (('floor-pi-session', 'slide'), ('floor-pi-scroll', 'drag')) if large else ()
        trace = make_journey('v12' if large else 'v3', (*prefix,
            ('stress-episodes-out', 'deep'), ('stress-playlist-out', 'deep'), ('floor-markdown', 'tap'),
            ('stress-markdown-end', 'deep'), ('stress-markdown-top', 'deep'), ('stress-chat-reverse', 'deep'),
            *agents, ('stress-goals-back', 'deep'), *pi,
        ), 61 if large else 53, (('floor-sessions-scroll', 'drag'), ('floor-home', 'slide')))
        return trace.replace('6144 125 v12 384 769 160 32 96', '32768 125 v12 1024 2144 26385 64 1024')
    extras = (*((n, 'tap') for n in COVERAGE), ('podcast-scroll-to-shows', 'drag'),
              *((n, 'tap') for n in PHOTO_STEPS), ('mail-thread-next', 'tap'))
    themes = (('home-use-cleanroom', 'tap'), ('home-use-after-hours', 'tap'))
    if variant == 'extras':
        return make_journey('v8', extras, 126, themes)
    return make_journey('v9', (*extras, *themes, *((n, 'tap') for n in EXPANDED_PLAYER[len(COVERAGE):-2])),
                        154, (('player-now-playing', 'tap'), ('player-now-playing-done', 'tap')))


class TestCurrentJourneyCLI(unittest.TestCase):
    def run_cli(self, *logs, flags=('--expect-variant', 'standard', '--expect-current')):
        with tempfile.TemporaryDirectory() as path:
            paths = [Path(path) / f'run-{i}.log' for i in range(1, len(logs) + 1)]
            for log, p in zip(logs, paths, strict=True):
                p.write_text(log)
            return subprocess.run([sys.executable, '-B', str(Path(bench.__file__)), '--json', *flags, *paths],
                                  capture_output=True, text=True)

    def test_current_rejects_controls_only_even_with_a_valid_end_record(self):
        result = self.run_cli(CONTROLS_ONLY)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected 113 actions, got 2', result.stderr)

    def test_current_requires_explicit_matching_header_version(self):
        trace = current_journey('standard')
        for header, message in [('', 'incomplete benchmark'),
                                (trace.splitlines()[0].split(' v2 ')[0] + '\n', 'expected v2 benchmark, got v1'),
                                (trace.splitlines()[0].replace(' v2 ', ' v3 ') + '\n',
                                 'expected v2 benchmark, got v3')]:
            with self.subTest(header=header):
                result = self.run_cli(header + trace.split('\n', 1)[1])
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)

    def test_current_rejects_truncated_trace_even_with_recounted_footer(self):
        trace = current_journey('standard').split('perf: action sync-done', 1)[0]
        result = self.run_cli(trace + f'perf: end 112 {trace.count("perf: frame ")}')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected 113 actions, got 112', result.stderr)

    def test_current_requires_ordered_milestones_unique_names_and_known_tail_at_full_count(self):
        trace = current_journey('standard')
        for invalid, message in [
            (trace.replace('bunk-agenda-scroll', 'not-a-milestone'), 'checkpoints'),
            (trace.replace('floor-markdown 0 0 tap', 'floor-markdown 10 0 slide'), 'checkpoints'),
            (trace.replace('floor-markdown ', 'temp ').replace('floor-markdown-warm ', 'floor-markdown ')
             .replace('temp ', 'floor-markdown-warm '), 'checkpoints'),
            (trace.replace('other-1 ', 'other-0 '), 'incomplete benchmark'),
            (trace.replace('sync-done', 'not-the-tail'), 'expected tail'),
        ]:
            with self.subTest(message=message):
                result = self.run_cli(invalid)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)

    def test_other_current_journeys_reject_a_valid_action_after_the_known_tail(self):
        for variant in ('deep', 'extras', 'extras-player'):
            with self.subTest(variant=variant):
                trace, footer = current_journey(variant).rsplit('perf: end ', 1)
                # Move one filler action from the middle to after the real tail; counts still match.
                filler = ('perf: action other-0 0 0 tap\n'
                          'perf: frame 5000 1000 1000 1000 0 0 0 0 2\n')
                self.assertIn(filler, trace)
                result = self.run_cli(trace.replace(filler, '') + filler + 'perf: end ' + footer,
                                      flags=('--expect-variant', variant, '--expect-current'))
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('expected tail', result.stderr)

    def test_historical_v2_and_v1_remain_available_without_current_gate(self):
        old_v2 = make_journey('v2', (('floor-markdown', 'tap'),), 36, (('floor-home', 'slide'),))
        for trace, flags in [(TRACE, ('--expect-version', 'v1')),
                             (old_v2, ('--expect-variant', 'standard', '--expect-version', 'v2'))]:
            with self.subTest(flags=flags):
                result = self.run_cli(trace, flags=flags)
                self.assertEqual(result.returncode, 0, result.stderr)
        result = self.run_cli(old_v2)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected 113 actions, got 36', result.stderr)

    def test_current_batch_requires_the_same_journey_in_every_launch(self):
        trace = current_journey('standard')
        result = self.run_cli(trace, trace.replace('other-0 ', 'alternate '))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('run-2.log', result.stderr)
        self.assertIn('action declarations differ', result.stderr)
        self.assertEqual(result.stdout, '')


class TestBenchmark(unittest.TestCase):
    def test_floor_view_steps(self):
        run = bench.summarize(current_journey('extras'), 'extras')
        steps = run['actions']
        steps[1:1] = [dict(name=name, kind='tap') for name in ('floor-show-unread', 'floor-show-all')]
        bench.check_current_journey(run)
        steps.pop(1)
        with self.assertRaises(ValueError):
            bench.check_current_journey(run)

    def test_floor_collection_steps(self):
        run = bench.summarize(current_journey('deep'), 'deep')
        steps = run['actions']
        steps.insert(1, dict(name='floor-menu', kind='slide'))
        steps.insert(-1, dict(name='floor-menu-back', kind='slide'))
        bench.check_current_journey(run)
        steps.pop(-2)
        with self.assertRaises(ValueError):
            bench.check_current_journey(run)

    def test_expanded_suites_require_coverage_and_complete_action_counts(self):
        for version, variant, names, total in [('v6', 'extras', COVERAGE, 116),
                                               ('v7', 'extras-player', EXPANDED_PLAYER, 144)]:
            data = bench.summarize(supplemental_trace(version, names, total), variant)
            self.assertEqual(data['version'], version)
            self.assertEqual(len(data['actions']), total)
            for checkpoints, count in [(names[:-1], total), (names[::-1], total), (names, total - 1)]:
                with self.subTest(version=version, count=count), self.assertRaises(ValueError):
                    bench.summarize(supplemental_trace(version, checkpoints, count), variant)

    def test_photo_suites_require_complete_ordered_photo_leg_before_mail(self):
        for version, variant, prefix, tail, total in [
            ('v8', 'extras', COVERAGE, (), 126),
            ('v9', 'extras-player', COVERAGE, EXPANDED_PLAYER[len(COVERAGE):], 154),
        ]:
            valid = supplemental_trace(version, prefix + PHOTO_STEPS + tail, total)
            self.assertEqual(len(bench.summarize(valid, variant)['actions']), total)
            for photos, count in [(PHOTO_STEPS[:-2] + PHOTO_STEPS[-1:], total),
                                  (PHOTO_STEPS[::-1], total), (PHOTO_STEPS, total-1)]:
                with self.subTest(version=version, photos=photos, count=count), self.assertRaises(ValueError):
                    bench.summarize(supplemental_trace(version, prefix + photos + tail, count), variant)

    def test_history_rejects_truncated_or_photo_mislabeled_supplemental_runs(self):
        for version, names, total in [('v4', (), 91), ('v5', PLAYER, 110),
                                      ('v6', COVERAGE, 116), ('v7', EXPANDED_PLAYER, 144)]:
            for actions, count in [(names, total-1), (names + PHOTO_STEPS, total)]:
                with self.subTest(version=version, count=count), self.assertRaises(ValueError):
                    bench.summarize(supplemental_trace(version, actions, count))

    def test_extras_trace_uses_v2_samples_and_requires_both_controls(self):
        extras = supplemental_trace('v4', (), 91)
        data = bench.summarize(extras, expected_variant='extras')
        self.assertEqual(data['variant'], 'extras')
        self.assertEqual(data['actions'][:4], bench.summarize(SWEEP_TRACE)['actions'])
        for trace, variant in [(extras, 'standard'), (SWEEP_TRACE, 'extras'),
                               (DEEP_TRACE, 'extras'), (extras.replace('control-scroll', 'scroll'), 'extras'),
                               (extras.replace('220 slide', '0 slide'), 'extras')]:
            with self.subTest(variant=variant), self.assertRaises(ValueError):
                bench.summarize(trace, expected_variant=variant)

    def test_player_trace_is_distinct_and_requires_both_playback_paths(self):
        historical = supplemental_trace('v5', PLAYER, 110)
        self.assertEqual(bench.summarize(historical, 'extras-player')['variant'], 'extras-player')
        with self.assertRaises(ValueError):
            bench.summarize(historical, 'extras')
        for names in (PLAYER[:5], PLAYER[5:], PLAYER[::-1]):
            with self.subTest(names=names), self.assertRaisesRegex(ValueError, 'player checkpoints'):
                bench.summarize(supplemental_trace('v5', names, 110), 'extras-player')

    def test_explicit_version_check_allows_archives_without_accepting_substitution(self):
        historical = supplemental_trace('v5', PLAYER, 110)
        self.assertEqual(bench.summarize(historical, 'extras-player', expected_version='v5')['version'], 'v5')
        with self.assertRaisesRegex(ValueError, 'expected v9 benchmark, got v5'):
            bench.summarize(historical, 'extras-player', expected_version='v9')

    # @relation(RF-SWT-HELM-IMG-004, scope=line, role=Test)
    def test_prepared_requires_complete_persistent_variants(self):
        trace = current_journey('heavy').replace('v15', 'v16')
        with self.assertRaises(ValueError):
            bench.summarize(trace, 'prepared')
        trace = trace.replace('perf: cache', 'perf: variants 6157 75000000 0\nperf: cache')
        self.assertEqual(bench.summarize(trace, 'prepared')['artwork']['variant_bytes'], 75000000)
        for invalid in ('6156 75000000 0', '6157 0 0', '6157 75000000 1'):
            with self.assertRaises(ValueError):
                bench.summarize(trace.replace('6157 75000000 0', invalid))

    def test_artwork_profile(self):
        self.assertNotIn('costs', bench.summarize(current_journey('historical-art'))['artwork'])
        trace = current_journey('heavy')
        data = bench.summarize(trace, 'heavy')
        self.assertEqual(data['artwork']['costs']['decode']['count'], 612)
        self.assertGreater(data['actions'][0]['worst_gap_art_ms']['upload'], 0)
        for bad in ('cache 12', 'cost read 612 1 50', 'cost lock -1 700 50', 'frame 1 2 3 4'):
            original = {'cache': 'cache 450000000', 'cost': ' '.join(bad.split()[:2]) + ' 612 700 50',
                        'frame': 'frame 1 2 3 4 12'}[bad.split()[0]]
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                bench.summarize(trace.replace(original, bad, 1))

    def test_artwork_requires_upload_churn_and_draws_on_each_surface(self):
        trace = current_journey('artwork')
        data = bench.summarize(trace, 'artwork')
        self.assertEqual(data['artwork']['podcast_uploads'], 380)
        self.assertEqual(data['artwork']['playlist_draws'], 721)
        record = trace.splitlines()[1]
        for bad in ('', record.replace('380', '0'), record.replace('232', '1'), record.replace(' 0 ', ' 1 '),
                    record.replace('450', '0'), record.replace('340', '0'), record.replace(' 8 ', ' 0 '),
                    record.replace('721', '0'), record.replace('850', '50')):
            with self.subTest(bad=bad), self.assertRaisesRegex(ValueError, 'artwork'):
                bench.summarize(trace.replace(record + '\n', bad + '\n'), 'artwork')

    def test_large_requires_large_fixture_not_a_relabelled_deep_run(self):
        trace = current_journey('large')
        self.assertEqual(bench.summarize(trace, 'large')['variant'], 'large')
        for old, new in [('32768 125', '6144 125'), (' 64 1024', ' 32 96'), ('1024 2144 26385', '384 769 160')]:
            with self.assertRaisesRegex(ValueError, 'large fixture'):
                bench.summarize(trace.replace(old, new), 'large')
        for action in ('stress-queue-out', 'floor-worker-scroll', 'floor-pi-scroll'):
            with self.assertRaisesRegex(ValueError, 'checkpoints'):
                bench.check_current_journey(bench.summarize(trace.replace(action, 'other-route'), 'large'))

    def test_deep_counts_missing_presents_even_after_readiness(self):
        data = bench.summarize(DEEP_TRACE)
        leg = data['actions'][-1]
        self.assertEqual(data['variant'], 'deep')
        self.assertEqual(data['missing_content_frames'], 2)
        self.assertEqual(leg['missing_content_frames'], 2)
        self.assertEqual(leg['longest_missing_streak'], 2)
        self.assertEqual(leg['directional_window_changes'], 2)
        self.assertEqual(leg['viewport_rows'], [50, 88])
        self.assertEqual(leg['interval_ms']['max'], 17)

    def test_deep_requires_direction_target_refills_and_markers(self):
        for bad in [DEEP_TRACE.replace('deep 81 2 0', 'deep -81 2 0'),
                    DEEP_TRACE.replace('deep 81 2 0', 'deep 91 2 0'),
                    DEEP_TRACE.replace('deep 81 2 0', 'deep 81 3 0'),
                    DEEP_TRACE.replace('deep 81 2 0', 'deep 81 2 3'),
                    DEEP_TRACE.replace('1 50 55 57 0 0', '1 80 85 57 0 0'),
                    DEEP_TRACE.replace('0 65 70 57 1 0', '0 65 70 57 0 0'),
                    DEEP_TRACE.replace('2 83 88 90 0 0', '2 83 88 90 1 0'),
                    SWEEP_TRACE.replace(' v2 ', ' v3 ')]:
            with self.subTest(trace=bad), self.assertRaises(ValueError):
                bench.summarize(bad)
        markdown = DEEP_TRACE.replace('deep 81 2 0', 'deep 81 0 11')
        markdown = markdown.replace('1 70 75 75 0 0', '1 70 75 75 0 3').replace('2 83 88 90 0 0', '2 83 88 90 0 8')
        self.assertEqual(bench.summarize(markdown)['actions'][-1]['markdown_markers'], 11)
        tail_disappeared = markdown.replace('1 70 75 75 0 3', '1 70 75 75 0 11')
        tail_disappeared = tail_disappeared.replace('2 83 88 90 0 8', '2 83 88 90 0 0')
        with self.assertRaisesRegex(ValueError, 'coverage'):
            bench.summarize(tail_disappeared)

    def test_sweep_separates_first_present_content_and_settle(self):
        data = bench.summarize(SWEEP_TRACE)
        modal, drag, _, _ = data['actions']
        self.assertEqual(data['fixture']['goals'], 384)
        self.assertEqual((modal['first_ms'], modal['ready_ms'], modal['finish_ms']), (5, 350, 502))
        self.assertEqual(modal['kind'], 'tap')
        self.assertNotIn('distance', modal)
        self.assertEqual(modal['interval_ms']['max'], 152)  # historical post-ready cadence
        self.assertEqual(modal['all_interval_ms']['max'], 345)
        self.assertEqual(modal['release_to_ready_max_ms'], 345)
        self.assertEqual(drag['all_interval_ms'], drag['interval_ms'])
        self.assertNotIn('release_to_ready_max_ms', drag)
        self.assertEqual(drag['distance'], 280)
        self.assertEqual(drag['interval_ms']['max'], 395)

    def test_slow_single_present_is_valid_when_ready_and_settled(self):
        tap = ('perf: frame 7000000 6990000 2000 1000 0 0 9 24 2')
        trace = SWEEP_TRACE.splitlines()
        trace[2:5] = [tap]
        modal = bench.summarize('\n'.join(trace).replace('end 4 8', 'end 4 6'))['actions'][0]
        self.assertEqual((modal['first_ms'], modal['ready_ms'], modal['finish_ms']), (7000, 7000, 7000))
        self.assertIsNone(modal['all_interval_ms'])  # no artificial frame at release
        self.assertEqual(modal['release_to_ready_max_ms'], 7000)

    def test_slide_can_finish_animating_before_content_is_ready(self):
        trace = SWEEP_TRACE.replace('floor-markdown 0 0 tap', 'floor-goal 10 0 slide')
        trace = trace.replace('0 0 0 0 0\nperf: frame 350000', '10 0 0 0 0\nperf: frame 350000')
        trace = trace.replace('350000 15000 2000 1000 0 0 9 24 1', '170000 15000 2000 1000 0 0 9 24 0')
        slide = bench.summarize(trace)['actions'][0]
        self.assertEqual((slide['first_ms'], slide['first_motion_ms'], slide['ready_ms']), (5, 170, 502))
        self.assertTrue(slide['skipped'])

    def test_v2_requires_real_settle_and_both_positive_controls(self):
        for bad in [SWEEP_TRACE.replace('502000 1000 2000 1000 0 0 0 0 2', '502000 1000 2000 1000 0 0 0 0 1'),
                    SWEEP_TRACE.replace('control-back 10 220 slide', 'control-back 10 0 slide'),
                    SWEEP_TRACE.replace('control-scroll 0 100 drag', 'control-scroll 0 0 drag'),
                    SWEEP_TRACE.replace('floor-markdown-scroll', 'floor-markdown'),
                    SWEEP_TRACE.replace('9 24 1', '9 24 2'),
                    SWEEP_TRACE.replace('0 300 0 0 2', '0 20 0 0 2')]:
            with self.subTest(trace=bad), self.assertRaises(ValueError):
                bench.summarize(bad)

    def test_skipped_and_partial_transitions(self):
        tap, _, control = bench.summarize(TRACE)['actions']
        self.assertEqual(tap['first_ms'], 33)
        self.assertEqual(tap['finish_ms'], 170)
        self.assertEqual(tap['interior'], 2)  # repeated phase isn't progress
        self.assertEqual(tap['sql'], 24)
        self.assertEqual(tap['bakes'], 5)
        self.assertEqual(tap['update_ms']['max'], 23)
        self.assertEqual(tap['draw_ms']['max'], 6)
        self.assertEqual(tap['present_ms']['max'], 4)
        self.assertTrue(control['skipped'])
        self.assertEqual(control['first_ms'], 230)
        self.assertIsNone(control['interval_ms'])  # no fake 0 ms cadence

    def test_scroll_does_not_count_idle_or_tap_latency(self):
        drag = bench.summarize(TRACE)['actions'][1]
        self.assertEqual(drag['interval_ms']['p95'], 33.333)
        self.assertEqual(drag['over_budget'], 1)
        self.assertEqual(drag['estimated_misses'], 1)
        self.assertEqual(drag['distance'], 30)

    def test_budget_is_not_an_estimated_drop(self):
        smooth = bench.summarize(TRACE.replace('54999', '38332'))['actions'][1]
        self.assertEqual(smooth['over_budget'], 0)
        late = bench.summarize(TRACE.replace('54999', '39000'))['actions'][1]
        self.assertEqual(late['over_budget'], 1)
        self.assertEqual(late['estimated_misses'], 0)
        long_gap = bench.summarize(TRACE.replace('54999', '121666'))['actions'][1]
        self.assertEqual(long_gap['estimated_misses'], 5)

    def test_scroll_stall_requires_visible_gap(self):
        control = TRACE.replace('action drag 0 0', 'action drag 0 100')
        with self.assertRaisesRegex(ValueError, 'stall'):
            bench.summarize(control)
        drag = bench.summarize(control.replace('54999', '121666'))['actions'][1]
        self.assertEqual(drag['control_ms'], 100)
        self.assertEqual(drag['estimated_misses'], 5)

    def test_invalid_runs_are_not_baselines(self):
        for bad in [TRACE[:-2], TRACE + '\n' + TRACE, TRACE.replace('54999', '10000'),
                    TRACE.replace('0 30 0 0', '0 0 0 0').replace('0 10 0 0', '0 0 0 0'),
                    TRACE.replace('230000 224000', '10000 4000'),
                    TRACE.replace('170000 1000 3000 1000 0', '170000 1000 3000 1000 4')]:
            with self.subTest(trace=bad), self.assertRaises(ValueError):
                bench.summarize(bad)


if __name__ == '__main__':
    unittest.main()
