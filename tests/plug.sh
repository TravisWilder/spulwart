#!/usr/bin/env bash
# The printer's smart plug: the real plug.cpp with the ESP-IDF HTTP client on the PC, against mock
# Shellys. Without network, in the ESP-IDF container; takes about 15 s after the first build.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$ROOT/.cache/ccache" "$ROOT/.cache/home" "$ROOT/.cache/tests/plug"
box() {
  docker run --rm -i --network none -u "$(id -u):$(id -g)" -e HOME=/cache/home -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache \
    -e IDF_COMPONENT_MANAGER=0 -e PART -v "$ROOT":/work -v "$ROOT/.cache":/cache -w /work/tests/plug --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s
}
box <<'IN'
set -euo pipefail
. /opt/esp/idf/export.sh > /dev/null 2>&1
B=/cache/tests/plug
idf.py --preview -B $B -DSDKCONFIG=$B/sdkconfig -DIDF_TARGET=linux build > $B/build.log 2>&1 || { grep -E "error|Error" $B/build.log | head -20; tail -5 $B/build.log; exit 1; }
IN
# The parts at the same time, each with its own plugs in its own container.
part() {
  PART=$1 box <<'IN'
set -euo pipefail
python3 -I fake_shelly.py > /tmp/server.log 2>&1 &
trap 'kill %1' EXIT
for i in $(seq 50); do grep -q ready /tmp/server.log && break; sleep 0.1; done
timeout 120 /cache/tests/plug/plug_test.elf
IN
}
pids=() rc=0
for p in 1 2 3; do part $p > "$ROOT/.cache/tests/plug/part$p.log" 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
cat "$ROOT"/.cache/tests/plug/part?.log | grep -v ' checks, '
cat "$ROOT"/.cache/tests/plug/part?.log | awk '/ checks, / {c += $1; f += $3; n++} END {print c " checks, " f " failed"; exit n != 3}' || { echo "a part did not finish"; rc=1; }
exit $rc
