#!/usr/bin/env bash
# Queries the device's API (GET only), e.g. for troubleshooting.
#
#   tools/api.sh /api/ams
#   tools/api.sh restart     restart the device (with the next one the only exception to "GET only")
#   tools/api.sh printer-on | printer-off   switch the smart plug of the first printer; only when the owner
#                            asks for it. The device refuses to switch off while printing, drying or hot
#   tools/api.sh spool-profile GFL99 'Generic PLA' 9 11   give these spools this filament profile and its name;
#                            changes the inventory (and the slot, if a spool is in one): only when the owner asks
#   tools/api.sh dry-plan 10 switch the drying schedule on, from 10 points above the target ("off": switch it off);
#                            days and hours stay as they are: only when the owner asks
#   tools/api.sh dry-stop 1 2  end the drying of these AMS (0 = AMS-A, 1 = AMS-B, 128 = AMS HT-A): only when the owner asks
#   tools/api.sh watch 50    for 50 s, show the header state (/api/live) every second
#                            with its response time, using a single sign-in
#   tools/api.sh drying 600  for 600 s, read drying state and printer replies every 3 s
#                            and show every change; ends after start and end were seen
#   tools/api.sh phases 14400 60   for hours: look every 60 s and print a line only when something
#                            changes: job, phase, humidity and drying per AMS (id:phase, humidity,
#                            temperature, remaining minutes at that moment), plugs;
#                            with "once" as a third value it ends after the first change
#   tools/api.sh job 7200 10 follow a print: look every 10 s and print a line only when something changes:
#                            state, printer messages, last command, active slot, spools it is booked to;
#                            ends after the print
#   tools/api.sh load 30     for 30 s, three browsers' worth of requests at once, then /api/diag: how
#                            much CPU time, memory and stack is left under load (tools/diag_view.py)
#   tools/api.sh export      how long the encrypted export of the settings takes; with a throw-away
#                            password, the file is not kept
#   tools/api.sh open /api/log   without signing in: only the HTTP status and the size, to see
#                            what the device gives away without a password
#
# Address and password come from .env as in upload_ota.sh; the password
# is only passed to curl via standard input and is never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
PATH_ARG=${1:?path missing, e.g. /api/ams}
case "$PATH_ARG" in /api/*|/licenses|restart|watch|drying|phases|job|load|export|open|printer-on|printer-off|spool-profile|dry-plan|dry-stop) ;; *) echo "only /api/... and /licenses are allowed" >&2; exit 2 ;; esac
ENV_FILE=$ROOT/.env; [ -f "$ENV_FILE" ] || ENV_FILE=$(dirname "$ROOT")/.env   # in the project or one level above
[ -f "$ENV_FILE" ] || { echo ".env is missing" >&2; exit 1; }

set -a
# shellcheck disable=SC1091
. "$ENV_FILE"
set +a
: "${SPULWART_HOST:?SPULWART_HOST is missing in .env}"
: "${SPULWART_PASSWORD:?SPULWART_PASSWORD is missing in .env}"
BASE="http://$SPULWART_HOST"

if [ "$PATH_ARG" = open ]; then
  case "${2:-}" in /api/*) ;; *) echo "path missing, e.g. /api/log" >&2; exit 2 ;; esac
  curl -sS --max-time 15 -o /dev/null -w 'HTTP %{http_code}, %{size_download} bytes\n' "$BASE$2"
  exit
fi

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
if [ "$PATH_ARG" = printer-on ] || [ "$PATH_ARG" = printer-off ]; then
  on=true; [ "$PATH_ARG" = printer-on ] || on=false
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data "{\"printer\":0,\"on\":$on}" \
       -w '\nHTTP %{http_code}\n' "$BASE/api/plug/switch"
  exit
fi
if [ "$PATH_ARG" = spool-profile ]; then
  [[ ${2:-} =~ ^[A-Za-z0-9]{4,11}$ && ${3:-} =~ ^[A-Za-z][A-Za-z0-9\ +-]{2,46}$ ]] && [ $# -ge 4 ] ||
    { echo "usage: spool-profile <profile id> <its name> <spool number> ..." >&2; exit 2; }
  profile=$2; name=$3; shift 3
  for id in "$@"; do
    [[ $id =~ ^[1-9][0-9]*$ ]] || { echo "not a spool number: $id" >&2; exit 2; }
    printf 'spool %s: ' "$id"
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' -o /dev/null -w 'HTTP %{http_code}\n' \
         --data "{\"id\":$id,\"profile_id\":\"$profile\",\"slicer_profile\":\"$name\"}" "$BASE/api/spool/save"
  done
  exit
fi
if [ "$PATH_ARG" = dry-plan ]; then
  [[ ${2:-} =~ ^(off|[0-9]{1,2})$ ]] || { echo "usage: dry-plan <points above the target>|off" >&2; exit 2; }
  body=$(curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/drying" | python3 -c '
import json, sys
p = json.load(sys.stdin)["printers"][0]; plan = p["plan"]; plan["on"] = sys.argv[1] != "off"
if plan["on"]: plan["margin"] = int(sys.argv[1])
print(json.dumps({"printer": p["printer"], "plan": plan}))' "$2")
  echo "$body"
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' -w '\nHTTP %{http_code}\n' --data "$body" "$BASE/api/drying/settings"
  exit
fi
if [ "$PATH_ARG" = dry-stop ]; then
  shift; [ $# -ge 1 ] || { echo "usage: dry-stop <AMS id> ..." >&2; exit 2; }
  for id in "$@"; do
    [[ $id =~ ^[0-9]{1,3}$ ]] || { echo "not an AMS id: $id" >&2; exit 2; }
    printf 'AMS %s: ' "$id"
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' -w ' HTTP %{http_code}\n' \
         --data "{\"printer\":0,\"unit\":$id,\"stop\":true}" "$BASE/api/printer/drying"
    sleep 3   # one command after the other
  done
  exit
fi
if [ "$PATH_ARG" = export ]; then
  curl -sS --max-time 60 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data '{"passphrase":"only-for-measuring"}' \
       -o /dev/null -w 'HTTP %{http_code}, %{size_download} bytes in %{time_total} s\n' "$BASE/api/backup/export"
  exit
fi
if [ "$PATH_ARG" = load ]; then
  end=$((SECONDS + ${2:-30}))
  one() {
    local n=0 bad=0 worst=0 r
    while [ $SECONDS -lt $end ]; do
      for p in "$@"; do
        r=$(curl -sS --max-time 10 -b "$JAR" -o /dev/null -w '%{http_code} %{time_total}' "$BASE$p" 2>/dev/null || true)
        n=$((n + 1)); [ "${r%% *}" = 200 ] || bad=$((bad + 1))
        worst=$(printf '%s\n%s\n' "$worst" "${r##* }" | sort -g | tail -1)
      done
    done
    echo "$n requests ($*), $bad failed, slowest $worst s" >&2
  }
  one /api/status /api/live & one /api/spools /api/usage & one / /api/status &
  wait
  curl -sS --max-time 15 -b "$JAR" "$BASE/api/diag"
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
if [ "$PATH_ARG" = job ]; then
  end=$((SECONDS + ${2:-7200})); last=; began=; missed=0
  while [ $SECONDS -lt $end ]; do
    # first line: "on" or "off"; second line: what counts as a change; third line: what is printed
    now=$({ curl -sS --max-time 10 -b "$JAR" "$BASE/api/status"; echo; curl -sS --max-time 10 -b "$JAR" "$BASE/api/usage"; } 2>/dev/null | python3 -c '
import json, sys
try:
    dec, t = json.JSONDecoder(), sys.stdin.read().lstrip()
    s, i = dec.raw_decode(t); u = dec.raw_decode(t[i:].lstrip())[0]
except ValueError:
    sys.exit()
p, c = s["printer"], u["current"]
name = lambda n: "none" if n is None else str(n)
key = [p.get("link"), p.get("job_state"), "command %s %s %s" % (p.get("cmd_seq", 0), p.get("last_cmd", "-"), p.get("last_cmd_result", "")),
       "messages " + (json.dumps(p["hms"]) if p.get("hms") else "none")]
lines = c.get("lines", [])
for l in lines:
    key.append("%s spool %s%s" % (l.get("slot_name", l.get("slot")), l.get("spool", 0), "".join(" %s %s" % (k, l[k]) for k in ("refill", "runout", "from_layer") if k in l)))
key += ["switch " + json.dumps(w) for w in c.get("switches", [])]
print("on" if c.get("active") else "off"); print(" | ".join(map(str, key)))
print("layer %s/%s, %s %%, %s min left, %s g | " % (p.get("layer"), p.get("total_layers"), p.get("percent"), p.get("remaining_min"), "+".join(str(l.get("live_g")) for l in lines) or 0) + " | ".join(map(str, key)))' || true)
    if [ -z "$now" ]; then
      missed=$((missed + 1)); [ $missed -ne 5 ] || echo "$(date +%T) no answer five times in a row"
    else
      missed=0; row=${now#*$'\n'}
      if [ "${row%%$'\n'*}" != "$last" ]; then echo "$(date +%T) ${row#*$'\n'}"; last=${row%%$'\n'*}; fi
      case $now in on*) began=1 ;; *) [ -z "$began" ] || exit 0 ;; esac
    fi
    sleep "${3:-10}"
  done
  exit
fi
if [ "$PATH_ARG" = phases ]; then
  end=$((SECONDS + ${2:-3600})); last=; missed=0
  while [ $SECONDS -lt $end ]; do
    # first line: what counts as a change; second line: what is printed
    now=$(curl -sS --max-time 10 -b "$JAR" "$BASE/api/status" 2>/dev/null | python3 -c '
import json, sys
try:
    s = json.load(sys.stdin); p = s["printer"]
except (ValueError, KeyError):
    sys.exit()
key = [s["device"]["version"], p.get("link"), p.get("job_state")]; row = list(key)
for u in p.get("units", []):
    d = u.get("dry") or {}; a = u.get("auto") or {}
    left = d.get("left_min") or 0
    k = "%s:%s%s%s" % (u["id"], a.get("phase", "-"), "+own" if a.get("heating") else "", " heating" if left else "")
    key.append(k)
    row.append("%s %s%% %s C%s%s" % (k, u.get("humidity_pct"), u.get("temp_c"), " %s min left" % left if left else "", " blocked: " + d["why"] if d.get("why") else ""))
for n, g in [("printer plug", p.get("plug"))] + [("plug %s" % g.get("unit"), g) for g in p.get("ht_plugs", [])]:
    if g:
        key.append("%s %s %s" % (n, "on" if g.get("on") else "off", g.get("after"))); row.append(key[-1])
print(" | ".join(map(str, key))); print(" | ".join(map(str, row)))' || true)
    if [ -z "$now" ]; then
      missed=$((missed + 1)); [ $missed -ne 5 ] || { echo "$(date +%T) no answer five times in a row"; [ "${4:-}" != once ] || exit 0; }
    else
      missed=0
      if [ "${now%%$'\n'*}" != "$last" ]; then
        echo "$(date +%T) ${now#*$'\n'}"
        [ "${4:-}" != once ] || [ -z "$last" ] || exit 0
        last=${now%%$'\n'*}
      fi
    fi
    sleep "${3:-60}"
  done
  exit
fi
curl -sS --max-time 15 -b "$JAR" -w '\nHTTP %{http_code}\n' "$BASE$PATH_ARG"
