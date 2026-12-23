#!/usr/bin/env bash
# Generates supplementary fonts with Latin-1 characters (ä ö ü ß ° …) for LVGL.
# All other characters and the symbols come from LVGL's built-in
# Montserrat fonts through the fallback chain.
# Source: Montserrat (SIL Open Font License, tools/fonts/OFL.txt).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
for size in 14 20 28; do
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e npm_config_cache=/tmp/npm \
    -v "$ROOT":/work -w /work node:22-alpine \
    npx --yes lv_font_conv@1.5.3 \
      --font tools/fonts/Montserrat-Medium.ttf -r 0xA0-0xFF \
      --size "$size" --bpp 4 --format lvgl --no-compress \
      --lv-include lvgl.h --lv-fallback "lv_font_montserrat_$size" \
      -o "firmware/main/fonts/sw_font_$size.c"
done

# Large digits for the weight card: only the characters it shows (instead of LVGL's
# whole Montserrat 48, which needs about 50 times as much flash).
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e npm_config_cache=/tmp/npm \
  -v "$ROOT":/work -w /work node:22-alpine \
  npx --yes lv_font_conv@1.5.3 \
    --font tools/fonts/Montserrat-Medium.ttf -r 0x20,0x2D,0x30-0x39,0x67 \
    --size 48 --bpp 4 --format lvgl --no-compress \
    --lv-include lvgl.h \
    -o "firmware/main/fonts/sw_digits_48.c"
