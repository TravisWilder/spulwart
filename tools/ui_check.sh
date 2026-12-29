#!/usr/bin/env bash
# Runs tools/ui_check.py in the Playwright image against the device from .env (like upload_ota.sh).
# Only the address is passed to the container (not the password: "Web access without
# password" must be enabled). The address is never printed.
#
#   [UI_TABS=Einstellungen,Lager] [UI_DEMO=1] [UI_SPOOL=17] tools/ui_check.sh [webapp/dist/index.html]
#   UI_WATCH=70 tools/ui_check.sh     what an open page shows for 70 s, e.g. while an update is installed
#
# Images in .cache/ui (chmod 600): they show address and network name, do not pass them on.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
ENV_FILE=$ROOT/.env; [ -f "$ENV_FILE" ] || ENV_FILE=$(dirname "$ROOT")/.env   # in the project or one level above
[ -f "$ENV_FILE" ] || { echo ".env is missing" >&2; exit 1; }
[ -d "$ROOT/.cache/pwlib/playwright" ] || { echo "Playwright is missing: see the top of tools/ui_check.py" >&2; exit 1; }

HOST=$(set -a; . "$ENV_FILE"; printf '%s' "${SPULWART_HOST:-}")
[ -n "$HOST" ] || { echo "SPULWART_HOST is missing in .env" >&2; exit 1; }

mkdir -p "$ROOT/.cache/ui"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e PYTHONPATH=/work/.cache/pwlib -e "UI_HOST=$HOST" -e "UI_TABS=${UI_TABS:-}" -e "UI_DEMO=${UI_DEMO:-}" -e "UI_WATCH=${UI_WATCH:-}" -e "UI_SPOOL=${UI_SPOOL:-}" \
  -v "$ROOT":/work -w /work mcr.microsoft.com/playwright/python:v1.66.0-noble \
  sh -c 'python3 tools/ui_check.py "$UI_HOST" .cache/ui "$@"' sh "$@"
chmod 600 "$ROOT"/.cache/ui/*.png 2>/dev/null || true
