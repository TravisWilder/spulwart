"""Generates the API description for other programs (OpenAPI 3.1):
python3 tools/gen_openapi.py writes firmware/main/web/openapi.json.
Contains exactly the paths that an API key may use (core/access.cpp);
webapp/tests/openapi.test.mjs checks this."""
import json

def ref(name): return {"$ref": f"#/components/schemas/{name}"}
def obj(props, required=()): return {"type": "object", "properties": props} | ({"required": list(required)} if required else {})
def arr(items): return {"type": "array", "items": items}
def answer(schema, text="OK"): return {"description": text, "content": {"application/json": {"schema": schema}}}
S, B, N = {"type": "string"}, {"type": "boolean"}, {"type": "number"}
I = {"type": "integer"}
def d(schema, text): return schema | {"description": text}

errors = {"401": answer(ref("Error"), "Key missing or unknown"), "403": answer(ref("Error"), "Key may not do this (key_scope)")}
def get(summary, schema, params=()):
    return {"get": {"summary": summary, "responses": {"200": answer(schema)} | errors} | ({"parameters": list(params)} if params else {})}
def post(summary, body, schema, extra=None):
    return {"post": {"summary": summary, "description": "Needs a key with write access.",
                     "requestBody": {"required": True, "content": {"application/json": {"schema": body}}},
                     "responses": {"200": answer(schema), "400": answer(ref("Error"), "Invalid value")} | errors | (extra or {})}}
missing = {"404": answer(ref("Error"), "Not found")}
printer_param = {"name": "printer", "in": "query", "schema": I, "description": "Number from 'printers' in /api/status, default 0 (the first one)"}
def query_param(name, text, low, high=None):
    return {"name": name, "in": "query", "schema": I | {"minimum": low} | ({"maximum": high} if high else {}), "description": text}
id_param = {"name": "id", "in": "query", "required": True, "schema": I}
by_id = obj({"id": I}, ["id"])
ok = ref("Ok")

spool = {
    "id": d(I, "Spool number. Leave out to create a new spool."),
    "material": d(S, "PLA, PETG, …"), "subtype": S, "brand": S, "color_name": S,
    "colors": d(arr(S), "Up to four colours, #rrggbb"), "alpha": d(arr(I), "Opacity per colour, 0 to 255"), "td": d(N, "Transmission distance in mm"),
    "nozzle_min_c": I, "nozzle_max_c": I,
    "label_g": d(I, "Filament weight when new"), "empty_g": d(I, "Weight of the empty spool, -1 = unknown"),
    "empty_est": d(B, "The empty weight is only estimated"),
    "price": d(N, "What the full spool cost, in the currency set in the web app, 0 = unknown"),
    "gross_g": d(I, "Last weighing including the spool, -1 = never"), "used_g": d(N, "Used since the last weighing"),
    "location": S, "place": d(I, "0 = no fixed place. A stock takes as many places in a row as it has spools, from this one on"), "out": d(B, "Taken out of its storage location"),
    "tag": d(S, "UID of the NFC tag, hex"), "tags": d(arr(S), "Further tags"), "note": S, "slicer_profile": S,
    "profile_id": d(S, "Filament profile of the printer"), "count": d(I, "Stock: number of identical unopened spools"), "archived": d(B, "Used up"),
    "dried": d(I, "Unix time of the last drying, 0 = unknown; a new value restarts the counting of dry_from and kept_min"),
}
read_only = {"remaining_g": d(I, "Filament left"), "weigh_needed": B, "printed_g": N,
             "dry_from": d(I, "In dry air since (Unix time)"), "kept_min": d(I, "Minutes in dry air since the drying, without the current stay"),
             "used_at": d(I, "Last print (Unix time)"),
             "printer": d(S, "Only in the answer to save, if the spool is in a slot: what happens at the printer (sent, waiting, printing, no_profile, failed, …)"),
             "created": d(I, "Unix time"), "updated": d(I, "Unix time")}
read_only = {k: v | {"readOnly": True} for k, v in read_only.items()}
leds = {"led_first": d(I, "First LED of the shelf light, from 0"), "led_count": d(I, "0 = no light"), "led_reverse": d(B, "Place 1 is at the far end")}
tree = {"parent": d(S, "Name of the location this one is in, empty = topmost. Spools lie only in locations that no other one names as its parent."),
        "kind": d(S, "room, shelf, level or empty"), "columns": d(I, "The locations in it are shown in that many columns, 0 = automatically")}

