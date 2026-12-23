#!/usr/bin/env bash
# Tests for the core logic on the PC (in the ESP-IDF container, whose host g++ is sufficient),
# with AddressSanitizer and UndefinedBehaviorSanitizer. -Wno-maybe-uninitialized: false positive
# in ArduinoJson templates that get inlined with the sanitizers.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
AJ=firmware/managed_components/bblanchon__arduinojson/src
[ -d "$ROOT/$AJ" ] || { echo "ArduinoJson is missing: run docker/run.sh build first" >&2; exit 1; }

# Each source on its own and only rebuilt on changes (including its headers), all cores in parallel.
docker run --rm -i -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work -e AJ="$AJ" --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
export O=.cache/tests/obj
export CXX="g++ -std=gnu++20 -O1 -g -Wall -Wextra -Werror -Wno-maybe-uninitialized -fsanitize=address,undefined -fno-sanitize-recover=all -I firmware/components/core/include -isystem $AJ"
mkdir -p $O
key=$( (echo "$CXX $(g++ -dumpfullversion)"; cat firmware/dependencies.lock) | sha256sum)
[ "$(cat $O/key 2>/dev/null || true)" = "$key" ] || { rm -f $O/*.o $O/*.d; echo "$key" > $O/key; }
one() {
  o=$O/$(basename "$1").o
  if [ -f "$o" ] && [ -f "$o.d" ]; then
    new=0
    for d in "$1" $(sed -e 's/^[^:]*://' -e 's/\\$//' "$o.d"); do [ -e "$d" ] && [ ! "$d" -nt "$o" ] || { new=1; break; }; done
    [ $new = 1 ] || return 0
  fi
  $CXX -MMD -MF "$o.d" -c "$1" -o "$o"
}
export -f one
srcs=(tests/core/test_core.cpp firmware/components/core/src/*.cpp)
printf '%s\n' "${srcs[@]}" | xargs -P "$(nproc)" -I{} bash -c 'one "$1"' _ {}
objs=(); for f in "${srcs[@]}"; do objs+=("$O/$(basename "$f").o"); done
g++ -fsanitize=address,undefined -o .cache/tests/test_core "${objs[@]}"
.cache/tests/test_core
IN
