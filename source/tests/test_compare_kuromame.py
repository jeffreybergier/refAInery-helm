import contextlib
import io
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import compare_kuromame as cmp
import rec_benchmark

TARGET = ('reuse=no host checkout at run time:\n'
          '0123456789abcdef0123456789abcdef01234567\n'
          'aaaa  build/ios-bench/HELMbench.ipa\n'
          'Kuromame\n'
          'iPhone5,2\n'
          '\t<key>ProductVersion</key>\n'
          '\t<string>8.4.1</string>\n')

# Six actions: a slide, a drag, a first tap, the deliberate second tap of the
# double tap, and both injected controls (drag stall 100 ms, back stall 220 ms).
RUN1 = '''perf: begin 1000000 opengles2 1 320 548 6144 125 v2 384 769 160 32 96
perf: action swipe 10 0 slide
perf: frame 5000 1000 2000 1000 10 0 0 0 0
perf: frame 55000 1500 2000 1000 7 0 9 24 0
perf: frame 105000 1000 2000 1000 4 0 0 1 0
perf: frame 155000 1000 2000 1000 0 0 0 0 2
perf: action scrolly 0 0 drag
perf: frame 5000 1000 1000 1000 0 20 0 0 1
perf: frame 21666 1000 1000 1000 0 30 0 0 1
perf: frame 54999 1000 1000 1000 0 60 0 0 2
perf: action tapone 0 0 tap
perf: frame 5000 1000 2000 1000 0 0 9 24 0
perf: frame 350000 15000 2000 1000 0 0 0 0 2
perf: action tapdone 0 0 tap
perf: frame 360000 1000 2000 1000 0 0 0 0 0
perf: frame 380000 1000 2000 1000 0 0 0 0 1
perf: frame 530000 1000 2000 1000 0 0 0 0 2
perf: action control-scroll 0 100 drag
perf: frame 5000 1000 1000 1000 0 0 0 0 1
perf: frame 112000 101000 1000 1000 0 20 0 0 2
perf: action control-back 10 220 slide
perf: frame 230000 224000 1000 5000 0 0 2 0 2
perf: end 6 15
'''

RUN2 = RUN1.replace('55000 1500', '56000 1600').replace('350000 15000', '351000 15000')
RUN3 = RUN2.replace('351000 15000', '360000 15000')

# Same valid trace, different action order.
ORDERED = '''perf: begin 1000000 opengles2 1 320 548 6144 125 v2 384 769 160 32 96
perf: action scrolly 0 0 drag
perf: frame 5000 1000 1000 1000 0 20 0 0 1
perf: frame 21666 1000 1000 1000 0 30 0 0 1
perf: frame 54999 1000 1000 1000 0 60 0 0 2
perf: action swipe 10 0 slide
perf: frame 5000 1000 2000 1000 10 0 0 0 0
perf: frame 55000 1500 2000 1000 7 0 9 24 0
perf: frame 105000 1000 2000 1000 4 0 0 1 0
perf: frame 155000 1000 2000 1000 0 0 0 0 2
perf: action tapone 0 0 tap
perf: frame 5000 1000 2000 1000 0 0 9 24 0
perf: frame 350000 15000 2000 1000 0 0 0 0 2
perf: action tapdone 0 0 tap
perf: frame 360000 1000 2000 1000 0 0 0 0 0
perf: frame 380000 1000 2000 1000 0 0 0 0 1
perf: frame 530000 1000 2000 1000 0 0 0 0 2
perf: action control-scroll 0 100 drag
perf: frame 5000 1000 1000 1000 0 0 0 0 1
perf: frame 112000 101000 1000 1000 0 20 0 0 2
perf: action control-back 10 220 slide
perf: frame 230000 224000 1000 5000 0 0 2 0 2
perf: end 6 15
'''


