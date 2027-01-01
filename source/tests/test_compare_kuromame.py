import contextlib
import csv
import io
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import compare_kuromame as cmp
from test_rec_benchmark import COVERAGE, EXPANDED_PLAYER, PHOTO_STEPS, PLAYER, current_journey, supplemental_trace

TARGET = '''reuse=no host checkout at run time:
0123456789abcdef0123456789abcdef01234567
aaaa  build/ios-bench/HELMbench.ipa
Kuromame
iPhone5,2
    <key>ProductVersion</key>
    <string>8.4.1</string>
'''
HEADER = 'perf: begin 1000000 opengles2 1 320 548 6144 125 v2 384 769 160 32 96'
SLIDE = '''perf: action swipe 3 0 slide
perf: frame 5000 1000 2000 1000 3 0 0 0 0
perf: frame 55000 1500 2000 1000 2 0 9 24 0
perf: frame 105000 1000 2000 1000 1 0 0 1 1
perf: frame 155000 1000 2000 1000 0 0 0 0 2'''
DRAG = '''perf: action scrolly 0 0 drag
perf: frame 5000 1000 1000 1000 0 20 0 0 1
perf: frame 21666 1000 1000 1000 0 30 0 0 1
perf: frame 54999 1000 1000 1000 0 60 0 0 2'''
# The clock restarts at each release. The driver's 700 ms between actions
# isn't logged here, and either tap can wait through a disambiguation timeout.
TAPS = '''perf: action tapone 0 0 tap
perf: frame 5000 1000 2000 1000 0 0 9 24 0
perf: frame 350000 15000 2000 1000 0 0 0 0 2
perf: action tapdone 0 0 tap
perf: frame 5000 1000 2000 1000 0 0 0 0 0
perf: frame 380000 1000 2000 1000 0 0 0 0 1
perf: frame 530000 1000 2000 1000 0 0 0 0 2'''
CONTROLS = '''perf: action control-scroll 0 100 drag
perf: frame 5000 1000 1000 1000 0 0 0 0 1
perf: frame 112000 101000 1000 1000 0 20 0 0 2
perf: action control-back 10 220 slide
perf: frame 230000 224000 1000 5000 0 0 2 0 2'''


DEEP_TARGET = TARGET.replace('/ios-bench/', '/ios-bench-deep/')
DEEP_HEADER = HEADER.replace(' v2 ', ' v3 ')
DEEP = '''perf: action stress-chat 0 0 deep 16 2 0
perf: frame 5000 1000 1000 1000 0 20 0 0 1 2 5 0 0 0
perf: frame 21666 1000 1000 1000 0 60 1 0 0 7 10 3 1 0
perf: frame 38000 1000 1000 1000 0 100 0 0 0 11 14 3 1 0
perf: frame 54999 1000 1000 1000 0 160 1 0 2 15 18 10 0 0'''


def trace(*blocks, header=HEADER):
    body = '\n'.join(blocks or (SLIDE, DRAG, TAPS, CONTROLS))
    return f'{header}\n{body}\nperf: end {body.count("perf: action")} {body.count("perf: frame")}\n'


