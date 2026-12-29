#!/usr/bin/env python3
"""Generate tiny silent fixtures locally for the optional HELMbench player tail."""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

OUT = Path(__file__).resolve().parents[1] / 'build/helmbench-player'
DURATION = 32  # Leave room for the UI checks; keep the bitrate and dimensions tiny.


def prepare(ffmpeg):
    OUT.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=OUT) as work:
        work = Path(work)
        fixture = ['/* Generated locally by prepare_bench_players.py. Do not commit. */\n',
                   f'#define BENCH_FIXTURE_MS {DURATION * 1000}\n']
        for name, source, flags, suffix in (
            ('video', 'testsrc2=s=32x32:r=4',
             ['-an', '-c:v', 'libx264', '-profile:v', 'baseline', '-level:v', '3.0',
              '-pix_fmt', 'yuv420p', '-threads', '1', '-crf', '33'], 'mp4'),
            ('podcast', 'anullsrc=r=22050:cl=mono', ['-vn', '-c:a', 'aac'], 'm4a'),
        ):
            path = work / f'{name}.{suffix}'
            subprocess.run([ffmpeg, '-nostdin', '-v', 'error', '-f', 'lavfi', '-i', source,
                            '-t', str(DURATION), *flags, '-movflags', '+faststart', str(path)], check=True)
            data = path.read_bytes()
            if not 0 < len(data) <= 32 * 1024:
                raise ValueError(f'unexpected {name} fixture size: {len(data)}')
            if name == 'video':
                fixture.append(f'#define BENCH_VIDEO_REVISION "{sha256(data).hexdigest()}"\n')
            fixture.append(f'static const unsigned char bench_fixture_{name}[] = {{\n')
            fixture.extend('  ' + ','.join(map(str, data[i:i+24])) + ',\n' for i in range(0, len(data), 24))
            fixture.append('};\n')
            print(f'{name}: {len(data)} bytes, sha256 {sha256(data).hexdigest()}')
        header = work / 'fixtures.h'
        header.write_text(''.join(fixture), encoding='ascii')
        header.replace(OUT / header.name)


if __name__ == '__main__':
    if len(sys.argv) > 2:
        raise SystemExit('Usage: prepare_bench_players.py [ffmpeg]')
    prepare(sys.argv[1] if len(sys.argv) == 2 else 'ffmpeg')