doc = {
    "openapi": "3.1.0",
    "info": {"title": "Spulwart", "version": "1", "description":
             "Filament inventory on the device. Create an access key in Settings, Access, and send it as 'Authorization: Bearer swk_…'. "
             "A key can never change settings, control a print or install firmware. The answers may gain fields; ignore unknown ones."},
    "servers": [{"url": "/"}],
    "security": [{"key": []}],
    "paths": {
        "/api/status": get("Device, printer, trays, scale", d({"type": "object"}, "device, net, printer, printers (all set up, with id), sd, inventory, nfc, scale"), [printer_param]),
        "/api/spools": get("All spools, or one page of them",
                           obj({"total": d(I, "Spools in the inventory"), "generation": d(I, "Grows with every change of the inventory"), "next_id": I, "spools": arr(ref("Spool")),
                                "since": d(I, "Only in an answer that holds just the changes"), "removed": d(arr(I), "Only together with since: numbers of deleted spools")}),
                           [query_param("offset", "Skip this many spools, default 0", 0), query_param("limit", "Spools per page, 1 to 200; left out = all", 1, 200),
                            query_param("since", "A generation from an earlier answer: only what was changed after it. If that is too long ago, the answer is an ordinary one without 'since'.", 0)]),
        "/api/spools/export": {"get": {"summary": "Whole inventory as a file (JSON lines)", "responses":
                                       {"200": {"description": "OK", "content": {"application/x-ndjson": {"schema": S}}}} | errors}},
        "/api/spool/save": post("Create or change a spool. Fields that are left out keep their value.", ref("Spool"), ref("Spool"), missing),
        "/api/spool/delete": post("Delete a spool", by_id, ok, missing),
        "/api/spool/duplicate": post("Copy a spool (new number, without tag)", by_id, ref("Spool"), missing),
        "/api/spool/fill_empty": post("Enter the empty weight of this spool for all weighed spools of the same brand and nominal weight that lack one",
                                      by_id, obj({"count": d(I, "Number of spools changed")})),
        "/api/spool/split": post("Take one spool from the stock", by_id, ref("Spool"), missing),
        "/api/spool/store": post("Put a spool into a storage location. Without a location the suggested one is used.",
                                 obj({"id": I, "location": S, "place": I}, ["id"]), ref("Spool"), missing | {"409": answer(ref("Error"), "No free place")}),
        "/api/spool/suggest": get("Suggested storage location for a spool", obj({"location": {"type": ["string", "null"]}, "place": I}), [id_param]),
        "/api/spool/history": get("What happened to a spool, the oldest entry first. Only what is known is in an entry; about the last 100 are kept.",
                                  obj({"id": I, "entries": arr(obj({
                                      "kind": {"type": "string", "enum": ["created", "taken_off", "split", "weighed", "weigh_undone", "adjusted", "printed", "moved", "stored",
                                                                          "loaded", "unloaded", "stay", "dried", "emptied", "reused", "counted"]},
                                      "time": d(I, "Unix time; missing if the clock was not set"), "where": d(S, "Tray"), "ams": d(S, "Its AMS"),
                                      "delta_g": d(N, "Change of the filament"), "left_g": d(I, "Filament left afterwards"), "gross_g": d(I, "Weight with the spool"),
                                      "minutes": d(I, "How long it was in the AMS or was heated"), "temp": d(I, "Degrees Celsius"),
                                      "rh_before": d(I, "Humidity in percent, measured cold"), "rh_after": I, "rh_min": I, "rh_avg": I, "rh_max": I,
                                      "name": d(S, "Name of the print"), "layer": I, "layers": I, "from": S, "to": S, "from_place": I, "place": I,
                                      "count": I, "count_before": I, "spool": d(I, "Number of the other spool")}))}), [id_param]),
        "/api/locations": get("Storage locations with occupancy, in the user's order", obj({"locations": arr(ref("Location")), "light": d(B, "Shelf light is set up")})),
        "/api/location/save": post("Create or change a location. 'old' is the present name when renaming.",
                                   obj({"old": S, "name": S, "places": I, "tag": S} | tree | leds, ["name"]), ref("Location"), missing),
        "/api/location/delete": post("Delete a location. Those in it move up one level.", obj({"name": S}, ["name"]), ok, missing),
        "/api/location/order": post("Order of the locations and what they are in. Unknown names are skipped; locations that are left out follow after the named ones.",
                                    obj({"names": arr(S), "parents": d(arr(I), "For each name the position in 'names' of the location it is in, -1 = topmost. Left out: nothing changes there.")}, ["names"]),
                                    ok | {"409": answer(ref("Error"), "Spools lie in a location that others are to be put into")}),
        "/api/ams": get("Trays of the printer and the spools in them; 'assigned' lists the spools in all printers", {"type": "object"}, [printer_param]),
        "/api/ams/assign": post("Tell which spool is in a tray (spool_id 0 = none). With write access to the printer, the tray is set there too.",
                                obj({"slot": d(I, "'slot' from /api/ams"), "spool_id": I}, ["slot", "spool_id"]), ok),
        "/api/usage": get("Running job and last prints with filament used", {"type": "object"}, [printer_param]),
        "/api/scale": get("Scale reading", {"type": "object"}),
        "/api/scale/tare": post("Set the scale to zero", {"type": "object"}, ok),
        "/api/nfc": get("Last scanned tag", {"type": "object"}),
        "/api/events": get("Event list since the last restart", {"type": "object"}),
    },
    "components": {
        "securitySchemes": {"key": {"type": "http", "scheme": "bearer"}},
        "schemas": {
            "Ok": obj({"ok": B}), "Error": obj({"error": d(S, "Short code"), "field": S, "reason": S}, ["error"]),
            "Spool": obj(spool | read_only),
            "Location": obj({"name": S, "places": d(I, "0 = unlimited"), "tag": S, "count": I, "free": I} | tree | leds),
        },
    },
}
json.dump(doc, open("firmware/main/web/openapi.json", "w"), ensure_ascii=False, separators=(",", ":"))
