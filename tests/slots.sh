#!/usr/bin/env bash
# Spools in the slots on the PC: the real ams.cpp, care.cpp, slotset.cpp and staging.cpp, and what history.cpp writes
# about them into files (tests/slots/slots_test.cpp). /data is a folder in the memory of the container.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker run --rm -i --network none --tmpfs /data:mode=1777 -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s <<'IN'
set -euo pipefail
. tests/host.sh
run_test slots "-std=gnu++23 -w $SAN -I tests/slots/stubs -I tests/ui/stubs -I firmware/main $INC" tests/slots/slots_test.cpp firmware/main/history.cpp firmware/main/staging.cpp firmware/main/state.cpp
IN