class TestCompareKuromame(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)

    def dir_with(self, name, traces, target=TARGET):
        directory = self.tmp / name
        directory.mkdir()
        if target is not None:
            (directory / 'target.txt').write_text(target)
        for index, trace in enumerate(traces, 1):
            (directory / f'run-{index}.log').write_text(trace)
        return directory

    def test_table_reports_medians_worst_gap_and_motion(self):
        a = self.dir_with('a', [RUN1, RUN2])
        b = self.dir_with('b', [RUN1, RUN2])
        rows, summary = cmp.compare_dirs(a, b)
        self.assertEqual([row['name'] for row in rows], ['swipe', 'scrolly', 'tapone', 'tapdone'])
        swipe, scrolly, tapone, tapdone = rows
        self.assertEqual((swipe['kind'], swipe['a_interior'], swipe['a_possible']), ('slide', 2, 9))
        self.assertEqual(swipe['a_worst_gap'], 51.0)  # worst all-interval gap across runs (RUN2)
        self.assertEqual((scrolly['a_p95'], scrolly['a_p99']), (33.333, 33.333))
        self.assertEqual(scrolly['a_distance'], 40)
        self.assertEqual((tapone['a_first_med'], tapone['a_ready_med']), (5.0, 350.5))
        self.assertEqual(tapone['a_steady_max'], None)  # pre-ready dynamics only
        self.assertEqual(tapone['double_tap'], '')
        self.assertEqual(tapdone['double_tap'], 'yes')  # second of a deliberate double tap
        self.assertEqual(tapdone['a_steady_max'], 150.0)
        self.assertEqual(summary['controls'],
                         [('control-scroll', 'drag', 100), ('control-back', 'slide', 220)])
        self.assertIn('scanout', summary['caveat'])

    def test_three_run_median_uses_the_middle_launch(self):
        a = self.dir_with('a', [RUN1, RUN2, RUN3])
        rows, _ = cmp.compare_dirs(a, a)
        tapone = next(row for row in rows if row['name'] == 'tapone')
        self.assertEqual(tapone['a_ready_med'], 351.0)  # median of 350, 351, 360

    def test_self_comparison_has_zero_spread_and_is_deterministic(self):
        a = self.dir_with('a', [RUN1, RUN2])
        rows, summary = cmp.compare_dirs(a, a)
        for row in rows:
            self.assertEqual(row['a_first_spread'], row['b_first_spread'])
            self.assertEqual(row['a_first_med'], row['b_first_med'])
            self.assertEqual(row['a_worst_gap'], row['b_worst_gap'])
            self.assertEqual(row['a_first_spread'], 0.0)
        self.assertEqual(summary['worst_steady']['a'], summary['worst_steady']['b'])
        self.assertEqual(cmp.to_md(rows, summary), cmp.to_md(rows, summary))
        self.assertEqual(cmp.to_tsv(rows), cmp.to_tsv(rows))

    def test_deliberate_double_tap_is_excluded_from_the_stutter_view(self):
        a = self.dir_with('a', [RUN1, RUN2])
        _, summary = cmp.compare_dirs(a, a)
        self.assertEqual(summary['double_taps'], ['tapdone'])
        # tapdone has a 150 ms steady gap; without exclusion it would win.
        self.assertEqual(summary['worst_steady']['a'], {'name': 'swipe', 'ms': 51.0})

    def test_per_run_losses_scroll_targets_and_skips_are_summarized(self):
        a = self.dir_with('a', [RUN1, RUN2])
        _, summary = cmp.compare_dirs(a, a)
        expected = [{'over_budget': sum(act['over_budget'] for act in rec_benchmark.summarize(trace)['actions']
                                        if not act['control_ms']),
                     'misses': sum(act['estimated_misses'] for act in rec_benchmark.summarize(trace)['actions']
                                   if not act['control_ms'])}
                    for trace in (RUN1, RUN2)]
        self.assertEqual(summary['losses']['a'], expected)
        self.assertEqual(summary['scroll']['a']['p95'], [])  # scrolly p95 33.3 ms misses the 16.67 ms budget
        self.assertEqual(summary['scroll']['a']['p99'], ['scrolly'])
        self.assertEqual(summary['skips']['a'], [])

    def test_rejects_unequal_run_counts(self):
        a = self.dir_with('a', [RUN1, RUN2])
        b = self.dir_with('b', [RUN1])
        with self.assertRaisesRegex(ValueError, 'run counts differ'):
            cmp.compare_dirs(a, b)

    def test_rejects_empty_directory(self):
        a = self.dir_with('a', [RUN1])
        b = self.tmp / 'empty'
        b.mkdir()
        (b / 'target.txt').write_text(TARGET)
        with self.assertRaisesRegex(ValueError, 'no run-'):
            cmp.compare_dirs(a, b)

    def test_rejects_missing_target(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [RUN1], target=None)
        with self.assertRaisesRegex(ValueError, 'target.txt'):
            cmp.compare_dirs(a, b)

    def test_rejects_mixed_action_order(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [ORDERED])
        with self.assertRaisesRegex(ValueError, 'action order'):
            cmp.compare_dirs(a, b)

    def test_rejects_fixture_mismatch(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [RUN1.replace('v2 384', 'v2 385')])
        with self.assertRaisesRegex(ValueError, 'fixture'):
            cmp.compare_dirs(a, b)

    def test_rejects_renderer_or_size_mismatch(self):
        a = self.dir_with('a', [RUN1])
        for index, bad in enumerate([RUN1.replace('opengles2 1 320 548', 'metal 1 320 548'),
                                     RUN1.replace('320 548', '320 568')]):
            b = self.dir_with(f'b{index}', [bad])
            with self.subTest(trace=bad[:40]), self.assertRaises(ValueError):
                cmp.compare_dirs(a, b)

    def test_per_run_timer_cost_does_not_block_comparison(self):
        # Real kuromame traces report a different measured timer_ns per run.
        a = self.dir_with('a', [RUN1, RUN2])
        b = self.dir_with('b', [RUN1.replace('6144 125', '6144 999'),
                                RUN2.replace('6144 125', '6144 111')])
        rows, summary = cmp.compare_dirs(a, b)
        self.assertEqual(len(rows), 4)
        self.assertEqual(summary['identity'], ('Kuromame', 'iPhone5,2', '8.4.1'))

    def test_rejects_device_mismatch(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [RUN1], target=TARGET.replace('iPhone5,2', 'iPhone8,1'))
        with self.assertRaisesRegex(ValueError, 'device'):
            cmp.compare_dirs(a, b)

    def test_rejects_control_mismatch(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [RUN1.replace('control-back 10 220', 'control-back 10 0')])
        with self.assertRaises(ValueError):
            cmp.compare_dirs(a, b)

    def test_rejects_undetected_injected_stall(self):
        a = self.dir_with('a', [RUN1])
        b = self.dir_with('b', [RUN1.replace('112000 101000', '21666 1000')])
        with self.assertRaisesRegex(ValueError, 'stall'):
            cmp.compare_dirs(a, b)

    def test_rejects_incomplete_log(self):
        a = self.dir_with('a', [RUN1, RUN2])
        b = self.dir_with('b', [RUN1, RUN2[: -len('perf: end 6 15\n')]])
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            cmp.compare_dirs(a, b)

    def test_rejects_runs_that_disagree_inside_one_directory(self):
        a = self.dir_with('a', [RUN1, ORDERED])
        with self.assertRaisesRegex(ValueError, 'action order'):
            cmp.compare_dirs(a, a)

    def test_main_writes_reproducible_tsv_and_md(self):
        a = self.dir_with('a', [RUN1, RUN2])
        b = self.dir_with('b', [RUN1, RUN2])
        tsv, md = self.tmp / 'out.tsv', self.tmp / 'out.md'
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            cmp.main([str(a), str(b), '--tsv', str(tsv), '--md', str(md)])
        text = tsv.read_text()
        self.assertIn('name\tkind', text)
        self.assertIn('tapdone', text)
        self.assertNotIn('control-scroll\t', text)  # controls stay out of the table
        self.assertEqual(md.read_text(), out.getvalue().strip() + '\n')
        self.assertIn('scanout', out.getvalue())


if __name__ == '__main__':
    unittest.main()