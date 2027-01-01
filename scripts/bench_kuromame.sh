#!/usr/bin/env bash
# Physical benchmark only. Never take a destination from an argument or env.
set -euo pipefail
cd "$(dirname "$0")/.."
variant=standard
build_env=(-e HELM_BENCHMARK=rec)
ipa=build/ios-bench/HELMbench.ipa
if [[ ${HELM_BENCH_DEEP:-} == 1 && ${HELM_BENCH_EXTRAS:-} == 1 ]]; then
  echo 'Select only one HELMbench variant' >&2; exit 2
elif [[ ${HELM_BENCH_ARTWORK:-} == 1 || ${HELM_BENCH_HEAVY:-} == 1 || ${HELM_BENCH_PREPARED:-} == 1 ]]; then
  [[ ${HELM_BENCH_LARGE:-} != 1 && ${HELM_BENCH_DEEP:-} != 1 && ${HELM_BENCH_EXTRAS:-} != 1 && ${HELM_BENCH_REPLAY:-} != 1 ]] || exit 2
  if [[ ${HELM_BENCH_PREPARED:-} == 1 ]]; then
    [[ ${HELM_BENCH_ARTWORK:-} != 1 && ${HELM_BENCH_HEAVY:-} != 1 ]] || exit 2
    variant=prepared
    build_env+=(-e HELM_BENCH_PREPARED=1)
  elif [[ ${HELM_BENCH_HEAVY:-} == 1 ]]; then
    [[ ${HELM_BENCH_ARTWORK:-} != 1 ]] || exit 2
    variant=heavy
    build_env+=(-e HELM_BENCH_HEAVY=1)
  else
    variant=artwork
    build_env+=(-e HELM_BENCH_ARTWORK=1)
  fi
  ipa=build/ios-bench-$variant/HELMbench.ipa
elif [[ ${HELM_BENCH_LARGE:-} == 1 ]]; then
  [[ ${HELM_BENCH_DEEP:-} != 1 && ${HELM_BENCH_EXTRAS:-} != 1 && ${HELM_BENCH_REPLAY:-} != 1 ]] || exit 2
  variant=large
  build_env+=(-e HELM_BENCH_LARGE=1)
  ipa=build/ios-bench-large/HELMbench.ipa
elif [[ ${HELM_BENCH_REPLAY:-} == 1 ]]; then
  [[ ${HELM_BENCH_DEEP:-} != 1 && ${HELM_BENCH_EXTRAS:-} != 1 ]] || exit 2
  variant=replay
  build_env+=(-e HELM_BENCH_REPLAY=1)
  ipa=build/ios-bench-replay/HELMbench.ipa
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
  build_env+=(-e HELM_BENCH_PLAYERS=1)
  ipa=build/ios-bench-extras-player/HELMbench.ipa
fi
validate=(python3 -B scripts/rec_benchmark.py --expect-variant "$variant" --expect-current)
reuse=no
if [[ ${1:-} == --reuse ]]; then reuse=yes; shift; fi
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
    if (info.get('HELMbenchReplay', False) is not (sys.argv[2] == 'replay') or
            info.get('HELMbenchPrepared', False) is not (sys.argv[2] == 'prepared') or
            info.get('HELMbenchHeavy', False) is not (sys.argv[2] in ('heavy', 'prepared')) or
            info.get('HELMbenchArtwork', False) is not (sys.argv[2] in ('artwork', 'heavy', 'prepared')) or
            info.get('HELMbenchLarge', False) is not (sys.argv[2] in ('large', 'artwork', 'heavy', 'prepared')) or
            info.get('HELMbenchDeep', False) is not (sys.argv[2] in ('deep', 'replay', 'large', 'artwork', 'heavy', 'prepared')) or
            info.get('HELMbenchExtras', False) is not (sys.argv[2] in ('extras', 'extras-player')) or
            info.get('HELMbenchPlayers', False) is not (sys.argv[2] == 'extras-player')):
        sys.exit(f'IPA benchmark variant does not match {sys.argv[2]}')
PY

