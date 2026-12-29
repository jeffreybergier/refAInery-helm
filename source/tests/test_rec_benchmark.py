import sys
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


class TestBenchmark(unittest.TestCase):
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
