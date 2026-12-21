#!/bin/sh
# Deploy the iOS preview IPA into the disposable ios6-vm QEMU guest and launch
# it. The NOC profile (origin + PAT) is provisioned through stdin so the
# token never appears in argv or logs. appinst leaves the new container owned
# by root, which would block SQLite from creating the sandboxed store, so the
# container is chowned to mobile before first launch.
set -eu
vm=${VM_SSH:-ios6-vm}
root=$(cd "$(dirname "$0")/.." && pwd)
env_file=${ENV_FILE:-$root/.env}
[ -r "$env_file" ] || { echo "missing $env_file" >&2; exit 1; }
ipa=$root/build/ios-preview/RefAIneryPreview.ipa
[ -r "$ipa" ] || { echo "missing $ipa; run build_ios_preview.py first" >&2; exit 1; }

scp -O -q "$ipa" "$vm":/tmp/app.ipa
ssh "$vm" 'appinst /tmp/app.ipa >/dev/null 2>&1
C=$(ls -dt /var/mobile/Applications/*/RefAIneryPreview.app | head -1 | xargs dirname)
chown -R mobile:mobile "$C"
echo "$C" > /tmp/container-path'
C=$(ssh "$vm" 'cat /tmp/container-path')
prefs="$C/Library/Application Support/refAInery/FoundryPreview"
ssh "$vm" "mkdir -p '$prefs'"
sed -n 's/^HELM_NOC_ORIGIN=//p' "$env_file" | ssh "$vm" "cat > '$prefs/.origin'"
sed -n 's/^HELM_NOC_PAT=//p' "$env_file" | ssh "$vm" "cat > '$prefs/.pat'"
ssh "$vm" "cat '$prefs/.origin' '$prefs/.pat' > '$prefs/noc.profile'
rm -f '$prefs/.origin' '$prefs/.pat'
chown mobile:mobile '$prefs/noc.profile'
chmod 600 '$prefs/noc.profile'
# The prefs directory was just created by root; re-chown the whole container
# so the mobile-owned app can create its sandboxed SQLite store inside it.
chown -R mobile:mobile "$C"
# iOS 6 has no pkill and no awk. The kill pipeline must run on the guest, so
# its command substitution is escaped for the remote shell (unescaped, the
# host expanded it and the guest received an empty kill). tr and cut are
# POSIX and always present; the guest's ps aux keeps USER left-justified, so
# after squeezing space runs the PID is always field 2 (ps ax right-aligns
# the PID, so its field position is not stable there).
kill -9 \$(ps aux | grep RefAIneryPreview | grep -v grep | tr -s ' ' | cut -d' ' -f2) 2>/dev/null || true
sleep 1
uiopen refainery-foundry-preview://"
echo "deployed $C"