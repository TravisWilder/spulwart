#!/usr/bin/env bash
# Queries the device's API (GET only), e.g. for troubleshooting.
#
#   tools/api.sh /api/ams
#   tools/api.sh restart     restart the device (the only exception to "GET only")
#   tools/api.sh watch 50    for 50 s, show the header state (/api/live) every second
#                            with its response time, using a single sign-in
#   tools/api.sh drying 600  for 600 s, read drying state and printer replies every 3 s
#                            and show every change; ends after start and end were seen
#
# Address and password come from .env as in upload_ota.sh; the password
# is only passed to curl via standard input and is never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
PATH_ARG=${1:?path missing, e.g. /api/ams}
case "$PATH_ARG" in /api/*|/licenses|restart|watch|drying) ;; *) echo "only /api/... and /licenses are allowed" >&2; exit 2 ;; esac
ENV_FILE=$ROOT/.env; [ -f "$ENV_FILE" ] || ENV_FILE=$(dirname "$ROOT")/.env   # in the project or one level above
[ -f "$ENV_FILE" ] || { echo ".env is missing" >&2; exit 1; }

set -a
# shellcheck disable=SC1091
. "$ENV_FILE"
set +a
: "${SPULWART_HOST:?SPULWART_HOST is missing in .env}"
: "${SPULWART_PASSWORD:?SPULWART_PASSWORD is missing in .env}"
BASE="http://$SPULWART_HOST"

mkdir -p "$ROOT/.cache"
JAR=$(mktemp "$ROOT/.cache/api-cookie.XXXXXX")
chmod 600 "$JAR"
trap 'rm -f "$JAR"' EXIT

python3 -c 'import json, os; print(json.dumps({"password": os.environ["SPULWART_PASSWORD"]}))' |
  curl -sS -f --max-time 15 -c "$JAR" -o /dev/null \
       -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary @- "$BASE/api/login" ||
  { echo "Login failed" >&2; exit 1; }

if [ "$PATH_ARG" = restart ]; then
  curl -sS -f --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data '{}' "$BASE/api/reboot"; echo
  exit
fi
if [ "$PATH_ARG" = watch ]; then
  end=$((SECONDS + ${2:-50}))
  while [ $SECONDS -lt $end ]; do
    out=$(curl -sS --max-time 3 -b "$JAR" -w '\n%{http_code} %{time_total}' "$BASE/api/live" 2>/dev/null || true)
    printf '%s ' "$(date +%T)"
    printf '%s' "$out" | python3 -c '
import json, sys
lines = sys.stdin.read().rsplit("\n", 1)
try:
    d = json.loads(lines[0]); u = d.get("update") or {}
    print(lines[1], d["version"], "uptime", d["uptime_s"], u.get("phase", "-"), u.get("percent", ""), u.get("error", ""))
except (ValueError, KeyError, IndexError):
    print("no answer", lines[-1][:20])'
    sleep 1
  done
  exit
fi
if [ "$PATH_ARG" = drying ]; then
  end=$((SECONDS + ${2:-600})); last=; began=
  while [ $SECONDS -lt $end ]; do
    now=$(curl -sS --max-time 5 -b "$JAR" "$BASE/api/status" 2>/dev/null | python3 -c '
import json, sys
try:
    p = json.load(sys.stdin)["printer"]
except (ValueError, KeyError):
    sys.exit()
row = ["%s %s answer %s: %s %s" % (p["link"], p.get("job_state"), p.get("cmd_seq", 0), p.get("last_cmd", "-"), p.get("last_cmd_result", ""))]
for u in p["units"]:
    d = u.get("dry") or {}
    row.append("%s: %s" % (u["id"], "drying %s min, %s C, %s h, reasons %s" % (d["left_min"], d.get("set_temp"), d.get("set_hours"), d.get("reasons", 0))
               if d.get("left_min") else "off, reasons %s" % d.get("reasons", 0)))
print(" | ".join(row))' || true)
    if [ -n "$now" ] && [ "$now" != "$last" ]; then echo "$(date +%T) $now"; last=$now; fi
    case $now in *drying*) began=1 ;; ?*) [ -z "$began" ] || exit 0 ;; esac
    sleep 3
  done
  exit
fi
curl -sS --max-time 15 -b "$JAR" -w '\nHTTP %{http_code}\n' "$BASE$PATH_ARG"
