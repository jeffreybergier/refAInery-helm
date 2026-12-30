#!/usr/bin/env python3
"""Build the fat ARMv7 + ARM64 preview inside the Altivec Intelligence image."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import zlib
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/ios-preview'
SDK = Path('/osxcross/modern/SDK/iPhoneOS8.4.sdk')
TOOLS = Path('/osxcross/modern/bin')
CORE = Path('/altivec/libs/core/build-phone')
DATE = ROOT / 'source/deps/c-dt'
DATE_SOURCES = [DATE / name for name in ('dt_core.c', 'dt_util.c')]
NAME = 'refAInery'
# Keep the installed identity and Keychain group stable across upgrades.
BUNDLE_ID = 'test.refainery.foundry'
REC_BENCH = os.environ.get('HELM_BENCHMARK') == 'rec'
DEEP_BENCH = REC_BENCH and os.environ.get('HELM_BENCH_DEEP') == '1'
EXTRAS_BENCH = REC_BENCH and os.environ.get('HELM_BENCH_EXTRAS') == '1'
PLAYER_BENCH = os.environ.get('HELM_BENCH_PLAYERS') == '1'
PLAYER_FIXTURES = ROOT / 'build/helmbench-player'
if DEEP_BENCH and EXTRAS_BENCH:
    raise SystemExit('Select only one HELMbench variant')
if PLAYER_BENCH and not EXTRAS_BENCH:
    raise SystemExit('HELM_BENCH_PLAYERS requires HELM_BENCHMARK=rec and HELM_BENCH_EXTRAS=1')
if REC_BENCH:
    suffix = '-extras-player' if PLAYER_BENCH else '-deep' if DEEP_BENCH else '-extras' if EXTRAS_BENCH else ''
    OUT = ROOT / f'build/ios-bench{suffix}'
    NAME = 'HELMbench'
    BUNDLE_ID = 'test.refainery.helmbench'
# arm64 first exists in iOS 7.0; the ARMv7 slice keeps the iOS 5.0 floor.
TARGETS = (('armv7', 'armv7-apple-ios5.0'), ('arm64', 'arm64-apple-ios7.0'))
SDL_VERSION = '2.0.3'
SDL_SHA = 'a5a69a6abf80bcce713fa873607735fe712f44276a7f048d60a61bb2f6b3c90c'


def run(*args):
    subprocess.run(args, check=True)


def change(root, path, before, after):
    path = root / path
    original = path.read_text()
    if original.count(before) != 1:
        raise ValueError(f'unexpected SDL source: {path}')
    path.write_text(original.replace(before, after))


def prepare_sdl():
    archive = OUT / f'SDL2-{SDL_VERSION}.tar.gz'
    cached = ROOT / 'build/ios-preview' / archive.name
    if REC_BENCH and cached.is_file():
        archive = cached
    elif (DEEP_BENCH or EXTRAS_BENCH) and (ROOT / 'build/ios-bench' / archive.name).is_file():
        archive = ROOT / 'build/ios-bench' / archive.name
    if not archive.is_file():
        if EXTRAS_BENCH:
            raise SystemExit(f'Populate {archive} from a local SDL archive before building extras')
        temporary = archive.with_suffix('.download')
        run('curl', '--fail', '--silent', '--show-error', '--location',
            f'https://www.libsdl.org/release/{archive.name}', '-o', temporary)
        temporary.rename(archive)
    if sha256(archive.read_bytes()).hexdigest() != SDL_SHA:
        raise ValueError(f'unexpected SDL source archive: {archive}')
    source = OUT / f'SDL2-{SDL_VERSION}'
    if source.exists():
        shutil.rmtree(source)
    with tarfile.open(archive) as package:
        package.extractall(OUT, filter='data')
    # SDK declares a const-qualified array of string pointers. Match its API.
    change(source, 'src/render/opengles2/SDL_gles2funcs.h',
           'glShaderSource, (GLuint, GLsizei, const char **, const GLint *)',
           'glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)')
    change(source, 'src/render/opengles2/SDL_render_gles2.c',
           '        data->glShaderSource(entry->id, 1, (const char **)&instance->data, NULL);',
           '        const GLchar *source = (const GLchar *)instance->data;\n'
           '        data->glShaderSource(entry->id, 1, &source, NULL);')
    change(source, 'src/render/opengles2/SDL_render_gles2.c',
           '            if (!shader->instances)\n                continue;\n', '')
    # SDL 2.0.3's GLES drivers pass top-left window coordinates straight to
    # GL. Flip against the drawable in pixels (not the shrinking viewport),
    # and move viewport-relative clips with it. Leave texture targets alone.
    for suffix in ('', '2'):
        path = f'src/render/opengles{suffix}/SDL_render_gles{suffix}.c'
        change(source, path, '''    data->glViewport(renderer->viewport.x, renderer->viewport.y,
               renderer->viewport.w, renderer->viewport.h);''',
               '''    SDL_Rect viewport = renderer->viewport;
    if (!renderer->target) {
        int height;
        SDL_GL_GetDrawableSize(renderer->window, NULL, &height);
        viewport.y = height - viewport.y - viewport.h;
    }
    data->glViewport(viewport.x, viewport.y, viewport.w, viewport.h);
    if (!SDL_RectEmpty(&renderer->clip_rect)) {
        renderer->UpdateClipRect(renderer);
    }''')
        change(source, path,
               '        data->glScissor(rect->x, renderer->viewport.h - rect->y - rect->h, rect->w, rect->h);',
               '''        int x = rect->x, top = renderer->viewport.h;
        if (!renderer->target) {
            SDL_GL_GetDrawableSize(renderer->window, NULL, &top);
            top -= renderer->viewport.y;
            x += renderer->viewport.x;
        }
        data->glScissor(x, top - rect->y - rect->h, rect->w, rect->h);''')
    # The media adapter routes legacy remote events at UIApplication, so
    # backgrounding or changing the keyboard's first responder cannot steal
    # transport. The benchmark omits the subclass and uses UIKit's default.
    change(source, 'src/video/uikit/SDL_uikitappdelegate.m',
           'UIApplicationMain(argc, argv, NULL, [SDLUIKitDelegate getAppDelegateClassName]);',
           'NSString *principal = NSClassFromString(@"RFMediaApplication") ? @"RFMediaApplication" : nil;\n'
           '    UIApplicationMain(argc, argv, principal, [SDLUIKitDelegate getAppDelegateClassName]);')
    # A legacy VoIP cold launch can occur while locked. Do not enter
    # SDL_main (GL initialization and Keychain/account UI) until active.
    change(source, 'src/video/uikit/SDL_uikitappdelegate.m',
           '- (void)postFinishLaunch\n{', '''- (void)resumeLaunch:(NSNotification *)note
{
    (void)note;
    [[NSNotificationCenter defaultCenter] removeObserver:self
        name:UIApplicationDidBecomeActiveNotification object:nil];
    [self performSelector:@selector(postFinishLaunch) withObject:nil afterDelay:0.0];
}

- (void)postFinishLaunch
{
    if ([[UIApplication sharedApplication] applicationState] == UIApplicationStateBackground) {
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resumeLaunch:)
            name:UIApplicationDidBecomeActiveNotification object:nil];
        return;
    }''')
    change(source, 'src/video/uikit/SDL_uikitopenglview.m',
           '            return NO;', '            return nil;')
    # Honor the RGBA drawable requested for SDL controls above AVPlayerLayer.
    change(source, 'src/video/uikit/SDL_uikitopenglview.m',
           '        eaglLayer.opaque = YES;', '        eaglLayer.opaque = (aBits == 0);')
    change(source, 'src/video/uikit/SDL_uikitopengles.m',
           'static int UIKit_GL_Initialize(_THIS);\n', '')
    change(source, 'src/video/uikit/SDL_uikitwindow.m',
           '    UIWindow *uiwindow = ((SDL_WindowData *) window->driverdata)->uiwindow;\n\n    if (fullscreen)',
           '    if (fullscreen)')
    change(source, 'src/video/uikit/SDL_uikitviewcontroller.m', '        BOOL rotate = NO;\n', '')
    # Back the entire screen on legacy UIKit. HELM reserves the actual bar
    # overlap inside that drawable instead of presenting a smaller GL layer.
    change(source, 'src/video/uikit/SDL_uikitviewcontroller.m',
           '@synthesize window;', '''@synthesize window;

- (BOOL)wantsFullScreenLayout
{
    return ![self respondsToSelector:@selector(topLayoutGuide)];
}''')
    # Keep a driver-specific render error instead of the generic one so
    # renderer failures stay diagnosable from the app's boot log.
    change(source, 'src/render/SDL_render.c',
           '        if (index == n) {\n            SDL_SetError("Couldn\'t find matching render driver");\n            return NULL;\n        }',
           '        if (index == n) {\n            if (SDL_GetError()[0] == 0) {\n                SDL_SetError("Couldn\'t find matching render driver");\n            }\n            return NULL;\n        }')
    for filename in ('SDL_uikitappdelegate.m', 'SDL_uikitviewcontroller.m'):
        path = 'src/video/uikit/' + filename
        change(source, path, '- (NSUInteger)supportedInterfaceOrientations\n',
               '- (NSUInteger)XPOrientationMask\n')
        change(source, path, '- (BOOL)shouldAutorotateToInterfaceOrientation:',
               '- (NSUInteger)supportedInterfaceOrientations\n{\n'
               '    return [self XPOrientationMask];\n}\n\n'
               '- (BOOL)shouldAutorotateToInterfaceOrientation:')
        change(source, path, '[self supportedInterfaceOrientations]', '[self XPOrientationMask]')
    change(source, 'include/SDL_config_iphoneos.h', '#define SDL_AUDIO_DRIVER_COREAUDIO 1\n', '')
    # HELM uses its own native editors. SDL's unused keyboard handler moves
    # their host view back to (0,0), underneath the visible status bar.
    change(source, 'include/SDL_config_iphoneos.h', '#define SDL_IPHONE_KEYBOARD 1',
           '#define SDL_IPHONE_KEYBOARD 0')
    # The X86 CPUID abstraction has four outputs even when callers need only one.
    for code, indent in (('00000000', '            '), ('00000001', '        '),
                         ('80000005', '        ')):
        line = f'{indent}cpuid(0x{code}, a, b, c, d);\n'
        change(source, 'src/cpuinfo/SDL_cpuinfo.c', line, line + indent + '(void)a;\n')
    path = source / 'src/video/SDL_blit_auto.c'
    # XRGB destinations do not store alpha. Remove that dead extraction from
    # the ten generated scaling kernels that actually discard it.
    prefix = re.compile(r'(static void SDL_Blit_[A-Z0-9]+_(?:RGB|BGR)888_Scale\(SDL_BlitInfo \*info\)\n'
                        r'\{\n    Uint32 pixel;\n    Uint32 R, G, B, A;.+?\n\})', re.S)
    count = 0
    def without_alpha(match):
        nonlocal count
        block = match.group(1)
        if len(re.findall(r'\bA\b', block)) != 2 or not re.search(r' A = [^;]+;', block):
            return block
        count += 1
        return re.sub(r' A = [^;]+;', '', block.replace('R, G, B, A;', 'R, G, B;'))
    text = prefix.sub(without_alpha, path.read_text())
    if count != 10:
        raise ValueError(f'expected ten XRGB scaling kernels, found {count}')
    path.write_text(text)
    return source


def sdl_sources(source):
    project = source / 'Xcode-iOS/SDL/SDL.xcodeproj/project.pbxproj'
    phase = project.read_text().split('/* Begin PBXSourcesBuildPhase section */', 1)[1]
    phase = phase.split('/* End PBXSourcesBuildPhase section */', 1)[0]
    # Keep the upstream source phase, but omit the deprecated UIAccelerometer
    # adapter. The UI uses the touchscreen, not a controller or accelerometer.
    choices = {
        'SDL_sysjoystick.m': ['joystick/dummy/SDL_sysjoystick.c'],
        'SDLUIAccelerationDelegate.m': [],
        'SDL_coreaudio.c': [],
        'SDL_dynapi.c': [],  # disabled by SDL on iOS
        'SDL_yuv_mmx.c': [],  # x86 only
        'SDL_systimer.c': ['timer/unix/SDL_systimer.c'],
        'SDL_sysloadso.c': ['loadso/dummy/SDL_sysloadso.c'],
        'SDL_syshaptic.c': ['haptic/dummy/SDL_syshaptic.c'],
        **{f'SDL_sys{part}.c': [f'thread/pthread/SDL_sys{part}.c']
           for part in ('cond', 'mutex', 'sem', 'thread', 'tls')},
    }
    for name in dict.fromkeys(re.findall(r'/\* (\S+) in Sources \*/', phase)):
        if name in choices:
            yield from (source / 'src' / item for item in choices[name])
        else:
            paths = list((source / 'src').rglob(name))
            if len(paths) != 1:
                raise ValueError(f'ambiguous Xcode input: {name}')
            yield paths[0]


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
    sdl = prepare_sdl()
    external = ['-isystem', str(sdl / 'include'), '-isystem', str(CORE / 'include')]
    native = [ROOT / 'source/native' / (name + '.c') for name in ('noc_transport', 'noc_sync', 'noc_outbox', 'noc_assets')]
    libraries = [CORE / 'lib' / name for name in
                 ('libsqlite3.a', 'libcjson.a', 'libcurl.a', 'libssl.a', 'libcrypto.a', 'libz.a')]
    network_frameworks = ['-framework', 'SystemConfiguration', '-framework', 'Security']
    frameworks = ('UIKit', 'Foundation', 'CoreFoundation', 'CoreGraphics',
                  'CoreText', 'QuartzCore', 'OpenGLES', 'AudioToolbox', 'CoreAudio',
                  'AVFoundation', 'CoreMedia', 'MediaPlayer')
    sources = [ROOT / 'source' / 'shared' / (name + '.c')
               for name in ('main', 'ui', 'store', 'viewport', 'listview', 'theme', 'session_model', 'markdown')]
    sources.extend(ROOT / 'source' / 'iOS' / name for name in ('text_coretext.c', 'composer.m', 'window.m'))
    sources.extend([*native, *DATE_SOURCES, ROOT / 'source/native/noc_media.c', ROOT / 'source/native/noc_worker.c',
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

        def compile_source(source, flags, base=base, objects=objects):
            name = '_'.join(source.relative_to(ROOT).parts)
            dest = objects / (name + '.o')
            run(*base, *flags, '-c', source, '-o', dest)
            return dest

        with ThreadPoolExecutor(max_workers=8) as pool:
            vendor = list(pool.map(lambda s: compile_source(s, external), sdl_sources(sdl)))
        gfx = ROOT / 'source/deps/SDL2_gfx'
        for name in ('SDL2_gfxPrimitives.c', 'SDL2_rotozoom.c'):
            # Upstream 1.0.4 has unused temporary assignments; keep strict flags on HELM.
            vendor.append(compile_source(gfx / name, [*external, '-Wno-unused-but-set-variable']))
        for name in ('md4c.c', 'entity.c'):
            vendor.append(compile_source(ROOT / 'source/deps/md4c' / name, external))
        archive = OUT / f'libSDL2-{arch}.a'
        archive.unlink(missing_ok=True)
        run(TOOLS / 'ar', 'rcs', archive, *vendor)
        flags = [*external, '-isystem', str(gfx), '-I', str(ROOT / 'source/shared'), '-I', str(ROOT / 'source/native'),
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
        if EXTRAS_BENCH:
            flags.append('-DRF_BENCH_EXTRAS')
        if PLAYER_BENCH:
            flags.extend(['-DRF_BENCH_PLAYERS', '-I', str(PLAYER_FIXTURES)])
        app = []
        for source in sources:
            unit_flags = [*flags, '-fno-objc-arc'] if source.suffix == '.m' else flags
            # The iOS 5 ARMv7 deployment target has no TLS; Helm only uses
            # stb_image's default decode settings and never reads its failure
            # strings, so keep the decoder single-threaded on both slices.
            if source.name == 'noc_media.c':
                # This unit instantiates the stb decoder; compile it with
                # warnings-as-errors, but don't run the analyzer over stb_image.
                app.append(compile_source(source, [*flags, '-DSTBI_NO_THREAD_LOCALS',
                                                   '-DSTBI_NO_FAILURE_STRINGS']))
            else:
                run(*base, *unit_flags, '--analyze', '-Xanalyzer', '-analyzer-werror',
                    source, '-o', objects / (source.stem + '.plist'))
                app.append(compile_source(source, unit_flags))
        binary = OUT / f'{NAME}-{arch}'
        run(*base, '-o', binary, *app, archive, *libraries,
            '-lobjc', '-lm', *network_frameworks,
            *(arg for framework in frameworks for arg in ('-framework', framework)))
        binaries.append(binary)
        # Standalone guest smoke tests; intentionally not included in the IPA.
        date_objects = [app[sources.index(unit)] for unit in DATE_SOURCES]
        for name, source in (('noc-probe', 'noc_transport_test.c'), ('noc-sync-test', 'noc_sync_test.c')):
            probe = OUT / f'{name}-{arch}'
            extra = [app[sources.index(ROOT / 'source/native/noc_media.c')]] if name == 'noc-sync-test' else []
            run(*base, *flags, *native, *date_objects, *extra, ROOT / 'source/shared/store.c',
                ROOT / 'source/tests' / source, '-o', probe, *libraries,
                *network_frameworks, '-framework', 'CoreFoundation')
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
        'CFBundleExecutable': NAME, 'CFBundlePackageType': 'APPL',
        'CFBundleVersion': '1', 'CFBundleShortVersionString': '0.1',
        'MinimumOSVersion': '5.0', 'UIDeviceFamily': [1],
        **({'UIBackgroundModes': ['audio', 'voip'] if background else ['audio']}
           if media and not PLAYER_BENCH else {}),
        **({'HELMbenchDeep': True} if DEEP_BENCH else {}),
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
