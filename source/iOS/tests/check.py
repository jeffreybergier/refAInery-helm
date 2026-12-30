#!/usr/bin/env python3
"""Host sample assertions and isolated adapter cross-check (compose ios-preview).

Requires the generated test-only media_adapter.h include directory and the
SDL headers/archives from the standard ios-preview service. Never installs
or executes the ARM fixture binaries.
"""
from pathlib import Path
import os
import plistlib
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
IOS = ROOT / 'source/iOS'
TESTS = IOS / 'tests'
OUT = ROOT / 'build/tests/iOS/adapter'
PREVIEW = ROOT / 'build/ios-preview'
SDK = '/osxcross/modern/SDK/iPhoneOS8.4.sdk'
TOOLS = '/osxcross/modern/bin'


def run(*args):
    subprocess.run(args, check=True)


def symbols(path, *flags):
    output = subprocess.check_output([TOOLS + '/nm', *flags, path], text=True)
    return {line.split()[-1] for line in output.splitlines() if line.strip()}


# @relation(RF-SWT-MEDIA-HELM-000, scope=range_start, role=Test)
def check_workflow_ownership(arch):
    """Inspect real preview objects and the linked release-shaped slice."""
    objects = PREVIEW / f'objects-{arch}'
    linked = symbols(PREVIEW / f'refAInery-{arch}', '-g')
    fork = '_OBJC_CLASS_$_RDLPDownloadedPlayerViewController'
    for symbol in ('_rf_media_session_start', '_rf_media_store_queue', '_rf_media_worker_open',
                   '_rf_media_player_load', '_rf_ios_native_lease_acquire',
                   '_rf_media_session_podcast_start', '_rf_podcast_request', '_rf_podcast_wifi',
                   '_OBJC_CLASS_$_RFMediaApplication', fork):
        assert symbol in linked, (arch, symbol)
    shared_ui = symbols(objects / 'source_shared_main.c.o', '-u')
    shared_session = symbols(objects / 'source_shared_media_session.c.o', '-u')
    adapter = symbols(objects / 'source_iOS_media_adapter.m.o', '-u')
    assert {'_rf_media_session_start', '_rf_media_session_command'} <= shared_ui
    assert {'_rf_ios_window_player', '_rf_ios_background_start', '_rf_ios_background_stop'} <= shared_ui
    assert '_rf_media_player_load' in shared_session
    assert fork in adapter
    imported = {'RDLPPlayerQueue', 'RDLPPlayerViewController', 'RDLPPlayerControls',
                'RDLPPlayerNavigationController'}
    assert not {f'_OBJC_CLASS_$_{name}' for name in imported} & linked
    dependencies = symbols(objects / 'source_iOS_RDLPDownloadedPlayerViewController.m.o', '-u')
    assert not any(value.startswith(('_sqlite3_', '_rf_media_session_', '_rf_media_store_')) or
                   value in ('_OBJC_CLASS_$_NSUserDefaults', '_OBJC_CLASS_$_NSFileManager')
                   for value in dependencies)
    print(f'PASS: {arch} shared UI/session -> adapter -> single-item fork, no legacy workflow',
          flush=True)
    if arch == 'armv7':
        assert '_OBJC_CLASS_$_AVAudioPlayer' in dependencies, 'missing legacy memory decoder'
        assert '_CFDataCreateWithBytesNoCopy' in dependencies, 'missing leased memory input'
        print('PASS: ARMv7 single-item fork links the legacy in-memory audio APIs', flush=True)
# @relation(RF-SWT-MEDIA-HELM-000, scope=range_end)


def main():
    abi = Path(sys.argv[1]).resolve()
    if not (abi / 'media_adapter.h').is_file():
        raise SystemExit(f'Missing private test ABI in {abi}')
    app = PREVIEW / 'Payload/refAInery.app'
    with (app / 'Info.plist').open('rb') as manifest:
        assert {'audio', 'voip'} == set(plistlib.load(manifest)['UIBackgroundModes'])
    assert (app / 'RDLPPlayer.bundle').is_dir() and (app / 'LICENSE-Retro-DLP.txt').is_file()
    OUT.mkdir(parents=True, exist_ok=True)
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Werror',
                    '-I', abi, '-I', IOS, '-x', 'c', '-fsyntax-only', '-'],
                   input=b'#include "media_platform.h"\n', check=True)
    sample = OUT / 'playback-sample-test'
    run(os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', IOS,
        TESTS / 'playback_sample_test.c', '-lm', '-o', sample)
    run(sample)
    print('PASS: host sample assertions (UBSan)', flush=True)
    sources = (IOS / 'media_adapter.m', IOS / 'RDLPDownloadedPlayerViewController.m',
               TESTS / 'media_adapter_test.m')
    frameworks = ('Foundation', 'UIKit', 'CoreGraphics', 'QuartzCore', 'CoreMedia',
                  'AVFoundation', 'MediaPlayer', 'OpenGLES', 'AudioToolbox',
                  'CoreAudio', 'CoreFoundation', 'SystemConfiguration')
    for arch, minimum in [('armv7', '5.0'), ('arm64', '7.0')]:
        check_workflow_ownership(arch)
        compiler = ['clang', '-target', f'{arch}-apple-ios{minimum}', '-isysroot', SDK, '-B' + TOOLS]
        flags = ['-std=c11', '-Wall', '-Wextra', '-Wpedantic', '-Werror',
                 '-Wunguarded-availability', '-fno-objc-arc', '-I', abi, '-I', IOS,
                 '-I', ROOT / 'source/shared',
                 '-isystem', PREVIEW / 'SDL2-2.0.3/include']
        objects = []
        for source in sources:
            obj = OUT / f'{source.stem}-{arch}.o'
            run(*compiler, *flags, '-c', source, '-o', obj)
            run(*compiler, *flags, '--analyze', '-Xanalyzer', '-analyzer-werror',
                source, '-o', obj.with_suffix('.plist'))
            objects.append(obj)
        preview_objects = PREVIEW / f'objects-{arch}'
        run(*compiler, *objects, preview_objects / 'source_iOS_window.m.o',
            preview_objects / 'source_shared_theme.c.o', PREVIEW / f'libSDL2-{arch}.a',
            *(arg for framework in frameworks for arg in ('-framework', framework)),
            '-o', OUT / f'media-adapter-test-{arch}')
        print(f'PASS: adapter/test compile, analyze and link for {arch} (no iOS runtime)', flush=True)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: check.py PRIVATE_ABI_INCLUDE_DIR')
    main()
