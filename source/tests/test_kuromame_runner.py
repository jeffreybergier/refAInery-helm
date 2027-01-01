import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

from test_rec_benchmark import (CONTROLS_ONLY, COVERAGE, EXPANDED_PLAYER, PLAYER,
                                current_journey, make_journey, supplemental_trace)


ROOT = Path(__file__).resolve().parents[2]


class TestKuromameRunner(unittest.TestCase):
    def test_fresh_modes_use_the_compose_service_with_exact_flags(self):
        for mode, flags in (
            ({}, []),
            ({'HELM_BENCH_DEEP': '1'}, ['-e', 'HELM_BENCH_DEEP=1']),
            ({'HELM_BENCH_LARGE': '1'}, ['-e', 'HELM_BENCH_LARGE=1']),
            ({'HELM_BENCH_ARTWORK': '1'}, ['-e', 'HELM_BENCH_ARTWORK=1']),
            ({'HELM_BENCH_HEAVY': '1'}, ['-e', 'HELM_BENCH_HEAVY=1']),
            ({'HELM_BENCH_PREPARED': '1'}, ['-e', 'HELM_BENCH_PREPARED=1']),
            ({'HELM_BENCH_EXTRAS': '1'}, ['-e', 'HELM_BENCH_EXTRAS=1']),
            ({'HELM_BENCH_EXTRAS': '1', 'HELM_BENCH_PLAYERS': '1'},
             ['-e', 'HELM_BENCH_EXTRAS=1', '-e', 'HELM_BENCH_PLAYERS=1']),
        ):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as path:
                work = Path(path)
                (work / 'scripts').mkdir()
                shutil.copy(ROOT / 'scripts/bench_kuromame.sh', work / 'scripts')
                for name, script in (
                    ('podman', "printf '%s\\n' \"$@\"; exit 47"),
                    ('ssh', 'exit 99'),
                ):
                    fake = work / name
                    fake.write_text(f'#!/bin/sh\n{script}\n')
                    fake.chmod(0o700)
                env = {k: v for k, v in os.environ.items() if not k.startswith('HELM_BENCH_')}
                env.update(mode, PATH=f'{work}:{env["PATH"]}', XDG_RUNTIME_DIR=path)
                p = subprocess.run(['bash', 'scripts/bench_kuromame.sh', '3'],
                                   cwd=work, env=env, capture_output=True, text=True)
                self.assertEqual(p.returncode, 47, p.stderr)
                self.assertEqual(p.stdout.splitlines(), [
                    'compose', 'run', '--rm', '-e', 'HELM_BENCHMARK=rec', *flags, 'ios-preview',
                ])

    def run_on_minimal_phone(self, work, listing_fails=False, *, variant='standard',
                             log=None, fixture_variant=None, second_log=None):
        if log is None:
            log = current_journey(variant)
        host_bin = work / 'host-bin'
        phone_bin = work / 'phone-bin'
        data = work / 'Containers/Data/Application/synthetic'
        ipa_dir = work / ('build/ios-bench' + ('' if variant == 'standard' else '-' + variant))
        for d in (host_bin, phone_bin, data / 'Documents', work / 'scripts', ipa_dir):
            d.mkdir(parents=True)
        trace = data / 'Documents/test.refainery.helmbench.trace'
        store = data / f'Library/Application Support/helmbench-{fixture_variant or variant}.sqlite'
        expected_trace = f'bench: pid 317\nbench: fresh-db {store}\n{log}\n'
        for script in ('bench_kuromame.sh', 'rec_benchmark.py'):
            shutil.copy(ROOT / 'scripts' / script, work / 'scripts')
        deep, extras, players = variant == 'deep', variant.startswith('extras'), variant == 'extras-player'
        with zipfile.ZipFile(ipa_dir / 'HELMbench.ipa', 'w') as ipa:
            ipa.writestr('Payload/HELMbench.app/Info.plist', plistlib.dumps({
                'CFBundleIdentifier': 'test.refainery.helmbench', 'CFBundleExecutable': 'HELMbench',
                'HELMbenchDeep': deep or variant in ('large', 'artwork', 'heavy', 'prepared'),
                'HELMbenchLarge': variant in ('large', 'artwork', 'heavy', 'prepared'),
                'HELMbenchArtwork': variant in ('artwork', 'heavy', 'prepared'),
                'HELMbenchHeavy': variant in ('heavy', 'prepared'), 'HELMbenchPrepared': variant == 'prepared',
                'HELMbenchExtras': extras, 'HELMbenchPlayers': players,
            }))
        subprocess.run(['git', 'init', '-q', str(work)], check=True)
        subprocess.run(['git', '-C', str(work), '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                        'commit', '-q', '--allow-empty', '-m', 'test'], check=True)
        for name in ('cat', 'grep', 'mktemp', 'rm', 'rmdir'):
            (phone_bin / name).symlink_to(shutil.which(name))
        timeout = host_bin / 'timeout'
        timeout.write_text('#!/bin/sh\nif [ "$HELM_BENCH_HEAVY" = 1 ] || [ "$HELM_BENCH_PREPARED" = 1 ]; then [ "$1" -ge 400 ] || exit 97; '
                           'else [ "$1" = 275 ] || exit 97; fi\nshift; exec "$@"\n')
        timeout.chmod(0o700)
        podman = host_bin / 'podman'
        podman.write_text('#!/bin/sh\nexit 98\n')  # --reuse must not attempt a build.
        podman.chmod(0o700)
        (work / 'fixture.log').write_text(expected_trace)
        if second_log is not None:
            (work / 'fixture-2.log').write_text(f'bench: pid 317\nbench: fresh-db {store}\n{second_log}\n')
        (work / 'SystemVersion.plist').write_text('ProductVersion\n8.4.1\n')
        for name, script in {
            'sysctl': 'case "$2" in kern.hostname) echo Kuromame;; hw.machine) echo iPhone5,2;; esac',
            'appinst': 'echo installed > "$WORK/installed"',
            'sleep': ':',
            'activator': 'echo springboard',
            'uiopen': '[ "$1" = refainery-helmbench://run ] || exit 71; '
                      'echo active > "$WORK/active"; '
                      'suffix=; [ ! -f "$TRACE" ] || suffix=-2; cat "$WORK/fixture$suffix.log" > "$TRACE"',
            'launchctl': '''[ -z "$LISTING_FAILS" ] || exit 69
printf '111\\t0\\tUIKitApplication:test.refainery.helmbench-other[0x1]\\n'
if [ -f "$WORK/active" ]; then
    printf '317\\t0\\tUIKitApplication:test.refainery.helmbench[0x2]\\n'
else
    printf '%s\\t0\\tUIKitApplication:test.refainery.helmbench[0x2]\\n' -
fi''',
        }.items():
            fake = phone_bin / name
            fake.write_text(f'#!/bin/sh\n{script}\n')
            fake.chmod(0o700)
        fake = host_bin / 'ssh'
        fake.write_text(f'''#!{sys.executable}
import os, sys
assert sys.argv[1:-1] == ['-T', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=8',
                          '-o', 'StrictHostKeyChecking=yes', 'kuromame']
script = sys.argv[-1].replace('/var/mobile/Containers/Data', os.environ['WORK'] + '/Containers/Data')
script = script.replace('/System/Library/CoreServices/SystemVersion.plist', os.environ['WORK'] + '/SystemVersion.plist')
script = script.replace('/tmp/helmbench.', os.environ['WORK'] + '/helmbench.')
script = 'kill() {{ [ "$2" = 317 ] || exit 70; rm "$WORK/active"; }}\\n' + script
os.environ['PATH'] = os.environ['WORK'] + '/phone-bin'
os.execv('/bin/sh', ['/bin/sh', '-c', script])
''')
        fake.chmod(0o700)
        env = {k: v for k, v in os.environ.items() if not k.startswith('HELM_BENCH_')}
        env.update(PATH=f'{host_bin}:{env["PATH"]}', WORK=str(work), TRACE=str(trace),
                   XDG_RUNTIME_DIR=str(work), TMPDIR=str(work),
                   HELM_BENCH_HEAVY=str(int(variant == 'heavy')),
                   HELM_BENCH_PREPARED=str(int(variant == 'prepared')),
                   HELM_BENCH_LARGE=str(int(variant == 'large')), HELM_BENCH_ARTWORK=str(int(variant == 'artwork')),
                   HELM_BENCH_DEEP=str(int(deep)), HELM_BENCH_EXTRAS=str(int(extras)),
                   HELM_BENCH_PLAYERS=str(int(players)), LISTING_FAILS='1' if listing_fails else '')
        runs = '2' if second_log is not None else '1'
        result = subprocess.run(['bash', 'scripts/bench_kuromame.sh', '--reuse', runs],
                                cwd=work, env=env, capture_output=True, text=True, timeout=10)
        evidence, = (work / 'build/kuromame').iterdir()
        return result, evidence, expected_trace

    def test_minimal_phone_matches_and_stops_only_the_benchmark_job(self):
        with tempfile.TemporaryDirectory() as path:
            work = Path(path)
            result, evidence, trace = self.run_on_minimal_phone(work)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual((evidence / 'run-1.log').read_text(), trace)
            self.assertEqual((evidence / 'shutdown.txt').read_text(), 'HELMbench not running\n')
            self.assertFalse((work / 'active').exists())

    def test_reuse_accepts_only_the_current_trace_for_each_variant(self):
        for variant, version in (('standard', 'v2'), ('deep', 'v3'), ('large', 'v12'), ('artwork', 'v14'), ('heavy', 'v15'), ('prepared', 'v16'), ('extras', 'v8'), ('extras-player', 'v9')):
            with self.subTest(variant=variant), tempfile.TemporaryDirectory() as path:
                result, evidence, trace = self.run_on_minimal_phone(Path(path), variant=variant)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual((evidence / 'run-1.log').read_text(), trace)
                self.assertIn(f'"version": "{version}"', (evidence / 'summary.json').read_text())
                self.assertEqual((evidence / 'shutdown.txt').read_text(), 'HELMbench not running\n')

    def test_reuse_rejects_old_same_variant_traces_and_keeps_raw_evidence(self):
        for variant, current, stale, actions, count in (
            ('extras', 'v8', 'v4', (), 91), ('extras', 'v8', 'v6', COVERAGE, 116),
            ('extras-player', 'v9', 'v5', PLAYER, 110),
            ('extras-player', 'v9', 'v7', EXPANDED_PLAYER, 144),
        ):
            with self.subTest(stale=stale), tempfile.TemporaryDirectory() as path:
                result, evidence, trace = self.run_on_minimal_phone(
                    Path(path), variant=variant, log=supplemental_trace(stale, actions, count))
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f'expected {current} benchmark, got {stale}', result.stderr)
                self.assertEqual((evidence / 'run-1.log').read_text(), trace)
                self.assertFalse((evidence / 'summary.json').exists())
                self.assertEqual((evidence / 'shutdown.txt').read_text(), 'HELMbench not running\n')

    def test_large_rejects_previous_sparse_queue_version(self):
        with tempfile.TemporaryDirectory() as path:
            stale = current_journey('large').replace(' v12 ', ' v11 ')
            result, evidence, _ = self.run_on_minimal_phone(Path(path), variant='large', log=stale)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('expected v12 benchmark, got v11', result.stderr)
            self.assertFalse((evidence / 'summary.json').exists())

    def test_reuse_rejects_incomplete_standard_journeys_and_keeps_raw_evidence(self):
        for log, count in [(CONTROLS_ONLY, 2),
                           (make_journey('v2', (), 36, (('floor-home', 'slide'),)), 36)]:
            with self.subTest(count=count), tempfile.TemporaryDirectory() as path:
                result, evidence, trace = self.run_on_minimal_phone(Path(path), log=log)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f'expected 113 actions, got {count}', result.stderr)
                self.assertEqual((evidence / 'run-1.log').read_text(), trace)
                self.assertFalse((evidence / 'summary.json').exists())
                self.assertEqual((evidence / 'shutdown.txt').read_text(), 'HELMbench not running\n')

    def test_runner_does_not_publish_summary_for_unmatched_launches(self):
        trace = current_journey('standard')
        for matched in (True, False):
            with self.subTest(matched=matched), tempfile.TemporaryDirectory() as path:
                second = (trace.replace('perf: frame 5000 ', 'perf: frame 5100 ', 1)
                          if matched else trace.replace('other-0 ', 'alternate '))
                result, evidence, _ = self.run_on_minimal_phone(Path(path), log=trace, second_log=second)
                self.assertEqual(result.returncode == 0, matched, result.stderr)
                self.assertIn(second, (evidence / 'run-2.log').read_text())
                self.assertEqual((evidence / 'summary.json').exists(), matched)
                if not matched:
                    self.assertIn('action declarations differ', result.stderr)
                self.assertEqual((evidence / 'shutdown.txt').read_text(), 'HELMbench not running\n')

    def test_current_trace_cannot_substitute_another_variants_fixture_database(self):
        with tempfile.TemporaryDirectory() as path:
            result, evidence, _ = self.run_on_minimal_phone(Path(path), fixture_variant='deep')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('Missing or mismatched HELMbench fixture path', result.stderr)
            self.assertFalse((evidence / 'summary.json').exists())

    def test_failed_process_listing_does_not_install_or_claim_shutdown(self):
        with tempfile.TemporaryDirectory() as path:
            work = Path(path)
            result, evidence, _ = self.run_on_minimal_phone(work, listing_fails=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse((work / 'installed').exists())
            self.assertNotIn('not running', (evidence / 'shutdown.txt').read_text())


if __name__ == '__main__':
    unittest.main()
