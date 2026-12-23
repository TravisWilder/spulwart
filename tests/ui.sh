#!/usr/bin/env bash
# Touch UI on the PC: builds the real ui.cpp against LVGL (tests/ui/ui_test.cpp),
# plays through user interactions and stores screenshots as PNG in .cache/ui-host.
# Needs a previous docker/run.sh build (components and sdkconfig.h).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
[ -f "$ROOT/firmware/build/config/sdkconfig.h" ] || { echo "run docker/run.sh build first" >&2; exit 1; }
mkdir -p "$ROOT/.cache/ui-host/obj"
rm -f "$ROOT"/.cache/ui-host/*.565 "$ROOT"/.cache/ui-host/*.png

docker run --rm -i -u "$(id -u):$(id -g)" -v "$ROOT":/work -w /work --entrypoint bash "$IMAGE" -s <<'IN' && rc=0 || rc=$?
set -euo pipefail
L=firmware/managed_components/lvgl__lvgl
O=.cache/ui-host/obj
INC="-I tests/ui/stubs -I firmware/build/config -I firmware/config -I $L -I $L/src -I $L/include"
DEF="-DLV_CONF_KCONFIG_EXTERNAL_INCLUDE=\"lv_host_conf.h\" -DCONFIG_LV_CONF_SKIP=1 -DESP_PLATFORM_HOST"
# Rebuild LVGL only if its source or the settings have changed.
key=$(cat firmware/build/config/sdkconfig.h tests/ui/stubs/lv_host_conf.h firmware/dependencies.lock | sha256sum)
if [ ! -f $O/lvgl.a ] || [ "$(cat $O/key 2>/dev/null)" != "$key" ]; then
  rm -rf $O/lv && mkdir -p $O/lv
  export INC DEF O
  find $L/src -name '*.c' | xargs -P "$(nproc)" -I{} sh -c 'gcc -O1 -w -DLV_KCONFIG_PRESENT $DEF $INC -c "$1" -o "$O/lv/$(echo "$1" | tr / _).o"' _ {}
  rm -f $O/lvgl.a && ar rcs $O/lvgl.a $O/lv/*.o
  echo "$key" > $O/key
fi
CXX="g++ -std=gnu++23 -O1 -g -w -fsanitize=address,undefined -fno-sanitize=alignment -DLV_KCONFIG_PRESENT $DEF $INC -I firmware/main -I firmware/components/board/include -I firmware/components/core/include -isystem firmware/managed_components/bblanchon__arduinojson/src"
rm -f $O/*.cpp.o
for f in firmware/main/fonts/*.c; do gcc -O1 -w -DLV_KCONFIG_PRESENT $DEF $INC -c "$f" -o "$O/$(basename "$f").o" & done
for f in tests/ui/ui_test.cpp firmware/main/slotset.cpp firmware/main/cali.cpp firmware/main/staging.cpp firmware/main/state.cpp firmware/main/i18n.cpp firmware/components/core/src/*.cpp; do
  # Path in the name: main/ and core/ have files with the same name
  $CXX -c "$f" -o "$O/$(echo "$f" | tr / _).o" & pids="${pids:-} $!"
done
for p in $pids; do wait "$p"; done
wait
g++ -fsanitize=address,undefined -o $O/ui_test $O/*.cpp.o $O/*.c.o $O/lvgl.a -lm -lpthread
$O/ui_test .cache/ui-host
IN

python3 -I "$ROOT/tools/rgb565_png.py" "$ROOT/.cache/ui-host"
rm -f "$ROOT"/.cache/ui-host/*.565
exit $rc
