#!/usr/bin/env python3
"""Build the fat ARMv7 + ARM64 preview inside the Altivec Intelligence image."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import zlib
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/ios-preview'
SDK = Path('/osxcross/modern/SDK/iPhoneOS8.4.sdk')
TOOLS = Path('/osxcross/modern/bin')
CORE = Path('/altivec/libs/core/build-phone')
SDL = Path('/altivec/libs/sdl2/build-phone')
SDL_INCLUDE = SDL / 'include/SDL2'
SDL_LIB = SDL / 'lib/libSDL2.a'
GFX_LIB = SDL / 'lib/libSDL2_gfx.a'
SDL_NOTICES = ('SDL2-LICENSE.txt', 'SDL2_gfx-LICENSE.txt')
SDL_FRAMEWORKS = ('UIKit', 'Foundation', 'CoreFoundation', 'CoreGraphics',
                  'QuartzCore', 'OpenGLES', 'AudioToolbox', 'CoreAudio')
DATE = ROOT / 'source/deps/c-dt'
DATE_SOURCES = [DATE / name for name in ('dt_core.c', 'dt_util.c')]
NAME = 'refAInery'
# Keep the installed identity and Keychain group stable across upgrades.
BUNDLE_ID = 'test.refainery.foundry'
REC_BENCH = os.environ.get('HELM_BENCHMARK') == 'rec'
REPLAY = REC_BENCH and os.environ.get('HELM_BENCH_REPLAY') == '1'
PREPARED = REC_BENCH and os.environ.get('HELM_BENCH_PREPARED') == '1'
if PREPARED and os.environ.get('HELM_BENCH_HEAVY') == '1':
    sys.exit('Select only one HELMbench variant')
HEAVY = PREPARED or (REC_BENCH and os.environ.get('HELM_BENCH_HEAVY') == '1')
if HEAVY and os.environ.get('HELM_BENCH_ARTWORK') == '1':
    raise SystemExit('Select only one HELMbench variant')
ARTWORK = HEAVY or (REC_BENCH and os.environ.get('HELM_BENCH_ARTWORK') == '1')
if ARTWORK and os.environ.get('HELM_BENCH_LARGE') == '1':
    raise SystemExit('Select only one HELMbench variant')
LARGE = ARTWORK or (REC_BENCH and os.environ.get('HELM_BENCH_LARGE') == '1')
if LARGE and (REPLAY or os.environ.get('HELM_BENCH_DEEP') == '1'):
    raise SystemExit('Select only one HELMbench variant')
DEEP_BENCH = LARGE or REPLAY or (REC_BENCH and os.environ.get('HELM_BENCH_DEEP') == '1')
EXTRAS_BENCH = REC_BENCH and os.environ.get('HELM_BENCH_EXTRAS') == '1'
PLAYER_BENCH = os.environ.get('HELM_BENCH_PLAYERS') == '1'
PLAYER_FIXTURES = ROOT / 'build/helmbench-player'
if DEEP_BENCH and EXTRAS_BENCH:
    raise SystemExit('Select only one HELMbench variant')
if PLAYER_BENCH and not EXTRAS_BENCH:
    raise SystemExit('HELM_BENCH_PLAYERS requires HELM_BENCHMARK=rec and HELM_BENCH_EXTRAS=1')
if REC_BENCH:
    suffix = next((name for enabled, name in (
        (PLAYER_BENCH, '-extras-player'), (REPLAY, '-replay'), (PREPARED, '-prepared'), (HEAVY, '-heavy'), (ARTWORK, '-artwork'), (LARGE, '-large'),
        (DEEP_BENCH, '-deep'), (EXTRAS_BENCH, '-extras')) if enabled), '')
    OUT = ROOT / f'build/ios-bench{suffix}'
    NAME = 'HELMbench'
    BUNDLE_ID = 'test.refainery.helmbench'
# arm64 first exists in iOS 7.0; the ARMv7 slice keeps the iOS 5.0 floor.
TARGETS = (('armv7', 'armv7-apple-ios5.0'), ('arm64', 'arm64-apple-ios7.0'))


def run(*args):
    subprocess.run(args, check=True)


def check_sdl():
    for path in (SDL_INCLUDE / 'SDL.h', SDL_INCLUDE / 'SDL2_gfxPrimitives.h',
                 SDL_LIB, GFX_LIB, *(SDL / 'lib' / name for name in SDL_NOTICES)):
        if not path.is_file():
            raise SystemExit(f'Missing {path}. Set ALTIVEC_IMAGE to an Altivec image with '
                             'the SDL2 and SDL2_gfx phone SDK (see README.md).')
    for archive in (SDL_LIB, GFX_LIB):
        run(TOOLS / 'lipo', archive, '-verify_arch', *(arch for arch, _ in TARGETS))


def launch_image(width, height):
    def chunk(tag, data):
        return (struct.pack('>I', len(data)) + tag + data +
                struct.pack('>I', zlib.crc32(tag + data)))
    header = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    scanline = b'\x00' + b'\x19\x15\x11' * width
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
            chunk(b'IDAT', zlib.compress(scanline * height)) + chunk(b'IEND', b''))


def compiler(target):
    return ['clang', '-target', target, '-isysroot', str(SDK),
            '-B' + str(TOOLS), '-O2', '-Wall', '-Werror', '-Wunguarded-availability']


def copy_date_notice(out):
    shutil.copyfile(DATE / 'LICENCE', out / 'LICENSE-c-dt.txt')


def build_date_test():
    if not SDK.is_dir():
        raise SystemExit('The Altivec modern iOS SDK is required.')
    out = ROOT / 'build/ios-date-test'
    out.mkdir(parents=True, exist_ok=True)
    copy_date_notice(out)
    for arch, target in TARGETS:
        binary = out / f'helm-date-test-{arch}'
        run(*compiler(target), '-std=c11', '-Wextra', '-Wpedantic', '-D_DARWIN_C_SOURCE',
            '-I', ROOT / 'source/shared', ROOT / 'source/tests/helm_date_test.c',
            *DATE_SOURCES, '-o', binary)
        print(binary, flush=True)


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    if not SDK.is_dir() or not (CORE / 'lib/libsqlite3.a').is_file():
        raise SystemExit('The Altivec modern iOS SDK and Core phone libraries are required.')
    if not (ROOT / 'source/deps/stb/stb_image.h').is_file():
        raise SystemExit('Missing stb: run git submodule update --init --recursive')
    if PLAYER_BENCH and not (PLAYER_FIXTURES / 'fixtures.h').is_file():
        raise SystemExit('Run python3 scripts/prepare_bench_players.py locally before building extras-player')
    check_sdl()
    external = ['-isystem', str(SDL_INCLUDE), '-isystem', str(CORE / 'include')]
    native = [ROOT / 'source/native' / (name + '.c') for name in ('noc_transport', 'noc_sync', 'noc_outbox', 'noc_assets')]
    libraries = [CORE / 'lib' / name for name in
                 ('libsqlite3.a', 'libcjson.a', 'libcurl.a', 'libssl.a', 'libcrypto.a', 'libz.a')]
    network_frameworks = ['-framework', 'SystemConfiguration', '-framework', 'Security']
    frameworks = (*SDL_FRAMEWORKS, 'CoreText', 'CoreMedia', 'MediaPlayer', 'ImageIO', 'AssetsLibrary')
    sources = [ROOT / 'source' / 'shared' / (name + '.c')
               for name in ('main', 'ui', 'store', 'viewport', 'listview', 'theme', 'session_model', 'markdown')]
    sources.extend(ROOT / 'source' / 'iOS' / name for name in ('text_coretext.c', 'composer.m', 'window.m', 'photo_picker.m'))
    sources.extend([*native, *DATE_SOURCES, ROOT / 'source/native/file_apple.m', ROOT / 'source/native/noc_media.c', ROOT / 'source/native/noc_worker.c',
                    ROOT / 'source/native/noc_platform.c'])

    benchmark = os.environ.get('HELM_BENCHMARK') == '1'
    media = not benchmark
    account = not benchmark and not REC_BENCH and os.environ.get('HELM_FILE_FIXTURE') != '1'
    background = media and not REC_BENCH
    if background:
        sources.append(ROOT / 'source/iOS/background.m')
    if media:
        sources.extend(ROOT / 'source/shared' / f'media_{name}.c' for name in ('session', 'store'))
        sources.extend(ROOT / 'source/native' / f'media_{name}.c'
                       for name in ('worker', 'wire', 'catalog', 'device', 'storage'))
        sources.extend(ROOT / 'source/iOS' / name
                       for name in ('media_adapter.m', 'RDLPDownloadedPlayerViewController.m'))
    cocoa = Path('/altivec/libs/cocoa/build-phone')
    if account:
        sources.append(ROOT / 'source/iOS/account.m')
        libraries.append(cocoa / 'lib/libAltivecCocoa.a')
    binaries = []
    for arch, target in TARGETS:
        base = compiler(target)
        objects = OUT / f'objects-{arch}'
        objects.mkdir(exist_ok=True)
        flags = [*external, '-I', str(ROOT / 'source/shared'), '-I', str(ROOT / 'source/native'),
                 '-std=c11', '-Wextra', '-Wpedantic', '-D_DARWIN_C_SOURCE', '-DRF_NOC_CLIENT']
        if media:
            flags.extend(['-DRF_HELM_MEDIA', '-I', str(ROOT / 'source/iOS')])
        if background:
            flags.extend(['-DRF_IOS_BACKGROUND', '-DRF_UNRESTRICTED_DOWNLOADS'])
        if account:
            flags.extend(['-DRF_IOS_ACCOUNT', '-isystem', str(cocoa / 'include')])
        if os.environ.get('HELM_TRACE_FRAMES') == '1':
            flags.append('-DRF_TRACE_FRAMES')
        if benchmark:
            flags.append('-DRF_BENCHMARK')
        if REC_BENCH:
            flags.append('-DRF_REC_BENCHMARK')
        if DEEP_BENCH:
            flags.append('-DRF_BENCH_DEEP')
        if REPLAY:
            flags.append('-DRF_BENCH_REPLAY')
        if LARGE:
            flags.append('-DRF_BENCH_LARGE')
        if ARTWORK:
            flags.append('-DRF_BENCH_ARTWORK')
        if HEAVY:
            flags.append('-DRF_BENCH_HEAVY')
        if PREPARED:
            flags.append('-DRF_BENCH_PREPARED')
        if EXTRAS_BENCH:
            flags.append('-DRF_BENCH_EXTRAS')
        if PLAYER_BENCH:
            flags.extend(['-DRF_BENCH_PLAYERS', '-I', str(PLAYER_FIXTURES)])

        def compile_source(source):
            name = '_'.join(source.relative_to(ROOT).parts)
            dest = objects / (name + '.o')
            unit_flags = [*flags, '-fno-objc-arc'] if source.suffix == '.m' else flags
            if source.parent == ROOT / 'source/deps/md4c':
                unit_flags = external
            elif source.name == 'noc_media.c':
                # ARMv7 iOS 5 has no TLS. Compile the stb decoder with warnings
                # as errors, but don't analyze the third-party implementation.
                unit_flags = [*flags, '-DSTBI_NO_THREAD_LOCALS', '-DSTBI_NO_FAILURE_STRINGS', '-DRF_IOS_JPEG']
            else:
                run(*base, *unit_flags, '--analyze', '-Xanalyzer', '-analyzer-werror',
                    source, '-o', objects / (source.stem + '.plist'))
            run(*base, *unit_flags, '-c', source, '-o', dest)
            return dest

        md4c = [ROOT / 'source/deps/md4c' / name for name in ('md4c.c', 'entity.c')]
        with ThreadPoolExecutor(max_workers=8) as pool:
            app = list(pool.map(compile_source, [*sources, *md4c]))
        binary = OUT / f'{NAME}-{arch}'
        run(*base, '-o', binary, *app, GFX_LIB, SDL_LIB, *libraries,
            '-lobjc', '-lm', *network_frameworks, '-weak_framework', 'AVFoundation',
            *(arg for framework in frameworks for arg in ('-framework', framework)))
        binaries.append(binary)
        # Standalone guest smoke tests; intentionally not included in the IPA.
        date_objects = [app[sources.index(unit)] for unit in DATE_SOURCES]
        for name, source in (('noc-probe', 'noc_transport_test.c'), ('noc-sync-test', 'noc_sync_test.c')):
            probe = OUT / f'{name}-{arch}'
            extra = [app[sources.index(ROOT / 'source/native/noc_media.c')]] if name == 'noc-sync-test' else []
            run(*base, *flags, *native, *date_objects, *extra, ROOT / 'source/shared/store.c',
                ROOT / 'source/tests' / source, '-o', probe, *libraries,
                *network_frameworks, '-framework', 'CoreFoundation', '-framework', 'CoreGraphics', '-framework', 'ImageIO')
    for name in ('noc-probe', 'noc-sync-test'):
        run(TOOLS / 'lipo', '-create', *[OUT / f'{name}-{arch}' for arch, _ in TARGETS],
            '-output', OUT / name)
        run('ldid', '-S', OUT / name)

    payload = OUT / 'Payload'
    bundle = payload / (NAME + '.app')
    if bundle.exists():
        shutil.rmtree(bundle)
    bundle.mkdir(parents=True)
    binary = bundle / NAME
    copy_date_notice(bundle)
    copy_date_notice(OUT)  # The standalone fixture probes also link c-dt.
    for notice in SDL_NOTICES:
        shutil.copyfile(SDL / 'lib' / notice, bundle / notice)
    if media:
        player = ROOT / 'source/iOS/player'
        shutil.copyfile(player / 'LICENSE-Retro-DLP.txt', bundle / 'LICENSE-Retro-DLP.txt')
        shutil.copytree(player / 'RDLPPlayer.bundle', bundle / 'RDLPPlayer.bundle')
    for image, width, height in (('Default.png', 320, 480),
                                 ('Default@2x.png', 640, 960),
                                 ('Default-568h@2x.png', 640, 1136)):
        (bundle / image).write_bytes(launch_image(width, height))
    shutil.copyfile(CORE / 'lib/cacert.pem', bundle / 'cacert.pem')
    run(TOOLS / 'lipo', '-create', *binaries, '-output', binary)
    # Sign with the same container entitlements a jailed Retro-DLP carries so
    # launchd applies the app sandbox with container access (Library/
    # Application Support stays writable inside the sandbox).
    entitlements = OUT / f'{NAME}.entitlements'
    entitlements.write_bytes(plistlib.dumps({
        'application-identifier': BUNDLE_ID,
        'keychain-access-groups': [BUNDLE_ID],
        'com.apple.private.security.container-required': BUNDLE_ID,
    }))
    run('ldid', f'-S{entitlements}', binary)
    (bundle / 'Info.plist').write_bytes(plistlib.dumps({
        'CFBundleIdentifier': BUNDLE_ID,
        'CFBundleDisplayName': NAME, 'CFBundleName': NAME,
        'NSPhotoLibraryUsageDescription': 'Choose a photo to review and send in a MESS conversation.',
        'CFBundleExecutable': NAME, 'CFBundlePackageType': 'APPL',
        'CFBundleVersion': '1', 'CFBundleShortVersionString': '0.1',
        'MinimumOSVersion': '5.0', 'UIDeviceFamily': [1],
        **({'NSPrincipalClass': 'RFMediaApplication'} if media else {}),
        **({'UIBackgroundModes': ['audio', 'voip'] if background else ['audio']}
           if media and not PLAYER_BENCH else {}),
        **({'HELMbenchDeep': True} if DEEP_BENCH else {}),
        **({'HELMbenchReplay': True} if REPLAY else {}),
        **({'HELMbenchLarge': True} if LARGE else {}),
        **({'HELMbenchArtwork': True} if ARTWORK else {}),
        **({'HELMbenchHeavy': True} if HEAVY else {}),
        **({'HELMbenchPrepared': True} if PREPARED else {}),
        **({'HELMbenchExtras': True} if EXTRAS_BENCH else {}),
        **({'HELMbenchPlayers': True} if PLAYER_BENCH else {}),
        'UISupportedInterfaceOrientations': ['UIInterfaceOrientationPortrait',
                                             'UIInterfaceOrientationLandscapeLeft',
                                             'UIInterfaceOrientationLandscapeRight'],
        'CFBundleURLTypes': [{'CFBundleURLSchemes': [
            'refainery-helmbench' if REC_BENCH else 'refainery-foundry-preview']}],
    }))
    with ZipFile(OUT / (NAME + '.ipa'), 'w', ZIP_DEFLATED) as ipa:
        for path in sorted(bundle.rglob('*')):
            if path.is_file():
                ipa.write(path, path.relative_to(OUT))
    print(OUT / (NAME + '.ipa'))


if __name__ == '__main__':
    os.chdir(ROOT)
    if not (DATE / 'LICENCE').is_file():
        raise SystemExit('Missing c-dt: run git submodule update --init --recursive')
    if sys.argv[1:] == ['date-test']:
        build_date_test()
    elif len(sys.argv) == 1:
        build()
    else:
        raise SystemExit('Usage: build_ios_preview.py [date-test]')