# The heavy database and its WAL are written before the app starts timing.
# Leave room for the poll commands and shutdown in the outer SSH timeout.
phone_timeout=275
if [[ $variant == heavy || $variant == prepared ]]; then phone_timeout=460; fi
phone() {
  timeout "$phone_timeout" ssh -T -o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=yes kuromame '
    set -e
    [ "$(sysctl -n kern.hostname)" = Kuromame ] && [ "$(sysctl -n hw.machine)" = iPhone5,2 ] || {
      echo "Not kuromame; stopping" >&2; exit 1;
    }
    bench_pid() {
      # Kuromame has launchctl but no awk. Do not confuse a failed listing
      # with an idle job, or an inactive job (PID dash) with a process.
      jobs=$(launchctl list) || { echo "Cannot list Kuromame jobs" >&2; return 1; }
      found=
      while read -r job_pid job_status job_label; do
        case "$job_label" in UIKitApplication:test.refainery.helmbench\[*\]) ;; *) continue;; esac
        case "$job_pid" in ""|*[!0-9]*) continue;; esac
        if [ "$job_pid" -le 1 ] || [ -n "$found" ]; then
          echo "Ambiguous HELMbench job listing" >&2; return 1
        fi
        found=$job_pid
      done <<EOF
$jobs
EOF
      printf "%s" "$found"
    }
    stop_benchmark() {
      # SDL can consume SIGTERM. Only signal the PID of the exact app job.
      stop_pid=$(bench_pid) || return 1
      if [ -z "$stop_pid" ]; then return 0; fi
      kill -TERM "$stop_pid" || :
      sleep 2
      stop_pid=$(bench_pid) || return 1
      if [ -z "$stop_pid" ]; then return 0; fi
      kill -KILL "$stop_pid" || :
      sleep 1
      stop_pid=$(bench_pid) || return 1
      if [ -n "$stop_pid" ]; then echo "HELMbench did not exit" >&2; return 1; fi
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
# A second, host-side cleanup covers interrupted SSH as well as normal completion.
finish() {
  rc=$?
  trap - EXIT
  if ! phone 'stop_benchmark; echo "HELMbench not running"' > "$out/shutdown.txt"; then rc=1; fi
  exit "$rc"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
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
    trap '\''rc=$?; trap - EXIT; stop_benchmark || rc=1; rm -f "$marker" || rc=1; exit "$rc"'\'' EXIT
    variant='"$variant"'
    if [ "$(activator current-mode)" = lockscreen ]; then
      activator send libactivator.lockscreen.dismiss >&2
    fi
    sleep 2
    if [ "$(activator current-mode)" = lockscreen ]; then echo "Unlock kuromame first" >&2; exit 1; fi
    uiopen refainery-helmbench://run >&2
    sleep 10
    i=0
    # Allow startup, the bounded 220 s sweep, and buffered trace export.
    polls=245
    if [ "$variant" = heavy ] || [ "$variant" = prepared ]; then polls=380; fi
    while [ "$i" -lt "$polls" ]; do
      fresh=
      for log in /var/mobile/Containers/Data/Application/*/Documents/test.refainery.helmbench.trace; do
        if [ "$log" -nt "$marker" ]; then
          [ -z "$fresh" ] || { echo "Multiple fresh HELMbench traces" >&2; exit 1; }
          fresh=$log
        fi
      done
      pid=$(bench_pid) || exit 1
      if [ -n "$fresh" ]; then
        if [ -z "$pid" ] || grep -Eq "^perf: (end|error) " "$fresh"; then
          grep -E "^(perf: |bench: |stationary: |boot: store-open)" "$fresh" || :
          data=${fresh%/Documents/*}
          db=$(grep "^bench: fresh-db " "$fresh" || :)
          db=${db#bench: fresh-db }; db=${db#/private}
          case "$db" in
            "$data"/Library/*/helmbench-"$variant".sqlite) ;;
            *) echo "Missing or mismatched HELMbench fixture path" >&2; exit 1;;
          esac
          [ -n "$pid" ] && grep -Fxq "bench: pid $pid" "$fresh"
          exit $?
        fi
      fi
      [ -n "$pid" ] || { echo "HELMbench did not stay running" >&2; exit 1; }
      sleep 1; i=$((i+1))
    done
    if [ -n "$fresh" ]; then grep -E "^(perf: |bench: |stationary: |boot: store-open)" "$fresh" || :; fi
    echo "No fresh completed trace on kuromame" >&2; exit 1
  ' > "$log"
  "${validate[@]}" "$log"
done
# Only publish a summary after all launches pass the matched-journey check.
"${validate[@]}" --json "$out"/run-*.log > "$out/summary.json.tmp" || {
  rc=$?
  rm -f "$out/summary.json.tmp"
  exit "$rc"
}
mv "$out/summary.json.tmp" "$out/summary.json"
