#!/usr/bin/env bash
# Run against NOC's real HTTPS routes with no production upstreams or secrets.
set -euo pipefail
cd "$(dirname "$0")/.."
port=${HELM_FIXTURE_PORT:-18444}
origin="https://127.0.0.1:$port"
work=$(mktemp -d)
server=
stop() {
  if [[ -n $server ]]; then kill "$server"; wait "$server"; server=; fi
}
cleanup() { stop; rm -rf -- "$work"; }
trap cleanup EXIT
umask 077
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=Helm-test \
  -addext 'subjectAltName=IP:127.0.0.1' -keyout "$work/key.pem" \
  -out "$work/cert.pem" > "$work/cert.log" 2>&1
{ printf rfn_; openssl rand -hex 32; } > "$work/pat"
start() {
  : > "$work/server.log"
  HELM_FIXTURE_SLOW_ACK=1 node scripts/noc_fixture.mjs "${HELM_NOC_REPO:-../refAInery-noc}" \
    "$work/key.pem" "$work/cert.pem" "$port" < "$work/pat" > "$work/server.log" 2>&1 &
  server=$!
  for _ in {1..50}; do
    if grep -q '^Fixture ready' "$work/server.log"; then return; fi
    if ! kill -0 "$server" 2>/dev/null; then server=; break; fi
    sleep .1
  done
  printf '%s\n' 'Isolated NOC fixture did not start' >&2
  exit 1
}
probe() { build/noc-probe "$origin" "$work/cert.pem" < "$work/pat"; }
sync() { build/noc-sync-test "$origin" "$work/cert.pem" "$work/client.sqlite" "$1" < "$work/pat"; }
start
if [[ ${HELM_FIXTURE_AUTO_PACKS:-0} == 1 ]]; then
  build/noc-sync-test "$origin" "$work/cert.pem" "$work/images.sqlite" image-packs < "$work/pat"
  cp "$work/cert.pem" "$work/fixture-ca.pem"
  { printf '%s\n' "$origin"; tr -d '\r\n' < "$work/pat"; printf '\n'; } > "$work/noc.profile"
  build/noc-worker-test "$work/"
  exit
fi
probe
grep -q '^Fixture reused status connection$' "$work/server.log"
[[ $(printf 'rfn_%064d\n' 0 | build/noc-probe "$origin" "$work/cert.pem" || :) == 'transport=1 status=401' ]]
[[ $(build/noc-probe "https://localhost:$port" "$work/cert.pem" < "$work/pat" || :) == 'transport=0 status=0' ]]
build/noc-sync-test "$origin" "$work/cert.pem" "$work/links.sqlite" links < "$work/pat"
sync online
cp "$work/cert.pem" "$work/fixture-ca.pem"
{ printf '%s\n' "$origin"; tr -d '\r\n' < "$work/pat"; printf '\n'; } > "$work/noc.profile"
build/noc-worker-test "$work/"
sync packs
kill -HUP "$server"
sync resume
sync send
sleep 2
sync reconcile
[[ $(grep -c '^Fixture MESS effect$' "$work/server.log") == 1 ]]
sync floor-write
sync floor-compose
[[ $(grep -c '^Fixture prompt effect$' "$work/server.log") == 1 ]]
# --- send-status slice: a failed send stays failed across a retry lookup,
# and the retry never produces a second dispatch (reject count stays 1).
sync fail
sleep 2
before=$(grep -c '^Fixture status lookup' "$work/server.log" || true)
sync failretry
after=$(grep -c '^Fixture status lookup' "$work/server.log" || true)
[[ $after -gt $before ]]
[[ $(grep -c '^Fixture MESS reject$' "$work/server.log") == 1 ]]
# --- end send-status slice ---
stop
sync offline
start
sync reset
