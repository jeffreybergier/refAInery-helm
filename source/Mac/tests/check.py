"""Inspect the packaged app inside mac-preview, without running Mac binaries."""
from pathlib import Path
import plistlib
import re
import subprocess
import zipfile

product = Path('build/apple/macOS/release/refAInery')
contents = product / 'refAInery.app/Contents'
info = plistlib.loads((contents / 'Info.plist').read_bytes())
assert info['CFBundleName'] == info['CFBundleExecutable'] == 'refAInery'
assert info['LSMinimumSystemVersion'] == '10.4' and info['NSHighResolutionCapable']
exe = contents / 'MacOS/refAInery'
tools = Path('/osxcross/modern/bin')
with zipfile.ZipFile(product / 'refAInery.zip') as package:
    for file in (exe, contents / 'Info.plist'):
        assert package.read(str(file.relative_to(product))) == file.read_bytes(), file
    for name in ('cacert.pem', 'AltivecCore-Licenses.txt', 'SDL2-LICENSE.txt',
                 'SDL2_gfx-LICENSE.txt', 'LICENSE-Font-Awesome.txt', 'LICENSE-ICU.txt',
                 'LICENSE-c-dt.txt', 'LICENSE-md4c.md', 'LICENSE-stb.txt'):
        resource = contents / 'Resources' / name
        assert package.read(str(resource.relative_to(product))) == resource.read_bytes(), name
floors = {'ppc': '10.4', 'i386': '10.4', 'x86_64': '10.9', 'arm64': '11.0'}
for arch, floor in floors.items():
    subprocess.run([tools / 'lipo', exe, '-verify_arch', arch], check=True)
    loads = subprocess.check_output([tools / 'otool', '-arch', arch, '-l', exe], text=True)
    minimum = re.search(r'cmd LC_(?:VERSION_MIN_MACOSX|BUILD_VERSION)\s+cmdsize \d+\s+'
                        r'(?:platform \S+\s+)?(?:version|minos) (\S+)', loads)
    assert minimum and minimum[1] == floor, (arch, minimum)
    libs = subprocess.check_output([tools / 'otool', '-arch', arch, '-L', exe], text=True)
    assert 'AppKit.framework' in libs or 'Cocoa.framework' in libs, arch
    if arch in ('ppc', 'i386'):
        imports = subprocess.check_output([tools / 'nm', '-arch', arch, '-u', exe], text=True)
        unavailable = [s for s in imports.splitlines() if '$UNIX2003' in s or '$INODE64' in s]
        assert not unavailable, (arch, unavailable)
    for lib in ('CoreText.framework', 'QuickTime.framework', 'libSDL', 'libpango', 'libcairo', '/usr/local/'):
        assert lib not in libs, (arch, lib)
    print('PASS: Mac bundle', arch)
