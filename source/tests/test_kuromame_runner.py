import os
from pathlib import Path
import plistlib
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile


ROOT = Path(__file__).resolve().parents[2]


class TestKuromameRunner(unittest.TestCase):
    def test_fresh_modes_use_the_compose_service_with_exact_flags(self):
        for mode, flags in (
            ({}, []),
            ({'HELM_BENCH_DEEP': '1'}, ['-e', 'HELM_BENCH_DEEP=1']),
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

    def run_on_minimal_phone(self, work, listing_fails=False):
        host_bin = work / 'host-bin'
        phone_bin = work / 'phone-bin'
        data = work / 'Containers/Data/Application/synthetic'
        for d in (host_bin, phone_bin, data / 'Documents', work / 'scripts', work / 'build/ios-bench'):
            d.mkdir(parents=True)
        trace = data / 'Documents/test.refainery.helmbench.trace'
        store = data / 'Library/Application Support/helmbench-standard.sqlite'
        expected_trace = f'bench: pid 317\nbench: fresh-db {store}\nperf: end 113 0\n'
        shutil.copy(ROOT / 'scripts/bench_kuromame.sh', work / 'scripts')
        with zipfile.ZipFile(work / 'build/ios-bench/HELMbench.ipa', 'w') as ipa:
            ipa.writestr('Payload/HELMbench.app/Info.plist', plistlib.dumps({
                'CFBundleIdentifier': 'test.refainery.helmbench', 'CFBundleExecutable': 'HELMbench',
            }))
        # The synthetic trace exercises the transport; the real analyzer has its own tests.
        (work / 'scripts/rec_benchmark.py').write_text('print("{}")\n')
        subprocess.run(['git', 'init', '-q', str(work)], check=True)
        subprocess.run(['git', '-C', str(work), '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                        'commit', '-q', '--allow-empty', '-m', 'test'], check=True)
        for name in ('cat', 'grep', 'mktemp', 'rm', 'rmdir'):
            (phone_bin / name).symlink_to(shutil.which(name))
        (work / 'SystemVersion.plist').write_text('ProductVersion\n8.4.1\n')
        for name, script in {
            'sysctl': 'case "$2" in kern.hostname) echo Kuromame;; hw.machine) echo iPhone5,2;; esac',
            'appinst': 'echo installed > "$WORK/installed"',
            'sleep': ':',
            'activator': 'echo springboard',
            'uiopen': f'echo active > "$WORK/active"; printf %s {shlex.quote(expected_trace)} > "$TRACE"',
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
assert sys.argv[-2] == 'kuromame'
script = sys.argv[-1].replace('/var/mobile/Containers/Data', os.environ['WORK'] + '/Containers/Data')
script = script.replace('/System/Library/CoreServices/SystemVersion.plist', os.environ['WORK'] + '/SystemVersion.plist')
script = 'kill() {{ [ "$2" = 317 ] || exit 70; rm "$WORK/active"; }}\\n' + script
os.environ['PATH'] = os.environ['WORK'] + '/phone-bin'
os.execv('/bin/sh', ['/bin/sh', '-c', script])
''')
        fake.chmod(0o700)
        env = {k: v for k, v in os.environ.items() if not k.startswith('HELM_BENCH_')}
        env.update(PATH=f'{host_bin}:{env["PATH"]}', WORK=str(work), TRACE=str(trace),
                   XDG_RUNTIME_DIR=str(work), LISTING_FAILS='1' if listing_fails else '')
        result = subprocess.run(['bash', 'scripts/bench_kuromame.sh', '--reuse', '1'],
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

    def test_failed_process_listing_does_not_install_or_claim_shutdown(self):
        with tempfile.TemporaryDirectory() as path:
            work = Path(path)
            result, evidence, _ = self.run_on_minimal_phone(work, listing_fails=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse((work / 'installed').exists())
            self.assertNotIn('not running', (evidence / 'shutdown.txt').read_text())


if __name__ == '__main__':
    unittest.main()
