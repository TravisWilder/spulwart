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
. tests/host.sh
L=firmware/managed_components/lvgl__lvgl
O=.cache/ui-host/obj
INC_UI="-I tests/ui/stubs -I firmware/build/config -I firmware/config -I $L -I $L/src -I $L/include"
DEF="-DLV_CONF_KCONFIG_EXTERNAL_INCLUDE=\"lv_host_conf.h\" -DCONFIG_LV_CONF_SKIP=1 -DESP_PLATFORM_HOST"
# Rebuild LVGL only if its source or the settings have changed.
key=$(cat firmware/build/config/sdkconfig.h tests/ui/stubs/lv_host_conf.h firmware/dependencies.lock | sha256sum)
if [ ! -f $O/lvgl.a ] || [ "$(cat $O/key 2>/dev/null)" != "$key" ]; then
  rm -rf $O/lv && mkdir -p $O/lv
  export INC_UI DEF O
  find $L/src -name '*.c' | xargs -P "$(nproc)" -I{} sh -c 'gcc -O1 -w -DLV_KCONFIG_PRESENT $DEF $INC_UI -c "$1" -o "$O/lv/$(echo "$1" | tr / _).o"' _ {}
  rm -f $O/lvgl.a && ar rcs $O/lvgl.a $O/lv/*.o
  echo "$key" > $O/key
fi
core
UI="-w -DLV_KCONFIG_PRESENT $DEF $INC_UI"
compile $O/fonts "-O1 $UI" firmware/main/fonts/*.c; FONTS=("${OBJS[@]}")
compile $O/main "-std=gnu++23 -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment $UI -I firmware/main -I firmware/components/board/include $INC" \
  firmware/main/{slotset,cali,staging,state,i18n}.cpp tests/ui/ui_test.cpp
g++ -fsanitize=address,undefined -o $O/ui_test "${OBJS[@]}" "${CORE[@]}" "${FONTS[@]}" $O/lvgl.a -lm -lpthread
$O/ui_test .cache/ui-host
IN

python3 -I "$ROOT/tools/rgb565_png.py" "$ROOT/.cache/ui-host"
rm -f "$ROOT"/.cache/ui-host/*.565
exit $rc
