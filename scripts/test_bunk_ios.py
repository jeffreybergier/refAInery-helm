"""Drive a freshly installed, unlocked iOS 6 disposable guest. See docs/bunk-ios.md."""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import secrets
import select
import subprocess as sp
import sys
import tempfile
import time

VM = Path.home() / 'Virtualization/QEMU/iPhone 5 - iOS 6.0'
ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/bunk-ios'
SSH = ['ssh', '-oBatchMode=yes', '-oConnectTimeout=5', '-oLogLevel=ERROR',
       '-oControlMaster=no', '-oControlPath=none', '-oHostName=127.0.0.1', '-p2223']
APP = 'test.refainery.bunk.ios6'


def guard():
    if len(sys.argv) != 2 or not sys.argv[1].isdigit() or (
            VM / '.session/pid').read_text().strip() != sys.argv[1]:
        raise SystemExit('Supply the PID of your own fresh disposable session')
    os.kill(int(sys.argv[1]), 0)
    if b'qemu-system-arm' not in Path(f'/proc/{sys.argv[1]}/cmdline').read_bytes():
        raise SystemExit('Expected the running iPhone 5 QEMU session')


def guest(command, data=None):
    guard()
    return sp.check_output([*SSH, 'ios6-vm', command], input=data, timeout=45).decode().strip()


def display(*args):
    guard()
    env = os.environ.copy()
    for key in ('IOS_BASE', 'IOS_QEMU'):
        env.pop(key, None)
    sp.run([VM / 'ios-session.sh', *map(str, args)], check=True, env=env, timeout=12)


def tap(x, y):
    display('drag', x, y, x, y)
    time.sleep(0.8)


@contextmanager
def child(args, **kwargs):
    proc = sp.Popen(args, **kwargs)
    try:
        yield proc
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait()


@contextmanager
def connected(container, evidence):
    token = 'rfn_' + secrets.token_hex(32)
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        env = dict(PATH=os.environ['PATH'], HOME=directory, XDG_CONFIG_HOME=directory,
                   XDG_DATA_HOME=directory, XDG_STATE_HOME=directory, TMPDIR=directory)
        sp.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2',
                '-subj', '/CN=BUNK-test', '-addext', 'subjectAltName=IP:127.0.0.1',
                '-keyout', 'key.pem', '-out', 'ca.pem'], check=True, cwd=work,
               env=env, stderr=sp.DEVNULL)
        log = evidence / 'noc.log'
        with log.open('w') as output, child(
                ['node', ROOT / 'scripts/bunk-ios-noc.mjs'], cwd=work, env=env,
                stdin=sp.PIPE, stdout=output) as server:
            server.stdin.write(token.encode())
            server.stdin.close()
            for _ in range(100):
                match = re.search(r'^READY (\d+)$', log.read_text(), re.M)
                if match and server.poll() is None:
                    break
                if server.poll() is not None:
                    raise RuntimeError('NOC fixture failed')
                time.sleep(.1)
            else:
                raise TimeoutError('NOC fixture')
            port = int(match[1])
            if not 1024 <= port <= 65535 or port == 8000:
                raise RuntimeError('Unexpected fixture port')
            guard()
            with child([*SSH, '-oExitOnForwardFailure=yes', '-R',
                        f'127.0.0.1:{port}:127.0.0.1:{port}', 'ios6-vm',
                        'echo READY; read hold'], stdin=sp.PIPE, stdout=sp.PIPE) as tunnel:
                if not select.select([tunnel.stdout], [], [], 10)[0] or tunnel.stdout.readline() != b'READY\n':
                    raise RuntimeError('SSH reverse tunnel unavailable')
                prefs = container + '/Library/Application Support/refAInery/FoundryPreview'
                guest(f"""set -e; umask 077; cd "{container}/Library"
                    test ! -e "{prefs}"
                    su mobile -c 'mkdir -p "{prefs}"'
                    cd "{prefs}"; cat > fixture-ca.pem; chown mobile fixture-ca.pem""",
                      (work / 'ca.pem').read_bytes())
                guest(f'cd "{prefs}" && umask 077 && cat > noc.profile && chown mobile noc.profile',
                      f'https://127.0.0.1:{port}\n{token}\n'.encode())
                guest('uiopen helm-bunk-test://')
                yield
                if tunnel.poll() is not None or 'Synthetic BUNK read' not in log.read_text():
                    raise RuntimeError('No connected BUNK read')


