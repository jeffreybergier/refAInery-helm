import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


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


if __name__ == '__main__':
    unittest.main()
