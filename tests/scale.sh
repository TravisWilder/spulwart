#!/usr/bin/env bash
# Weighing on the PC: the real scale.cpp with a made-up load cell (tests/scale/scale_test.cpp).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker run --rm -i --network none -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s <<'IN'
set -euo pipefail
. tests/host.sh
run_test scale "-std=gnu++23 -w $SAN -I tests/scale/stubs -I tests/ui/stubs -I firmware/main $INC" tests/scale/scale_test.cpp firmware/main/state.cpp
IN
