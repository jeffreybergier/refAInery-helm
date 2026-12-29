#!/usr/bin/env bash
# Physical benchmark only. Never take a destination from an argument or env.
set -euo pipefail
cd "$(dirname "$0")/.."
variant=standard
build_env=(-e HELM_BENCHMARK=rec)
ipa=build/ios-bench/HELMbench.ipa
if [[ ${HELM_BENCH_DEEP:-} == 1 && ${HELM_BENCH_EXTRAS:-} == 1 ]]; then
  echo 'Select only one HELMbench variant' >&2; exit 2
elif [[ ${HELM_BENCH_DEEP:-} == 1 ]]; then
  variant=deep
  build_env+=(-e HELM_BENCH_DEEP=1)
  ipa=build/ios-bench-deep/HELMbench.ipa
elif [[ ${HELM_BENCH_EXTRAS:-} == 1 ]]; then
  variant=extras
  build_env+=(-e HELM_BENCH_EXTRAS=1)
  ipa=build/ios-bench-extras/HELMbench.ipa
fi
if [[ ${HELM_BENCH_PLAYERS:-} == 1 ]]; then
  [[ $variant == extras ]] || { echo 'HELM_BENCH_PLAYERS requires HELM_BENCH_EXTRAS=1' >&2; exit 2; }
  variant=extras-player
  ipa=build/ios-bench-extras-player/HELMbench.ipa
fi
reuse=no
if [[ ${1:-} == --reuse ]]; then reuse=yes; shift; fi
if [[ $variant == extras-player && $reuse == no ]]; then
  echo 'Build extras-player offline first (docs/kuromame.md), then pass --reuse' >&2; exit 2
fi
runs=${1:-1}
if [[ $# -gt 1 || ! $runs =~ ^[1-9][0-9]?$ ]]; then
  echo 'usage: bash scripts/bench_kuromame.sh [--reuse] [1..99]' >&2; exit 2
fi
# FLOOR can have several worktrees, but the phone has only one foreground app.
exec 9>"${XDG_RUNTIME_DIR:-/run/user/$UID}/helmbench-kuromame.lock"
flock -n 9 || { echo 'kuromame benchmark already running' >&2; exit 1; }
if [[ $reuse == no ]]; then
  podman compose run --rm "${build_env[@]}" ios-preview
fi
python3 - "$ipa" "$variant" <<'PY'
import plistlib, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as ipa:
    info = plistlib.loads(ipa.read('Payload/HELMbench.app/Info.plist'))
    if info['CFBundleIdentifier'] != 'test.refainery.helmbench' or info['CFBundleExecutable'] != 'HELMbench':
        sys.exit('Refusing non-benchmark IPA')
    if (info.get('HELMbenchDeep', False) is not (sys.argv[2] == 'deep') or
            info.get('HELMbenchExtras', False) is not (sys.argv[2] in ('extras', 'extras-player')) or
            info.get('HELMbenchPlayers', False) is not (sys.argv[2] == 'extras-player')):
        sys.exit(f'IPA benchmark variant does not match {sys.argv[2]}')
PY

phone() {
  timeout 275 ssh -T -o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=yes kuromame '
    set -e
    [ "$(sysctl -n kern.hostname)" = Kuromame ] && [ "$(sysctl -n hw.machine)" = iPhone5,2 ] || {
      echo "Not kuromame; stopping" >&2; exit 1;
    }
    running() { launchctl list | grep -Fq "UIKitApplication:test.refainery.helmbench["; }
    stop_benchmark() {
      # SDL can consume SIGTERM without exiting. Never let uiopen resume
      # a finished process and leave the previous trace in place.
      if running; then killall HELMbench || :; sleep 2; fi
      if running; then killall -KILL HELMbench || :; sleep 1; fi
      if running; then echo "HELMbench did not exit" >&2; exit 1; fi
    }
  '"$1"
}
mkdir -p build/kuromame
out=$(mktemp -d build/kuromame/"$(date -u +%Y%m%dT%H%M%SZ)"-XXXXXX)
echo "Evidence: $out"
{
  echo "reuse=$reuse variant=$variant host checkout at run time:"
  git rev-parse HEAD
  git status --porcelain
  sha256sum "$ipa"
  phone 'sysctl -n kern.hostname; sysctl -n hw.machine; grep -A1 ProductVersion /System/Library/CoreServices/SystemVersion.plist'
} > "$out/target.txt"
phone '
  dir=$(mktemp -d /tmp/helmbench.XXXXXX)
  trap '\''rm -f "$dir/probe.ipa"; rmdir "$dir"'\'' EXIT
  cat > "$dir/probe.ipa"
  stop_benchmark
  appinst "$dir/probe.ipa"
' < "$ipa"
for ((i=1; i<=runs; ++i)); do
  log=$out/run-$i.log
  phone '
    stop_benchmark
    marker=$(mktemp /tmp/helmbench.XXXXXX)
    trap '\''rm -f "$marker"'\'' EXIT
    if [ "$(activator current-mode)" = lockscreen ]; then
      activator send libactivator.lockscreen.dismiss >&2
    fi
    sleep 2
    if [ "$(activator current-mode)" = lockscreen ]; then echo "Unlock kuromame first" >&2; exit 1; fi
    uiopen refainery-helmbench://run >&2
    sleep 10
    i=0
    # Allow startup, the bounded 220 s sweep, and buffered trace export.
    while [ "$i" -lt 245 ]; do
      for log in /var/mobile/Containers/Data/Application/*/Documents/helm-bench.log; do
        if [ "$log" -nt "$marker" ] && grep -Eq "^perf: (end|error) " "$log"; then
          grep "^perf: " "$log"; exit 0
        fi
      done
      sleep 1; i=$((i+1))
    done
    echo "No fresh completed trace on kuromame" >&2; exit 1
  ' > "$log"
  python3 scripts/rec_benchmark.py --expect-variant "$variant" "$log"
done
python3 scripts/rec_benchmark.py --expect-variant "$variant" --json "$out"/run-*.log > "$out/summary.json"
