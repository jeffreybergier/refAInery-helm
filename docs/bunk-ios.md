# BUNK on the disposable iOS 6 VM

This is an opt-in ARMv7 test, not the shipping IPA. It uses HELM's real SDL
screens, UIKit bridge, file-profile loader, TLS transport, worker and SQLite
cache. The sibling NOC's protected HTTPS listener authorizes a fresh random
PAT; its BUNK provider and other modules are synthetic. No local bypass,
production PIM store, Keychain account, deployed service or physical device
is involved. Never point this test at a real account or reuse the guest.

## Build

Use a HELM checkout with initialized submodules, adjacent matching
`refAInery-noc` and `refAInery-mess` checkouts, the README's populated
Altivec SDK volume, Node with SQLite and full ICU, Python 3, OpenSSL and
the designated iPhone 5 launcher/SSH alias. From HELM:

```sh
podman compose run --rm --entrypoint python3 ios-preview -B scripts/build_bunk_ios.py
```

Only use outputs from a successful build. The script runs the preview builder
in a private work directory with the [Altivec SDL image](../README.md#build-and-check).
The probe links the same prebuilt SDL library without needing a prior preview.
It substitutes two test translation units (frame observer and clipboard
readback), selects the file fixture rather than account code and packages
`test.refainery.bunk.ios6` with its own URL scheme. It leaves the normal
preview untouched. The two signed command-line probes are outside the IPA.

## Run once per fresh session

Run as the VM owner on the VM host. Use Bash in the same terminal throughout.
If another session exists, **stop here**; never reuse or stop it. The launcher
must already have its runtime libraries. If QEMU needs libsndio.so.7, use
an existing trusted library directory via a command-local
`LD_LIBRARY_PATH=/path/to/lib session start headless` instead of a system
change. Do not change host settings.

```bash
vm="$HOME/Virtualization/QEMU/iPhone 5 - iOS 6.0"
session() { env -u IOS_BASE -u IOS_QEMU "$vm/ios-session.sh" "$@"; }
out="$PWD/build/bunk-ios"
session status
# Only if idle and no session directory exists:
test ! -e "$vm/.session" && session start headless && owned=$(<"$vm/.session/pid")
# Wait for "alive", then for SSH and the lock screen.
session agent-status
ssh -o BatchMode=yes -o ConnectTimeout=5 ios6-vm sw_vers
session screenshot "$out/lock.png"
```

Confirm iPhone OS 6.0 (10A405). Check the screenshot; wake with
`session home` if asleep. Check each command succeeds before proceeding.

```bash
scp -O -o BatchMode=yes "$out"/{HelmBunkTest.ipa,bunk-worker,helm-date-test-armv7} ios6-vm:/tmp/
ssh -o BatchMode=yes ios6-vm 'appinst /tmp/HelmBunkTest.ipa && ipainstaller -i test.refainery.bunk.ios6'
# Recheck the screen after installation. If black, session home, then
# wait for the slider. On the lock screen only:
session drag 100 1040 487 1040
sleep 2
session screenshot "$out/unlocked.png"
# Confirm SpringBoard, portrait 640x1136. Do not launch the app yourself.
set -o pipefail
python3 scripts/test_bunk_ios.py "$owned" 2>&1 | tee "$out/run.log"
```

The driver checks the supplied session PID, guest build and installed identity.
It runs the existing civil-date vectors under five TZ settings and the
scripted BUNK sync/authorization suite (real worker, simulated responses).
Then it creates a private temporary HOME, short-lived test certificate and
synthetic PAT. Only the test HTTPS listener is forwarded, from guest
127.0.0.1 to host 127.0.0.1 on the same ephemeral port. The PAT goes over
stdin, not arguments or logs, into a mobile-owned 0600 profile in the test
sandbox. The PAT and cache remain in the guest until discard. No manual Sync
Now is required. A failed tunnel, clock mismatch, TLS error or missing
fixture data is a failure, not grounds to disable verification.

## Evidence and teardown

The driver prints its unique `build/bunk-ios/run-*/` directory. Check
`probes.log`, `noc.log`, the console trace and PNGs. It taps the bed artwork,
checks the two-row menu and 24 synced contacts, ends both SSH forwarding and
NOC, and waits for the next automatic poll to mark the cache stale. It scrolls,
opens the expected reader, taps Note Copy twice and checks each write and
general pasteboard string in the guest (Snow, space, 雪, LF, Second line,
two trailing spaces). Only PASS/FAIL is recorded. Back must restore the
settled scroll offset. It returns home and enters Calendar with four events
on different days. Check that today starts at the second row, three rows fit,
a drag reaches the final date four days ahead, and Today returns to the same
position. Open today's synthetic workshop, go back, hide and restore all
calendars and return to the menu. The final frame field in Calendar is a
signed day offset from today. Frame checks inspect pane state, not pixels. Manually review
artwork, clipping, My Card, stale indication, detail text and calendar dots
in the screenshots. Avoid crossing guest midnight during the run.

On success **or failure**, collect diagnostics before discard. Check that
the PID is still yours. Do not force-stop, reuse a profile or clean up a
different session. Retry only in a new disposable session.

```bash
[[ -n ${owned:-} && $(<"$vm/.session/pid") == "$owned" ]] && session stop
session status
```
