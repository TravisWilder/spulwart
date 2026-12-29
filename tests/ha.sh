#!/usr/bin/env bash
# Home Assistant on the PC: the real ha.cpp against a made-up broker (tests/ha/ha_test.cpp).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker run --rm -i --network none -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s <<'IN'
set -euo pipefail
. tests/host.sh
run_test ha "-std=gnu++23 -w $SAN -I tests/ha/stubs -I tests/ota/stubs -I tests/ui/stubs -I firmware/main $INC" tests/ha/ha_test.cpp firmware/main/ha.cpp firmware/main/state.cpp
IN
