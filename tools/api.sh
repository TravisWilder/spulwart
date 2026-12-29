#!/usr/bin/env bash
# Queries the device's API (GET only), e.g. for troubleshooting.
#
#   tools/api.sh /api/ams
#   tools/api.sh restart     restart the device (with the next one the only exception to "GET only")
#   tools/api.sh printer-on | printer-off   switch the smart plug of the first printer; only when the owner
#                            asks for it. The device refuses to switch off while printing, drying or hot
#   tools/api.sh spool-profile GFL99 'Generic PLA' 9 11   give these spools this filament profile and its name;
#                            changes the inventory (and the slot, if a spool is in one): only when the owner asks
#   tools/api.sh spool-add file.json   create the spools in this file (a JSON list, fields as in /api/spools, without
#                            id); stops at the first one the device refuses: only when the owner asks
#   tools/api.sh spool-place 'Shelf' 40:15 39:14   store these spools at this location, spool number : place, in this
#                            order; stops at the first one the device refuses: only when the owner asks
#   tools/api.sh spool-empty 250 55 57   give these spools this empty weight in grams: only when the owner asks
#   tools/api.sh spool-maker Sunlu 23   give these spools this maker (spool-brand renames it on all): only when the
#                            owner asks
#   tools/api.sh spool-note 'Weighed in a bag' 23   replace the note of these spools: only when the owner asks
#   tools/api.sh spool-weight 756 23   what this spool weighs now with its reel, in grams, as if weighed on the scale:
#                            only when the owner asks
#   tools/api.sh spool-color-name Silver 84   give these spools this colour name (the colour itself stays): only when
#                            the owner asks
#   tools/api.sh spool-color c0c0c0 14   give these spools this colour (the name stays): only when the owner asks
#   tools/api.sh spool-merge 58 74   make one stock of these entries under the first number and delete the others;
#                            only if they are alike and lie next to each other: only when the owner asks
#   tools/api.sh spool-delete 10  delete this entry (a stock: all of its spools)
#   tools/api.sh spool-split 14   take the last spool out of this stock; it becomes an entry of its own with a number
#                            the device chooses: only when the owner asks
#   tools/api.sh spool-brand 'Old name' New   rename this maker on all spools (exactly this spelling): only when the
#                            owner asks
#   tools/api.sh spool-subtype eSUN ABS + ''   change the subtype of all spools of this maker and material from the
#                            first to the second ('' = none): only when the owner asks
#   tools/api.sh loc-places 16 'Shelf 1' 'Shelf 2'   give these storage locations this many numbered places
#                            (0 = none): only when the owner asks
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
#   tools/api.sh loc-tree file.json   puts storage locations into each other, from a JSON list of
#                            {"name", "parent", "kind", "columns"}, those above first: creates what is missing, changes
#                            nothing else, then lists the tree; only when the owner asks
#   tools/api.sh spool-types file.json   adds spool types or changes those of the same name, from a JSON list of
#                            {"name", "g", "img"} (img: short name of the picture, docs/img/spools/spools.json), keeps
#                            the others, then lists them; only when the owner asks
#   tools/api.sh loc-order   test: turns the order of the storage locations round, restarts the device, looks whether
#                            it has kept it and restores the old order; shows no names
#   tools/api.sh update-check   searches for an update (installs nothing), then how long it took and how long each core
#                            did not get to rest meanwhile
#   tools/api.sh open /api/log   without signing in: only the HTTP status and the size, to see
#                            what the device gives away without a password
#
# Address and password come from .env as in upload_ota.sh; the password
# is only passed to curl via standard input and is never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
PATH_ARG=${1:?path missing, e.g. /api/ams}
case "$PATH_ARG" in /api/*|/licenses|restart|watch|drying|phases|job|load|export|update-check|open|printer-on|printer-off|spool-profile|spool-add|spool-place|spool-empty|spool-maker|spool-note|spool-weight|spool-color-name|spool-color|spool-merge|spool-delete|spool-split|spool-brand|spool-subtype|loc-places|loc-tree|spool-types|dry-plan|dry-stop|loc-order) ;; *) echo "only /api/... and /licenses are allowed" >&2; exit 2 ;; esac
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
if [ "$PATH_ARG" = spool-add ]; then
  [ -f "${2:-}" ] || { echo "usage: spool-add <file.json>" >&2; exit 2; }
  python3 -c '
import json, sys
spools = json.load(open(sys.argv[1]))
if any("id" in s for s in spools): sys.exit("only new spools, without id")
for s in spools: print(json.dumps(s))' "$2" > "$JAR.new"
  trap 'rm -f "$JAR" "$JAR.new"' EXIT
  while IFS= read -r body; do
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary "$body" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = {"count": 1} | json.load(sys.stdin)
if "id" not in r: sys.exit("refused: %s" % r)
print("spool %s: %s x %s %s %s, %s, place %s" % tuple(r.get(k) for k in ("id", "count", "material", "subtype", "color_name", "location", "place")))' || exit 1
  done < "$JAR.new"
  exit
fi
if [ "$PATH_ARG" = spool-place ]; then
  [ -n "${2:-}" ] && [ $# -ge 3 ] || { echo "usage: spool-place <location> <spool>:<place> ..." >&2; exit 2; }
  location=$2; shift 2
  for pair in "$@"; do [[ $pair =~ ^[1-9][0-9]*:[1-9][0-9]*$ ]] || { echo "not <spool>:<place>: $pair" >&2; exit 2; }; done
  for pair in "$@"; do
    python3 -c 'import json, sys; print(json.dumps({"id": int(sys.argv[1]), "location": sys.argv[3], "place": int(sys.argv[2])}))' \
        "${pair%:*}" "${pair#*:}" "$location" |
      curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary @- "$BASE/api/spool/store" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "place" not in r: sys.exit("spool %s refused: %s" % (sys.argv[1], r))
print("spool %s: place %s" % (sys.argv[1], r["place"]))' "${pair%:*}" || exit 1
  done
  exit
fi
if [ "$PATH_ARG" = spool-empty ]; then
  [[ ${2:-} =~ ^[1-9][0-9]{1,3}$ ]] && [ $# -ge 3 ] || { echo "usage: spool-empty <grams> <spool number> ..." >&2; exit 2; }
  grams=$2; shift 2
  for id in "$@"; do [[ $id =~ ^[1-9][0-9]*$ ]] || { echo "not a spool number: $id" >&2; exit 2; }; done
  for id in "$@"; do
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' \
         --data "{\"id\":$id,\"empty_g\":$grams}" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("spool %s refused: %s" % (sys.argv[1], r))
print("spool %s: empty weight %s g" % (r["id"], r["empty_g"]))' "$id" || exit 1
  done
  exit
fi
if [ "$PATH_ARG" = spool-weight ]; then
  [[ ${2:-} =~ ^[1-9][0-9]{0,3}$ && ${3:-} =~ ^[1-9][0-9]*$ && $# -eq 3 ]] || { echo "usage: spool-weight <grams with the reel> <spool number>" >&2; exit 2; }
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' \
       --data "{\"id\":$3,\"gross_g\":$2,\"used_g\":0,\"weigh_needed\":false}" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("refused: %s" % r)
print("spool %s: %s g with a reel of %s g, %s g left" % (r["id"], r["gross_g"], r["empty_g"], r["remaining_g"]))'
  exit
fi
if [ "$PATH_ARG" = spool-color-name ] || [ "$PATH_ARG" = spool-maker ] || [ "$PATH_ARG" = spool-note ]; then
  [ -n "${2:-}" ] && [ $# -ge 3 ] || { echo "usage: $PATH_ARG <name> <spool number> ..." >&2; exit 2; }
  field=color_name; [ "$PATH_ARG" = spool-maker ] && field=brand
  [ "$PATH_ARG" = spool-note ] && field=note
  name=$2; shift 2
  for id in "$@"; do [[ $id =~ ^[1-9][0-9]*$ ]] || { echo "not a spool number: $id" >&2; exit 2; }; done
  for id in "$@"; do
    python3 -c 'import json, sys; print(json.dumps({"id": int(sys.argv[1]), sys.argv[3]: sys.argv[2]}))' "$id" "$name" "$field" |
      curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary @- "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("spool %s refused: %s" % (sys.argv[1], r))
print("spool %s: %s %s" % (r["id"], {"brand": "maker", "note": "note"}.get(sys.argv[2], "colour name"), r[sys.argv[2]]))' "$id" "$field" || exit 1
  done
  exit
fi
if [ "$PATH_ARG" = spool-color ]; then
  [[ ${2:-} =~ ^[0-9a-f]{6}$ ]] && [ $# -ge 3 ] || { echo "usage: spool-color <rrggbb> <spool number> ..." >&2; exit 2; }
  color=$2; shift 2
  for id in "$@"; do [[ $id =~ ^[1-9][0-9]*$ ]] || { echo "not a spool number: $id" >&2; exit 2; }; done
  for id in "$@"; do
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' \
         --data "{\"id\":$id,\"colors\":[\"#$color\"]}" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("spool %s refused: %s" % (sys.argv[1], r))
print("spool %s: colour %s" % (r["id"], ", ".join(r["colors"])))' "$id" || exit 1
  done
  exit
fi
if [ "$PATH_ARG" = spool-merge ]; then
  [ $# -ge 3 ] || { echo "usage: spool-merge <spool number to keep> <spool number> ..." >&2; exit 2; }
  shift
  for id in "$@"; do [[ $id =~ ^[1-9][0-9]*$ ]] || { echo "not a spool number: $id" >&2; exit 2; }; done
  body=$(curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/spools" | python3 -c '
import json, sys
ids = [int(i) for i in sys.argv[1:]]
have = {s["id"]: s for s in json.load(sys.stdin)["spools"]}
if len(set(ids)) != len(ids) or any(i not in have for i in ids): sys.exit("a number twice or unknown")
group = [have[i] for i in ids]
own = {"id", "place", "count", "created", "updated"}
for s in group[1:]:
    other = sorted(k for k in s.keys() | group[0].keys() if k not in own and s.get(k) != group[0].get(k))
    if other: sys.exit("spool %s differs from %s: %s" % (s["id"], ids[0], ", ".join(other)))
if group[0]["tag"] or group[0]["out"] or not group[0]["location"]: sys.exit("only spools without a tag that are in storage")
place = 0
if any(s["place"] for s in group):
    by = sorted(group, key=lambda s: s["place"])
    place = by[0]["place"]
    if not place or any(a["place"] + a.get("count", 1) != b["place"] for a, b in zip(by, by[1:])): sys.exit("their places are not next to each other")
print(json.dumps({"id": ids[0], "count": sum(s.get("count", 1) for s in group), "location": group[0]["location"], "place": place}))' "$@") || exit 1
  # The others go first: a stock needs the places next to it free.
  for id in "${@:2}"; do
    code=$(curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' -o /dev/null -w '%{http_code}' --data "{\"id\":$id}" "$BASE/api/spool/delete")
    [ "$code" = 200 ] || { echo "spool $id not deleted: HTTP $code" >&2; exit 1; }
    echo "spool $id: deleted"
  done
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary "$body" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("refused: %s; still to be saved: %s" % (r, sys.argv[1]))
print("spool %s: %s spools from place %s on" % (r["id"], r.get("count", 1), r["place"]))' "$body"
  exit
fi
if [ "$PATH_ARG" = spool-delete ]; then
  [[ ${2:-} =~ ^[1-9][0-9]*$ && $# -eq 2 ]] || { echo "usage: spool-delete <spool number>" >&2; exit 2; }
  code=$(curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' -o /dev/null -w '%{http_code}' --data "{\"id\":$2}" "$BASE/api/spool/delete")
  [ "$code" = 200 ] || { echo "spool $2 not deleted: HTTP $code" >&2; exit 1; }
  echo "spool $2: deleted"
  exit
fi
if [ "$PATH_ARG" = spool-split ]; then
  [[ ${2:-} =~ ^[1-9][0-9]*$ && $# -eq 2 ]] || { echo "usage: spool-split <spool number>" >&2; exit 2; }
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data "{\"id\":$2}" "$BASE/api/spool/split" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("refused: %s" % r)
print("spool %s: new entry, %s, place %s" % (r["id"], r["location"], r["place"]))'
  exit
fi
if [ "$PATH_ARG" = spool-brand ] || [ "$PATH_ARG" = spool-subtype ]; then
  if [ "$PATH_ARG" = spool-brand ]; then
    [ $# = 3 ] && [ -n "$2" ] && [ -n "$3" ] || { echo "usage: spool-brand <old name> <new name>" >&2; exit 2; }
    field=brand; old=$2; new=$3; match='{}'
  else
    [ $# = 5 ] && [ -n "$2" ] && [ -n "$3" ] && [ "$4" != "$5" ] || { echo "usage: spool-subtype <maker> <material> <old> <new>" >&2; exit 2; }
    field=subtype; old=$4; new=$5
    match=$(python3 -c 'import json, sys; print(json.dumps({"brand": sys.argv[1], "material": sys.argv[2]}))' "$2" "$3")
  fi
  curl -sS -f --max-time 30 -b "$JAR" "$BASE/api/spools" | python3 -c '
import json, sys
field, old, new, match = *sys.argv[1:4], json.loads(sys.argv[4])
for s in json.load(sys.stdin)["spools"]:
    if s.get(field, "") == old and all(s.get(k) == v for k, v in match.items()): print(json.dumps({"id": s["id"], field: new}))' \
      "$field" "$old" "$new" "$match" > "$JAR.new"
  trap 'rm -f "$JAR" "$JAR.new"' EXIT
  [ -s "$JAR.new" ] || { echo "no spool matches" >&2; exit 1; }
  while IFS= read -r body; do
    curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary "$body" "$BASE/api/spool/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "id" not in r: sys.exit("refused: %s" % r)
print("spool %s: %s %s%s, %s%s" % (r["id"], r.get("brand", ""), r["material"], r.get("subtype", ""), r.get("color_name", ""), ", printer: %s" % r["printer"] if "printer" in r else ""))' || exit 1
  done < "$JAR.new"
  exit
fi
if [ "$PATH_ARG" = loc-places ]; then
  [[ ${2:-} =~ ^[0-9]{1,3}$ ]] && [ $# -ge 3 ] || { echo "usage: loc-places <places> <location> ..." >&2; exit 2; }
  places=$2; shift 2
  for name in "$@"; do
    python3 -c 'import json, sys; print(json.dumps({"old": sys.argv[1], "name": sys.argv[1], "places": int(sys.argv[2])}))' "$name" "$places" |
      curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary @- "$BASE/api/location/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "places" not in r: sys.exit("%s refused: %s" % (sys.argv[1], r))
print("%s: %s places" % (r["name"], r["places"]))' "$name" || exit 1
  done
  exit
fi
if [ "$PATH_ARG" = spool-types ]; then
  [ -f "${2:-}" ] || { echo "usage: spool-types <file.json>" >&2; exit 2; }
  known=$(curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/store?name=spooltypes")
  body=$(python3 -c '
import json, sys
types = {t["name"].lower(): t for t in json.loads(sys.argv[2]).get("types", [])}
for t in json.load(open(sys.argv[1])):
    assert set(t) <= {"name", "g", "img"} and t.get("name") and 5 <= t["g"] <= 5000, t
    types[t["name"].lower()] = types.get(t["name"].lower(), {}) | t
assert len(types) <= 60
print(json.dumps({"types": sorted(types.values(), key=lambda t: t["name"].lower())}))' "$2" "$known")
  curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' \
       --data "$body" "$BASE/api/store?name=spooltypes" -o /dev/null -w 'HTTP %{http_code}\n'
  curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/store?name=spooltypes" | python3 -c '
import json, sys
for t in json.load(sys.stdin)["types"]: print(t["name"], t["g"], "g", t.get("img", "-"))'
  exit
fi

if [ "$PATH_ARG" = loc-tree ]; then
  [ -f "${2:-}" ] || { echo "usage: loc-tree <file.json>" >&2; exit 2; }
  known=$(curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/locations")
  python3 -c '
import json, sys
have = {l["name"].lower() for l in json.loads(sys.argv[2])["locations"]}
for l in json.load(open(sys.argv[1])):
    assert set(l) <= {"name", "parent", "kind", "columns"} and l.get("name"), l
    print(json.dumps(({"old": l["name"]} if l["name"].lower() in have else {}) | l))' "$2" "$known" |
    while IFS= read -r body; do
      curl -sS --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary "$body" "$BASE/api/location/save" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if "places" not in r: sys.exit("refused: %s %s" % (sys.argv[1], r))' "$body" || exit 1
    done
  curl -sS -f --max-time 15 -b "$JAR" "$BASE/api/locations" | python3 -c '
import json, sys
all_ = json.load(sys.stdin)["locations"]
up = {l["name"].lower(): l.get("parent", "").lower() for l in all_}
def level(n): return 0 if not up.get(n) else 1 + level(up[n])
for l in all_: print("%s%s: %d places, %d spools" % ("  " * level(l["name"].lower()), l["name"], l["places"], l["count"]))'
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
if [ "$PATH_ARG" = loc-order ]; then
  post() { curl -sS -f --max-time 15 -b "$JAR" -o /dev/null -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data-binary "$2" "$BASE$1"; }
  order() { curl -sS -f --max-time 5 -b "$JAR" "$BASE/api/locations" 2>/dev/null | python3 -c '
import json, sys
all_ = json.load(sys.stdin)["locations"]
if sys.argv[1:]:   # within each location, since the list follows the tree
    kids = lambda up: [x for l in reversed(all_) if l.get("parent", "") == up for x in [l, *kids(l["name"])]]
    all_ = kids("")
names = [l["name"] for l in all_]
print(json.dumps({"names": names, "parents": [names.index(l["parent"]) if l.get("parent") else -1 for l in all_]}))' "$@" 2>/dev/null; }
  old=$(order); new=$(order reversed)
  [ -n "$old" ] && [ "$old" != "$new" ] || { echo "fewer than two locations" >&2; exit 1; }
  trap 'post /api/location/order "$old" || echo "The old order could not be restored" >&2; rm -f "$JAR"' EXIT
  same() { if [ "$(order)" = "$2" ]; then echo "ok      $1"; else echo "FAILED  $1"; fi; }
  post /api/location/order "$new"; same "turned round" "$new"
  sleep 2; post /api/reboot '{}'; sleep 5
  for _ in $(seq 40); do now=$(order || true); [ -z "$now" ] || break; sleep 1; done
  same "kept over a restart" "$new"
  post /api/location/order "$old"; same "old order restored" "$old"
  exit
fi
if [ "$PATH_ARG" = export ]; then
  curl -sS --max-time 60 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data '{"passphrase":"only-for-measuring"}' \
       -o /dev/null -w 'HTTP %{http_code}, %{size_download} bytes in %{time_total} s\n' "$BASE/api/backup/export"
  exit
fi
if [ "$PATH_ARG" = update-check ]; then
  json() { curl -sS --max-time 15 -b "$JAR" "$BASE$1"; }
  before=$(json /api/diag)
  curl -sS -f --max-time 15 -b "$JAR" -H 'X-Spulwart: 1' -H 'Content-Type: application/json' --data '{}' -o /dev/null "$BASE/api/update/check"
  for _ in $(seq 60); do
    sleep 1; now=$(json /api/update)
    case $now in *'"checking"'*) ;; *) break ;; esac
  done
  sleep 1; after=$(json /api/diag)
  printf '%s\n%s\n%s\n' "$before" "$now" "$after" | python3 -c '
import json, sys
a, u, b = map(json.loads, sys.stdin.read().splitlines())
print("%s %s %s, %.1f s" % (u["phase"], u.get("version", ""), u.get("error", ""), (b["uptime_ms"] - a["uptime_ms"]) / 1000))
for c in (0, 1):
    print("core %d without rest, ms:" % c, " ".join(str(g["ms"]) for g in b["idle"]["gaps"] if g["core"] == c and g["t"] >= a["uptime_ms"]) or "-")
print("internal RAM free %d, minimum %d (before: %d)" % (b["heap"]["free"], b["heap"]["min"], a["heap"]["min"]))'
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