class TestCompareKuromame(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)

    def dir_with(self, name, *traces, target=TARGET):
        directory = self.tmp / name
        directory.mkdir()
        if target is not None:
            (directory / 'target.txt').write_text(target)
        for index, text in enumerate(traces, 1):
            (directory / f'run-{index}.log').write_text(text)
        return directory

    def report(self, a, b):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            cmp.main([str(a), str(b)])
        raw = out.getvalue()
        rows = csv.DictReader(io.StringIO(raw), delimiter='\t')
        return {(r['scope'], r['name']): r for r in rows}, raw, err.getvalue()

    def test_artwork_comparison_is_opt_in_and_directional(self):
        a = self.dir_with('a', current_journey('large'), target=TARGET.replace('ios-bench/', 'ios-bench-large/'))
        b = self.dir_with('b', current_journey('artwork'), target=TARGET.replace('ios-bench/', 'ios-bench-artwork/'))
        with self.assertRaisesRegex(ValueError, 'version'):
            cmp.compare_dirs(a, b)
        self.assertTrue(cmp.compare_dirs(a, b, artwork=True)[0])
        c = self.dir_with('c', current_journey('heavy'), target=TARGET.replace('ios-bench/', 'ios-bench-heavy/'))
        self.assertTrue(cmp.compare_dirs(b, c, artwork=True)[0])
        old = self.dir_with('old', current_journey('historical-art'), target=TARGET.replace('ios-bench/', 'ios-bench-artwork/'))
        self.assertTrue(cmp.compare_dirs(a, old, artwork=True)[0])
        prepared = self.dir_with('prepared', current_journey('prepared'), target=TARGET.replace('ios-bench/', 'ios-bench-prepared/'))
        self.assertTrue(cmp.compare_dirs(c, prepared, artwork=True)[0])
        for left, right in ((b, a), (a, a), (b, b), (c, b), (old, c), (prepared, c), (b, prepared)):
            with self.assertRaisesRegex(ValueError, 'artwork'):
                cmp.compare_dirs(left, right, artwork=True)

    def test_adjacent_taps_never_drop_post_ready_gap(self):
        a = self.dir_with('a', trace())
        rows, raw, notes = self.report(a, a)
        self.assertNotIn('double tap', (raw + notes).lower())
        self.assertNotIn('double_tap', raw)
        tap = rows['action', 'tapdone']
        self.assertEqual(float(tap['a_cadence_gap_max_ms']), 150)
        run = rows['run', 'run-1']
        self.assertEqual((run['a_cadence_gap_action'], float(run['a_cadence_gap_max_ms'])), ('tapdone', 150))
        self.assertEqual((run['a_over_budget'], run['a_estimated_misses']), ('5', '15'))

    def test_first_ready_wait_and_settle_are_distinct_and_compare_both_sides(self):
        a = self.dir_with('a', trace(), trace().replace('380000', '390000'), trace().replace('380000', '400000'))
        b = self.dir_with('b', *(trace().replace('530000', '500000') for _ in range(3)))
        rows, _, _ = self.report(a, b)
        tap = rows['action', 'tapdone']
        self.assertEqual(tuple(float(tap['a_' + key]) for key in
                               ('first_med_ms', 'ready_med_ms', 'pre_ready_wait_max_ms',
                                'settle_med_ms', 'all_gap_max_ms', 'cadence_gap_max_ms')),
                         (5, 390, 395, 530, 395, 150))
        self.assertEqual((float(tap['b_settle_med_ms']), float(tap['b_cadence_gap_max_ms'])), (500, 120))
        ready_at_settle = rows['action', 'tapone']
        self.assertEqual(ready_at_settle['a_cadence_gap_max_ms'], '')
        self.assertEqual(float(ready_at_settle['a_pre_ready_wait_max_ms']), 345)

    def test_single_present_tap_has_a_wait_but_no_frame_gap(self):
        single = '''perf: action single 0 0 tap
perf: frame 500000 497000 2000 1000 0 0 0 0 2'''
        a = self.dir_with('a', trace(single, CONTROLS))
        rows, _, _ = self.report(a, a)
        tap = rows['action', 'single']
        self.assertEqual(float(tap['a_pre_ready_wait_max_ms']), 500)
        self.assertEqual(tap['a_all_gap_max_ms'], '')
        self.assertEqual(tap['a_cadence_gap_max_ms'], '')

    def test_slide_readiness_distinguishes_partial_visibility_from_full_pane(self):
        a = self.dir_with('a', trace())
        b = self.dir_with('b', trace().replace('1 0 0 1 1', '0 0 0 1 1'))
        rows, _, _ = self.report(a, b)
        slide = rows['action', 'swipe']
        self.assertEqual((slide['a_ready_med_ms'], slide['b_ready_med_ms']), ('105.0', '105.0'))
        self.assertEqual((slide['a_unclipped_ready_med_ms'], slide['b_unclipped_ready_med_ms']),
                         ('155.0', '105.0'))
        self.assertEqual(rows['action', 'tapdone']['a_unclipped_ready_med_ms'], '')

    def test_mixed_full_partial_and_complete_slide_coverage_is_reported(self):
        partial = SLIDE.replace('1 0 0 1 1', '2 0 0 1 1')
        complete = SLIDE.replace('2 0 9 24 0', '3 0 9 24 0').replace('1 0 0 1 1', '0 0 0 1 1')
        a = self.dir_with('a', *(trace(slide, CONTROLS) for slide in (SLIDE, partial, complete)))
        b = self.dir_with('b', *(trace(SLIDE, CONTROLS) for _ in range(3)))
        rows, _, _ = self.report(a, b)
        slide = rows['action', 'swipe']
        self.assertEqual((float(slide['a_interior_med']), slide['possible']), (1, '2'))
        self.assertEqual((slide['a_partial_skips'], slide['a_complete_skips']), ('1', '1'))
        for run, expected in enumerate([('0', '0'), ('1', '0'), ('0', '1')], 1):
            row = rows['run', f'run-{run}']
            self.assertEqual((row['a_partial_skips'], row['a_complete_skips']), expected)
            self.assertEqual((row['b_partial_skips'], row['b_complete_skips']), ('0', '0'))

    def test_zero_possible_interior_phases_is_not_a_skip(self):
        slide = (SLIDE.replace('swipe 3', 'swipe 1').replace('3 0 0 0 0', '1 0 0 0 0')
                 .replace('2 0 9 24 0', '1 0 9 24 0'))
        a = self.dir_with('a', trace(slide, CONTROLS))
        rows, _, _ = self.report(a, a)
        self.assertEqual(rows['action', 'swipe']['possible'], '0')
        self.assertEqual(rows['run', 'run-1']['a_complete_skips'], '0')

    def test_v1_does_not_invent_ready_or_pre_ready_wait(self):
        header = HEADER.split(' v2 ')[0]
        legacy = ''.join(line.rsplit(' ', 1)[0] + '\n' for line in (SLIDE + '\n' + CONTROLS).splitlines())
        a = self.dir_with('a', trace(legacy, header=header))
        rows, _, _ = self.report(a, a)
        swipe = rows['action', 'swipe']
        self.assertEqual((swipe['a_ready_med_ms'], swipe['a_pre_ready_wait_max_ms'],
                          swipe['a_unclipped_ready_med_ms']), ('', '', ''))
        self.assertEqual(float(swipe['a_settle_med_ms']), 155)

    def test_tsv_is_rectangular_deterministic_and_controls_are_not_perf(self):
        a = self.dir_with('a', trace())
        b = self.dir_with('b', trace(header=HEADER.replace('6144 125', '6144 999')))
        rows, raw, notes = self.report(a, b)
        self.assertEqual(list(rows), [('action', name) for name in ('swipe', 'scrolly', 'tapone', 'tapdone')]
                         + [('run', 'run-1')])
        self.assertEqual(len({len(line.split('\t')) for line in raw.splitlines()}), 1)
        self.assertEqual(raw, self.report(a, b)[1])
        self.assertNotIn('control-', raw)
        self.assertIn('control-scroll', notes)
        self.assertIn('control-back', notes)
        self.assertIn('not display scanout', notes)
        self.assertEqual(rows['run', 'run-1']['a_frames'], '12')
        drag = rows['action', 'scrolly']
        self.assertEqual((float(drag['a_cadence_p95_med_ms']), float(drag['a_cadence_p99_med_ms']),
                          float(drag['a_distance_med'])), (33.333, 33.333, 40))
        for row in rows.values():
            for key, value in row.items():
                if key.startswith('a_'):
                    self.assertEqual(row['b_' + key[2:]], value)

    def test_deep_reports_missing_viewport_frames_and_streaks_only_where_measured(self):
        no_blank = DEEP.replace('0 7 10 3 1 0', '1 7 10 3 0 0').replace('0 11 14 3 1 0', '1 11 14 3 0 0')
        a = self.dir_with('a', trace(SLIDE, DEEP, CONTROLS, header=DEEP_HEADER), target=DEEP_TARGET)
        b = self.dir_with('b', trace(SLIDE, no_blank, CONTROLS, header=DEEP_HEADER), target=DEEP_TARGET)
        rows, _, _ = self.report(a, b)
        deep = rows['action', 'stress-chat']
        self.assertEqual((deep['a_missing_content_frames_med'], deep['b_missing_content_frames_med']), ('2', '0'))
        self.assertEqual((deep['a_longest_missing_streak'], deep['b_longest_missing_streak']), ('2', '0'))
        self.assertEqual(deep['a_distance_med'], '140')
        self.assertEqual(rows['action', 'swipe']['a_longest_missing_streak'], '')
        run = rows['run', 'run-1']
        self.assertEqual((run['a_missing_content_frames'], run['b_missing_content_frames']), ('2', '0'))
        standard = self.dir_with('standard', trace())
        self.assertNotIn('missing_content', self.report(standard, standard)[1])

    def test_target_accepts_prefixed_ipa_paths_for_standard_and_deep_variants(self):
        for label, metadata, data in (
            ('standard', TARGET, trace()),
            ('deep', DEEP_TARGET, trace(DEEP, CONTROLS, header=DEEP_HEADER)),
            ('large', TARGET.replace('/ios-bench/', '/ios-bench-large/'),
             trace(DEEP, CONTROLS, header=HEADER.replace(' v2 ', ' v11 ').replace('6144', '16384')
                   .replace(' 32 96', ' 16 512'))),
            ('replay', TARGET.replace('/ios-bench/', '/ios-bench-replay/'),
             trace(DEEP, CONTROLS, header=HEADER.replace(' v2 ', ' v10 ').replace(' 160 ', ' 24933 '))),
        ):
            with self.subTest(label=label):
                target = metadata.replace('  build/', '  /old checkout/build/')
                directory = self.dir_with(label, data, target=target)
                self.assertTrue(self.report(directory, directory)[0])

    def test_historical_supplemental_paths_accept_relative_and_prefixed_ipas(self):
        for variant, data in [('extras', supplemental_trace('v4', (), 91)),
                              ('extras-player', supplemental_trace('v5', PLAYER, 110))]:
            target = TARGET.replace('/ios-bench/', f'/ios-bench-{variant}/')
            relative = self.dir_with(variant, data, target=target)
            absolute = self.dir_with(variant + '-absolute', data,
                                     target=target.replace('  build/', '  /old checkout/build/'))
            rows, _, _ = self.report(relative, absolute)
            self.assertIn(('run', 'run-1'), rows)
            self.assertNotIn(('action', 'control-back'), rows)

    def test_matches_each_supplemental_version_but_never_mixes_them(self):
        for variant, runs in [
            ('extras', [('v4', (), 91), ('v6', COVERAGE, 116), ('v8', COVERAGE + PHOTO_STEPS, 126)]),
            ('extras-player', [('v5', PLAYER, 110), ('v7', EXPANDED_PLAYER, 144),
                               ('v9', COVERAGE + PHOTO_STEPS + EXPANDED_PLAYER[len(COVERAGE):], 154)]),
        ]:
            target = TARGET.replace('/ios-bench/', f'/ios-bench-{variant}/')
            traces = [supplemental_trace(*run) for run in runs]
            directories = [self.dir_with(run[0], data, target=target) for run, data in zip(runs, traces)]
            for directory in directories:
                with self.subTest(version=directory.name):
                    self.assertIn(('run', 'run-1'), self.report(directory, directory)[0])
            for a, b in zip(directories, directories[1:]):
                with self.subTest(a=a.name, b=b.name), self.assertRaisesRegex(ValueError, 'version'):
                    cmp.compare_dirs(a, b)
            mixed = self.dir_with(variant + '-mixed', *traces, target=target)
            with self.assertRaisesRegex(ValueError, 'version'):
                cmp.compare_dirs(mixed, mixed)

    def test_supplemental_bad_trace_is_rejected_before_report(self):
        target = TARGET.replace('/ios-bench/', '/ios-bench-extras/')
        data = supplemental_trace('v6', COVERAGE, 116)
        a = self.dir_with('a', data, target=target)
        for label, bad in [('stall', data.replace('112000 101000', '21666 1000')),
                           ('checkpoint', data.replace('news-unread', 'wrong-unread')),
                           ('error', data + '\nperf: error wrong screen')]:
            with self.subTest(label=label), self.assertRaisesRegex(ValueError, label):
                cmp.compare_dirs(a, self.dir_with(label, bad, target=target))

    def test_deep_rejects_different_fixture_variant_or_leg_contract(self):
        good = trace(DEEP, CONTROLS, header=DEEP_HEADER)
        a = self.dir_with('a', good, target=DEEP_TARGET)
        for label, bad in {
            'fixture': good.replace('v3 384', 'v3 385'),
            'target': good.replace('deep 16 2 0', 'deep 15 2 0'),
            'window changes': good.replace('deep 16 2 0', 'deep 16 1 0'),
            'variant': trace(header=HEADER),
        }.items():
            with self.subTest(label=label), self.assertRaisesRegex(ValueError, 'differ'):
                cmp.compare_dirs(a, self.dir_with(label, bad, target=DEEP_TARGET))

    def test_original_run_names_are_used_in_numeric_order(self):
        a = self.dir_with('a', trace(), trace())
        (a / 'run-1.log').rename(a / 'run-10.log')
        rows, _, _ = self.report(a, a)
        self.assertEqual([name for scope, name in rows if scope == 'run'], ['run-2', 'run-10'])
        b = self.dir_with('b', trace(), trace())
        with self.assertRaisesRegex(ValueError, 'filenames'):
            cmp.compare_dirs(a, b)

    def test_rejects_condition_mismatches_across_and_within_directories(self):
        good = trace()
        a = self.dir_with('a', good)
        variants = {
            'episodes': good.replace('6144', '6145'),
            'fixture': good.replace('v2 384', 'v2 385'),
            'renderer': good.replace('opengles2', 'metal'),
            'vsync': good.replace('opengles2 1', 'opengles2 0'),
            'size': good.replace('320 548', '320 568'),
            'action': trace(DRAG, SLIDE, TAPS, CONTROLS),
            'phases': good.replace('swipe 3', 'swipe 4'),
            'control phases': good.replace('control-back 10', 'control-back 11'),
        }
        for index, (label, variant) in enumerate(variants.items()):
            with self.subTest(label=label, where='across'), self.assertRaises(ValueError):
                cmp.compare_dirs(a, self.dir_with(f'across-{index}', variant))
            with self.subTest(label=label, where='within'), self.assertRaises(ValueError):
                mixed = self.dir_with(f'within-{index}', good, variant)
                cmp.compare_dirs(mixed, mixed)

    def test_rejects_missing_or_incompatible_capture_metadata(self):
        good = trace()
        a = self.dir_with('a', good)
        for label, b in [
            ('run counts', self.dir_with('count', good, good)),
            ('no run-', self.dir_with('empty')),
            ('target.txt', self.dir_with('no-target', good, target=None)),
            ('device', self.dir_with('device', good, target=TARGET.replace('iPhone5,2', 'iPhone8,1'))),
        ]:
            with self.subTest(label=label), self.assertRaisesRegex((OSError, ValueError), label):
                cmp.compare_dirs(a, b)

    def test_rejects_bad_trace_or_undetected_control_before_rendering(self):
        good = trace()
        a = self.dir_with('a', good)
        for label, bad in [
            ('stall', good.replace('112000 101000', '21666 1000')),
            ('control', good.replace('control-back 10 220', 'control-back 10 0')),
            ('incomplete', good[:good.rindex('perf: end')]),
        ]:
            with self.subTest(label=label):
                b = self.dir_with(label, bad)
                out, err = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    with self.assertRaises(SystemExit) as status:
                        cmp.main([str(a), str(b)])
                self.assertEqual(status.exception.code, 1)
                self.assertIn(label, err.getvalue())
                self.assertIn(str(b / 'run-1.log'), err.getvalue())
                self.assertEqual(out.getvalue(), '')


if __name__ == '__main__':
    unittest.main()
