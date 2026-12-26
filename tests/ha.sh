#!/usr/bin/env bash
# Home Assistant on the PC: the real ha.cpp against a made-up broker (tests/ha/ha_test.cpp).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
mkdir -p "$ROOT/.cache/tests/ha"
docker run --rm -i --network none -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
O=.cache/tests/ha
CXX="g++ -std=gnu++23 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I tests/ha/stubs -I tests/ota/stubs -I tests/ui/stubs -I firmware/main -I firmware/components/core/include -isystem firmware/managed_components/bblanchon__arduinojson/src"
pids=() objs=()   # only what is built now gets linked
for f in tests/ha/ha_test.cpp firmware/main/ha.cpp firmware/main/state.cpp firmware/components/core/src/*.cpp; do
  o=$O/$(echo "$f" | tr / _).o
  objs+=("$o")
  $CXX -c "$f" -o "$o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
g++ -fsanitize=address,undefined -o $O/ha_test "${objs[@]}" -lpthread
timeout 60 $O/ha_test
IN
