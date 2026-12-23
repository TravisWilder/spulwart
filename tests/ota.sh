#!/usr/bin/env bash
# Writing an update on the PC: the real ota.cpp with a made-up flash (tests/ota/ota_test.cpp).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
mkdir -p "$ROOT/.cache/tests/ota"
docker run --rm -i --network none -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
g++ -std=gnu++23 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I tests/ota/stubs -I tests/scale/stubs -I tests/ui/stubs \
  -I firmware/main -I firmware/components/core/include -o .cache/tests/ota/ota_test tests/ota/ota_test.cpp -lpthread
timeout 60 .cache/tests/ota/ota_test
IN
