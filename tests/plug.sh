#!/usr/bin/env bash
# The printer's smart plug: the real plug.cpp with the ESP-IDF HTTP client on the PC, against mock
# Shellys. Without network, in the ESP-IDF container; takes about 30 s after the first build.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
mkdir -p "$ROOT/.cache/ccache" "$ROOT/.cache/home" "$ROOT/.cache/tests/plug"
docker run --rm -i --network none -u "$(id -u):$(id -g)" -e HOME=/cache/home -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache \
  -e IDF_COMPONENT_MANAGER=0 -v "$ROOT":/work -v "$ROOT/.cache":/cache -w /work/tests/plug --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
. /opt/esp/idf/export.sh > /dev/null 2>&1
B=/cache/tests/plug
idf.py --preview -B $B -DSDKCONFIG=$B/sdkconfig -DIDF_TARGET=linux build > $B/build.log 2>&1 || { grep -E "error|Error" $B/build.log | head -20; tail -5 $B/build.log; exit 1; }
python3 -I fake_shelly.py > $B/server.log 2>&1 &
trap 'kill %1' EXIT
for i in $(seq 50); do grep -q ready $B/server.log && break; sleep 0.1; done
timeout 120 $B/plug_test.elf
IN
