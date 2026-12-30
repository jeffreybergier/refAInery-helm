"""Opt-in ARMv7 guest tests. Run inside ios-preview, never over its output."""
import os
from pathlib import Path
import plistlib
import shutil
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZIP_DEFLATED

import build_ios_preview as ios


def build_worker(out):
    objects = out / 'objects-armv7'
    units = ['native/' + name for name in
             ('noc_sync', 'noc_outbox', 'noc_assets', 'noc_worker', 'noc_media')]
    units += ['deps/c-dt/dt_core', 'deps/c-dt/dt_util', 'shared/store']
    linked = [objects / ('source_' + unit.replace('/', '_') + '.c.o') for unit in units]
    frameworks = (*ios.SDL_FRAMEWORKS, 'AVFoundation')
    binary = out / 'bunk-worker'
    ios.run(*ios.compiler(ios.TARGETS[0][1]), '-std=c11', '-Wextra', '-Wpedantic',
            '-D_DARWIN_C_SOURCE', '-isystem', ios.SDL_INCLUDE,
            '-isystem', ios.CORE / 'include', '-I', ios.ROOT / 'source/shared',
            '-I', ios.ROOT / 'source/native',
            ios.ROOT / 'source/iOS/tests/bunk_worker.c', *linked, ios.SDL_LIB,
            *(ios.CORE / 'lib' / f'lib{lib}.a' for lib in ('sqlite3', 'cjson', 'crypto')),
            '-lobjc', '-lm', *(arg for f in frameworks for arg in ('-framework', f)),
            '-o', binary)
    ios.run('ldid', '-S', binary)


def build_tests(root, work):
    # Use the normal compiler, analyzer, signing and packaging paths on a
    # private source tree. Only the two observing translation units differ.
    src = work / 'source'
    for folder in ('shared', 'native', 'iOS'):
        shutil.copytree(root / 'source' / folder, src / folder)
    # Keep the companion headers and .inc files beside their probe sources.
    (src / 'tests').symlink_to(root / 'source/tests')
    (src / 'deps').symlink_to(root / 'source/deps')
    for unit, wrapper in [('shared/main.c', 'bunk_ui.c'), ('iOS/composer.m', 'bunk_clipboard.m')]:
        path = src / unit
        path.rename(path.with_stem(path.stem + '_original'))
        shutil.copyfile(src / 'iOS/tests' / wrapper, path)

    ios.ROOT = work
    ios.OUT = out = work / 'preview'
    ios.NAME = 'HelmBunkTest'
    ios.BUNDLE_ID = 'test.refainery.bunk.ios6'
    ios.TARGETS = (next(t for t in ios.TARGETS if t[0] == 'armv7'),)
    ios.DATE = src / 'deps/c-dt'
    ios.DATE_SOURCES = [ios.DATE / path.name for path in ios.DATE_SOURCES]
    os.environ.update(HELM_FILE_FIXTURE='1', HELM_BENCHMARK='0')
    out.mkdir()
    ios.build()
    ios.build_date_test()
    build_worker(out)
    date = work / 'build/ios-date-test/helm-date-test-armv7'
    ios.run('ldid', '-S', date)

    dest = root / 'build/bunk-ios'
    dest.mkdir(exist_ok=True)
    bundle = out / 'Payload' / (ios.NAME + '.app')
    plist = bundle / 'Info.plist'
    info = plistlib.loads(plist.read_bytes())
    info['CFBundleURLTypes'] = [{'CFBundleURLSchemes': ['helm-bunk-test']}]
    plist.write_bytes(plistlib.dumps(info))
    with ZipFile(dest / 'HelmBunkTest.ipa', 'w', ZIP_DEFLATED) as ipa:
        for path in sorted(bundle.rglob('*')):
            if path.is_file():
                ipa.write(path, path.relative_to(out))
    for path in (date, out / 'bunk-worker', out / 'LICENSE-c-dt.txt', bundle / 'SDL2-LICENSE.txt'):
        shutil.copyfile(path, dest / path.name)
    print(dest)


if __name__ == '__main__':
    os.chdir(ios.ROOT)
    (ios.ROOT / 'build').mkdir(exist_ok=True)
    with TemporaryDirectory(dir=ios.ROOT / 'build') as directory:
        build_tests(ios.ROOT, Path(directory))
