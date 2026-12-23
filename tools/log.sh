#!/usr/bin/env bash
# Reads the device's console log (/api/log) for troubleshooting, with one sign-in.
#
#   tools/log.sh                 everything the device still has
#   tools/log.sh 1234            from line 1234 on (the last line of the output names where to go on)
#   tools/log.sh 0 'usage|prn'   only lines matching the expression (grep -E)
#
# Addresses (IP, MAC), serial numbers and network names are masked before anything is printed.
# Address and password come from .env as in api.sh; the password is only passed to curl via
# standard input and is never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
SINCE=${1:-0}
FILTER=${2:-}
case "$SINCE" in ''|*[!0-9]*) echo "line number expected" >&2; exit 2 ;; esac
ENV_FILE=$ROOT/.env; [ -f "$ENV_FILE" ] || ENV_FILE=$(dirname "$ROOT")/.env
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

BASE=$BASE JAR=$JAR SINCE=$SINCE FILTER=$FILTER python3 -I "$HERE/log_mask.py"
