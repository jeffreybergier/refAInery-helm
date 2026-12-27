#!/bin/sh
# Install on the disposable iOS 6 VM. Enter credentials in Foundry, never
# copy a developer's .env or a plaintext PAT to the guest.
set -eu
vm=${VM_SSH:-ios6-vm}
root=$(cd "$(dirname "$0")/.." && pwd)
ipa=$root/build/ios-preview/RefAIneryPreview.ipa
[ -r "$ipa" ] || { echo "missing $ipa; run build_ios_preview.py first" >&2; exit 1; }

scp -O -q "$ipa" "$vm":/tmp/app.ipa
ssh "$vm" 'set -e
appinst /tmp/app.ipa
rm -f /tmp/app.ipa
uiopen refainery-foundry-preview://'
