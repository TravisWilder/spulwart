#!/usr/bin/env bash
# Installs a firmware through the device's web update and waits until the
# new version is running.
#
#   tools/upload_ota.sh [firmware.bin]     (default: firmware/build/spulwart.bin)
#
# Address and web password are in .env, here or one level above (not in the repository):
#   SPULWART_HOST=spulwart.local          # name or address of the device
#   SPULWART_PASSWORD=...                 # password of the web UI
#
# The password is only passed to curl via standard input (not visible on the
# command line) and is never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
BIN=${1:-$ROOT/firmware/build/spulwart.bin}
ENV_FILE=$ROOT/.env; [ -f "$ENV_FILE" ] || ENV_FILE=$(dirname "$ROOT")/.env   # in the project or one level above
[ -f "$ENV_FILE" ] || { echo ".env is missing" >&2; exit 1; }
[ -f "$BIN" ] || { echo "Firmware not found: $BIN" >&2; exit 1; }

set -a
# shellcheck disable=SC1091
. "$ENV_FILE"
set +a
: "${SPULWART_HOST:?SPULWART_HOST is missing in .env}"
: "${SPULWART_PASSWORD:?SPULWART_PASSWORD is missing in .env}"
BASE="http://$SPULWART_HOST"

mkdir -p "$ROOT/.cache"
JAR=$(mktemp "$ROOT/.cache/ota-cookie.XXXXXX")
chmod 600 "$JAR"
trap 'rm -f "$JAR"' EXIT

want=$(python3 - "$BIN" <<'EOF'
import sys
# Version field of esp_app_desc_t: magic 0xABCD5432, version from byte 16, 32 characters.
d = open(sys.argv[1], 'rb').read()
i = d.find(bytes.fromhex('3254cdab'))
print(d[i + 16:i + 48].split(b'\0')[0].decode() if i >= 0 else '?')
EOF
)
echo "Firmware: $(basename "$BIN"), version $want, $(stat -c %s "$BIN") bytes"

echo "Logging in ..."
python3 -c 'import json, os; print(json.dumps({"password": os.environ["SPULWART_PASSWORD"]}))' |
  curl -sS -f --max-time 15 -c "$JAR" -o /dev/null \
       -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary @- "$BASE/api/login" ||
  { echo "Login failed" >&2; exit 1; }

echo "Uploading ..."
start=$(date +%s)
# OTA_RATE=60K slows it down: with good reception, devices with 0.33.0 to 0.34.2 otherwise restart midway.
# On weak Wi-Fi it is better to abort: below 8 KB/s for 40 s, it would take more than five minutes.
curl -sS -f ${OTA_RATE:+--limit-rate "$OTA_RATE"} --max-time 600 --speed-limit 8000 --speed-time 40 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/octet-stream' \
     --data-binary @"$BIN" "$BASE/api/ota" -o /dev/null -w 'HTTP %{http_code}, %{speed_upload} bytes/s\n' ||
  { [ $? = 22 ] && why="rejected by the device" || why="aborted (too slow or disconnected)"
    echo "Upload $why, the device keeps its version" >&2; exit 1; }
echo "Uploaded in $(( $(date +%s) - start )) s, the device is restarting ..."

sleep 10
for _ in $(seq 1 30); do
  v=$(curl -sS --max-time 3 -b "$JAR" "$BASE/api/status" 2>/dev/null |
      python3 -c 'import json, sys; print(json.load(sys.stdin)["device"]["version"])' 2>/dev/null || true)
  if [ -n "$v" ]; then
    echo "Running: version $v"
    [ "$v" = "$want" ] && exit 0
    echo "Expected $want" >&2
    exit 1
  fi
  sleep 3
done
echo "The device does not come back" >&2
exit 1
