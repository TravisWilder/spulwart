#!/usr/bin/env bash
# Build and check everything, independent parts in parallel. Logs in .cache/tests/*.log.
#   Web app (build, svelte-check, tests) -> then firmware and browser workflows
#   alongside: core logic, UI, scale, smart plug, Home Assistant, slots, settings and update on the PC (needs an earlier build)
set -uo pipefail
cd "$(dirname "$0")/.."
L=.cache/tests; mkdir -p $L
PW=mcr.microsoft.com/playwright/python:v1.66.0-noble

step() {   # name, command...
  local n=$1 t=$SECONDS; shift
  if "$@" > "$L/$n.log" 2>&1; then echo "ok      $n ($((SECONDS - t)) s)"
  else echo "FAILED  $n ($((SECONDS - t)) s), see $L/$n.log"; tail -15 "$L/$n.log" | cut -c1-300; return 1; fi
}
flow() {
  docker run --rm --network none -u "$(id -u):$(id -g)" -e HOME=/tmp -e PYTHONPATH=/work/.cache/pwlib \
    -v "$PWD":/work -w /work $PW python3 tools/ui_flow.py
}
firmware() {
  docker/run.sh fw || return 1
  ! grep -E "(^|[^a-z])(warning|error):" "$L/firmware.log"   # no compiler warnings
}

licenses() { docker/run.sh licenses --check && docker/run.sh licenses --selftest; }

# Services may open connections right at startup: the TCP/IP part must come before them,
# the smart plug (queries immediately) only after the network.
start_order() {
  awk '/esp_netif_init\(\)/ {n = NR} /net::start\(\)/ {w = NR} /plug::start\(\)/ {p = NR}
       /::start\(/ && !/diag::|weblog::|safemode::|heap_mark/ && !s {s = NR}   # these open no connection
       END {print "netif " n ", first service " s ", net " w ", plug " p; exit !(n && s && w && p && n < s && w < p)}' firmware/main/main.cpp
}

pids=()
step start_order start_order & pids+=($!)
step core tests/run.sh & pids+=($!)
step display tests/ui.sh & pids+=($!)
step plug tests/plug.sh & pids+=($!)
step ha tests/ha.sh & pids+=($!)
step labels tests/labels.sh & pids+=($!)
step slots tests/slots.sh & pids+=($!)
step scale tests/scale.sh & pids+=($!)
step settings tests/settings.sh & pids+=($!)
step ota tests/ota.sh & pids+=($!)
step release bash -c 'python3 tools/release.py selftest && python3 tools/public_export.py --selftest' & pids+=($!)
if step web docker/run.sh weball; then
  { step firmware firmware && step licenses licenses; } & pids+=($!)   # the list follows the linker
  step flows flow & pids+=($!)
else
  rc=1
fi
for p in "${pids[@]}"; do wait "$p" || rc=1; done
grep -h ' checks, ' $L/core.log $L/display.log $L/scale.log $L/plug.log $L/ha.log $L/labels.log $L/slots.log $L/settings.log $L/ota.log
grep -E '^# (pass|fail) ' $L/web.log | paste -sd' '
exit "${rc:-0}"
