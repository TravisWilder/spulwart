#!/usr/bin/env bash
# Deleting the setup: the real settings.cpp with ESP-IDF's settings store on the PC. Without network, in the ESP-IDF container.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
mkdir -p "$ROOT/.cache/ccache" "$ROOT/.cache/home" "$ROOT/.cache/tests/settings"
docker run --rm -i --network none -u "$(id -u):$(id -g)" -e HOME=/cache/home -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache \
  -e IDF_COMPONENT_MANAGER=0 -v "$ROOT":/work -v "$ROOT/.cache":/cache -w /work/tests/settings --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
. /opt/esp/idf/export.sh > /dev/null 2>&1
B=/cache/tests/settings
idf.py --preview -B $B -DSDKCONFIG=$B/sdkconfig -DIDF_TARGET=linux build > $B/build.log 2>&1 || { grep -E "error|Error" $B/build.log | head -20; tail -5 $B/build.log; exit 1; }
cd $B && timeout 60 ./settings_test.elf
IN
