#!/usr/bin/env bash
# Writing an update on the PC: the real ota.cpp with a made-up flash (tests/ota/ota_test.cpp).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker run --rm -i --network none -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s <<'IN'
set -euo pipefail
. tests/host.sh
run_test ota "-std=gnu++23 -w $SAN -I tests/ota/stubs -I tests/scale/stubs -I tests/ui/stubs -I firmware/main $INC" tests/ota/ota_test.cpp
IN
