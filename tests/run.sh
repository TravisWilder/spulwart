#!/usr/bin/env bash
# Tests of the core logic on the PC, with AddressSanitizer and UndefinedBehaviorSanitizer (tests/core/*.cpp).
#   tests/run.sh [test_name...]   all tests, or only these
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
docker run --rm -i --network none -u "$(id -u):$(id -g)" -e LABEL_CASES -v "$ROOT":/work -w /work --entrypoint bash "${IMAGE:-espressif/idf:v6.1.1}" -s -- "$@" <<'IN'
set -euo pipefail
. tests/host.sh
core
compile .cache/tests/core/obj "$STRICT" tests/core/*.cpp
g++ -fsanitize=address,undefined -o .cache/tests/test_core "${OBJS[@]}" "${CORE[@]}"
.cache/tests/test_core "$@"
IN
