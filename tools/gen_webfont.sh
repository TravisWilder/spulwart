#!/usr/bin/env bash
# Generates the font of the web app for systems without Apple's (firmware/main/web/inter.woff2):
# Inter, reduced to the characters of European languages, the symbols of the web app and the weights 400 to 700.
# On Apple devices the web app keeps the system font and never loads this file.
# Source: Inter 4.1 (SIL Open Font License, tools/fonts/Inter-OFL.txt), file InterVariable.ttf of
# https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
#
#   tools/gen_webfont.sh <InterVariable.ttf>
#
# Needs Python with fonttools and brotli:
#   python3 -m venv .cache/fontvenv && .cache/fontvenv/bin/pip install fonttools==4.60.1 brotli==1.2.1
set -euo pipefail

SOURCE=$(realpath "${1:?path of InterVariable.ttf missing}")
cd "$(dirname "$0")/.."
PY=${PY:-.cache/fontvenv/bin/python}
SHA=$(sha256sum "$SOURCE" | cut -d' ' -f1)
[ "$SHA" = 4989b125924991b90d05b2d16e0e388c48f7d5bb8b30539bbf9c755278d0ccaf ] || { echo "not InterVariable.ttf of Inter 4.1" >&2; exit 1; }
TMP=$(mktemp -d .cache/webfont.XXXXXX)
trap 'rm -rf "$TMP"' EXIT

"$PY" -I -m fontTools.varLib.instancer "$SOURCE" opsz=14 wght=400:700 --no-recalc-timestamp -q -o "$TMP/inter.ttf"
# No contextual alternates (calt): they turn "->" into an arrow, also in names and notes.
"$PY" -I -m fontTools.subset "$TMP/inter.ttf" \
  --unicodes='U+0020-007E,U+00A0-017F,U+0218-021B,U+1E9E,U+2010-2015,U+2018-201E,U+2020-2022,U+2026,U+202F,U+2030,U+2032,U+2033,U+2039,U+203A,U+20AC,U+2122,U+2190-2193,U+2196-2199,U+2212,U+2248,U+2260,U+2264,U+2265,U+25B2,U+25BC,U+26A0,U+2713' \
  --layout-features='kern,mark,mkmk,ccmp,locl,tnum' --flavor=woff2 --output-file=firmware/main/web/inter.woff2
ls -l firmware/main/web/inter.woff2