# @relation(RF-SWT-BUNK-UI, scope=range_start, role=Test)
def journey(container, evidence):
    docs = container + '/Documents'

    def check(tag, screen, count=None, stale=None, position=None, *, scrolled=False, reader=None):
        deadline = time.monotonic() + 75
        while time.monotonic() < deadline:
            line = guest(f"grep '^bunk: ' {docs}/rf-boot.log 2>/dev/null | tail -1")
            if line.startswith('bunk: ' + screen + ' '):
                rows, pos, ready, old, top, height, selected = map(int, line.split()[2:])
                if ((count is None or rows == count) and (position is None or pos == position)
                        and (not scrolled or pos > 0)
                        and (reader is None or reader == selected)
                        and (stale is None or (ready and old == stale))):
                    display('screenshot', evidence / (tag + '.png'))
                    print(tag, line, flush=True)
                    return pos, top, height
            time.sleep(.6)
        raise RuntimeError(f'{tag}: unexpected frame {line}')

    with connected(container, evidence):
        check('home', 'home')
        tap(410, 995)  # bunk bed, not the label
        check('menu', 'menu', 2)
        tap(170, 180)
        check('online', 'contacts', 24, 0, 0)

    # Both listener and tunnel are gone. Wait for a failed worker poll.
    check('offline', 'contacts', 24, 1, 0)
    display('drag', 320, 970, 320, 310)
    pos, top, height = check('scrolled', 'contacts', 24, 1, scrolled=True)
    # Center a fully visible row, even when deceleration stops mid-row.
    reader = pos // height + 3
    tap(320, 40 + 2 * (top + reader * height - pos) + height)
    check('card', 'card', 5, 1, reader=reader)
    for attempt in (1, 2):
        tap(570, 268)
        if guest(f'cat {docs}/copy-{attempt}') != 'PASS':
            raise RuntimeError(f'UIKit clipboard mismatch on attempt {attempt}')
        print('Exact clipboard', attempt)
    tap(44, 84)
    check('restored', 'contacts', 24, 1, pos)
    tap(44, 84)
    check('contacts-back', 'menu', 2)
    tap(44, 84)
    check('home-back', 'home')
    tap(410, 995)
    check('again', 'menu', 2)
    tap(170, 302)
    pos, top, height = check('calendar', 'day', 4, 1, reader=0)
    if pos != height or 548 - top < max(230, 3 * height):
        raise RuntimeError('Expected three visible agenda rows, anchored on today')
    display('drag', 320, 1040, 320, 680)
    check('later', 'day', 4, 1, 3 * height, reader=4)
    tap(348, 164)  # Today in the single-row toolbar
    check('today', 'day', 4, 1, pos, reader=0)
    tap(300, 40 + 2 * top + height)
    check('occurrence', 'event', 4, 1)
    tap(44, 84)
    check('agenda-back', 'day', 4, 1, pos, reader=0)
    for action, x, rows in [('hide', 375, 0), ('show', 125, 4)]:
        tap(540, 164)
        check(action, 'sources', 1, 1)
        tap(x, 166)
        tap(570, 166)
        check(action + '-done', 'day', rows, 1)
    tap(44, 84)
    check('calendar-back', 'menu', 2)
# @relation(RF-SWT-BUNK-UI, scope=range_end)


if __name__ == '__main__':
    guard()
    if '10A405' not in guest('sw_vers'):
        raise SystemExit('Expected disposable iOS 6.0')
    info = guest('ipainstaller -i ' + APP)
    match = re.search(r'^Data: (/private/var/mobile/Applications/[A-F0-9-]{36})$', info, re.M)
    if not match or 'Identifier: ' + APP not in info:
        raise SystemExit('Missing isolated IPA')
    evidence = Path(tempfile.mkdtemp(prefix='run-', dir=OUT))
    print(evidence, flush=True)
    guest(f'test ! -e "{match[1]}/Documents/rf-boot.log"')
    probes = guest("""set -e
        cd /tmp
        chmod +x helm-date-test-armv7 bunk-worker
        for zone in UTC0 Asia/Tokyo America/New_York Europe/Berlin Pacific/Apia; do
            echo "$zone"
            TZ="$zone" ./helm-date-test-armv7
        done
        TZ=Asia/Tokyo ./bunk-worker""")
    (evidence / 'probes.log').write_text(probes + '\n')
    print(probes, flush=True)
    try:
        journey(match[1], evidence)
        print('BUNK iOS journey passed')
    except Exception:
        display('screenshot', evidence / 'failure.png')
        raise
