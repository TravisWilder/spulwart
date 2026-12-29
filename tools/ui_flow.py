"""Checks settings workflows against a simulated API (no device, only
made-up values): sub-tabs, saving per tab, write access without a reload.
Each workflow has its own browser; up to six run at the same time.

Usage after docker/run.sh web (Playwright: see the header of ui_check.py):
  docker run --rm --network none -u "$(id -u):$(id -g)" -e HOME=/tmp -e PYTHONPATH=/work/.cache/pwlib \
      -v "$PWD":/work -w /work mcr.microsoft.com/playwright/python:v1.66.0-noble python3 tools/ui_flow.py
"""
import json
from urllib.parse import parse_qs, urlsplit
import os
import re
import sys
import time
import traceback
from concurrent.futures import ProcessPoolExecutor
from datetime import datetime, timedelta
from zoneinfo import ZoneInfo

from playwright.sync_api import expect, sync_playwright

HOST = "http://spulwart.test"
OUT = ".cache/ui"
BERLIN = "CET-1CEST,M3.5.0,M10.5.0/3"
PEM = "-----BEGIN %s-----\nZHVtbXk=\n-----END %s-----\n"


class Device:
    """Device with the same quirk as the real one: after the certificates are saved it
    reconnects and reports signing and slots only a few seconds later."""

    def __init__(self, password_set=True):
        self.password_set = password_set
        self.setup_code = None   # first setup in the home network: signed in only with the code on the display
        self.cfg = {"wifi_ssid": "Testnetz", "wifi_pass_set": True, "hostname": "spulwart", "timezone": "CET-1CEST,M3.5.0,M10.5.0/3", "timezone_name": "",
                    "lang": "de", "printer_name": "Drucker", "printer_host": "printer.test", "printer_serial": "TEST0001",
                    "printer_code_set": True, "printer_pin": "ab" * 32, "slicer_set": False, "slicer_crl_set": False,
                    "web_open": True, "screen_off": 300, "brightness": 80, "rotated": False, "ask_second": True, "ask_place": True, "reuse_numbers": False}
        self.posts = []
        self.fonts = []          # fonts the page has asked for
        self.online_at = 0.0
        self.cmd_seq = 0
        self.result = "success"
        self.staged = None
        self.printers = [{"id": 0, "name": "Drucker", "host": "printer.test", "serial": "TEST0001", "code_set": True, "pin": "ab" * 32, "hide_external": False}]
        self.cali_gen = 1
        self.store = {}
        self.nfc = None
        self.locations = []
        self.scale = None        # reply of the scale, None = no scale
        self.assigned = []       # spools in slots: {"spool_id", "slot", "name"}
        self.set_result = "sent" # what happens at the printer after saving
        self.past, self.past_reads = [], []   # history of a spool, and who asked for it
        self.keeps = False   # True: a changed spool is there with the next look at the inventory
        self.keys = [{"id": 1, "name": "Hausautomation", "write": False, "created": 1767600000, "last_used": 1767700000}]
        self.https = {"enabled": False, "active": False, "host": "spulwart.local"}
        self.update = {"current": "0.0.0", "url": "", "default_url": "https://example.test/releases/latest/download/update.json", "auto": True,
                       "key_id": "fedcba9876543210", "phase": "idle"}
        self.log = ["I (100) net: up", "W (200) printer: silent", "  more of it", "E (300) usage: bad", "I (400) usage: Active slot 0000 -> 0100 at layer 89, 47 %"]
        self.usage_current = {"active": False}
        self.source = "available"   # what the search finds: phase or error code
        self.light = {"host": "", "brightness": 60, "seconds": 20, "lit": False, "leds": 0}
        self.prompt = ""         # answer to input prompts
        self.accept = True       # answer to questions (confirm)
        self.asked = []          # the questions asked
        self.plug = None         # smart plug: {"host", "known", "on", "watts", "after", "block"}
        self.plug_pass = False
        self.ht = []             # AMS with their plugs: {"unit", "name", "host", …}, "same" = shares the plug of that AMS
        self.plan = {"on": False, "ask": False, "days": 127, "from": 1380, "to": 360, "margin": 15}
        self.external = []       # external spools as the printer reports them
        self.history = []        # /api/usage
        self.link = "online"
        self.live = {"version": "0.0.0", "uptime_s": 200000}   # /api/live; plus "update"
        self.gone = False        # does not answer (restart)
        self.tray_more = {}      # further fields of a tray in /api/status, by its number
        self.generation = 100    # change counter of the inventory
        self.spool_reads = 0     # how often the list was fetched
        self.spool_queries = []
        self.states = {}         # generation -> spools as they were sent then
        self.deleted = set()     # spools missing in the list although a slot still names them
        base = {"material": "PLA", "subtype": "", "brand": "Beispiel", "color_name": "Blau", "colors": ["#203070"], "tag": "", "note": "",
                "label_g": 1000, "empty_g": -1, "gross_g": -1, "remaining_g": 800, "location": "", "place": 0, "archived": False}
        self.spools = [base | {"id": 1, "out": True}, base | {"id": 2, "out": True, "location": "Regal"},
                       base | {"id": 3, "out": False, "location": "Regal"}]
        self.job = "IDLE"
        self.signed_in = False   # signed in even though web access is open
        self.sign_need = "signed"   # "open": printer in Developer Mode
        self.control = "ok"     # as in /api/status: ok, locked, no_signing
        self.dry = None         # units[0].dry, None = AMS without heater
        self.auto = {"on": False}   # printer.dry_auto
        self.auto_unit = None       # units[0].auto
        self.goal = 0
        self.printer_more = {}      # further fields of printer in /api/status
        self.finding = None
        self.label = {"on": False, "url_set": False, "seq": 0, "sent": 0, "total": 0,   # /api/label
                      "format": {"w": 50, "h": 30, "density": 3, "fields": ["qr", "number", "material"]}}
        self.label_polls, self.label_error = 0, ""

    def brief(self):   # short form of all printers
        return [{"id": p["id"], "name": p["name"], "link": "online", "job_state": self.job if p["id"] == 0 else "PAUSE", "percent": 40,
                 "problem": False} for p in self.printers]

    def status(self):
        online = time.time() >= self.online_at
        trays = [{"id": i, "slot": i, "name": f"A{i + 1}", "loaded": True, "material": "PETG", "color": "#202020"} | self.tray_more.get(i, {}) for i in range(4)]
        for a in (a for a in self.assigned if a["slot"] < 4):
            sp = next(s for s in self.spools if s["id"] == a["spool_id"])
            trays[a["slot"]] |= {"spool_id": sp["id"], "spool_g": sp["remaining_g"], "spool_full": sp["label_g"], "spool_color": sp["color_name"]}
        pr = {"link": "online" if online else "connecting", "name": "Drucker", "job_state": self.job, "job_name": "", "percent": -1, "control": self.control,
              "layer": -1, "total_layers": 0, "remaining_min": -1, "reports": 1, "connects": 1, "disconnects": 0, "heartbeat_acks": 1,
              "signing": (self.cfg["slicer_set"] or self.sign_need == "open") and online,
              "temps": {"nozzle_left": 31, "nozzle_right": 30, "bed": 28, "chamber": 27},
              "sign_need": self.sign_need if online else "unknown", "hms": [], "external": [] if self.printers[0]["hide_external"] else self.external, "active_slot": 2,
              "units": [{"id": 0, "temp_c": 29.4, "humidity_pct": 44, "kind": "ams_2_pro" if self.dry else "ams", "trays": trays} | ({"dry": self.dry} if self.dry else {})] if online else []}
        pr["dry_auto"] = self.auto
        if self.auto_unit and pr["units"]:
            pr["units"][0]["auto"] = self.auto_unit
        if self.link != "online":
            pr["link"] = self.link
        if self.plug:
            pr["plug"] = {k: v for k, v in self.plug.items() if k != "host"} | {"control": self.control == "ok"}
            pr["nozzle_c"] = 180
        ht = [{k: v for k, v in p.items() if k != "host"} | {"control": self.control == "ok", "units": [x["unit"] for x in self.ht if p["unit"] in (x["unit"], x.get("same"))]}
              for p in self.ht if p["host"]]
        if ht:
            pr["ht_plugs"] = ht
        pr |= self.printer_more
        if self.cmd_seq:
            pr.update(cmd_seq=self.cmd_seq, last_cmd="ams_filament_setting", last_cmd_result=self.result)
        return {"device": {"version": "0.0.0", "idf": "v6", "uptime_s": 200000, "heap_internal": 150000, "heap_internal_min": 90000,
                           "heap_psram": 1800000, "partition": "ota_1", "own_layout": True,
                           "slots": [{"label": "ota_0", "version": "0.38.0", "state": "ready"}, {"label": "ota_1", "version": "0.39.0", "state": "active"}]},
                "net": {"ssid": "Testnetz", "ip": "", "rssi": -80, "channel": 6, "hostname": "spulwart", "time": ""},
                "nfc": {"reader": "not_found"}, "scale": {"connected": True, "calibrated": False, "raw": 1234},
                "sd": {"mounted": False}, "inventory": {"spools": 1, "fs_used": 16384, "fs_total": 7208960, "weigh": 1}, "printer": pr, "printers": self.brief()} | ({"finding": self.finding} if self.finding else {})

    def handle(self, route):
        req = route.request
        path, _, query = req.url.removeprefix(HOST).partition("?")
        nr = int(query.removeprefix("printer=")) if query.startswith("printer=") else 0
        body = json.loads(req.post_data) if req.post_data else None
        if req.method == "POST":
            self.posts.append((path + ("?" + query if nr else ""), body))
        if self.gone:
            return route.abort()
        if path == "/api/live":
            return route.fulfill(json=self.live | {"inventory": self.generation, "printers": [p | ({"link": self.link} if p["id"] == 0 else {}) for p in self.brief()]})
        if path in ("/api/wifi/reconnect", "/api/reboot"):
            return route.fulfill(json={"ok": True})
        if path == "/api/session":
            return route.fulfill(json={"password_set": self.password_set, "open": self.cfg["web_open"], "authorized": not self.setup_code or self.signed_in,
                                       "control": self.control == "ok" or self.signed_in, "control_open": self.control == "ok"})
        if path == "/api/login":
            self.signed_in = body["password"] == (self.setup_code or "dummy-pass-1")
            return route.fulfill(json={"ok": True}) if self.signed_in else route.fulfill(status=401, json={"error": "wrong_password"})
        if path == "/api/session/control":
            if body["allow"] and not self.signed_in and body.get("password") != "dummy-pass-1":
                return route.fulfill(status=403, json={"error": "wrong_password"})
            self.control = "ok" if body["allow"] else "locked"
            return route.fulfill(json={"ok": True})
        if path == "/api/printer/control":
            if self.control != "ok":
                return route.fulfill(status=403, json={"error": "control_locked"})
            self.cmd_seq += 1
            self.job = {"pause": "PAUSE", "resume": "RUNNING", "stop": "FAILED"}[body["action"]]
            return route.fulfill(json={"ok": True})
        if path == "/api/printer/drying":
            self.cmd_seq += 1
            if self.result == "success":   # the AMS reports the start only in the next report
                self.dry_next = {k: v for k, v in self.dry.items() if k not in ("left_min", "set_temp", "set_hours")}
                if not body.get("stop"):
                    self.dry_next |= {"left_min": body["hours"] * 60 - 1, "set_temp": body["temp"], "set_hours": body["hours"]}
            return route.fulfill(json={"ok": True})
        if path == "/api/drying":
            return route.fulfill(json={"printers": [{"printer": 0, "name": "Drucker", "on": self.auto["on"], "plug": bool(self.plug), "plan": self.plan, "units": [
                {"id": 0, "name": "AMS-A", "chosen": self.goal, "suggested": 20, "humidity_pct": 44}] if self.dry else []}]})
        if path == "/api/drying/settings":
            if self.control != "ok" and not self.signed_in:
                return route.fulfill(status=403, json={"error": "control_locked"})
            if "plan" in body:
                self.plan = body["plan"]
            elif "on" in body:
                self.auto = {"on": body["on"]}
            else:
                self.goal = body["goal"]
            return route.fulfill(json={"ok": True})
        if path == "/api/drying/run":
            return route.fulfill(json={"ok": True})
        if path == "/api/drying/history":
            rh = [44 - i % 3 for i in range(200)] + [12] * 24 + [None] * 4 + [24 + i // 20 for i in range(60)]
            return route.fulfill(json={"step_s": 1800, "end": 1800000000, "rh": rh, "heating": [0] * 200 + [1] * 24 + [0] * 64})
        if path == "/api/spool/history":
            nr = int(parse_qs(query)["id"][0])
            self.past_reads.append(nr)
            return route.fulfill(json={"id": nr, "entries": self.past}) if self.past is not None else route.fulfill(status=404, json={"error": "not_found"})
        if path == "/api/status":
            s = self.status()
            s["printer"]["id"] = nr
            if nr:
                trays = [{"id": i, "slot": 16 * nr + i, "loaded": True, "material": "ABS", "color": "#406080"} for i in range(4)]
                s["printer"] |= {"name": next((p["name"] for p in self.printers if p["id"] == nr), ""), "job_state": "PAUSE", "job_name": "Anderes Teil", "percent": 40,
                                 "units": [{"id": 0, "trays": trays}]}
            return route.fulfill(json=s)
        if path == "/api/usage":
            return route.fulfill(json={"printer": nr, "current": self.usage_current, "history": self.history})
        if path == "/api/log":
            since = int(parse_qs(urlsplit(req.url).query).get("since", ["0"])[0])
            part = self.log[since:since + 3]   # in parts, like the device
            return route.fulfill(json={"first": 0, "next": since + len(part), "end": len(self.log), "uptime_ms": 500, "text": "".join(l + "\n" for l in part)})
        if path == "/api/printers":
            return route.fulfill(json={"max": 3, "printers": self.printers})
        if path == "/api/printers/save":
            if any(p["serial"] == body["serial"] and p["id"] != body.get("id") for p in self.printers):
                return route.fulfill(status=409, json={"error": "printer_exists"})
            new = {"id": body.get("id", len(self.printers)), "name": body["name"], "host": body["host"], "serial": body["serial"], "code_set": True, "pin": "", "hide_external": False}
            self.printers = [p for p in self.printers if p["id"] != new["id"]] + [new]
            return route.fulfill(json={"ok": True, "id": new["id"]})
        if path == "/api/printers/options":
            next(p for p in self.printers if p["id"] == body["id"])["hide_external"] = body["hide_external"]
            return route.fulfill(json={"ok": True})
        if path == "/api/printers/delete":
            self.printers = [p for p in self.printers if p["id"] != body["id"]]
            return route.fulfill(json={"ok": True})
        if path == "/api/config" and req.method == "GET":
            return route.fulfill(json=self.cfg)
        if path == "/api/config":
            self.cfg.update({k: v for k, v in body.items() if k in self.cfg})
            return route.fulfill(json={"ok": True, "restart": False, "logged_out": False})
        if path == "/api/spools":
            self.spool_reads += 1
            self.spool_queries.append(query)
            here = [s for s in self.spools if s["id"] not in self.deleted]
            q = {k: int(v[0]) for k, v in parse_qs(query).items()}
            base = {"generation": self.generation, "total": len(here)}
            if q.get("since") in self.states:   # only what is different from what was sent then
                old = self.states[q["since"]]
                ids = {s["id"] for s in here}
                return route.fulfill(json=base | {"since": q["since"], "removed": [i for i in old if i not in ids],
                                                  "spools": [s for s in here if old.get(s["id"]) != json.dumps(s)]})
            self.states[self.generation] = {s["id"]: json.dumps(s) for s in here}
            return route.fulfill(json=base | {"spools": here[q.get("offset", 0):][:q.get("limit", 9999)]})
        if path == "/api/nfc":
            return route.fulfill(json=self.nfc) if self.nfc else route.fulfill(status=404, json={"error": "not_found"})
        if path == "/api/ams":
            trays = [{"slot": 0, "name": "A1", "loaded": True, "present": True, "material": "PETG", "color": "#202020", "spool": None},
                     {"slot": 1, "name": "A2", "loaded": False, "present": True, "spool": None},
                     {"slot": 2, "name": "A3", "loaded": False, "present": False, "spool": None}]
            if nr:
                for x in trays:
                    x["slot"] += 16 * nr
                trays[0]["material"] = "ABS"
            for x in trays:
                x["spool"] = next((s for a in self.assigned if a["slot"] == x["slot"] for s in self.spools if s["id"] == a["spool_id"]), None)
            return route.fulfill(json={"printer": nr, "printers": self.brief(), "online": True, "units": [{"name": "AMS-A", "number": 1, "trays": trays}], "external": [], "assigned": self.assigned}
                                 | ({"staged": self.staged} if self.staged else {}))
        if path == "/api/nfc/bambu-key":
            if "key" in body and len(body["key"]) != 32:
                return route.fulfill(status=400, json={"error": "bambu_key_format"})
            self.cfg["bambu_key_set"] = "key" in body
            return route.fulfill(json={"ok": True})
        if path == "/api/nfc/write":
            return route.fulfill(json={"ok": True, "format": "openspool", "spool_id": 0})
        if path == "/api/events":
            return route.fulfill(json={"uptime_s": 500, "events": [
                {"kind": "login_failed", "up": 490, "time": 1767600000, "repeat": 3},
                {"kind": "dry_end", "up": 480, "text": "AMS-C", "temp": 45, "rh": 19},
                {"kind": "dry_start", "up": 420, "text": "AMS-C", "value": 45, "temp": 26, "rh": 23},
                {"kind": "assigned", "up": 400, "spool": 7, "slot": "A2"}, {"kind": "used", "up": 300, "spool": 7, "value": 123},
                {"kind": "boot", "up": 1, "text": "crash"}]})
        if path == "/api/cali":
            row = {"extruder": 1, "flow": "S", "diameter": "0.4", "filament": "GFG99"}
            rows = [row | {"idx": 4, "name": "PETG Beispiel", "k": 0.02}, row | {"idx": 5, "name": "PETG zwei", "k": 0.031}]
            return route.fulfill(json={"signing": True, "age_s": 30 if self.cali_gen > 1 else -1, "generation": self.cali_gen,
                                       "nozzles": [], "rows": rows if self.cali_gen > 1 else [],
                                       "generic": [{"id": "GFL99", "type": "PLA"}, {"id": "GFG99", "type": "PETG"}],
                                       "seen": [{"id": "P7654321", "type": "PLA", "slot": 1, "name": "A2"}]})
        if path == "/api/cali/refresh":
            self.cali_gen += 1
            return route.fulfill(json={"ok": True})
        if path == "/api/store":
            name = req.url.split("name=")[1]
            if req.method == "POST":
                self.store[name] = body
                return route.fulfill(json={"ok": True})
            return route.fulfill(json=self.store.get(name, {}))
        if path == "/api/spool/delete":
            if not any(s["id"] == body["id"] for s in self.spools):
                return route.fulfill(status=404, json={"error": "not_found"})
            self.spools = [s for s in self.spools if s["id"] != body["id"]]
            self.assigned = [a for a in self.assigned if a["spool_id"] != body["id"]]
            self.generation += 1
            return route.fulfill(json={"ok": True})
        if path == "/api/spool/split":
            stock = next(s for s in self.spools if s["id"] == body["id"])
            stock["count"] -= 1
            self.spools.append({k: v for k, v in stock.items() if k != "count"} | {"id": 1 + max(s["id"] for s in self.spools)})
            return route.fulfill(json=self.spools[-1])
        if path == "/api/spool/fill_empty":
            like = next(s for s in self.spools if s["id"] == body["id"])
            missing = [s for s in self.spools if s["brand"] == like["brand"] and s["gross_g"] >= 0 and s["empty_g"] < 0]
            for s in missing:
                s |= {"empty_g": like["empty_g"], "empty_est": like.get("empty_est", False)}
            return route.fulfill(json={"count": len(missing)})
        if path == "/api/spool/save":
            in_slot = any(a["spool_id"] == body.get("id") for a in self.assigned)
            for x in self.spools:
                if self.keeps and x["id"] == body.get("id"):
                    x.update(body)
                    self.generation += 1
            return route.fulfill(json={"id": 9} | body | ({"printer": self.set_result} if in_slot else {}))
        if path.startswith("/api/scale/") and self.scale:
            what = body.get("do")
            if path == "/api/scale/options":
                self.scale |= body
            if path == "/api/scale/calibrate":
                self.scale |= {"cal_zero_set": body["step"] == "zero", "calibrated": True}
            if path in ("/api/scale/answer", "/api/scale/last") and self.scale.pop("gone", False):
                return route.fulfill(status=409, json={"error": "gone"})
            if path == "/api/scale/answer":
                ask = self.scale.pop("ask")
                if what in ("save", "bag"):
                    g = ask["grams"] - (self.scale["bag_g"] if what == "bag" else 0)
                    self.scale["last"] = {"seq": 1, "spool": ask["spool"], "grams": g, "rest": g - 250, "before": 612, "undo": True, "bag": what == "bag"}
            if path == "/api/scale/last" and what in ("full", "usual", "later"):
                self.scale["last"].pop("first")
                return route.fulfill(json={"ok": True})
            if path == "/api/scale/last" and what == "undo":
                self.scale.pop("last")
            return route.fulfill(json={"ok": True})
        if path == "/api/scale":
            return route.fulfill(json=self.scale) if self.scale else route.fulfill(status=404, json={"error": "not_found"})
        if path == "/api/locations":
            return route.fulfill(json={"locations": self.locations, "light": bool(self.light["host"])})
        if path == "/api/location/save":
            self.locations = [l | {k: v for k, v in body.items() if k != "old"} if l["name"] == body.get("old") else l for l in self.locations]
            if "old" not in body:
                self.locations.append(body | {"count": 0, "free": body["places"] or -1})
            return route.fulfill(json=body)
        if path == "/api/location/order":
            names = body["names"]
            self.locations.sort(key=lambda l: names.index(l["name"]))
            for l, up in zip(self.locations, body["parents"]):
                l["parent"] = names[up] if up >= 0 else ""
            return route.fulfill(json={"ok": True})
        if path == "/api/plug" and req.method == "GET":
            return route.fulfill(json={"plugs": [{"printer": 0, "name": "Drucker", "host": "", "pass_set": self.plug_pass, "units": self.ht} | (self.plug or {})]
                                       + [{"printer": p["id"], "name": p["name"], "host": "", "pass_set": False, "units": []} for p in self.printers[1:]]})
        if path == "/api/plug":
            if "same" in body:
                next(p for p in self.ht if p["unit"] == body["unit"]).update(host="", same=body["same"])
                return route.fulfill(json={"ok": True})
            if body["host"].startswith("https"):
                return route.fulfill(status=400, json={"error": "plug_host_bad"})
            if "unit" in body:
                ht = next(p for p in self.ht if p["unit"] == body["unit"])
                ht.pop("same", None)
                ht |= {"host": body["host"], "known": True, "on": True, "watts": 3.2, "gen": 1, "after": "off", "block": ""}
                return route.fulfill(json={"ok": True})
            self.plug_pass = body.get("pass", "x" if self.plug_pass else "") != ""
            host = body["host"].removeprefix("http://").strip("/")
            self.plug = {"host": host, "known": True, "on": True, "watts": 21.82, "gen": 1, "after": "off", "block": ""} if host else None
            return route.fulfill(json={"ok": True})
        if path == "/api/plug/switch" and "unit" in body:
            next(p for p in self.ht if p["unit"] == body["unit"])["on"] = body["on"]
            return route.fulfill(json={"ok": True})
        if path == "/api/plug/switch":
            self.plug["on"] = body["on"]
            self.link = "online" if body["on"] else "offline"
            return route.fulfill(json={"ok": True})
        if path == "/api/plug/after":
            self.plug["after"] = "wait_end" if body["on"] else "off"
            return route.fulfill(json={"ok": True})
        if path == "/api/label" and req.method == "GET":
            r = self.label | {"busy": self.label_polls > 0}
            self.label_polls = max(0, self.label_polls - 1)
            return route.fulfill(json=r)
        if path == "/api/label":
            if self.label["url_set"] and body["url"] and "/" not in body["url"].split("://")[-1]:
                body = {"url": body["url"] + "/api/webhook/stored"}   # like the device: the stored ID stays
            bad = body["url"] and not re.fullmatch(r"(https?://)?[\w.:-]+/api/webhook/[\w-]+", body["url"])
            if bad:
                return route.fulfill(status=400, json={"error": "label_url"})
            self.label |= {"on": bool(body["url"]), "url_set": bool(body["url"]), "host": body["url"].split("/api/webhook/")[0]}
            return route.fulfill(json={"ok": True})
        if path == "/api/label/preview":
            q = parse_qs(query)
            w, h = min(384, round(float(q["w"][0]) * 8)), round(float(q["h"][0]) * 8)
            box = min(5, h // 36)
            text = {"type": "text_fit", "value": f"#{q['spool'][0]}", "x": 40 + 29 * box, "y": h // 2 - 50, "width": 150, "height": 100, "size": 60}
            code = {"type": "qrcode", "data": f"http://spulwart.local/#spool={q['spool'][0]}", "x": 14, "y": (h - 29 * box) // 2, "boxsize": box}
            return route.fulfill(json={"width": w, "height": h, "payload": [code, text] if "qr" in q["fields"][0].split(",") else [text]})
        if path in ("/api/label/print", "/api/label/test"):
            n = len(body.get("spools", [0]))
            self.label |= {"seq": self.label["seq"] + 1, "total": n, "sent": 0 if self.label_error else n, "format": body.get("format", self.label["format"])}
            self.label.pop("error", None)
            if self.label_error:
                self.label["error"] = self.label_error
            self.label_polls = 1
            return route.fulfill(json={"ok": True})
        if path == "/api/light" and req.method == "GET":
            return route.fulfill(json=self.light)
        if path == "/api/light":
            self.light |= body | {"leds": 120}
            return route.fulfill(json={"ok": True})
        if path == "/api/light/show":
            self.light.pop("error", None)
            if body.get("first", 0) + body.get("count", 0) > 120:
                self.light["error"] = "light_range"
            return route.fulfill(json={"ok": True})
        if path == "/api/ams/assign":
            self.assigned = [a for a in self.assigned if a["slot"] != body["slot"] and a["spool_id"] != body["spool_id"]]
            if body["spool_id"]:
                self.assigned.append(body | {"name": f"A{body['slot'] % 16 + 1}"})
            return route.fulfill(json={"ok": True} | ({"printer": ["sent", "sent", "waiting"][body["slot"] % 16]} if body["spool_id"] else {}))
        if path == "/api/keys" and req.method == "GET":
            return route.fulfill(json={"max": 8, "need_password": not self.signed_in, "keys": self.keys})
        if path == "/api/keys":
            if not self.signed_in and body.get("password") != "dummy-pass-1":
                return route.fulfill(status=403, json={"error": "wrong_password"})
            self.keys.append({"id": 1 + len(self.keys), "name": body["name"], "write": body["write"], "created": 1767700000})
            return route.fulfill(json={"key": "swk_" + "0123456789abcdef" * 2})
        if path == "/api/keys/delete":
            self.keys = [k for k in self.keys if k["id"] != body["id"]]
            return route.fulfill(json={"ok": True})
        if path == "/api/https" and req.method == "GET":
            return route.fulfill(json=self.https)
        if path == "/api/https":
            self.https |= {"enabled": True, "active": True, "fingerprint": ":".join(["AB"] * 32), "until": 1867000000}
            return route.fulfill(json={"ok": True})
        if path == "/api/update" and req.method == "GET":
            out = dict(self.update)
            if self.update["phase"] == "checking":     # done at the next poll
                found = {"version": "9.9.9", "notes": "Neu: Beispiel\nZweite Zeile", "size": 2200000}
                self.update |= ({"phase": self.source} | found) if self.source in ("available", "current") else {"phase": "failed", "error": self.source}
            elif self.update["phase"] == "installing":
                self.update |= {"percent": 60} if self.update["percent"] < 60 else {"phase": "done"}   # 0, 60, done
            return route.fulfill(json=out)
        if path == "/api/update/source":
            if body["url"] and not body["url"].startswith("https://"):
                return route.fulfill(status=400, json={"error": "upd_url"})
            self.update |= {"url": body["url"], "key_id": "0123456789abcdef" if body["url"] else "fedcba9876543210", "phase": "idle"}
            return route.fulfill(json={"ok": True})
        if path == "/api/update/check":
            self.update = {k: self.update[k] for k in ("current", "url", "default_url", "auto", "key_id")} | {"phase": "checking"}
            return route.fulfill(json={"ok": True})
        if path == "/api/update/auto":
            self.update["auto"] = body["on"]
            return route.fulfill(json={"ok": True})
        if path == "/api/update/install":
            self.update |= {"phase": "installing", "percent": 0}
            return route.fulfill(json={"ok": True})
        if path == "/api/printer/slicer":
            self.online_at = time.time() + 2
            self.cfg["slicer_set"] = not body.get("clear") and (self.cfg["slicer_set"] or "cert" in body)
            self.cfg["slicer_crl_set"] = not body.get("clear") and (self.cfg["slicer_crl_set"] or "crl" in body)
            return route.fulfill(json={"ok": True})
        if path == "/api/printer/ams-filament":
            self.cmd_seq += 1
            return route.fulfill(json={"ok": True})
        return route.fulfill(status=404, json={"error": "not_found"})


# The pages ask the device every 1 to 10 seconds; here PACE times as often. The time limit of a request stays real.
PACE = 4
FASTER = """(() => { const real = window.setTimeout;
  window.setTimeout = (f, ms = 0, ...a) => real(f, ms >= 1000 && ms <= 10000 && !String(f).includes('abort') ? ms / %d : ms, ...a); })()""" % PACE


def pause(page, ms):
    """So long that something would have happened by then, in the time of the page."""
    page.wait_for_timeout(ms / PACE)


def open_page(browser, dev, hash_="", viewport=None):
    page = browser.new_context(viewport=viewport or {"width": 1280, "height": 900}, locale="de-DE", timezone_id="America/New_York").new_page()
    page.set_default_timeout(8000)   # report errors quickly instead of after 30 s
    page.add_init_script(FASTER)
    page.on("pageerror", lambda e: (_ for _ in ()).throw(AssertionError(f"Seitenfehler: {e}")))
    def answer(d):
        if d.type == "prompt":
            return d.accept(dev.prompt)
        dev.asked.append(d.message)
        return d.accept() if dev.accept else d.dismiss()
    page.on("dialog", answer)
    html = open("webapp/dist/index.html", "rb").read()
    page.route(f"{HOST}/", lambda r: r.fulfill(body=html, content_type="text/html; charset=utf-8"))
    page.route(f"{HOST}/inter-*.woff2", lambda r: (dev.fonts.append(r.request.url), r.fulfill(path="firmware/main/web/inter.woff2", content_type="font/woff2")))
    page.route(f"{HOST}/api/**", dev.handle)
    page.goto(f"{HOST}/{hash_}")
    return page


def test_write_access(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/printer")
    expect(page.get_by_text("Bambu Lab hat diesen Weg nicht freigegeben")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-write-access.png", full_page=True)
    page.get_by_label("Zertifikat (PEM)").fill(PEM % ("CERTIFICATE", "CERTIFICATE"))
    page.get_by_label("Schlüssel (PEM)").fill(PEM % ("PRIVATE KEY", "PRIVATE KEY"))
    page.locator("section", has=page.get_by_label("Zertifikat (PEM)")).get_by_role("button", name="Speichern", exact=True).click()
    button = page.get_by_role("button", name="Werte zurückschreiben")
    expect(button).to_be_disabled()   # there at once, still waiting for the printer
    expect(page.get_by_text("Wird aktiviert").first).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-activation.png", full_page=True)
    expect(button).to_be_enabled(timeout=12000)   # without a reload
    page.get_by_label("Fach", exact=True).select_option(label="A3 · PETG")
    button.click()
    expect(page.get_by_text("Der Drucker hat den Schreibbefehl angenommen.")).to_be_visible(timeout=5000)
    assert dev.posts[-1] == ("/api/printer/ams-filament", {"slot": 2, "echo": True}), dev.posts[-1]
    dev.result = "verification failed errno 1"
    button.click()
    expect(page.get_by_text("abgelehnt (Autorisierung). [verification failed errno 1]")).to_be_visible(timeout=5000)
    page.get_by_role("button", name="Entfernen").click()
    expect(page.get_by_label("Zertifikat (PEM)")).to_be_visible()
    expect(button).to_have_count(0)


def test_developer_mode(browser):
    dev = Device()
    dev.sign_need = "open"
    page = open_page(browser, dev, "#settings/printer")
    expect(page.get_by_text("Nein. Er nimmt Befehle ohne Zertifikat an")).to_be_visible()
    expect(page.get_by_label("Zertifikat (PEM)")).to_have_count(0)   # not needed, so not in the way
    expect(page.get_by_text("Mit der zusätzlichen Sperrliste")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-developer-mode.png", full_page=True)
    button = page.get_by_role("button", name="Werte zurückschreiben")
    expect(button).to_be_enabled()
    button.click()
    expect(page.get_by_text("Der Drucker hat den Schreibbefehl angenommen.")).to_be_visible(timeout=5000)
    page.get_by_role("button", name="Trotzdem hinterlegen").click()
    expect(page.get_by_label("Zertifikat (PEM)")).to_be_visible()
    page.get_by_role("button", name="Abbrechen").click()
    # Developer Mode switched off again at the printer: both ways are shown, without a reload.
    dev.sign_need = "signed"
    expect(page.get_by_text("Ja, dieser Drucker nimmt nur unterschriebene Befehle an.")).to_be_visible(timeout=6000)
    expect(page.get_by_text("Es gibt zwei Wege")).to_be_visible()
    expect(page.get_by_label("Zertifikat (PEM)")).to_be_visible()
    expect(button).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-two-ways.png", full_page=True)
    dev.link = "offline"
    dev.sign_need = "unknown"
    expect(page.get_by_text("Das zeigt sich, sobald er verbunden ist.")).to_be_visible(timeout=6000)


def test_forms(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/network")
    expect(page.get_by_label("Gerätename im Netz")).to_have_value("spulwart")
    page.get_by_label("Gerätename im Netz").fill("spulwart2")
    page.get_by_role("link", name="Drucker").click()
    tabs = page.get_by_role("navigation", name="Drucker einstellen")
    mine = tabs.get_by_role("link").nth(1)
    expect(mine).to_have_text("Drucker")
    mine.click()
    page.get_by_label("Name", exact=True).fill("H2")
    tabs.get_by_role("link", name="Alle Drucker").click()
    expect(page.get_by_label("Seriennummer")).to_have_count(0)
    expect(mine.get_by_title("Nicht gespeicherte Änderungen")).to_be_visible()   # input is kept, the tab says so
    mine.click()
    expect(page.get_by_label("Name", exact=True)).to_have_value("H2")
    page.get_by_role("button", name="Drucker speichern").click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    expect(mine).to_have_text("H2")
    expect(mine.get_by_title("Nicht gespeicherte Änderungen")).to_have_count(0)
    assert dev.posts == [("/api/printers/save", {"id": 0, "name": "H2", "host": "printer.test", "serial": "TEST0001"})], dev.posts
    page.get_by_role("link", name="Netzwerk").click()   # input in the other tab was kept
    expect(page.get_by_label("Gerätename im Netz")).to_have_value("spulwart2")
    expect(page.get_by_text("Nicht gespeicherte Änderungen")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-unsaved.png")
    page.get_by_role("link", name="Allgemein").click()
    page.get_by_role("link", name="Display", exact=True).click()
    page.get_by_label("Display aus nach").select_option(label="nie")
    expect(page.get_by_label("nach dem zweiten auf der anderen Seite")).to_be_checked()
    page.get_by_label("nach dem Lagerort fragen").uncheck()
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.posts[-1][1]["ask_second"] is True and dev.posts[-1][1]["ask_place"] is False, dev.posts[-1]
    assert dev.posts[-1][1]["screen_off"] == 0 and "timezone" not in dev.posts[-1][1], dev.posts[-1]   # only its own fields
    page.get_by_role("link", name="Spulen", exact=True).click()
    page.get_by_label("Nummern gelöschter Spulen wieder vergeben").check()
    expect(page.get_by_text("Entferne vorher")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-numbers.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.posts[-1] == ("/api/config", {"reuse_numbers": True}), dev.posts[-1]


def test_timezone(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/general/language")   # browser is set to New York
    region, city = page.get_by_label("Region"), page.get_by_label("Ort", exact=True)
    expect(region).to_have_value("Europe")   # rule without a city (before 0.18): Berlin
    expect(city).to_have_value("Europe/Berlin")
    page.screenshot(path=f"{OUT}/flow-timezone.png", full_page=True)
    region.select_option(label="Asien")
    save = page.get_by_role("button", name="Speichern", exact=True)
    save.click()   # without a city: the browser demands a selection
    page.wait_for_timeout(300)
    assert dev.posts == [], dev.posts
    city.select_option(label="Tokyo")
    expect(page.get_by_text("(UTC+9)")).to_be_visible()
    save.click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    body = dev.posts[-1][1]
    assert (body["timezone"], body["timezone_name"]) == ("JST-9", "Asia/Tokyo"), body
    page.get_by_role("button", name="Wie in diesem Browser: New York").click()
    expect(region).to_have_value("America")
    region.select_option(label="Europa")
    city.select_option(label="Wien")   # same rule as Berlin, but stays Vienna
    save.click()
    page.wait_for_timeout(500)
    page.reload()
    expect(city).to_have_value("Europe/Vienna")
    region.select_option(label="Eigene Regel (POSIX)")
    page.get_by_label("POSIX-Regel").fill("XYZ-3")
    save.click()
    page.wait_for_timeout(500)
    page.reload()
    expect(page.get_by_label("POSIX-Regel")).to_have_value("XYZ-3")


def test_routes(browser):
    dev = Device()
    page = open_page(browser, dev, "#update", {"width": 390, "height": 844})
    link = page.get_by_role("link", name="Update")
    expect(link).to_have_attribute("aria-current", "page")
    expect(link).to_be_in_viewport()   # visible in the scrollable bar
    page.get_by_role("button", name="Status").click()
    expect(page.locator(".unit").first).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-status-phone.png", full_page=True)
    page.get_by_role("button", name="Einstellungen").click()   # remembers the sub-tab
    expect(link).to_have_attribute("aria-current", "page")
    page = open_page(browser, dev, "")   # without an address: the first tab
    expect(page.get_by_role("navigation").get_by_role("button")).to_have_text(["Status", "Inventar", "Lager", "Statistik", "Einstellungen"])
    expect(page.get_by_role("button", name="Status")).to_have_class(re.compile("active"))
    expect(page.locator(".unit").first).to_be_visible()
    expect(page.get_by_role("heading", name="Spulwart-Gerät")).to_have_count(0)


def test_assign(browser):
    dev = Device()
    page = open_page(browser, dev, "#inventory")
    badge = page.get_by_text("nicht am Platz")
    expect(badge).to_have_count(1)   # only the spool with a storage location, not the one without
    # The slots look like those of the status page, plus the number of the spool.
    trays = page.locator(".in-printer .tray")
    expect(trays.locator(".mat")).to_have_text(["PETG", "nicht eingestellt", "leer"])
    expect(trays.locator(".num")).to_have_count(0)
    dialog = page.locator("dialog")
    def assign(slot, spool):
        slot.click()
        dialog.locator(".pick", has_text=f"#{spool} ").click()
        expect(dialog).to_have_count(0)
    assign(trays.nth(0), 1)
    expect(page.get_by_text("A1: Zugeordnet, die Werte gehen an den Drucker")).to_be_visible()
    assert ("/api/ams/assign", {"slot": 0, "spool_id": 1}) in dev.posts, dev.posts
    expect(trays.nth(0).locator(".num")).to_have_text("#1")
    expect(trays.nth(0)).to_contain_text("800 g")
    page.screenshot(path=f"{OUT}/flow-in-printer.png", full_page=True)
    trays.nth(0).click()   # with a spool: edit it, the arrows are for another one
    expect(dialog.get_by_role("heading", name="Spule 1")).to_be_visible()
    page.keyboard.press("Escape")
    expect(dialog).to_have_count(0)
    page.get_by_role("button", name="A1: Andere Spule zuweisen").click()
    expect(dialog.locator(".current")).to_contain_text("#1")
    page.keyboard.press("Escape")
    expect(dialog).to_have_count(0)
    assign(trays.nth(2), 2)
    expect(page.get_by_text("sobald die Spule im AMS steckt")).to_be_visible()
    expect(page.get_by_text("die Werte gehen an den Drucker")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-assign.png", full_page=True)


# Upload a custom profile, select it in the spool dialog, set the K value per nozzle.
def test_profile(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/printer")
    preset = {"name": "Beispiel PETG @H2C", "filament_id": "GFG99", "filament_type": ["PETG"]}
    page.get_by_label("Dateien wählen").set_input_files(
        [{"name": "a.json", "mimeType": "application/json", "buffer": json.dumps(preset).encode()},
         {"name": "b.json", "mimeType": "application/json", "buffer": json.dumps(preset | {"name": "Beispiel PLA", "filament_id": "P1234567"}).encode()}])
    expect(page.get_by_text("2 Profile übernommen.")).to_be_visible()
    page.get_by_role("button", name="Profil Beispiel PLA entfernen").click()
    expect(page.get_by_text("Beispiel PLA")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-profiles.png", full_page=True)
    page.get_by_role("button", name="Inventar", exact=True).click()
    page.get_by_role("button", name="Bearbeiten").first.click()
    field = page.get_by_label("Slicer-Profil", exact=True)
    expect(field.locator("option").first).to_have_text("automatisch: Generic PLA")
    field.select_option(label="Beispiel PETG")
    page.get_by_text("Weitere Angaben").click()
    expect(page.get_by_label("Profilname (Notiz)")).to_have_value("Beispiel PETG")
    field.select_option(label="Generic PLA")   # the name goes with the profile, as the slicer calls it
    expect(page.get_by_label("Profilname (Notiz)")).to_have_value("Generic PLA")
    field.select_option("")
    expect(page.get_by_label("Profilname (Notiz)")).to_have_value("")
    field.select_option(label="Beispiel PETG")
    k = page.get_by_label("K-Wert links, Düse 0,4")
    k.select_option(label="0,031 · PETG zwei")
    k.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-k-value.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["profile_id"] == "GFG99", body
    assert body["k"] == [{"extruder": 1, "flow": "S", "diameter": "0.4", "k": 0.031, "name": "PETG zwei"}], body["k"]


def test_spool_fields(browser):
    dev = Device()
    dev.spools[0] |= {"tag": "04a1", "tags": ["04b1"], "colors": ["#ff3030", "#30a0ff"], "alpha": [90, 255], "td": 4.5, "printed_g": 123.4, "note": "a;b"}
    dev.spools[1] |= {"empty_g": 212}
    page = open_page(browser, dev, "#inventory")
    expect(page.get_by_text("NFC ×2")).to_be_visible()
    with page.expect_download() as d:
        page.get_by_role("button", name="Als Tabelle (CSV)").click()
    csv = open(d.value.path(), encoding="utf-8").read()
    assert csv.startswith("\ufeffNummer;Anzahl;Material;Untertyp;"), csv[:60]
    assert '#ff30305a #30a0ff;4,5;' in csv and '"a;b"' in csv and "04a1 04b1" in csv, csv
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(page.get_by_text("Insgesamt gedruckt: 123,4 g")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-spool-closed.png")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0   # nothing sticks out
    page.screenshot(path=f"{OUT}/flow-spool-phone.png")
    page.set_viewport_size({"width": 1280, "height": 900})
    expect(page.locator("details .set")).to_have_text("TD 4.5 mm")       # collapsed, but visible
    page.get_by_text("Weitere Angaben").click()
    expect(page.get_by_label("TD-Wert (mm)")).to_have_value("4.5")
    page.get_by_role("button", name="Leergewicht 212 g übernehmen").click()
    dev.nfc = {"reader": "ready", "scans": 1, "present": True, "uid": "04c1", "kind": "NTAG215", "age_s": 1, "spool": None, "writable": True, "ndef": {"format": "empty"}}
    page.get_by_label("Gewogen mit Spule").fill("619")
    expect(page.get_by_text("619 g gewogen − 212 g leere Spule = 407 g Rest")).to_be_visible()
    expect(page.locator(".dlg-head")).to_contain_text("407 g")
    page.get_by_role("button", name="Als weiteren Tag dazunehmen: 04c1").click()
    expect(page.get_by_text("Erst speichern, dann beschreiben.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-spool.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["tag"] == "04a1" and body["tags"] == ["04b1", "04c1"] and body["alpha"] == [90, 255] and body["td"] == 4.5 and body["empty_g"] == 212, body


# Scale: question about a weight that does not fit, undo, bag, calibration with a check.
def test_scale(browser):
    dev = Device()
    dev.scale = {"connected": True, "calibrated": True, "stable": True, "grams": 38, "raw": 1, "auto": True, "cal_zero_set": False, "bag_g": 0, "margin_g": 15}
    page = open_page(browser, dev, "#settings/scale")
    save = page.locator(".group", has=page.locator("#scale_bag")).get_by_role("button", name="Speichern", exact=True)
    expect(page.get_by_label("Nachfragen ab (g zu schwer)")).to_have_value("15")
    expect(save).to_be_disabled()
    page.get_by_label("Nachfragen ab (g zu schwer)").fill("3")
    save.click()
    expect(page.get_by_text("Beutel 0 bis 1000 g")).to_be_visible()
    page.get_by_label("Nachfragen ab (g zu schwer)").fill("20")
    page.get_by_role("button", name="38 g von der Waage").click()
    save.click()
    settle(page, lambda: dev.scale["bag_g"] == 38)
    assert dev.scale["margin_g"] == 20, dev.scale
    expect(save).to_be_disabled()
    # Too heavy: nothing is saved until it is answered
    dev.scale |= {"grams": 874, "ask": {"kind": "heavy", "spool": 1, "grams": 874, "expected": 836}}
    alert = page.get_by_role("alert")
    expect(alert).to_contain_text("38 g mehr als erwartet (836 g)", timeout=6000)
    page.screenshot(path=f"{OUT}/flow-scale-ask.png", full_page=True)
    alert.get_by_role("button", name="Mit Beutel (38 g)").click()
    expect(page.get_by_text("Zuletzt gewogen: Spule 1, 836 g")).to_be_visible(timeout=6000)
    expect(page.get_by_text("Rest 612 g → 586 g")).to_be_visible()
    expect(page.get_by_role("button", name="Mit Beutel")).to_have_count(0)      # already subtracted
    expect(alert).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-scale-last.png", full_page=True)
    page.get_by_role("button", name="Rückgängig").click()
    expect(page.get_by_text("Rückgängig gemacht.")).to_be_visible(timeout=6000)
    expect(page.get_by_text("Zuletzt gewogen")).to_have_count(0)
    # Too light: no bag to choose; answered on the display in the meantime
    dev.scale |= {"grams": 84, "gone": True, "ask": {"kind": "light", "spool": 1, "grams": 84}}
    expect(alert).to_contain_text("nur 84 g", timeout=6000)
    expect(alert.get_by_role("button")).to_have_count(2)
    alert.get_by_role("button", name="Trotzdem speichern").click()
    expect(page.get_by_text("Geht nicht mehr")).to_be_visible(timeout=6000)
    dev.scale.pop("ask")
    # Calibration: the third step shows what the scale says now
    page.get_by_role("button", name="Nullpunkt setzen").click()
    page.get_by_label("Referenzgewicht in Gramm").fill("500")
    dev.scale["grams"] = 500
    page.get_by_role("button", name="Kalibrieren", exact=True).click()
    expect(page.get_by_text("dann 500 g zeigen")).to_be_visible(timeout=6000)
    page.get_by_role("button", name="Passt", exact=True).click()
    expect(page.get_by_text("dann 500 g zeigen")).to_have_count(0)


# Link to the public list of empty weights with pictures: only where an empty weight is missing or estimated.
def test_empty_list(browser):
    dev = Device()
    dev.update["default_url"] = "https://example.test/someone/spulwart/releases/latest/download/update.json"
    page = open_page(browser, dev, "#inventory")
    page.get_by_role("button", name="Bearbeiten").first.click()
    link = page.get_by_role("link", name="Leergewichte mit Bildern (GitHub)")
    expect(link).to_have_attribute("href", "https://example.test/someone/spulwart/blob/HEAD/docs/de/empty-spools.md")
    expect(link).to_have_attribute("rel", "noopener noreferrer")   # the other side does not learn the device's address
    expect(link).to_have_attribute("target", "_blank")             # what was entered stays
    link.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-empty-list.png")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    page.get_by_label("Leergewicht", exact=True).fill("212")
    expect(link).to_have_count(0)
    page.goto(f"{HOST}/#settings/scale")
    expect(link).to_be_visible()
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    link.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-empty-list-phone.png")
    # Without a public repository there is no link.
    dev.update["default_url"] = "https://example.test/update.json"
    page.reload()
    expect(page.get_by_role("heading", name="Spulenarten")).to_be_visible()
    pause(page, 1000)
    expect(link).to_have_count(0)


# Pictures of the spool types: chosen from the list on GitHub, shown in the list and in the spool dialog.
def test_type_photos(browser):
    dev = Device()
    dev.update["default_url"] = "https://github.com/someone/spulwart/releases/latest/download/update.json"
    dev.store["spooltypes"] = {"types": [{"name": "Pappe", "g": 212}]}
    asked, up = [], {"ok": False}
    folder = f"{os.path.dirname(os.path.abspath(__file__))}/../docs/img/spools"
    def github(route):
        asked.append(route.request)
        file = route.request.url.removeprefix("https://raw.githubusercontent.com/someone/spulwart/HEAD/docs/img/spools/")
        if not up["ok"]:
            route.abort()
        elif re.fullmatch(r"[a-z-]+\.(jpg|json)", file) and os.path.exists(f"{folder}/{file}"):
            route.fulfill(path=f"{folder}/{file}", headers={"access-control-allow-origin": "*"})
        else:
            route.fulfill(status=404, body="")
    page = open_page(browser, dev, "#settings/scale")
    page.route("https://raw.githubusercontent.com/**", github)
    choose = page.get_by_role("button", name="Bild wählen", exact=True)
    expect(choose).to_be_visible()
    pause(page, 1000)
    assert asked == [], [r.url for r in asked]       # nothing is loaded before it is wanted
    choose.click()
    expect(page.get_by_text("Die Bilder auf GitHub sind gerade nicht erreichbar.")).to_be_visible()
    up["ok"] = True
    choose.click()                                    # close and open again: next attempt
    choose.click()
    pics = page.get_by_role("group", name="Bild wählen").get_by_role("button")
    expect(pics).to_have_count(5)
    page.locator(".pics img").last.scroll_into_view_if_needed()
    page.wait_for_function("[...document.querySelectorAll('.pics img')].every((i) => i.complete && i.naturalWidth > 0)")
    page.screenshot(path=f"{OUT}/flow-type-photos.png")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.screenshot(path=f"{OUT}/flow-type-photos-phone.png")
    page.set_viewport_size({"width": 1100, "height": 900})
    # A picture fills in name and weight; another one replaces only what came from a picture
    name, g = page.get_by_label("Name", exact=True), page.get_by_label("Leergewicht", exact=True)
    pics.filter(has_text="Giantarm").click()
    expect(name).to_have_value("Giantarm schwarz 1 kg")
    expect(g).to_have_value("192")
    g.fill("195")
    page.get_by_role("button", name="Anderes Bild").click()
    pics.filter(has_text="Refill").click()
    expect(name).to_have_value("Refill-Spule weiß")
    expect(g).to_have_value("195")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_text("Spulenart „Refill-Spule weiß“ gespeichert.")).to_be_visible()
    assert dev.store["spooltypes"]["types"] == [{"name": "Pappe", "g": 212}, {"name": "Refill-Spule weiß", "g": 195, "img": "refill-white"}], dev.store
    # An existing type gets a picture and keeps its name and weight
    page.get_by_role("button", name="Bearbeiten: Pappe").click()
    choose.click()
    pics.filter(has_text="eSUN").click()
    expect(name).to_have_value("Pappe")
    page.get_by_role("button", name="Speichern", exact=True).click()
    row = page.get_by_role("listitem").filter(has_text="Pappe")
    link = row.get_by_role("link")
    expect(link).to_have_attribute("href", "https://raw.githubusercontent.com/someone/spulwart/HEAD/docs/img/spools/esun-abs.jpg")
    expect(link).to_have_attribute("rel", "noopener noreferrer")
    expect(row.get_by_role("img", name="Leere Spule: Pappe")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-type-list.png")
    # The spool dialog shows the picture of the type that matches the empty weight
    page.goto(f"{HOST}/#inventory")
    page.get_by_role("button", name="Bearbeiten").first.click()
    empty = page.get_by_label("Leergewicht", exact=True)
    empty.fill("212")
    photo = page.get_by_role("dialog").get_by_role("img", name="Leere Spule: Pappe")
    expect(photo).to_be_visible()
    photo.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-type-dialog.png")
    empty.fill("213")
    expect(photo).to_have_count(0)
    # ... and the type can be chosen by its picture there
    by_photo = page.get_by_role("button", name="Spulenart nach Bild wählen")
    by_photo.click()
    tiles = page.get_by_role("group", name="Spulenart nach Bild wählen").get_by_role("button")
    expect(tiles).to_have_text([re.compile(r"Pappe\s*212 g"), re.compile(r"Refill-Spule weiß\s*195 g")])
    page.wait_for_function("[...document.querySelectorAll('.pics img')].every((i) => i.complete && i.naturalWidth > 0)")
    tiles.last.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-type-by-photo.png")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    by_photo.scroll_into_view_if_needed()
    page.locator(".dlg-body").evaluate("(b) => b.scrollBy(0, 260)")
    page.screenshot(path=f"{OUT}/flow-type-by-photo-phone.png")
    page.set_viewport_size({"width": 1100, "height": 900})
    tiles.last.click()
    expect(empty).to_have_value("195")
    expect(page.get_by_label("Spulenart", exact=True)).to_have_value("t:Refill-Spule weiß")
    expect(page.get_by_role("dialog").get_by_role("img", name="Leere Spule: Refill-Spule weiß")).to_be_visible()
    expect(tiles).to_have_count(0)
    expect(by_photo).to_be_focused()
    by_photo.click()
    expect(tiles.last).to_have_attribute("aria-pressed", "true")
    page.get_by_role("button", name="Schließen", exact=True).click()
    # Removed again; and GitHub never learns where the request comes from
    page.goto(f"{HOST}/#settings/scale")
    page.get_by_role("button", name="Bearbeiten: Pappe").click()
    page.get_by_role("button", name="Bild entfernen").click()
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_role("listitem").filter(has_text="Pappe").get_by_role("img")).to_have_count(0)
    assert {"name": "Pappe", "g": 212} in dev.store["spooltypes"]["types"], dev.store
    assert asked and not [r.url for r in asked if "referer" in r.headers or "cookie" in r.headers]
    # No type with a picture: nothing to choose by picture
    dev.store["spooltypes"] = {"types": [{"name": "Pappe", "g": 212}]}
    page.goto(f"{HOST}/#inventory")
    page.reload()
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(page.get_by_label("Spulenart", exact=True)).to_be_visible()
    pause(page, 1000)
    expect(by_photo).to_have_count(0)
    page.goto(f"{HOST}/#settings/scale")
    # A picture that no longer exists leaves no gap, a firmware without a repository offers none
    dev.store["spooltypes"] = {"types": [{"name": "Alt", "g": 100, "img": "weg"}]}
    page.reload()
    old = page.get_by_role("listitem").filter(has_text="Alt")
    expect(old).to_be_visible()
    expect(old.get_by_role("link")).to_have_count(0)
    dev.update["default_url"] = "https://example.test/update.json"
    page.reload()
    expect(old).to_be_visible()
    pause(page, 1000)
    expect(choose).to_have_count(0)


# Opened spools: estimate the empty weight with a ruler, enter it for the whole brand.
def test_opened_spool(browser):
    dev = Device()
    for s, g in zip(dev.spools, (840, 420, 1100)):
        s |= {"gross_g": g, "remaining_g": -1}
    page = open_page(browser, dev, "#inventory")
    expect(page.get_by_text("fehlt ein gewogenes Leergewicht")).to_have_count(0)   # nothing is known yet
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(page.get_by_text("deshalb ist der Rest unbekannt")).to_be_visible()
    page.get_by_role("button", name="Mit dem Lineal schätzen").click()
    expect(page.get_by_text("Genauer wird es mit Spule 2: Sie wiegt nur noch 420 g.")).to_be_visible()
    page.get_by_role("button", name="Schließen", exact=True).click()
    page.get_by_role("button", name="Bearbeiten").nth(1).click()
    page.get_by_role("button", name="Mit dem Lineal schätzen").click()
    expect(page.get_by_text("Genauer wird es")).to_have_count(0)
    rim, winding, core = (page.locator(f"#ruler_{k}") for k in ("rim", "winding", "core"))
    rim.fill("200")
    winding.fill("80")
    core.fill("110")
    expect(page.get_by_text("Das passt nicht zusammen")).to_be_visible()
    winding.fill("110")
    core.fill("80")
    core.press("Enter")                                     # does not save the spool
    expect(page.get_by_text("Etwa 190 g Filament, die leere Spule wiegt also etwa 230 g.")).to_be_visible()
    page.locator(".ruler").scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-ruler.png")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    page.locator(".ruler").scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-ruler-phone.png")
    page.set_viewport_size({"width": 1280, "height": 900})
    page.get_by_role("button", name="230 g als geschätztes Leergewicht übernehmen").click()
    expect(page.get_by_text("Dieses Leergewicht ist geschätzt.")).to_be_visible()
    expect(page.locator(".dlg-head")).to_contain_text("≈ 190 g")
    dev.spools[1] |= {"empty_g": 230, "empty_est": True, "remaining_g": 190}
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: any(p == "/api/spool/save" for p, b in dev.posts))
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["empty_g"] == 230 and body["empty_est"] is True and body["gross_g"] == 420, body
    # The others of the brand: one click
    offer = page.locator(".fill")
    expect(offer).to_contain_text("Beispiel (1000 g): Bei 2 Spulen fehlt ein gewogenes Leergewicht (#1, #3). Für diese Marke hast du 230 g geschätzt.")
    page.screenshot(path=f"{OUT}/flow-fill-empty.png")
    offer.get_by_role("button", name="230 g eintragen").click()
    expect(page.get_by_text("Leergewicht bei 2 Spulen eingetragen.")).to_be_visible()
    expect(page.locator("tbody")).to_contain_text("≈ 190 g")
    expect(offer).to_have_count(0)
    assert ("/api/spool/fill_empty", {"id": 2}) in dev.posts, dev.posts
    # Weighed empty later: the real value is offered for the estimates; "Don't suggest" lasts beyond a reload
    dev.spools[1] |= {"empty_g": 236, "gross_g": 236, "empty_est": False, "archived": True}
    page.reload()
    expect(offer).to_contain_text("Deine anderen dieser Marke wiegen leer 236 g.")
    offer.get_by_role("button", name="Nicht vorschlagen").click()
    expect(offer).to_have_count(0)
    page.reload()
    page.wait_for_timeout(600)
    expect(offer).to_have_count(0)
    # An own value in the field is no estimate any more
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(page.get_by_text("Dieses Leergewicht ist geschätzt.")).to_be_visible()
    page.get_by_label("Leergewicht", exact=True).fill("236")
    expect(page.get_by_text("Dieses Leergewicht ist geschätzt.")).to_have_count(0)
    # Weighed on the scale: the question can be answered here too
    dev.scale = {"connected": True, "calibrated": True, "stable": True, "grams": 1238, "raw": 1, "auto": True, "cal_zero_set": False, "bag_g": 0, "margin_g": 15,
                 "last": {"seq": 1, "spool": 3, "grams": 1238, "undo": True, "bag": False, "first": {"full": 238, "usual": 230, "estimated": True}}}
    page.goto(f"{HOST}/#settings/scale")
    page.reload()
    ask = page.get_by_role("alert")
    expect(ask).to_contain_text("Spule 3: 1238 g gespeichert, das Leergewicht ist unbekannt. Ist sie neu oder angebrochen?")
    expect(ask.get_by_role("button")).to_have_text(["Neu und voll: leer 238 g", "Angebrochen: leer etwa 230 g (geschätzt)", "Später"])
    page.screenshot(path=f"{OUT}/flow-scale-first.png", full_page=True)
    ask.get_by_role("button", name="Neu und voll").click()
    expect(page.get_by_text("Leergewicht gespeichert.")).to_be_visible(timeout=6000)
    expect(ask).to_have_count(0)
    assert ("/api/scale/last", {"do": "full"}) in dev.posts, dev.posts


# New spool: color from the list, automatic empty weight, spool types.
def test_new_spool(browser):
    dev = Device()
    dev.spools[0] |= {"color_name": "Nachtblau", "empty_g": 170}
    dev.spools[1] |= {"brand": "Andere", "color_name": "Moos", "colors": ["#445522"], "empty_g": 212, "gross_g": 212}
    dev.scale = {"connected": True, "calibrated": True, "stable": True, "grams": 1172, "auto": True}
    dev.nfc = {"reader": "ready", "scans": 1, "present": True, "uid": "04c1", "kind": "NTAG215", "age_s": 1, "spool": None, "writable": True, "ndef": {"format": "empty"}}
    dev.store["spooltypes"] = {"types": [{"name": "Pappe 1 kg", "g": 147}]}
    page = open_page(browser, dev, "#inventory")
    page.get_by_role("button", name="Neue Spule").click()
    page.get_by_label("Material *").fill("PLA")
    page.get_by_label("Marke").fill("Beispiel")
    # Color: a basic color sets value and name, a color code only the value, own spools both
    page.get_by_text("Farbe aus einer Liste wählen").click()
    page.get_by_role("button", name="Türkis").click()
    expect(page.get_by_label("Farbname")).to_have_value("Türkis")
    code = page.get_by_label("Farbcode 1")
    expect(code).to_have_value("#26a69a")
    code.fill("kein Code"[:7])
    code.press("Tab")
    expect(code).to_have_value("#26a69a")
    code.fill("16C")
    code.press("Tab")
    expect(code).to_have_value("#1166cc")
    expect(page.locator("#color0")).to_have_value("#1166cc")
    page.screenshot(path=f"{OUT}/flow-color-list.png")
    page.get_by_role("button", name="Moos").click()
    expect(page.get_by_label("Farbname")).to_have_value("Moos")
    page.get_by_label("Farbname").fill("Waldgrün")
    page.get_by_role("button", name="Blau", exact=True).first.click()
    expect(page.get_by_label("Farbname")).to_have_value("Waldgrün")   # entered by hand: stays
    page.get_by_text("Farbe aus einer Liste wählen").click()
    # This spool's tag is on the reader, so the spool is on the scale: weight and empty weight fill in by themselves
    page.get_by_role("button", name="Gescannten Tag übernehmen").click()
    gross, empty = page.get_by_label("Gewogen mit Spule"), page.get_by_label("Leergewicht", exact=True)
    expect(gross).to_have_value("1172")
    expect(empty).to_have_value("172")
    expect(page.get_by_text("aus der vollen Spule berechnet")).to_be_visible()
    expect(page.locator(".dlg-head")).to_contain_text("1000 g")
    gross.fill("1300")                      # does not match the user's own spools (170 g): suggestions only
    expect(empty).to_have_value("")
    expect(page.get_by_text("Ist die Spule neu oder schon angebrochen?")).to_be_visible()
    expect(page.get_by_role("button", name="Neu und voll: leer 300 g")).to_be_visible()
    expect(page.get_by_role("button", name="Angebrochen: Leergewicht 170 g übernehmen")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-new-or-opened.png")
    gross.fill("1190")                      # 20 g more than the others: could also be an opened spool, so ask
    expect(empty).to_have_value("")
    page.get_by_role("button", name="Neu und voll: leer 190 g").click()
    expect(empty).to_have_value("190")
    expect(page.get_by_text("Ist die Spule neu oder schon angebrochen?")).to_have_count(0)
    empty.fill("")
    gross.fill("612")                       # certainly opened
    expect(page.get_by_text("deshalb ist der Rest unbekannt")).to_be_visible()
    expect(page.get_by_role("button", name="Neu und voll")).to_have_count(0)
    page.get_by_role("button", name="Angebrochen: Leergewicht 170 g übernehmen").click()
    expect(page.locator(".dlg-head")).to_contain_text("442 g")
    page.get_by_role("button", name="Schließen", exact=True).click()   # start again with an untouched form
    page.get_by_role("button", name="Neue Spule").click()
    page.get_by_label("Material *").fill("PLA")
    page.get_by_label("Marke").fill("Beispiel")
    page.get_by_text("Farbe aus einer Liste wählen").click()
    page.get_by_role("button", name="Blau", exact=True).first.click()
    page.get_by_label("Farbname").fill("Waldgrün")
    page.get_by_text("Farbe aus einer Liste wählen").click()
    page.get_by_role("button", name="Gescannten Tag übernehmen").click()
    gross.fill("1165")
    expect(empty).to_have_value("165")
    # Spool type: saved ones and those from the inventory
    kinds = page.get_by_label("Spulenart", exact=True)
    expect(kinds.locator("option")).to_have_text(["– wählen –", "Pappe 1 kg · 147 g", "Beispiel 1000 g · 170 g", "Andere 1000 g · 212 g · leer gewogen"])
    kinds.select_option(label="Pappe 1 kg · 147 g")
    expect(empty).to_have_value("147")
    gross.fill("1172")
    expect(empty).to_have_value("147")      # selected: no longer overwritten
    dev.scale["grams"] = 158
    dev.prompt = "Kunststoff dunkel"
    page.get_by_role("button", name="Leere Spule auf der Waage: 158 g").click()
    expect(empty).to_have_value("158")
    page.get_by_role("button", name="als Spulenart merken").click()
    expect(page.get_by_text("Spulenart „Kunststoff dunkel“ gespeichert.")).to_be_visible()
    expect(kinds).to_have_value("t:Kunststoff dunkel")
    kinds.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-spool-type.png")
    page.set_viewport_size({"width": 390, "height": 844})
    page.get_by_text("Farbe aus einer Liste wählen").click()
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    page.get_by_text("Farbe aus einer Liste wählen").scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-color-list-phone.png")
    page.set_viewport_size({"width": 1280, "height": 900})
    assert dev.store["spooltypes"]["types"] == [{"name": "Kunststoff dunkel", "g": 158}, {"name": "Pappe 1 kg", "g": 147}], dev.store
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: any(p == "/api/spool/save" for p, b in dev.posts))
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["empty_g"] == 158 and body["gross_g"] == 1172 and body["colors"] == ["#1565c0"] and body["color_name"] == "Waldgrün" and body["tag"] == "04c1", body
    # They are managed in the settings
    page.goto(f"{HOST}/#settings/scale")
    expect(page.get_by_text("Pappe 1 kg")).to_be_visible()
    page.get_by_role("button", name="Bearbeiten: Pappe 1 kg").click()
    page.locator("#type_g").fill("151,4")
    page.locator("section", has=page.locator("#type_g")).get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: {"name": "Pappe 1 kg", "g": 151} in dev.store["spooltypes"]["types"])
    assert len(dev.store["spooltypes"]["types"]) == 2 and {"name": "Pappe 1 kg", "g": 151} in dev.store["spooltypes"]["types"], dev.store
    page.screenshot(path=f"{OUT}/flow-spool-types.png", full_page=True)
    page.get_by_role("button", name="Entfernen: Kunststoff dunkel").click()
    settle(page, lambda: len(dev.store["spooltypes"]["types"]) == 1)
    assert dev.store["spooltypes"]["types"] == [{"name": "Pappe 1 kg", "g": 151}], dev.store


# A changed spool that sits in a slot: the page says what happens at the printer.
# Added, weighed or given a tag at the display (or in another browser): the open page follows without a reload.
def test_follow_inventory(browser):
    dev = Device()
    dev.nfc = {"scans": 1, "uid": "04aa01", "kind": "NTAG215", "present": False, "age_s": 500, "spool": None, "location": None, "writable": True}
    page = open_page(browser, dev, "#inventory")
    rows = page.locator("table tbody tr")
    expect(rows).to_have_count(3)
    pause(page, 4600)
    assert dev.spool_reads == 1, f"fetched {dev.spool_reads} times although nothing has changed"
    dev.nfc = dev.nfc | {"scans": 2, "uid": "04aa02", "present": True, "age_s": 0}
    expect(page.get_by_text("Unbekannter Tag")).to_be_visible(timeout=4000)
    dev.spools.append(dev.spools[0] | {"id": 4, "color_name": "Vom Display", "tag": "04aa02"})
    dev.generation += 1
    expect(rows).to_have_count(4, timeout=6000)
    expect(page.get_by_role("cell", name="Vom Display")).to_be_visible()
    expect(page.locator(".scan")).to_contain_text("4")
    expect(page.get_by_text("Unbekannter Tag")).to_have_count(0)
    # While a spool is being edited, the input stays.
    page.get_by_role("button", name="Bearbeiten").first.click()
    page.get_by_label("Farbname").fill("Halb getippt")
    dev.spools.append(dev.spools[0] | {"id": 5, "color_name": "Noch eine"})
    dev.generation = 7      # the device was restarted: another counter
    expect(rows).to_have_count(5, timeout=6000)
    expect(page.get_by_label("Farbname")).to_have_value("Halb getippt")
    for tab, there in (("#storage", "#6"), ("#overview", "#6")):
        other = Device()
        p2 = open_page(browser, other, tab)
        expect(p2.locator("section").first).to_be_visible()
        p2.wait_for_timeout(500)
        other.spools.append(other.spools[1] | {"id": 6, "remaining_g": 50})
        other.generation += 1
        expect(p2.get_by_role("link", name=there).first).to_be_visible(timeout=6000)


# Many spools: read in parts, shown in pages; search and sorting go over all of them. A change brings only itself.
def test_pages(browser):
    dev = Device()
    dev.spools = [dev.spools[0] | {"id": i, "color_name": f"Farbe {i}"} for i in range(1, 251)]
    asked = dev.spool_queries
    page = open_page(browser, dev, "#inventory")
    rows = page.locator("table.inv tbody tr")
    pager = page.get_by_role("navigation", name="Seiten")
    expect(page.get_by_text("250 von 250")).to_be_visible()
    expect(rows).to_have_count(20)
    assert asked == ["limit=100", "offset=100&limit=100", "offset=200&limit=100"], asked
    expect(pager).to_contain_text("Seite 1 von 13")
    expect(pager.get_by_role("button", name="Zurück")).to_be_disabled()
    page.screenshot(path=f"{OUT}/flow-pages.png", full_page=True)
    pager.get_by_role("button", name="Weiter").click()
    expect(rows.first).to_contain_text("Farbe 21")
    expect(pager).to_contain_text("(21–40)")
    # Weighed elsewhere: only this spool is sent, the page stays.
    dev.spools[24] = dev.spools[24] | {"remaining_g": 123}
    dev.generation += 1
    expect(rows.nth(4)).to_contain_text("123 g", timeout=6000)
    assert asked[3:] == ["limit=100&since=100"], asked
    expect(pager).to_contain_text("Seite 2 von 13")
    # The search finds what is on another page and starts at the first one.
    search = page.get_by_placeholder("Suchen (Material")
    search.fill('"Farbe 24"')
    expect(page.get_by_text("11 von 250")).to_be_visible()   # 24 and 240 to 249
    expect(pager).to_have_count(0)
    search.fill("")
    page.get_by_role("columnheader", name="Nr").click()
    expect(rows.first).to_contain_text("Farbe 250")
    pager.get_by_label("je Seite").select_option("0")
    expect(rows).to_have_count(250)
    pager.get_by_label("je Seite").select_option("50")
    expect(pager).to_contain_text("Seite 1 von 5")
    page.reload()
    expect(rows).to_have_count(50)   # remembered in this browser
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    pager.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-pages-phone.png")
    pager.get_by_role("button", name="Weiter").click()   # the new page starts below the header
    count = page.get_by_text("250 von 250")
    expect(count).to_be_in_viewport()
    assert count.bounding_box()["y"] >= page.locator("header").first.bounding_box()["height"], count.bounding_box()


# Materials as buttons above the list: one tap shows only this one, another tap (or "Alle") everything again.
def test_materials(browser):
    dev = Device()
    dev.spools = [dev.spools[0] | {"id": i, "material": m, "archived": m == "TPU", "color_name": f"Farbe {i}"}
                  for i, m in enumerate(["PLA"] * 25 + ["PETG"] * 3 + ["ABS", "TPU"], 1)]
    page = open_page(browser, dev, "#inventory")
    rows = page.locator("table.inv tbody tr")
    group = page.get_by_role("group", name="Material")
    expect(group.get_by_role("button")).to_have_text(["Alle", re.compile("ABS 1"), re.compile("PETG 3"), re.compile("PLA 25")])   # used up ones are not shown
    page.get_by_role("navigation", name="Seiten").get_by_role("button", name="Weiter").click()
    petg = group.get_by_role("button", name="PETG")
    petg.click()
    expect(rows).to_have_count(3)
    expect(petg).to_have_attribute("aria-pressed", "true")
    page.screenshot(path=f"{OUT}/flow-materials.png")
    petg.click()
    expect(rows).to_have_count(20)
    group.get_by_role("button", name="ABS").click()
    expect(rows).to_have_count(1)
    page.get_by_label("Aufgebrauchte zeigen").check()
    expect(group.get_by_role("button", name="TPU")).to_be_visible()
    # Saved as a view, the material becomes part of the filter.
    dev.prompt = "Nur ABS"
    page.get_by_role("button", name="Ansicht merken").click()
    expect(page.get_by_role("button", name="Nur ABS", exact=True)).to_be_visible()
    expect(rows).to_have_count(1)
    expect(group.get_by_role("button", name="Alle")).to_have_attribute("aria-pressed", "true")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.screenshot(path=f"{OUT}/flow-materials-phone.png")


def test_saved_in_slot(browser):
    dev = Device()
    dev.assigned = [{"spool_id": 1, "slot": 0, "name": "A1"}]
    page = open_page(browser, dev, "#inventory")
    for result, text in (("sent", "A1: Die Werte gehen an den Drucker."), ("printing", "A1 druckt gerade."), ("failed", "nicht erreichbar"), ("same", None)):
        dev.set_result = result
        page.get_by_role("button", name="Bearbeiten").first.click()
        page.get_by_label("Farbname").fill("Neu")
        page.get_by_role("button", name="Speichern", exact=True).click()
        expect(page.locator("dialog")).to_have_count(0)
        if text:
            expect(page.get_by_text(text)).to_be_visible()
        else:
            expect(page.get_by_text("nicht erreichbar")).to_have_count(0)


def test_small_items(browser):
    dev = Device()
    dev.locations = [{"name": "Regal A", "places": 12, "tag": "04d1"}, {"name": "Regal B", "places": 0, "tag": ""},
                     {"name": "Keller Regal ganz oben rechts", "places": 16, "tag": "04d2", "dry": True}]
    page = open_page(browser, dev, "#location=Regal%20A")   # address from the location tag
    expect(page.locator(".loc.marked h3")).to_contain_text("Regal A")
    assert page.url.endswith("#storage"), page.url
    # The pencil is small and sits at the top right of its location, also next to a name that wraps.
    for i in range(3):
        card = page.locator(".loc").nth(i)
        box, pen = card.bounding_box(), card.get_by_role("button", name="Bearbeiten: ").bounding_box()
        assert pen["width"] <= 32 and pen["height"] <= 32, pen
        assert pen["y"] - box["y"] <= 14 and box["x"] + box["width"] - pen["x"] - pen["width"] <= 16, (box, pen)
    dev.nfc = {"reader": "ready", "scans": 1, "present": True, "uid": "04d1", "kind": "NTAG215", "age_s": 1, "spool": None, "writable": True, "ndef": {"format": "empty"}}
    page.locator(".loc.marked").get_by_role("button", name="Bearbeiten").click()
    page.get_by_role("button", name="Tag beschreiben").click()
    expect(page.get_by_text("Ein Handy öffnet mit diesem Tag jetzt den Ort.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-location.png")
    page.get_by_role("button", name="Abbrechen").click()

    dev.spools[0] |= {"tag": "04a1", "tags": ["04b1"]}
    dev.nfc |= {"uid": "04a1", "spool": 1}
    page.get_by_role("button", name="Inventar", exact=True).click()
    page.get_by_role("button", name="Bearbeiten").first.click()
    page.get_by_role("button", name="Tag löschen").click()
    expect(page.get_by_text("Tag gelöscht und von der Spule gelöst.")).to_be_visible()
    expect(page.get_by_label("NFC-Tag", exact=True)).to_have_value("04b1")   # the additional tag moves up
    page.get_by_role("button", name="Abbrechen").click()
    assert [b for p, b in dev.posts if p == "/api/nfc/write"] == [{"location": "Regal A"}, {"erase": "04a1"}], dev.posts

    page.get_by_role("button", name="Status").click()
    page.get_by_text("Ereignisse", exact=True).click()
    expect(page.get_by_text("Spule 7: 12,3 g verbraucht")).to_be_visible()
    expect(page.get_by_text("Anmeldung mit falschem Passwort")).to_be_visible()
    # Start and end of a drying say how warm and damp it was in the AMS.
    expect(page.get_by_text("AMS-C: Trocknen begonnen (eingestellt 45 °C), im AMS 26 °C, Feuchte 23 %")).to_be_visible()
    expect(page.get_by_text("AMS-C: Trocknen beendet, im AMS 45 °C, Feuchte 19 %")).to_be_visible()
    # Date and time stand in one line, the texts start below each other, on a phone, too.
    before = page.viewport_size
    for size in (before, {"width": 390, "height": 844}):
        page.set_viewport_size(size)
        lines = page.evaluate("""[...document.querySelectorAll('.events li')].map((li) => { const t = li.querySelector('time'), r = document.createRange(); r.selectNodeContents(t);
          return [r.getClientRects().length, Math.round(li.querySelector('span').getBoundingClientRect().left)]; })""")
        assert lines and all(n == 1 for n, _ in lines) and len({x for _, x in lines}) == 1, (size, lines)
        assert page.evaluate("document.documentElement.scrollWidth") <= size["width"], size
        page.get_by_text("Ereignisse", exact=True).scroll_into_view_if_needed()
        page.screenshot(path=f"{OUT}/flow-events{'-phone' if size is not before else ''}.png", full_page=True)
    page.set_viewport_size(before)

    page.get_by_role("button", name="Einstellungen").click()
    page.get_by_role("link", name="Allgemein").click()
    page.get_by_role("link", name="Display", exact=True).click()
    page.get_by_label("Helligkeit: 80 %").fill("40")
    page.get_by_label("Anzeige um 180° drehen").check()
    page.screenshot(path=f"{OUT}/flow-general.png")
    page.get_by_role("button", name="Speichern", exact=True).first.click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/config"][0]
    assert body["brightness"] == 40 and body["rotated"] is True, body


def test_foreign_tags(browser):
    dev = Device()
    dev.cfg["bambu_key_set"] = False
    dev.nfc = {"reader": "ready", "scans": 1, "present": False, "uid": "", "age_s": 999}
    page = open_page(browser, dev, "#inventory")
    pause(page, 1500)
    dev.nfc = {"reader": "ready", "scans": 2, "present": True, "uid": "0a0b0c0d", "kind": "MIFARE Classic 1K", "age_s": 1, "spool": None, "writable": False,
               "ndef": {"format": "no_key"}}
    page.get_by_role("link", name="Hinterlegen").click()
    panel = page.locator("section", has=page.get_by_label("Grundschlüssel (32 Hex-Zeichen)"))
    field = panel.get_by_label("Grundschlüssel (32 Hex-Zeichen)")
    expect(panel.get_by_text("bringt deshalb keinen Schlüssel mit")).to_be_visible()
    field.fill("0001")
    panel.get_by_role("button", name="Speichern", exact=True).click()
    expect(panel.get_by_text("Das sind keine 32 Hex-Zeichen.")).to_be_visible()
    field.fill("000102030405060708090a0b0c0d0e0f")
    panel.get_by_role("button", name="Speichern", exact=True).click()
    expect(panel.get_by_text("Leg zum Prüfen eine Bambu-Spule auf den Leser.")).to_be_visible()
    expect(field).to_have_value("")
    panel.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-bambu-key.png")
    page.get_by_role("button", name="Inventar", exact=True).click()
    pause(page, 1500)
    dev.nfc |= {"scans": 3, "ndef": {"format": "bambu", "material": "PLA", "subtype": "Basic", "brand": "Bambu Lab", "colors": ["#112233", "#445566"],
                                     "label_g": 1000, "nozzle_min_c": 190, "nozzle_max_c": 230, "bambu": "A0A1A2A3A4A5A6A7A8A9AAABACADAEAF", "profile_id": "GFA00"}}
    page.get_by_role("button", name="Neue Spule aus den Tag-Daten").click()
    expect(page.get_by_label("Untertyp")).to_have_value("Basic")
    page.screenshot(path=f"{OUT}/flow-bambu-spool.png")
    page.get_by_role("dialog").get_by_role("button", name="Speichern", exact=True).click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["bambu"].startswith("A0A1") and body["tag"] == "0a0b0c0d" and body["colors"] == ["#112233", "#445566"], body
    assert body["label_g"] == 1000 and body["profile_id"] == "GFA00" and body["nozzle_max_c"] == 230, body


def settle(page, done):
    """Wait up to 3 s until the simulated device has the expected state."""
    for _ in range(60):
        if done():
            return
        page.wait_for_timeout(50)


def test_views(browser):
    dev = Device()
    dev.spools[0] |= {"material": "PETG", "remaining_g": 90, "label_g": 1000, "note": "Testnotiz", "created": 1767225600, "colors": ["#c01020"], "color_name": "Kirsche"}
    dev.spools[2] |= {"brand": "Andere Marke", "remaining_g": 400}
    page = open_page(browser, dev, "#inventory")
    rows = page.locator("table.inv tbody tr")
    expect(rows).to_have_count(3)
    search = page.get_by_placeholder("Suchen (Material, Marke, Farbe, Ort, Notiz)")
    search.fill("farbe:rot")
    expect(rows).to_have_count(1)
    search.fill("rest>300 foo:1")
    expect(rows).to_have_count(2)
    expect(page.get_by_text("„foo“ kennt der Filter nicht.")).to_be_visible()
    page.get_by_text("Filter-Hilfe").click()
    page.screenshot(path=f"{OUT}/flow-filter.png")
    page.get_by_text("Filter-Hilfe").click()
    search.fill("rest>300")
    dev.prompt = "Genug da"
    page.get_by_role("button", name="Ansicht merken").click()
    expect(page.locator(".view.on")).to_contain_text("Genug da")
    settle(page, lambda: "views" in dev.store)   # the app shows the view even before it is saved
    assert dev.store["views"]["views"] == [{"name": "Genug da", "q": "rest>300", "archived": False, "sort": {"key": "id", "dir": 1}}], dev.store
    page.get_by_text("Spalten", exact=True).click()
    expect(page.get_by_label("Farbname")).to_be_visible()
    # two clicks at the same moment: neither may overwrite the other
    page.evaluate("""() => { for (const l of document.querySelectorAll('.pop label'))
        if (['Notiz', 'Farbname'].includes(l.textContent.trim())) l.querySelector('input').click(); }""")
    settle(page, lambda: "note" in dev.store["views"]["columns"] and "color_name" not in dev.store["views"]["columns"])
    page.screenshot(path=f"{OUT}/flow-columns.png")
    assert dev.store["views"]["columns"] == ["color", "material", "brand", "remaining_g", "location", "note"], dev.store
    # Second browser: the same columns and views
    page = open_page(browser, dev, "#overview")
    expect(page.get_by_role("heading", name="Rest nach Material")).to_be_visible()
    expect(page.get_by_text("Wenig Filament (unter 150 g)")).to_be_visible()
    page.get_by_role("button", name="Anpassen").click()
    page.get_by_role("button", name="Diagramm dazu").click()
    card = page.locator(".card").last
    card.get_by_label("Wert").select_option(label="Anzahl")
    card.get_by_label("Aufgeteilt nach").select_option(label="Farbe")
    card.get_by_label("Nur diese Spulen").fill("rest>50")
    expect(card.get_by_role("heading")).to_have_text("Anzahl nach Farbe · rest>50")
    page.screenshot(path=f"{OUT}/flow-charts.png", full_page=True)
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: dev.store["views"]["charts"][-1].get("q") == "rest>50")
    assert dev.store["views"]["charts"][-1] == {"field": "color", "measure": "count", "q": "rest>50"} and len(dev.store["views"]["views"]) == 1, dev.store
    page.get_by_role("link", name="Andere Marke").click()   # the row opens the list
    expect(page.locator("table.inv tbody tr")).to_have_count(1)
    expect(page.locator("table.inv thead")).to_contain_text("Notiz")
    page = open_page(browser, dev, "#inventory", {"width": 390, "height": 844})
    expect(page.locator("table.inv tbody tr")).to_have_count(3)
    page.get_by_text("Spalten", exact=True).click()
    expect(page.locator(".pop label").first).to_be_in_viewport()      # menu visible at once
    page.get_by_label("Notiz").scroll_into_view_if_needed()
    expect(page.get_by_label("Notiz")).to_be_in_viewport(ratio=1)
    box = page.locator(".pop").first.bounding_box()
    assert box["x"] >= 0 and box["x"] + box["width"] <= 390, box      # nothing sticks out at the sides
    page.screenshot(path=f"{OUT}/flow-columns-phone.png", full_page=True)


# One column for where a spool is right now: its AMS slot or its storage location. The latter alone is optional.
def test_where_column(browser):
    dev = Device()
    dev.locations = [{"name": "Regal", "places": 12, "tag": "", "count": 3, "free": 9}]
    dev.spools[0] |= {"location": "Regal", "place": 3, "out": False}
    dev.spools[1] |= {"location": "Regal", "place": 5, "out": False}
    dev.spools[2] |= {"location": "Regal", "place": 7, "out": True}
    dev.assigned = [{"spool_id": 1, "slot": 1, "name": "A2"}]
    # Saved by an older version: location and slot next to each other, a view sorted by the slot
    dev.store["views"] = {"columns": ["material", "location", "slot"], "views": [{"name": "Fächer", "q": "", "archived": False, "sort": {"key": "slot", "dir": 1}}]}
    page = open_page(browser, dev, "#inventory")
    head, where = page.locator("table.inv thead th"), page.locator("td.where")
    expect(head).to_have_text(["Nr. ▲", "Material", "Ort", ""])
    expect(where).to_have_text(["A2", "Regal · 5", re.compile("^Regal · 7 ?nicht am Platz$")])
    expect(where.first.locator(".badge")).to_have_attribute("title", "Lagerort: Regal · 3")
    expect(page.locator("tbody tr").first.locator(".badge", has_text="A2")).to_have_count(1)   # not at the material as well
    page.get_by_role("button", name="Fächer").click()
    expect(head.nth(2)).to_have_text("Ort ▲")
    expect(page.locator("tbody td.id")).to_have_text(["1", "2", "3"])
    search = page.get_by_placeholder("Suchen (Material, Marke, Farbe, Ort, Notiz)")
    for q, found in (("ort:regal", ["2", "3"]), ("ort:a2", ["1"]), ("lagerort:regal", ["1", "2", "3"])):
        search.fill(q)
        expect(page.locator("tbody td.id")).to_have_text(found)
    page.get_by_text("Spalten", exact=True).click()
    expect(page.get_by_label("AMS-Fach")).to_have_count(0)
    page.get_by_label("Lagerort", exact=True).click()
    settle(page, lambda: dev.store["views"]["columns"] == ["material", "location", "storage"])
    page.get_by_text("Spalten", exact=True).click()
    expect(page.locator("tbody tr").first.locator("td")).to_have_text(["1", re.compile("PLA"), "A2", "Regal · 3", ""])
    page.screenshot(path=f"{OUT}/flow-where.png", full_page=True)
    page = open_page(browser, dev, "#inventory", {"width": 390, "height": 844})
    expect(where_phone := page.locator("tbody tr").first.locator("td.where")).to_have_text("A2")
    where_phone.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-where-phone.png", full_page=True)


# Drying per spool: traffic light, filter, dialog, dry location, limits.
def test_care(browser):
    now = int(time.time())
    dev = Device()
    dev.locations = [{"name": "Regal", "places": 0, "tag": "", "count": 2, "free": -1}]
    dev.spools[0] |= {"material": "PA-CF", "dried": now - 20 * 86400}
    dev.spools[1] |= {"material": "PLA", "dried": now - 100 * 86400, "kept_min": 80 * 1440, "used_at": now - 200 * 86400}
    page = open_page(browser, dev, "#inventory")
    rows = page.locator("table.inv tbody tr")
    expect(rows).to_have_count(3)
    expect(page.locator(".badge", has_text="trocknen")).to_have_count(1)
    search = page.get_by_placeholder("Suchen (Material, Marke, Farbe, Ort, Notiz)")
    for text, count in (("ist:feucht", 1), ("getrocknet>90t", 1), ("getrocknet<=90t", 1), ("benutzt>180t", 1), ("ohne:getrocknet", 1), ("dried>10d", 2), ("", 3)):
        search.fill(text)
        expect(rows).to_have_count(count)
    page.get_by_text("Spalten", exact=True).click()
    page.get_by_label("Zuletzt getrocknet").check()
    settle(page, lambda: "dried" in dev.store.get("views", {}).get("columns", []))
    page.keyboard.press("Escape")
    expect(page.locator(".dry.due")).to_have_attribute("title", "Vor 20 Tagen getrocknet")
    expect(page.locator(".dry.ok")).to_have_attribute("title", "Vor 100 Tagen getrocknet, zählt trocken gelagert wie 40")
    page.screenshot(path=f"{OUT}/flow-care.png")
    # Dialog: nothing is sent as long as the date stays, "today" counts at once
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(page.get_by_text("Vor 20 Tagen getrocknet")).to_be_visible()
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: any(p == "/api/spool/save" for p, _ in dev.posts))
    assert "dried" not in [b for p, b in dev.posts if p == "/api/spool/save"][-1], dev.posts
    page.get_by_role("button", name="Bearbeiten").first.click()
    page.get_by_role("button", name="Heute getrocknet").click()
    expect(page.locator(".dry-line")).to_have_text("Heute getrocknet")
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    page.screenshot(path=f"{OUT}/flow-care-dialog.png")
    page.set_viewport_size({"width": 1280, "height": 900})
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: "dried" in [b for p, b in dev.posts if p == "/api/spool/save"][-1])
    assert abs([b for p, b in dev.posts if p == "/api/spool/save"][-1]["dried"] - now) < 86400, dev.posts
    # Location
    page = open_page(browser, dev, "#storage")
    page.get_by_role("button", name="Bearbeiten").first.click()
    page.get_by_label("Trocken gelagert").check()
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: any(p == "/api/location/save" for p, _ in dev.posts))
    assert [b for p, b in dev.posts if p == "/api/location/save"][0]["dry"] is True, dev.posts
    expect(page.locator(".badge", has_text="trocken")).to_be_visible()
    # Overview with the limits; red never before yellow
    page = open_page(browser, dev, "#overview")
    card = page.locator(".card", has=page.get_by_role("heading", name="bitte trocknen"))
    expect(card.locator("li")).to_have_count(1)
    # The spool without a date is named, too; the link shows exactly this one in the inventory
    card.get_by_role("link", name="1 Spule ohne Datum", exact=True).click()
    expect(page.locator("table.inv tbody tr")).to_have_count(1)
    expect(page.get_by_placeholder("Suchen (Material, Marke, Farbe, Ort, Notiz)")).to_have_value("ohne:getrocknet -ist:vorrat")
    page.go_back()
    card.get_by_text("Fristen in Tagen").click()
    page.screenshot(path=f"{OUT}/flow-care-overview.png", full_page=True)
    field = card.get_by_label("PA, PVA: bald (gelb)")
    field.fill("30")
    field.press("Tab")
    settle(page, lambda: dev.store["views"].get("care", {}).get("nylon") == [30, 30])
    expect(card.locator("li")).to_have_count(0)
    field.fill("0")
    field.press("Tab")
    expect(field).to_have_value("30")
    assert dev.store["views"]["care"] == {"nylon": [30, 30], "petg": [30, 60], "abs": [60, 120], "pla": [90, 180]}, dev.store


def test_stock(browser):
    dev = Device()
    dev.spools[2] |= {"count": 5, "remaining_g": 1000}
    page = open_page(browser, dev, "#overview")
    expect(page.get_by_text("6,6 kg").first).to_be_visible()   # 0,8 + 0,8 + 5 x 1
    page.get_by_role("button", name="Inventar", exact=True).click()
    expect(page.get_by_text("5 ×")).to_be_visible()
    page.locator(".in-printer .tray").first.click()
    expect(page.locator("dialog .pick")).to_have_count(2)   # two spools, no stock
    page.keyboard.press("Escape")
    expect(page.locator("dialog")).to_have_count(0)
    # In every row a pencil as large as the icons next to it; its name is in the tooltip and for screen readers.
    pens = page.locator("td.actions").get_by_role("button", name="Bearbeiten", exact=True)
    expect(pens).to_have_count(3)
    for i in range(3):
        pen, copy = pens.nth(i).bounding_box(), page.locator("td.actions").nth(i).get_by_role("button", name="Duplizieren").bounding_box()
        assert (pen["width"], pen["height"], pen["y"]) == (copy["width"], copy["height"], copy["y"]), (pen, copy)
        assert pens.nth(i).get_attribute("title") == "Bearbeiten"
        assert pen["x"] == pens.first.bounding_box()["x"], pen   # all pencils below each other: "Abteilen" stands left of them
    split = page.get_by_role("button", name="Abteilen").bounding_box()
    assert split["x"] + split["width"] < pens.last.bounding_box()["x"], split
    expect(page.locator("td.actions").filter(has_text="Bearbeiten")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-stock.png", full_page=True)
    # Asks first: declined, nothing happens.
    dev.accept = False
    page.get_by_role("button", name="Abteilen").click()
    assert dev.asked == ["Eine Spule aus Vorrat 3 entnehmen und als eigene Spule anlegen? Danach noch im Vorrat: 4."], dev.asked
    page.wait_for_timeout(200)
    assert "/api/spool/split" not in [p for p, _ in dev.posts], dev.posts
    expect(page.locator("dialog")).to_have_count(0)
    expect(page.get_by_text("5 ×")).to_be_visible()
    dev.accept = True
    page.get_by_role("button", name="Abteilen").click()
    expect(page.get_by_role("heading", name="Spule 4")).to_be_visible()
    page.get_by_role("button", name="Abbrechen").click()
    expect(page.get_by_text("4 ×")).to_be_visible()
    page.get_by_role("button", name="Neue Spule").click()
    page.get_by_label("Material *").fill("PLA")
    page.get_by_label("Anzahl Spulen").fill("3")
    expect(page.get_by_label("NFC-Tag", exact=True)).to_have_count(0)
    expect(page.get_by_text("Zum Benutzen eine abteilen")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-stock-new.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert body["count"] == 3 and body["tag"] == "" and body["gross_g"] == -1, body


# Deleting a spool in its dialog: in the inventory and on the status page.
def test_delete_in_dialog(browser):
    dev = Device()
    dev.spools[2] |= {"count": 5, "remaining_g": 1000}
    dev.assigned = [{"spool_id": 2, "slot": 1, "name": "A2"}]
    page = open_page(browser, dev, "#inventory")
    rows, dialog = page.locator("table tbody tr"), page.locator("dialog")
    expect(rows).to_have_count(3)
    page.get_by_role("button", name="Neue Spule").click()
    expect(dialog.get_by_role("button", name="Löschen")).to_have_count(0)   # nothing to delete yet
    page.get_by_role("button", name="Abbrechen").click()
    dev.accept = False
    page.get_by_role("button", name="Bearbeiten").first.click()
    dialog.get_by_role("button", name="Löschen").click()
    assert dev.asked == ["Spule 1 löschen?"], dev.asked
    expect(dialog).to_be_visible()
    assert "/api/spool/delete" not in [p for p, _ in dev.posts], dev.posts
    page.screenshot(path=f"{OUT}/flow-delete-dialog.png")
    dev.accept = True
    dialog.get_by_role("button", name="Löschen").click()
    expect(dialog).to_have_count(0)
    expect(rows).to_have_count(2)
    # A stock says how many spools go with it, in the list, too. One that is gone already: the dialog says so.
    dev.accept = False
    page.get_by_role("button", name="Löschen").last.click()
    page.get_by_role("button", name="Bearbeiten").last.click()
    dev.accept = True
    gone, dev.spools = dev.spools, dev.spools[:1]
    dialog.get_by_role("button", name="Löschen").click()
    assert dev.asked[-2:] == ["Vorrat 3 mit allen 5 Spulen löschen?"] * 2, dev.asked
    expect(dialog.locator(".msg.err")).to_be_visible()
    page.get_by_role("button", name="Abbrechen").click()
    dev.spools = gone
    page.get_by_role("button", name="Status", exact=True).click()
    page.get_by_title(re.compile(r"Spule bearbeiten \(#2\)")).click()
    dialog.get_by_role("button", name="Löschen").click()
    expect(dialog).to_have_count(0)
    expect(page.get_by_title(re.compile(r"Spule bearbeiten"))).to_have_count(0)
    assert [b["id"] for p, b in dev.posts if p == "/api/spool/delete"] == [1, 3, 2], dev.posts


# The number of a spool in Storage and Statistics edits it right there, the page stays (user, 2026-12-29).
def test_edit_in_place(browser):
    for tab, name in (("#storage", "Lager"), ("#overview", "Statistik")):
        dev = Device()
        dev.locations = [{"name": "Regal A", "places": 12, "tag": ""}]
        dev.spools[0] |= {"location": "Regal A", "place": 3, "remaining_g": 60, "weigh_needed": False}
        dev.assigned = [{"spool_id": 1, "slot": 0, "name": "A1"}]
        dev.set_result, dev.keeps = "sent", True
        page = open_page(browser, dev, tab)
        link, dialog = page.get_by_role("link", name="#1", exact=True).first, page.locator("dialog")
        link.click()
        expect(dialog.get_by_role("heading", name="Spule 1")).to_contain_text("A1")
        page.get_by_role("button", name="Abbrechen").click()
        expect(dialog).to_have_count(0)
        assert not [p for p, _ in dev.posts if p.startswith("/api/spool")] and page.url.endswith(tab), (dev.posts, page.url)
        link.click()
        page.get_by_label("Farbname").fill("Anders")
        page.screenshot(path=f"{OUT}/flow-edit-{tab[1:]}.png")
        dialog.get_by_role("button", name="Speichern", exact=True).click()
        expect(dialog).to_have_count(0)
        expect(page.get_by_text("Anders").first).to_be_visible()   # at once, not only with the next look at the device
        expect(page.get_by_text("A1: Die Werte gehen an den Drucker.")).to_be_visible()
        expect(page.get_by_role("button", name=name, exact=True)).to_have_class(re.compile("active"))
        assert page.url.endswith(tab), page.url
        # In a new tab it still opens in the inventory, as the address of a label does.
        assert link.get_attribute("href") == "#spool=1"
        link.click()
        dialog.get_by_role("button", name="Löschen").click()
        expect(dialog).to_have_count(0)
        expect(page.get_by_role("link", name="#1", exact=True)).to_have_count(0)
        assert page.url.endswith(tab), page.url


def past(now=None):
    """History of a spool as the device sends it: the oldest entry first."""
    at = lambda days, h, m: int(((now or datetime.now(ZoneInfo("America/New_York"))).replace(hour=h, minute=m, second=0, microsecond=0) - timedelta(days=days)).timestamp())
    a1 = {"slot": 0, "where": "A1", "ams": "AMS-A"}
    return [
        {"kind": "created", "time": at(11, 14, 5), "to": "Trockenbox", "left_g": 1000},
        {"kind": "moved", "time": at(9, 19, 15), "from": "Trockenbox", "to": "Regal", "place": 3},
        {"kind": "loaded", "time": at(8, 10, 30), "from": "Regal", "from_place": 3} | a1,
        {"kind": "printed", "time": at(7, 16, 48), "name": "Drache", "delta_g": -211, "left_g": 789} | a1,
        {"kind": "printed", "time": at(5, 11, 36), "name": "Gehäuse", "failed": True, "layer": 84, "layers": 210, "delta_g": -12, "left_g": 777} | a1,
        {"kind": "stored", "time": at(2, 18, 20), "to": "Regal", "place": 3},
        {"kind": "unloaded", "time": at(2, 18, 20), "minutes": 6 * 1440 + 470, "rh_min": 19, "rh_max": 34, "rh_avg": 26} | a1,
        {"kind": "weighed", "time": at(2, 18, 24), "gross_g": 968, "delta_g": -4, "left_g": 773},
        {"kind": "loaded", "time": at(1, 8, 52), "from": "Regal", "from_place": 3} | a1,
        {"kind": "dried", "time": at(1, 10, 2), "minutes": 70, "temp": 45, "too_short": True} | a1,
        {"kind": "dried", "time": at(1, 21, 40), "minutes": 480, "temp": 45, "rh_before": 34, "rh_after": 22} | a1,
        {"kind": "printed", "time": at(0, 8, 14), "name": "Halterung", "delta_g": -31.4, "left_g": 742} | a1,
    ]


# What happened to a spool: a tab in its window (user, 2026-12-29).
def test_history(browser):
    dev = Device()
    dev.past = past()
    page = open_page(browser, dev, "#inventory", viewport={"width": 1000, "height": 860})
    page.get_by_role("button", name="Neue Spule").click()
    expect(page.get_by_role("tab")).to_have_count(0)   # nothing has happened to it yet
    page.get_by_role("button", name="Abbrechen").click()
    page.get_by_role("button", name="Bearbeiten").first.click()
    dialog = page.locator("dialog")
    page.get_by_label("Farbname").fill("Halb getippt")
    assert dev.past_reads == [], "read although nobody looks at it"
    dialog.get_by_role("tab", name="Verlauf").click()
    rows = dialog.locator(".list li")
    expect(rows).to_have_count(12)
    expect(rows.nth(0)).to_contain_text("Gedruckt Halterung")
    expect(rows.nth(0)).to_contain_text("−31 g")
    expect(rows.nth(0)).to_contain_text("742 g")
    expect(rows.nth(1)).to_contain_text("8 h bei 45°")
    expect(rows.nth(1)).to_contain_text("AMS-A · Feuchte 34 → 22 %")
    expect(rows.nth(2)).to_have_class(re.compile("warn"))
    expect(rows.nth(4)).to_contain_text("4 g weniger als berechnet")
    expect(rows.nth(5)).to_contain_text("Eingelagert Regal · Platz 3")   # after it had left the AMS
    expect(rows.nth(6)).to_contain_text("Feuchte 19 bis 34 %, im Mittel 26 %")
    expect(rows.locator(".d", has_text=re.compile(r"\d"))).to_have_count(8)   # each day once
    expect(dialog.get_by_role("button", name="Speichern", exact=True)).to_be_hidden()
    expect(dialog.get_by_text("Je Spule bleiben etwa die letzten 100 Einträge.", exact=True)).to_be_visible()
    dialog.screenshot(path=f"{OUT}/flow-history.png")
    for name, count in (("Verbrauch", 5), ("Trocknen", 3), ("Ort", 6), ("Alles", 12)):
        dialog.get_by_role("button", name=name, exact=True).click()
        expect(rows).to_have_count(count)
    # Another entry meanwhile: shown by itself
    dev.past.append({"kind": "emptied", "time": dev.past[-1]["time"] + 60, "left_g": 700})
    dev.generation += 1
    expect(rows).to_have_count(13, timeout=6000)
    # What was entered before is still there, also after a look at the history.
    dialog.get_by_role("tab", name="Angaben").click()
    expect(page.get_by_label("Farbname")).to_have_value("Halb getippt")
    expect(dialog.get_by_role("button", name="Speichern", exact=True)).to_be_visible()
    dialog.get_by_role("tab", name="Verlauf").click()
    dialog.get_by_role("button", name="Schließen", exact=True).last.click()
    expect(dialog).to_have_count(0)

    # On a phone nothing sticks out; no entries yet, and a spool that is gone
    phone = open_page(browser, dev, "#inventory", viewport={"width": 390, "height": 860})
    phone.get_by_role("button", name="Bearbeiten").first.click()
    dialog = phone.locator("dialog")
    dialog.get_by_role("tab", name="Verlauf").click()
    expect(dialog.locator(".list li")).to_have_count(13)
    expect(dialog.locator(".list .l").first).to_be_hidden()
    assert phone.evaluate("(() => { const b = document.querySelector('.dlg-body'); return b.scrollWidth - b.clientWidth; })()") <= 0
    dialog.screenshot(path=f"{OUT}/flow-history-phone.png")
    dialog.get_by_role("button", name="Schließen", exact=True).last.click()
    dev.past = []
    phone.get_by_role("button", name="Bearbeiten").first.click()
    dialog.get_by_role("tab", name="Verlauf").click()
    expect(dialog.get_by_text("Noch keine Einträge.")).to_be_visible()
    expect(dialog.get_by_text("Aufgezeichnet wird seit Version 0.46.3.")).to_be_visible()
    dialog.get_by_role("button", name="Schließen", exact=True).last.click()
    dev.past = None
    phone.get_by_role("button", name="Bearbeiten").first.click()
    dialog.get_by_role("tab", name="Verlauf").click()
    expect(dialog.locator(".msg.err")).to_be_visible()


# A stock takes one place per spool, next to each other.
def test_stock_places(browser):
    dev = Device()
    dev.locations = [{"name": "Regal", "places": 12, "tag": "", "count": 7, "free": 5}]
    dev.spools[1] |= {"place": 5, "out": False}
    dev.spools[2] |= {"count": 6, "remaining_g": 1000, "place": 7}
    page = open_page(browser, dev, "#storage")
    expect(page.locator(".loc .place")).to_have_text(["5", "7–12"])
    line = page.locator(".loc .hint")
    expect(line).to_have_text(["7 Spulen · 5 Plätze frei: Nr. 1–4, 6"])   # how many and which ones in one line
    page.screenshot(path=f"{OUT}/flow-stock-places.png")
    for places, first, text in ((6, 6, "1 Spule · voll"), (7, 6, "1 Spule · 1 Platz frei: Nr. 7"), (50, 0, "1 Spule · 50 Plätze frei")):
        d2 = Device()
        d2.locations = [{"name": "Regal", "places": places, "tag": "", "count": 1, "free": places - first}]
        d2.spools = [d2.spools[0] | {"location": "Regal", "count": 6, "place": 1 if first else 0, "out": False}]
        p2 = open_page(browser, d2, "#storage")
        expect(p2.locator(".loc .hint")).to_have_text([text])
        p2.close()
    page.get_by_role("button", name="Inventar", exact=True).click()
    expect(page.locator("td.where", has_text="7–12")).to_be_visible()
    page.get_by_role("button", name="Neue Spule").click()
    page.get_by_label("Material *").fill("PLA")
    page.get_by_label("Anzahl Spulen").fill("3")
    page.get_by_label("Lagerort", exact=True).select_option("Regal")
    page.get_by_role("button", name="Platz 1–3 nehmen").click()
    expect(page.get_by_text("Belegt Platz 1–3.")).to_be_visible()
    page.get_by_label("Platz (1–12)").fill("3")
    expect(page.get_by_text("Ab diesem Platz sind keine 3 Plätze nebeneinander frei.")).to_be_visible()
    page.get_by_label("Platz (1–12)").scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-stock-places-dialog.png")
    page.get_by_label("Anzahl Spulen").fill("5")
    page.get_by_label("Platz (1–12)").fill("")
    expect(page.get_by_text("Für 5 Spulen sind nicht genug Plätze nebeneinander frei.")).to_be_visible()
    page.get_by_label("Anzahl Spulen").fill("1")
    page.get_by_role("button", name="Platz 1 nehmen").click()
    page.get_by_role("button", name="Speichern", exact=True).click()
    settle(page, lambda: any(p == "/api/spool/save" for p, _ in dev.posts))
    assert [b for p, b in dev.posts if p == "/api/spool/save"][0]["place"] == 1, dev.posts


def test_staged(browser):
    dev = Device()
    dev.staged = {"spool_id": 2, "source": "scanned"}
    page = open_page(browser, dev, "#inventory")
    expect(page.get_by_text("Spule #2 ist bereit")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-ready.png", full_page=True)
    dev.staged |= {"slot": 2, "name": "A3"}
    expect(page.get_by_text("Spule #2 steckt in A3")).to_be_visible(timeout=8000)   # next poll
    dev.staged = None
    expect(page.get_by_text("Spule #2 steckt")).to_have_count(0, timeout=8000)


def test_control(browser):
    dev = Device()
    dev.job, dev.control = "RUNNING", "locked"
    page = open_page(browser, dev, "#status")
    expect(page.get_by_text("Steuern ist gesperrt")).to_be_visible()
    expect(page.get_by_role("button", name="Stopp")).to_have_count(0)
    expect(page.locator(".tray.active")).to_have_count(1)      # frame: loaded in the extruder
    expect(page.locator(".tray").nth(2)).to_have_class(re.compile("active"))
    page.screenshot(path=f"{OUT}/flow-control-blocked.png", full_page=True)
    page.get_by_role("link", name="Freigeben").click()
    field = page.get_by_label("ohne Anmeldung erlauben")
    field.fill("falsch-1")
    field.press("Enter")   # does not submit the surrounding form
    expect(page.get_by_text("Passwort falsch.")).to_be_visible()
    assert not [p for p, _ in dev.posts if p == "/api/config"], dev.posts
    field.fill("dummy-pass-1")
    page.screenshot(path=f"{OUT}/flow-control-allow.png", full_page=True)
    page.get_by_role("button", name="Erlauben").click()
    expect(page.get_by_role("button", name="Wieder sperren")).to_be_visible()
    page.get_by_role("button", name="Status", exact=True).click()
    page.get_by_role("button", name="Pause", exact=True).click()
    expect(page.get_by_text("Der Drucker hat den Befehl angenommen.")).to_be_visible(timeout=5000)
    page.screenshot(path=f"{OUT}/flow-control.png", full_page=True)
    dev.result = "failed errno 1"
    page.get_by_role("button", name="Fortsetzen").click()
    expect(page.get_by_text("Der Drucker hat abgelehnt: failed errno 1")).to_be_visible(timeout=5000)
    page.get_by_role("button", name="Stopp").click()
    expect(page.get_by_role("button", name="Stopp")).to_have_count(0, timeout=5000)
    actions = [b["action"] for p, b in dev.posts if p == "/api/printer/control"]
    assert actions == ["pause", "resume", "stop"], actions
    # The cancelled print stands in the history: the printer itself is ready again.
    expect(page.locator(".head .state")).to_have_text("bereit")


# Open web access, but this browser is still signed in: don't show it as unlocked, don't ask for a password.
def test_control_signed_in(browser):
    dev = Device()
    dev.control, dev.signed_in = "locked", True
    page = open_page(browser, dev, "#settings/general")
    expect(page.get_by_text("nur in Browsern, die angemeldet sind")).to_be_visible()
    expect(page.get_by_role("button", name="Wieder sperren")).to_have_count(0)
    page.get_by_role("button", name="Erlauben").click()
    expect(page.get_by_role("button", name="Wieder sperren")).to_be_visible()
    assert dev.posts[-1] == ("/api/session/control", {"allow": True}), dev.posts[-1]
    page.get_by_role("button", name="Wieder sperren").click()
    expect(page.get_by_text("nur in Browsern, die angemeldet sind")).to_be_visible()


def test_access(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/access")   # address from before 0.41
    expect(page.get_by_role("link", name="API", exact=True)).to_have_attribute("aria-current", "page")
    expect(page.locator(".keys li", has_text="Hausautomation")).to_be_visible()
    create = page.get_by_role("button", name="Schlüssel anlegen")
    expect(create).to_be_disabled()
    page.get_by_label("Wofür?").fill("Skript")
    page.get_by_label("Passwort dieses Geräts").fill("falsch-falsch")
    page.get_by_label("darf auch ändern").check()
    create.click()
    expect(page.get_by_role("alert")).to_be_visible()
    expect(page.get_by_label("Neuer Schlüssel")).to_have_count(0)
    page.get_by_label("Passwort dieses Geräts").fill("dummy-pass-1")
    create.click()
    expect(page.get_by_label("Neuer Schlüssel")).to_have_value("swk_" + "0123456789abcdef" * 2)
    expect(page.get_by_role("alert")).to_have_count(0)
    expect(page.locator(".keys li")).to_have_count(2)
    page.screenshot(path=f"{OUT}/flow-access.png", full_page=True)
    page.locator(".keys li", has_text="Skript").get_by_role("button", name="Löschen").click()
    expect(page.locator(".keys li")).to_have_count(1)
    expect(page.get_by_label("Neuer Schlüssel")).to_have_count(0)
    for name in ("Home Assistant", "Regallicht"):
        page.get_by_role("link", name=name, exact=True).click()
        expect(page.get_by_role("heading", name=name, exact=True)).to_be_visible()
    page.get_by_role("link", name="Allgemein", exact=True).click()
    page.screenshot(path=f"{OUT}/flow-general-web.png", full_page=True)
    page.get_by_role("button", name="HTTPS einschalten").click()
    expect(page.get_by_text("Gespeichert").first).to_be_visible()
    assert dev.posts[-1] == ("/api/https", {"enabled": True}), dev.posts[-1]
    page = open_page(browser, dev, "#settings/general/web", {"width": 390, "height": 844})
    expect(page.get_by_text("HTTPS ist an.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-access-phone.png", full_page=True)
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.get_by_role("button", name="Neues Zertifikat").click()
    page.wait_for_timeout(200)
    assert dev.posts[-1] == ("/api/https", {"renew": True}), dev.posts[-1]


# The console with its two places for the firmware, repository, guide and licenses. The address of the repository
# comes from the built-in update source.
def test_info(browser):
    dev = Device()
    dev.update["default_url"] = "https://example.test/someone/spulwart/releases/latest/download/update.json"
    page = open_page(browser, dev, "#settings/log", {"width": 390, "height": 844})
    page.get_by_role("link", name="Info", exact=True).click()
    expect(page.get_by_role("heading", level=2)).to_have_text(["Spulwart-Gerät", "Info"])
    expect(page.get_by_text("0.0.0")).to_have_count(1)   # only in the upper section
    expect(page.get_by_text("-80 dBm · Kanal 6")).to_be_visible()
    page.get_by_role("button", name="WLAN neu verbinden").click()
    expect(page.get_by_text("sucht den stärksten Access Point")).to_be_visible()
    assert ("/api/wifi/reconnect", {}) in dev.posts, dev.posts
    # Both places of the firmware, and which one is running.
    expect(page.get_by_text("Ein Update kommt immer in den Bereich")).to_be_hidden()   # only on demand
    page.get_by_text("Technische Details").click()
    places = page.get_by_role("list").filter(has_text="ota_0").get_by_role("listitem")
    expect(places).to_have_text([re.compile(r"ota_0\s*0\.38\.0\s*bereit"), re.compile(r"ota_1\s*0\.39\.0\s*aktiv")])
    expect(page.get_by_text("Ein Update kommt immer in den Bereich")).to_be_visible()
    repo = "https://example.test/someone/spulwart"
    for name, url in (("Projektseite", repo), ("Anleitung", f"{repo}/blob/HEAD/docs/de/guide.md"), ("Veröffentlichte Versionen", f"{repo}/releases")):
        link = page.get_by_role("link", name=name, exact=True)
        expect(link).to_have_attribute("href", url)
        expect(link).to_have_attribute("rel", "noopener noreferrer")   # the other side does not learn the device's address
    expect(page.get_by_text("PolyForm Noncommercial")).to_be_visible()
    expect(page.get_by_role("link", name="Lizenzen anzeigen")).to_have_attribute("href", "/licenses")
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.screenshot(path=f"{OUT}/flow-info-phone.png", full_page=True)
    # What is wrong with reader and scale, with the remedy.
    dev.finding = "loose"
    expect(page.get_by_text("Die Waage setzt aus")).to_be_visible(timeout=6000)
    expect(page.get_by_text("meist ein Wackelkontakt")).to_be_visible()
    dev.finding = "scale"   # perhaps there is none: only on demand
    expect(page.get_by_text("Keine Waage gefunden")).to_be_visible(timeout=6000)
    expect(page.get_by_text("Hast du keine Waage eingebaut")).to_be_hidden()
    page.get_by_text("Keine Waage gefunden").click()
    expect(page.get_by_text("Hast du keine Waage eingebaut")).to_be_visible()
    # A source that does not belong to a repository: no links that lead nowhere.
    dev = Device()
    dev.update["default_url"] = "https://example.test/update.json"
    page = open_page(browser, dev, "#settings/info")
    expect(page.get_by_role("link", name="Lizenzen anzeigen")).to_be_visible()
    expect(page.get_by_text("0.0.0")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-info.png", full_page=True)
    expect(page.get_by_text("Projekt auf GitHub")).to_have_count(0)


def test_update_source(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/update")
    # Without an own source: the built-in one, with the daily search that can be switched off.
    expect(page.get_by_text("Eingebaute Quelle")).to_be_visible()
    expect(page.get_by_text("fedcba9876543210")).to_be_visible()
    auto = page.get_by_label("Einmal am Tag nach einer neuen Version sehen")
    expect(auto).to_be_checked()
    auto.uncheck()
    settle(page, lambda: dev.posts[-1:] == [("/api/update/auto", {"on": False})])
    expect(auto).not_to_be_checked()
    page.get_by_role("button", name="Eigene Quelle").click()
    save = page.get_by_role("button", name="Speichern", exact=True)
    page.get_by_label("Adresse der Datei").fill("http://example.test/update.json")
    expect(save).to_be_disabled()                       # no key yet
    page.get_by_label("Öffentlicher Schlüssel").fill(PEM % ("PUBLIC KEY", "PUBLIC KEY"))
    save.click()
    expect(page.get_by_text("muss mit https:// beginnen")).to_be_visible()
    page.get_by_label("Adresse der Datei").fill("https://example.test/update.json")
    save.click()
    expect(page.get_by_text("0123456789abcdef")).to_be_visible()
    expect(page.get_by_text("Eingebaute Quelle")).to_have_count(0)
    dev.source = "upd_signature"
    page.get_by_role("button", name="Nach Update suchen").click()
    expect(page.get_by_text("Die Signatur stimmt nicht")).to_be_visible(timeout=5000)
    expect(page.get_by_role("button", name="Einspielen")).to_have_count(0)
    dev.source = "current"
    page.get_by_role("button", name="Nach Update suchen").click()
    expect(page.get_by_text("schon die neueste Version")).to_be_visible(timeout=5000)
    expect(page.get_by_role("button", name="Einspielen")).to_have_count(0)
    dev.source = "available"
    page.get_by_role("button", name="Nach Update suchen").click()
    expect(page.get_by_text("Version 9.9.9 ist da")).to_be_visible(timeout=5000)
    page.screenshot(path=f"{OUT}/flow-update.png", full_page=True)
    page.get_by_role("button", name="Einspielen").click()
    expect(page.get_by_text("Verbindung zur Quelle wird aufgebaut")).to_be_visible()   # no "0 %" for seconds
    expect(page.get_by_text("60 %")).to_be_visible(timeout=5000)
    expect(page.locator(".msg.ok")).to_be_visible(timeout=8000)
    assert [p for p, _ in dev.posts].count("/api/update/install") == 1, dev.posts
    # Back to the built-in source.
    dev.update |= {"phase": "idle"}
    page = open_page(browser, dev, "#settings/update")
    page.get_by_role("button", name="Quelle ändern").click()
    page.get_by_role("button", name="Zurück zur eingebauten Quelle").click()
    expect(page.get_by_text("Eingebaute Quelle")).to_be_visible()
    assert dev.posts[-1] == ("/api/update/source", {"url": ""}), dev.posts[-1]


# Console log: parts are joined, filter by level, only after signing in.
def test_log(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/log")
    box = page.locator("pre")
    expect(box).to_contain_text("Active slot 0000 -> 0100 at layer 89", timeout=6000)
    expect(box.locator("span")).to_have_count(5)
    expect(box.locator("span.E")).to_have_text("E (300) usage: bad\n")
    page.get_by_label("Zeigen").select_option("W")
    expect(box.locator("span")).to_have_count(3)                 # the warning with its second line, the error
    expect(box).to_contain_text("more of it")
    page.get_by_label("Zeigen").select_option("E")
    expect(box.locator("span")).to_have_count(1)
    page.get_by_label("Zeigen").select_option("")
    dev.log.append("I (500) usage: Refill: filament 1 goes on from slot 0100 at layer 89")
    expect(box.locator("span")).to_have_count(6, timeout=6000)   # follows by itself
    with page.expect_download() as got:
        page.get_by_role("button", name="Herunterladen").click()
    assert got.value.suggested_filename == "spulwart-log.txt"
    page.screenshot(path=f"{OUT}/flow-log.png", full_page=True)
    dev.cfg["web_open"] = True   # web access without a password: readable without a sign-in
    page = open_page(browser, dev, "#settings/log")
    expect(page.locator("pre")).to_contain_text("Active slot 0000 -> 0100 at layer 89", timeout=6000)
    expect(page.locator(".msg.err")).to_have_count(0)


# Second printer: add, switch (status, control, slots), K values per printer, remove.
def test_printer_swap(browser):
    # A different serial number is a different printer: the page asks before the device forgets the old one.
    dev = Device()
    page = open_page(browser, dev, "#settings/printer/0")
    form = page.locator("section.one")
    expect(form.get_by_label("Seriennummer")).to_have_value("TEST0001")
    form.get_by_label("Seriennummer").fill("TEST0009")
    dev.accept = False
    form.get_by_role("button", name="Drucker speichern").click()
    settle(page, lambda: len(dev.asked) == 1)
    assert "anderer Drucker" in dev.asked[0] and "Steckdosen bleiben" in dev.asked[0], dev.asked
    assert dev.posts == [], dev.posts
    dev.accept = True
    form.get_by_role("button", name="Drucker speichern").click()
    expect(form.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.posts == [("/api/printers/save", {"id": 0, "name": "Drucker", "host": "printer.test", "serial": "TEST0009"})], dev.posts
    # Only the name: nothing to ask.
    form.get_by_label("Name", exact=True).fill("H2")
    form.get_by_role("button", name="Drucker speichern").click()
    settle(page, lambda: len(dev.posts) == 2)
    assert dev.posts[-1][1]["name"] == "H2" and len(dev.asked) == 2, (dev.posts, dev.asked)


def test_printers(browser):
    dev = Device()
    page = open_page(browser, dev, "#status")
    expect(page.get_by_role("heading", name="Drucker", exact=True)).to_be_visible()
    expect(page.get_by_role("group", name="Drucker wählen")).to_have_count(0)   # with one printer there is nothing to select
    page.get_by_role("button", name="Einstellungen").click()
    page.get_by_role("link", name="Drucker").click()
    # First tab: what applies to all printers. Then one per printer, then the form to add one.
    tabs = page.get_by_role("navigation", name="Drucker einstellen")
    expect(tabs.get_by_role("link")).to_have_text(["Alle Drucker", "Drucker", "+ Drucker hinzufügen"])
    expect(tabs.get_by_role("link", name="Alle Drucker")).to_have_attribute("aria-current", "page")
    expect(page.get_by_role("heading", name="Drucker-Schreibzugriff")).to_be_visible()
    expect(page.get_by_label("Seriennummer")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-all-printers.png", full_page=True)
    tabs.get_by_role("link", name="Drucker hinzufügen").click()
    form = page.locator("section.one")
    expect(page.get_by_role("heading", name="Drucker-Schreibzugriff")).to_have_count(0)
    form.get_by_role("button", name="Abbrechen").click()
    expect(tabs.get_by_role("link", name="Alle Drucker")).to_have_attribute("aria-current", "page")
    tabs.get_by_role("link", name="Drucker hinzufügen").click()
    expect(form.get_by_label("Adresse des Shelly")).to_have_count(0)   # only once the printer exists
    form.get_by_label("Name", exact=True).fill("Zweitdrucker")
    form.get_by_label("Adresse").fill("zwei.test")
    form.get_by_label("Seriennummer").fill("TEST0001")
    form.get_by_label("Zugangscode").fill("dummy")
    form.get_by_role("button", name="Drucker speichern").click()
    expect(form.get_by_text("mit dieser Seriennummer")).to_be_visible()
    form.get_by_label("Seriennummer").fill("TEST0002")
    form.get_by_role("button", name="Drucker speichern").click()
    expect(form.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.posts[-1] == ("/api/printers/save", {"name": "Zweitdrucker", "host": "zwei.test", "serial": "TEST0002", "code": "dummy"}), dev.posts[-1]
    # The new printer has its own tab, which is open now.
    expect(tabs.get_by_role("link", name="Zweitdrucker")).to_have_attribute("aria-current", "page")
    assert page.url.endswith("#settings/printer/1"), page.url
    expect(form.get_by_role("heading", name="Zweitdrucker")).to_be_visible()
    hide = form.get_by_label("Externe Spulen ausblenden")
    hide.check()
    settle(page, lambda: dev.posts[-1] == ("/api/printers/options", {"id": 1, "hide_external": True}))
    page.screenshot(path=f"{OUT}/flow-printer.png", full_page=True)
    # On a phone the tabs scroll, the page does not; the open one is in view.
    page.set_viewport_size({"width": 390, "height": 780})
    page.reload()
    expect(tabs.get_by_role("link", name="Zweitdrucker")).to_be_in_viewport(ratio=1)
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth"), "page is wider than the phone"
    page.screenshot(path=f"{OUT}/flow-printer-phone.png")
    page.set_viewport_size({"width": 1280, "height": 900})
    tabs.get_by_role("link", name="Drucker", exact=True).click()
    expect(form.get_by_label("Seriennummer")).to_have_value("TEST0001")
    expect(hide).not_to_be_checked()
    expect(form.get_by_role("button", name="Entfernen …")).to_have_count(0)   # the first one stays
    page.get_by_role("button", name="Status").click()
    group = page.get_by_role("group", name="Drucker wählen")
    group.get_by_role("button", name="Zweitdrucker").click()
    expect(page.get_by_text("Anderes Teil")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-two-printers.png", full_page=True)
    page.get_by_role("button", name="Fortsetzen").click()
    page.wait_for_timeout(300)
    assert dev.posts[-1] == ("/api/printer/control?printer=1", {"action": "resume"}), dev.posts[-1]
    page.get_by_role("button", name="Inventar", exact=True).click()   # the selection applies here too
    expect(page.locator(".in-printer .tray .mat").first).to_have_text("ABS")
    page.locator(".in-printer .tray").first.click()
    page.locator("dialog .pick", has_text="#1 ").click()
    page.wait_for_timeout(300)
    assert ("/api/ams/assign", {"slot": 16, "spool_id": 1}) in dev.posts, dev.posts
    page.get_by_role("button", name="Bearbeiten").first.click()
    page.get_by_label("Slicer-Profil", exact=True).select_option(label="Generic PETG")
    k = page.get_by_label("Zweitdrucker · K-Wert links, Düse 0,4")
    k.select_option(label="0,031 · PETG zwei")
    k.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-k-two-printers.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    page.wait_for_timeout(300)
    body = [b for p, b in dev.posts if p == "/api/spool/save"][0]
    assert (body["profile_id"], body["slicer_profile"]) == ("GFG99", "Generic PETG"), body
    assert body["k"] == [{"printer": 1, "extruder": 1, "flow": "S", "diameter": "0.4", "k": 0.031, "name": "PETG zwei"}], body["k"]
    page.get_by_role("button", name="Einstellungen").click()
    expect(tabs.get_by_role("link", name="Drucker", exact=True)).to_have_attribute("aria-current", "page")   # still the tab opened last
    tabs.get_by_role("link", name="Zweitdrucker").click()
    form.get_by_role("button", name="Entfernen …").click()
    expect(form.get_by_text("Drucker entfernt.")).to_be_visible()
    expect(tabs.get_by_role("link")).to_have_text(["Alle Drucker", "Drucker", "+ Drucker hinzufügen"])
    expect(form.get_by_label("Seriennummer")).to_have_value("TEST0001")
    page.get_by_role("button", name="Status").click()
    expect(page.get_by_role("heading", name="Drucker", exact=True)).to_be_visible()   # the first one applies again
    expect(group).to_have_count(0)

    # Nothing set up yet: straight to the form, without "cancel".
    dev = Device()
    dev.printers = []
    page = open_page(browser, dev, "#settings/printer")
    expect(page.locator("section.one").get_by_label("Seriennummer")).to_have_value("")
    expect(page.get_by_role("button", name="Abbrechen")).to_have_count(0)


# Smart plug of the printer: set up, switch off with confirmation, switch off after the print.
def test_plug(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/printer/0")
    page.get_by_label("Adresse des Shelly").fill("https://plug.test")
    page.get_by_role("button", name="Steckdose speichern").click()
    expect(page.get_by_text("ohne https")).to_be_visible()
    page.get_by_label("Adresse des Shelly").fill("http://plug.test/")
    page.get_by_label("Passwort (nur falls gesetzt)").fill("dummy-pass-1")
    page.get_by_role("button", name="Steckdose speichern").click()
    expect(page.get_by_text("Shelly der Generation 1, Steckdose an, 22 W")).to_be_visible()
    expect(page.get_by_label("Adresse des Shelly")).to_have_value("plug.test")
    assert dev.posts[-1] == ("/api/plug", {"printer": 0, "host": "http://plug.test/", "pass": "dummy-pass-1"}), dev.posts[-1]
    page.screenshot(path=f"{OUT}/flow-plug-setup.png", full_page=True)
    page.get_by_role("button", name="Passwort vergessen").click()
    expect(page.get_by_text("Passwort gelöscht.")).to_be_visible()
    page.get_by_role("button", name="Steckdose speichern").click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug", {"printer": 0, "host": "plug.test"}), dev.posts[-1]
    # Cold and finished: switch off after a confirmation, switch on without one.
    asked = []
    page.on("dialog", lambda d: asked.append(d.message))
    page.get_by_role("button", name="Status", exact=True).click()
    expect(page.get_by_text("Steckdose: an · 22 W")).to_be_visible()
    page.get_by_role("button", name="Drucker ausschalten").click()
    expect(page.get_by_text("Steckdose: aus")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug/switch", {"printer": 0, "on": False, "confirm": True}), dev.posts[-1]
    assert len(asked) == 1 and "nicht erreichbar" not in asked[0], asked
    page.screenshot(path=f"{OUT}/flow-plug-off.png")
    page.get_by_role("button", name="Drucker einschalten").click()
    expect(page.get_by_text("Steckdose: an · 22 W")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug/switch", {"printer": 0, "on": True}) and len(asked) == 1, dev.posts[-1]
    # AMS HT with a plug of its own: set up in the menu, switched on the status page, not while it dries.
    dev.ht = [{"unit": 128, "name": "AMS HT-A", "host": "", "pass_set": False}]
    page.get_by_role("button", name="Einstellungen").click()
    ht = page.locator("form", has=page.get_by_role("heading", name="Steckdose AMS HT-A (Shelly)"))
    ht.get_by_label("Adresse des Shelly").fill("ht.test")
    ht.get_by_role("button", name="Steckdose speichern").click()
    expect(ht.get_by_text("Shelly der Generation 1, Steckdose an, 3,2 W")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug", {"printer": 0, "unit": 128, "host": "ht.test"}), dev.posts[-1]
    page.screenshot(path=f"{OUT}/flow-plug-ht-setup.png", full_page=True)
    page.get_by_role("button", name="Status", exact=True).click()
    expect(page.get_by_text("Steckdose AMS HT-A: an · 3,2 W")).to_be_visible()
    page.get_by_role("button", name="AMS HT-A ausschalten").click()
    expect(page.get_by_text("Steckdose AMS HT-A: aus")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug/switch", {"printer": 0, "unit": 128, "on": False, "confirm": True}), dev.posts[-1]
    assert asked.pop() == "AMS HT-A ausschalten? Die Steckdose wird stromlos.", asked
    page.screenshot(path=f"{OUT}/flow-plug-ht.png")
    page.get_by_role("button", name="AMS HT-A einschalten").click()
    # An AMS 2 Pro may have an adapter: nothing to fill in until then. This one hangs on the plug of the AMS HT.
    dev.ht.insert(0, {"unit": 1, "name": "AMS-B", "host": "", "pass_set": False})
    page.get_by_role("button", name="Einstellungen").click()
    two = page.locator("form", has=page.get_by_role("heading", name="Netzteil AMS-B"))
    expect(two.get_by_label("Hat ein eigenes Netzteil")).not_to_be_checked()
    expect(two.get_by_role("button")).to_have_count(0)
    two.get_by_label("Hat ein eigenes Netzteil").check()
    expect(two.get_by_role("button", name="Steckdose speichern")).to_be_disabled()   # no address yet
    expect(two.get_by_label("Adresse des Shelly")).to_be_visible()
    two.get_by_label("Welcher Shelly?").select_option(label="Derselbe wie AMS HT-A")
    expect(two.get_by_label("Adresse des Shelly")).to_have_count(0)
    two.get_by_role("button", name="Steckdose speichern").click()
    expect(two.get_by_text("Gespeichert")).to_be_visible()
    assert dev.posts[-1] == ("/api/plug", {"printer": 0, "unit": 1, "same": 128}), dev.posts[-1]
    pause(page, 1800)   # the next answers of the device do not reset it
    expect(two.get_by_label("Welcher Shelly?")).to_have_value("128")
    page.screenshot(path=f"{OUT}/flow-plug-shared-setup.png", full_page=True)
    page.get_by_role("button", name="Status", exact=True).click()
    expect(page.get_by_text("Steckdose AMS-B + AMS HT-A: an · 3,2 W")).to_be_visible()   # one plug, one button
    expect(page.get_by_role("button", name="AMS-B + AMS HT-A ausschalten")).to_have_count(1)
    page.screenshot(path=f"{OUT}/flow-plug-shared.png")
    page.get_by_role("button", name="Einstellungen").click()
    two.get_by_label("Hat ein eigenes Netzteil").uncheck()
    two.get_by_role("button", name="Steckdose speichern").click()
    expect(two.get_by_role("button")).to_have_count(0)
    assert dev.posts[-1] == ("/api/plug", {"printer": 0, "unit": 1, "host": ""}), dev.posts[-1]
    dev.ht.pop(0)
    page.get_by_role("button", name="Status", exact=True).click()
    dev.ht[0]["block"] = "drying"
    expect(page.get_by_text("Das AMS trocknet gerade Filament.")).to_be_visible(timeout=8000)
    expect(page.get_by_role("button", name="AMS HT-A ausschalten")).to_have_count(0)
    # Printing: only "after the print", can be undone.
    dev.job, dev.plug["block"] = "RUNNING", "printing"
    expect(page.get_by_role("button", name="Nach dem Druck ausschalten")).to_be_visible(timeout=8000)
    expect(page.get_by_role("button", name="Drucker ausschalten")).to_have_count(0)
    page.get_by_role("button", name="Nach dem Druck ausschalten").click()
    expect(page.get_by_text("Schaltet nach dem Druck aus")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-plug-after-print.png")
    page.get_by_role("button", name="Nicht ausschalten").click()
    expect(page.get_by_role("button", name="Nach dem Druck ausschalten")).to_be_visible()
    # Finished, but hot.
    dev.job, dev.plug["block"] = "FINISH", "hot"
    expect(page.get_by_text("Die Düse ist noch heiß (180 °C).")).to_be_visible(timeout=8000)
    expect(page.get_by_role("button", name="Ausschalten, sobald möglich")).to_be_visible()
    # Printer not reachable, a print was running last: the confirmation says so.
    dev.job, dev.link, dev.plug["block"] = "RUNNING", "offline", ""
    page.get_by_role("button", name="Drucker ausschalten").click(timeout=8000)
    expect(page.get_by_text("Steckdose: aus")).to_be_visible()
    assert len(asked) == 2 and "nicht erreichbar" in asked[1] and "lief ein Druck" in asked[1], asked
    # Locked (web access without password): state yes, buttons no.
    dev.control = "locked"
    expect(page.get_by_text("Steuern ist gesperrt").first).to_be_visible(timeout=8000)
    expect(page.get_by_role("button", name="Drucker einschalten")).to_have_count(0)


# List of the last prints: columns, an entry from before the clock was set, narrow layout; external spools can be hidden.
def test_usage(browser):
    dev = Device()
    dev.external = [{"id": 255, "slot": 4080, "loaded": True, "material": "TPU", "color": "#a03050"}]
    done = {"source": "gcode", "outcome": "finished", "items": [{"spool": 1, "g": 41.26}]}
    dev.history = [done | {"name": "Halterung mit einem sehr langen Namen fuer die Werkbank", "source": "layers", "items": [{"spool": 1, "g": 12.0}, {"spool": 2, "g": 3.04}, {"spool": 3, "g": 101.5}]},
                   done | {"name": "Deckel", "time": 1767600000}, done | {"name": "Wuerfel", "time": 1767500000, "outcome": "failed", "percent": 37, "items": [{"spool": 2, "weigh": True}]}]
    # A refill: the spool that ran empty and the one that took over, each with its part.
    dev.history.insert(0, done | {"name": "Nachschub", "time": 1767700000, "items": [{"spool": 4, "g": 23.0, "emptied": True}, {"spool": 5, "g": 31.5, "from_layer": 89}]})
    dev.usage_current = {"active": True, "name": "Laufend", "plate": 1, "percent": 50, "source": "file", "file": "a.3mf", "layers": "ready", "layer": 100, "layer_count": 185,
                         "lines": [{"slot": 0, "slot_name": "A1", "filament": 1, "spool": 4, "grams": 60, "live_g": 23.0, "exact": True},
                                   {"slot": 256, "slot_name": "B1", "filament": 1, "spool": 5, "grams": 60, "live_g": 4.5, "exact": True, "from_layer": 89, "runout": True}],
                         "mapping": [0], "switches": []}
    page = open_page(browser, dev, "#status")
    expect(page.get_by_text("Nachschub ab Schicht 89, Spule davor leer gemeldet")).to_be_visible()
    rows = page.locator(".usage-hist li")
    expect(rows).to_have_count(4)
    expect(rows.first.locator(".badge").first).to_contain_text("#4 −23 g (leer)")
    expect(rows.first.locator(".badge").nth(1)).to_contain_text("ab Schicht 89")
    page.screenshot(path=f"{OUT}/flow-usage-refill.png", full_page=True)
    dev.history.pop(0)
    dev.usage_current = {"active": False}
    page = open_page(browser, dev, "#status")
    rows = page.locator(".usage-hist li")
    expect(rows).to_have_count(3)
    expect(rows.first).to_contain_text("Zeit unbekannt")
    dev.history[2]["name"] = ""      # started from the printer's storage, file not found
    expect(rows.nth(2)).to_contain_text("Druck ohne Namen", timeout=8000)
    left = [rows.nth(i).locator(".what").bounding_box()["x"] for i in range(3)]
    assert max(left) - min(left) < 1, left   # one column
    expect(page.get_by_text("Extern", exact=True)).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-usage.png", full_page=True)
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    rows.first.scroll_into_view_if_needed()
    page.screenshot(path=f"{OUT}/flow-usage-phone.png")
    dev.printers[0]["hide_external"] = True
    expect(page.get_by_text("Extern", exact=True)).to_have_count(0, timeout=8000)


# Shelf light: enter the address, LEDs at the location, show a spool on the shelf.
def test_drying(browser):
    dev = Device()
    page = open_page(browser, dev, "#status")
    expect(page.get_by_text("AMS-A", exact=True)).to_be_visible()
    expect(page.get_by_role("button", name="Trocknen", exact=True)).to_have_count(0)   # AMS without heater
    dev.dry = {"temp": 45, "hours": 12, "min_temp": 45, "max_temp": 50, "limit_slot": "A4", "limit_material": "PLA"}
    page.get_by_role("button", name="Trocknen", exact=True).click(timeout=5000)
    dlg = page.get_by_role("dialog")
    expect(dlg.get_by_text("Höchstens 50 °C, weil in A4 PLA steckt.")).to_be_visible()
    temp = dlg.get_by_label("Temperatur")
    assert (temp.get_attribute("max"), temp.input_value()) == ("50", "45")
    temp.fill("50")
    dlg.get_by_label("Dauer").fill("8")
    page.screenshot(path=f"{OUT}/flow-drying.png")
    # The printer rejects: the code is shown, nothing runs. A report in between leaves the selection alone.
    dev.result = "fail 1800_C06C"
    dlg.get_by_role("button", name="Trocknen starten").click()
    expect(dlg.get_by_text("Der Drucker hat abgelehnt: fail 1800_C06C")).to_be_visible(timeout=5000)
    assert dev.posts[-1] == ("/api/printer/drying", {"unit": 0, "temp": 50, "hours": 8}), dev.posts[-1]
    # Obstacle according to the printer: a hint, trying is still allowed.
    dev.dry |= {"why": "adapter"}
    expect(dlg.get_by_text("eigenes Netzteil")).to_be_visible(timeout=5000)
    dev.dry.pop("why")
    dev.result = "success"
    dlg.get_by_role("button", name="Trocknen starten").click()
    expect(dlg.get_by_text("Der Drucker hat angenommen.")).to_be_visible(timeout=5000)
    dev.dry = dev.dry_next
    expect(dlg.get_by_text("trocknet noch 7:59 h")).to_be_visible(timeout=5000)
    expect(dlg.get_by_text("50 °C für 8 h")).to_be_visible()
    expect(dlg.get_by_text("Der Drucker hat angenommen.")).to_have_count(0)
    page.screenshot(path=f"{OUT}/flow-drying-now.png")
    dlg.get_by_role("button", name="Trocknen beenden").click()
    settle(page, lambda: dev.posts[-1] == ("/api/printer/drying", {"unit": 0, "stop": True}))
    dev.dry = dev.dry_next
    expect(dlg.get_by_role("button", name="Trocknen starten")).to_be_visible(timeout=5000)
    # Control locked: starting is not possible, the way to unlock it is shown.
    dev.control = "locked"
    expect(dlg.get_by_role("button", name="Trocknen starten")).to_be_disabled(timeout=5000)
    expect(dlg.get_by_role("link", name="Freigeben")).to_be_visible()
    dlg.locator(".dlg-foot").get_by_role("button", name="Schließen").click()
    expect(dlg).to_have_count(0)
    # On the phone the button fits into the AMS header.
    dev.dry |= {"left_min": 719}
    page.set_viewport_size({"width": 390, "height": 844})
    expect(page.get_by_role("button", name="trocknet noch 11:59 h")).to_be_visible(timeout=5000)
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.screenshot(path=f"{OUT}/flow-drying-phone.png", full_page=True)


# Automatic drying: switch and target in the settings, approve and stop in the printer tile, course in the dialog.
def test_autodry_locked(browser):
    # Web access without a password and control not allowed: the drying settings can be read, not changed.
    dev = Device()
    dev.dry = {"temp": 45, "hours": 12, "min_temp": 45, "max_temp": 50, "limit_slot": "A4", "limit_material": "PLA"}
    dev.control, dev.auto = "locked", {"on": True}
    page = open_page(browser, dev, "#settings/printer/0")
    box = page.get_by_label("Feuchte überwachen und Trocknen vorschlagen")
    expect(box).to_be_checked()
    expect(box).to_be_disabled()
    expect(page.get_by_label("Ziel für AMS-A")).to_be_disabled()
    expect(page.get_by_role("button", name="Zeitplan speichern")).to_be_disabled()
    expect(page.get_by_text("Steuern ist gesperrt").first).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-autodry-locked.png", full_page=True)
    assert not [p for p, _ in dev.posts if p == "/api/drying/settings"], dev.posts


# Status page: the humidity is gray up to the target, orange above it, red from the limit of the schedule on.
def test_humidity_color(browser):
    dev = Device()   # reports 44 %
    dev.dry = {"temp": 45, "hours": 12, "min_temp": 45, "max_temp": 50, "limit_slot": "A4", "limit_material": "PLA"}
    page = open_page(browser, dev, "#status")
    rh = page.get_by_text("44 %", exact=True)
    expect(rh).to_be_visible(timeout=5000)
    color = lambda name: page.evaluate("""(name) => { const e = document.body.appendChild(document.createElement('i'));
        e.style.color = `var(${name})`; const c = getComputedStyle(e).color; e.remove(); return c; }""", name)
    dim, warn, bad = color("--dim"), color("--warn"), color("--bad")
    assert len({dim, warn, bad}) == 3
    expect(rh).to_have_css("color", dim)   # automatic drying is off: nothing to compare with
    assert rh.get_attribute("title") is None
    dev.auto = {"on": True, "due": 0, "queued": 0, "stuck": 0, "cooling": 0, "ready": True, "plan": "auto", "margin": 5}
    for goal, want in ((40, warn), (35, bad), (45, dim)):
        dev.auto_unit = {"phase": "idle", "goal": goal}
        expect(rh).to_have_attribute("title", f"Ziel {goal} %, zu feucht ab {goal + 5} %", timeout=5000)
        expect(rh).to_have_css("color", want)
        # The line below agrees with the color.
        line = "Automatik: Überwachung läuft. Zu feucht: AMS-A (44 %, Ziel 35 %)." if want == bad else "Automatik: Überwachung läuft, kein AMS ist zu feucht."
        expect(page.get_by_text(line, exact=True)).to_be_visible()
        page.screenshot(path=f"{OUT}/flow-humidity-{goal}.png", full_page=True)


def test_autodry(browser):
    dev = Device()
    dev.dry = {"temp": 45, "hours": 12, "min_temp": 45, "max_temp": 50, "limit_slot": "A4", "limit_material": "PLA"}
    page = open_page(browser, dev, "#settings/printer/0")
    box = page.get_by_label("Feuchte überwachen und Trocknen vorschlagen")
    expect(box).not_to_be_checked()
    box.check()
    settle(page, lambda: dev.posts[-1] == ("/api/drying/settings", {"printer": 0, "on": True}))
    goal = page.get_by_label("Ziel für AMS-A")
    expect(goal.locator("option:checked")).to_have_text("nach Material (20 %)")
    goal.select_option("25")
    settle(page, lambda: dev.posts[-1] == ("/api/drying/settings", {"printer": 0, "unit": 0, "goal": 25}))
    # Schedule: by itself on chosen days, or after an approval; what the device would reject is not sent.
    page.get_by_label("Nach Zeitplan trocknen").check()
    expect(page.get_by_text("Ohne Steckdose (Shelly) muss der Drucker")).to_be_visible()
    expect(page.get_by_text("ohne dass jemand zustimmt")).to_be_visible()
    page.get_by_label("Bis", exact=True).fill("01:00")
    page.get_by_role("button", name="Zeitplan speichern").click()
    expect(page.get_by_text("mindestens drei Stunden")).to_be_visible()
    page.get_by_label("Bis", exact=True).fill("06:30")
    expect(page.get_by_text("mindestens drei Stunden")).to_have_count(0)
    for day in ("Samstag", "Sonntag"):
        page.get_by_label(day).uncheck()
    page.get_by_label("Erst ab").select_option(label="20 Prozentpunkten über dem Ziel")
    page.screenshot(path=f"{OUT}/flow-autodry-settings.png", full_page=True)
    page.get_by_role("button", name="Zeitplan speichern").click()
    plan = {"on": True, "ask": False, "days": 31, "from": 1380, "to": 390, "margin": 20}
    settle(page, lambda: dev.posts[-1] == ("/api/drying/settings", {"printer": 0, "plan": plan}))
    page.get_by_label("Was trocknet im Zeitfenster?").select_option(label="Nur was ich vorher freigegeben habe")
    expect(page.get_by_label("Samstag")).to_have_count(0)
    expect(page.get_by_text("ohne dass jemand zustimmt")).to_have_count(0)
    page.get_by_role("button", name="Zeitplan speichern").click()
    settle(page, lambda: dev.posts[-1] == ("/api/drying/settings", {"printer": 0, "plan": plan | {"ask": True}}))

    # Too damp: names the AMS, one tap approves. On, but nothing due: no notice.
    page = open_page(browser, dev, "#status")
    expect(page.get_by_role("button", name="Trocknen", exact=True)).to_be_visible(timeout=5000)
    expect(page.get_by_role("button", name="Trocknen freigeben")).to_have_count(0)
    # Watching is visible, too: all dry enough, or since when an AMS is too damp.
    dev.auto_unit = {"phase": "idle", "goal": 40}
    expect(page.get_by_text("Überwachung läuft, kein AMS ist zu feucht.")).to_be_visible(timeout=5000)
    dev.auto_unit = {"phase": "idle", "goal": 25, "due_at": 1800000000}
    expect(page.get_by_text("AMS-A (44 %, Ziel 25 %): Bleibt es so, kommt der Vorschlag um")).to_be_visible(timeout=5000)
    page.screenshot(path=f"{OUT}/flow-autodry-pending.png", full_page=True)
    dev.auto = {"on": True, "due": 1, "queued": 0, "stuck": 0, "cooling": 0, "ready": True}
    dev.auto_unit = {"phase": "due", "goal": 25, "note": "stopped"}
    expect(page.get_by_text("AMS-A (44 %, Ziel 25 %)")).to_be_visible(timeout=5000)
    expect(page.get_by_text("Das letzte Trocknen wurde vorzeitig beendet.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-autodry-due.png", full_page=True)
    page.get_by_role("button", name="Trocknen freigeben").click()
    settle(page, lambda: dev.posts[-1] == ("/api/drying/run", {"printer": 0, "go": True}))
    # Schedule: names the next window; also while the printer is off, then it is switched on for it.
    night = datetime.now(ZoneInfo("America/New_York")).replace(hour=23, minute=0, second=0, microsecond=0) + timedelta(days=1)
    window = {"from": int(night.timestamp()), "to": int((night + timedelta(hours=7)).timestamp())}
    dev.auto = {"on": True, "due": 0, "queued": 1, "stuck": 0, "cooling": 0, "ready": False, "plan": "ask", "margin": 15, "wait_window": True} | window
    dev.auto_unit = {"phase": "queued", "goal": 25}
    expect(page.get_by_text("AMS-A freigegeben. Es geht im nächsten Zeitfenster los.")).to_be_visible(timeout=5000)
    expect(page.get_by_text("Nächstes Zeitfenster morgen von 23:00 bis 06:00 Uhr. Dann trocknet, was du freigegeben hast.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-autodry-window.png", full_page=True)
    dev.link = "offline"
    dev.auto |= {"plan": "auto", "queued": 0, "wait_window": False}
    dev.auto_unit = {"phase": "due", "goal": 25}
    expect(page.get_by_text("mindestens 15 Prozentpunkte über dem Ziel")).to_be_visible(timeout=5000)
    expect(page.get_by_role("button", name="Trocknen freigeben")).to_be_visible()
    dev.auto |= {"powered": True, "from": int(time.time()) - 60}
    expect(page.get_by_text("Spulwart hat den Drucker dafür eingeschaltet")).to_be_visible(timeout=5000)
    page.screenshot(path=f"{OUT}/flow-autodry-offline.png", full_page=True)
    dev.link = "online"
    # Waiting for the printer, then drying; stopping works in both.
    dev.auto = {"on": True, "due": 0, "queued": 1, "stuck": 0, "cooling": 0, "ready": False}
    dev.auto_unit = {"phase": "queued", "goal": 25}
    expect(page.get_by_text("sobald der Drucker frei ist")).to_be_visible(timeout=5000)
    dev.auto = {"on": True, "due": 0, "queued": 0, "stuck": 0, "cooling": 0, "ready": True}
    dev.auto_unit = {"phase": "drying", "goal": 25, "heating": True}
    dev.dry |= {"left_min": 719}
    expect(page.get_by_text("AMS-A trocknet.")).to_be_visible(timeout=5000)
    page.get_by_role("button", name="Automatik anhalten").click()
    settle(page, lambda: dev.posts[-1] == ("/api/drying/run", {"printer": 0, "go": False}))
    # Target missed in every stage: advice instead of more heating.
    dev.dry.pop("left_min")
    dev.auto = {"on": True, "due": 0, "queued": 0, "stuck": 1, "cooling": 0, "ready": True}
    dev.auto_unit = {"phase": "stuck", "goal": 25, "pass": 4}
    expect(page.get_by_text("Trockenmittel tauschen")).to_be_visible(timeout=5000)
    page.get_by_role("button", name="Erledigt").click()
    settle(page, lambda: dev.posts[-1] == ("/api/drying/run", {"printer": 0, "unit": 0, "retry": True}))
    # Control locked: the way to unlock it instead of the button.
    dev.auto_unit = {"phase": "due", "goal": 25}
    dev.control = "locked"
    expect(page.get_by_text("Zu feucht:")).to_be_visible(timeout=5000)
    expect(page.get_by_role("button", name="Trocknen freigeben")).to_have_count(0)
    # Course in the dialog, single values with the pointer or the arrow keys; fits on the phone.
    page.get_by_role("button", name="Trocknen", exact=True).click()
    chart = page.get_by_role("dialog").get_by_role("img", name="Luftfeuchte der letzten Tage")
    expect(chart).to_be_visible(timeout=5000)
    chart.hover(position={"x": 100, "y": 50})
    expect(page.get_by_role("dialog").locator("output")).to_contain_text("%")
    page.screenshot(path=f"{OUT}/flow-autodry-chart.png")
    page.mouse.move(0, 0)   # otherwise the resized chart moves away below the pointer and clears the value at some point
    expect(page.get_by_role("dialog").locator("output")).to_have_text("")
    page.set_viewport_size({"width": 390, "height": 844})
    chart.focus()
    page.keyboard.press("ArrowLeft")
    expect(page.get_by_role("dialog").locator("output")).to_contain_text("26 %")
    page.screenshot(path=f"{OUT}/flow-autodry-phone.png")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")


# Order of the storage locations: buttons, alphabetical, dragging; saved only at the end.
def test_location_order(browser):
    dev = Device()
    dev.locations = [{"name": n, "places": 0, "tag": "", "count": 0, "free": -1} for n in ("Regal 10", "Kiste", "Regal 2")]
    page = open_page(browser, dev, "#storage")
    cards = page.locator(".loc h3")
    expect(cards).to_have_text(["Regal 10", "Kiste", "Regal 2"])
    page.get_by_role("button", name="Anordnen").click()
    dialog = page.get_by_role("dialog")
    names = dialog.locator("li .name")
    expect(dialog.get_by_role("button", name="Nach oben: Regal 10")).to_be_disabled()
    expect(dialog.get_by_role("button", name="Nach unten: Regal 2")).to_be_disabled()
    dialog.get_by_role("button", name="Nach oben: Regal 2").click()
    expect(names).to_have_text(["Regal 10", "Regal 2", "Kiste"])
    page.keyboard.press("Enter")   # the focus has moved along
    expect(names).to_have_text(["Regal 2", "Regal 10", "Kiste"])
    dialog.get_by_role("button", name="Abbrechen").click()
    expect(cards).to_have_text(["Regal 10", "Kiste", "Regal 2"])
    assert not dev.posts, dev.posts

    page.get_by_role("button", name="Anordnen").click()
    dialog.get_by_role("button", name="Alphabetisch").click()
    expect(names).to_have_text(["Kiste", "Regal 2", "Regal 10"])
    grip, first = dialog.locator(".grip").nth(2).bounding_box(), dialog.locator("li").first.bounding_box()
    x = grip["x"] + grip["width"] / 2
    page.mouse.move(x, grip["y"] + grip["height"] / 2)
    page.mouse.down()
    page.mouse.move(x, first["y"] + first["height"] / 2, steps=8)
    expect(names).to_have_text(["Regal 10", "Kiste", "Regal 2"])
    page.screenshot(path=f"{OUT}/flow-location-order.png")
    page.mouse.up()
    page.mouse.move(x, grip["y"] + grip["height"] / 2)   # let go: nothing moves any more
    dialog.get_by_role("button", name="Nach unten: Regal 10").click()
    expect(names).to_have_text(["Kiste", "Regal 10", "Regal 2"])
    dialog.get_by_role("button", name="Speichern").click()
    expect(dialog).to_have_count(0)
    expect(cards).to_have_text(["Kiste", "Regal 10", "Regal 2"])
    assert dev.posts == [("/api/location/order", {"names": ["Kiste", "Regal 10", "Regal 2"], "parents": [-1, -1, -1]})], dev.posts
    page.set_viewport_size({"width": 390, "height": 844})
    page.get_by_role("button", name="Anordnen").click()
    page.screenshot(path=f"{OUT}/flow-location-order-phone.png")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")


# Room, shelf, levels, places: created, dragged into each other, shown as on the shelf at every width.
def test_location_tree(browser):
    dev = Device()
    levels, sides = ("oben", "mitte", "unten"), ("links", "mitte", "rechts")
    place = lambda name, parent="", **more: {"name": name, "places": 0, "tag": "", "parent": parent, "count": 0, "free": -1} | more
    upper = [f"Keller Regal oben {b}" for b in sides]
    dev.locations = [place(n, places=4, count=int(n == upper[0]), free=4 - int(n == upper[0])) for n in upper]
    dev.locations.append(place("Unter dem Schreibtisch", count=1))
    dev.spools = [dev.spools[0] | {"location": upper[0], "place": 2, "out": False}, dev.spools[1] | {"location": "Unter dem Schreibtisch", "out": False}]
    page = open_page(browser, dev, "#storage")
    dialog = page.get_by_role("dialog")

    # A room and a shelf in it; for what comes next, the button at the shelf suggests name and kind
    page.get_by_role("button", name="Neuer Ort", exact=True).click()
    expect(dialog.get_by_label("Liegt in").locator("option")).to_have_count(3)   # nowhere, and those without spools
    dialog.get_by_label("Name").fill("Keller")
    dialog.get_by_label("Art").select_option(label="Raum")
    dialog.get_by_role("button", name="Speichern").click()
    expect(dialog).to_have_count(0)
    page.get_by_role("button", name="Neuer Ort", exact=True).click()
    dialog.get_by_label("Liegt in").select_option("Keller")
    expect(dialog.get_by_label("Name")).to_have_value("Keller ")
    dialog.get_by_label("Name").fill("Keller Regal")
    dialog.get_by_label("Art").select_option(label="Regal")
    dialog.get_by_role("button", name="Speichern").click()
    expect(dialog).to_have_count(0)
    saved = [b for p, b in dev.posts if p == "/api/location/save"]
    assert [(b["name"], b["parent"], b["kind"]) for b in saved] == [("Keller", "", "room"), ("Keller Regal", "Keller", "shelf")], saved
    expect(page.get_by_role("group", name="Keller", exact=True).locator("h3").first).to_have_text(re.compile(r"^Keller\s*Raum"))
    for a in levels:
        dev.locations.append(place(f"Keller Regal {a}", "Keller Regal", kind="level"))
        if a != "oben":
            dev.locations += [place(f"Keller Regal {a} {b}", f"Keller Regal {a}", places=4, free=4) for b in sides]
    page.reload()
    page.get_by_role("button", name="Neuer Ort in Keller Regal", exact=True).click()
    expect(dialog.get_by_label("Name")).to_have_value("Keller Regal ")
    expect(dialog.get_by_label("Art")).to_have_value("level")
    dialog.get_by_role("button", name="Abbrechen").click()

    # Drag the first place behind the level "oben" and to the right, which puts it into that one
    page.set_viewport_size({"width": 1100, "height": 1400})
    page.get_by_role("button", name="Anordnen").click()
    names, rows = dialog.locator("li .name"), dialog.locator("li")
    expect(names).to_have_text([*upper, "Unter dem Schreibtisch", "Keller", "Regal", "oben", "mitte", *sides, "unten", *sides])
    grip, over = rows.nth(0).locator(".grip").bounding_box(), rows.nth(6).bounding_box()
    x = grip["x"] + grip["width"] / 2
    page.mouse.move(x, grip["y"] + grip["height"] / 2)
    page.mouse.down()
    page.mouse.move(x, over["y"] + over["height"] / 2, steps=12)
    page.mouse.move(x + 200, over["y"] + over["height"] / 2, steps=6)
    page.screenshot(path=f"{OUT}/flow-location-tree-drag.png")
    page.mouse.up()
    expect(names.nth(6)).to_have_text("links")
    # The other two with the buttons: behind the room, into it, into the shelf, up to the level and into that
    press = lambda way, name: dialog.get_by_role("button", name=f"{way}: {name}", exact=True)
    for name in upper[1:]:
        while press("Nach unten", name).is_enabled():
            press("Nach unten", name).click()
        for way in ("In den Ort davor", "In den Ort davor", "Nach oben", "Nach oben", "In den Ort davor"):
            press(way, name).click()
    expect(names).to_have_text(["Unter dem Schreibtisch", "Keller", "Regal", *(x for a in levels for x in (a, *sides))])
    expect(press("In den Ort davor", "Keller")).to_be_disabled()   # spools lie under the desk
    page.screenshot(path=f"{OUT}/flow-location-tree-arrange.png")
    dialog.get_by_role("button", name="Speichern").click()
    expect(dialog).to_have_count(0)
    body = [b for p, b in dev.posts if p == "/api/location/order"][-1]
    where = {n: body["names"][u] if u >= 0 else "" for n, u in zip(body["names"], body["parents"])}
    assert where == {"Keller": "", "Keller Regal": "Keller", "Unter dem Schreibtisch": ""} | {f"Keller Regal {a}": "Keller Regal" for a in levels} \
        | {f"Keller Regal {a} {b}": f"Keller Regal {a}" for a in levels for b in sides}, where

    # Three next to each other at every width, one level per row; on a phone below each other
    shelf = page.get_by_role("group", name="Keller Regal", exact=True)
    expect(shelf.locator(".loc h3")).to_have_text([*sides] * 3)
    expect(shelf.locator("h3").first).to_have_text(re.compile(r"^Regal\s*1 Spule · 35 Plätze frei$"))
    for width, across in ((760, 3), (1100, 3), (2400, 3), (390, 1)):
        page.set_viewport_size({"width": width, "height": 1400})
        for a in levels:
            cards = page.get_by_role("group", name=f"Keller Regal {a}", exact=True).locator(".loc")
            tops = {round(cards.nth(i).bounding_box()["y"]) for i in range(3)}
            assert len(tops) == (1 if across == 3 else 3), (width, a, tops)
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth"), width
        page.screenshot(path=f"{OUT}/flow-location-tree-{width}.png")
    page.set_viewport_size({"width": 1100, "height": 1000})

    # A location with others in it has columns instead of places and a tag
    page.get_by_role("button", name="Bearbeiten: Keller Regal oben", exact=True).click()
    expect(dialog.get_by_label("Name")).to_have_value("Keller Regal oben")
    expect(dialog.get_by_label("Plätze")).to_have_count(0)
    expect(dialog.get_by_label("Liegt in").locator("option")).to_have_count(11)   # not itself, nothing in it, not where spools lie
    dialog.get_by_label("Spalten").select_option("2")
    page.screenshot(path=f"{OUT}/flow-location-group.png")
    dialog.get_by_role("button", name="Speichern").click()
    expect(dialog).to_have_count(0)
    top = page.get_by_role("group", name="Keller Regal oben", exact=True).locator(".loc")
    y = [top.nth(i).bounding_box()["y"] for i in range(3)]
    assert y[0] == y[1] < y[2], y
    # Spools can only be put where nothing is below
    page.get_by_role("button", name="Inventar", exact=True).click()
    page.get_by_role("button", name="Bearbeiten").first.click()
    expect(dialog.get_by_label("Lagerort", exact=True).locator("option")).to_have_count(11)


def test_light(browser):
    dev = Device()
    dev.locations = [{"name": "Regal", "places": 10, "tag": "", "count": 2, "free": 8}]
    page = open_page(browser, dev, "#inventory")
    expect(page.get_by_role("button", name="Bearbeiten")).to_have_count(3)
    expect(page.get_by_role("button", name="Am Regal zeigen")).to_have_count(0)   # not set up
    page.get_by_role("button", name="Einstellungen").click()
    page.get_by_role("link", name="APIs").click()
    page.get_by_role("link", name="Regallicht").click()
    page.get_by_label("Adresse von WLED").fill("wled.test")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_text("verbunden, 120 LEDs")).to_be_visible()
    assert dev.posts[-1] == ("/api/light", {"host": "wled.test", "brightness": 60, "seconds": 20}), dev.posts[-1]
    page.screenshot(path=f"{OUT}/flow-rack-light.png")
    page.get_by_role("button", name="Lager", exact=True).click()
    page.get_by_role("button", name="Bearbeiten").click()
    page.get_by_label("Erste LED").fill("100")
    page.get_by_label("Anzahl LEDs").fill("60")
    page.get_by_role("button", name="Diese LEDs zeigen").click()
    expect(page.get_by_text("So viele LEDs hat der Streifen nicht.")).to_be_visible()
    page.get_by_label("Erste LED").fill("30")
    page.get_by_role("button", name="Diese LEDs zeigen").click()
    expect(page.get_by_text("So viele LEDs hat der Streifen nicht.")).to_have_count(0)
    page.get_by_label("Platz 1 ist am hinteren Ende").check()
    page.screenshot(path=f"{OUT}/flow-location-leds.png")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_role("button", name="Am Regal zeigen: Regal")).to_be_visible()
    body = [b for p, b in dev.posts if p == "/api/location/save"][0]
    assert (body["led_first"], body["led_count"], body["led_reverse"]) == (30, 60, True), body
    page.screenshot(path=f"{OUT}/flow-storage-light.png")
    page.get_by_role("button", name="Inventar", exact=True).click()
    page.get_by_role("button", name="Am Regal zeigen").click()   # only the spool that is stored there
    page.wait_for_timeout(300)
    assert dev.posts[-1] == ("/api/light/show", {"spool": 3}), dev.posts[-1]
    page.screenshot(path=f"{OUT}/flow-inventory-light.png")


# Status: weight in the slot, assign a spool, change it, remove the assignment.
def test_slot_dialog(browser):
    dev = Device()
    dev.assigned = [{"spool_id": 2, "slot": 1, "name": "A2"}]
    dev.spools[2] |= {"material": "PETG", "color_name": "Schwarz", "colors": ["#202020"], "remaining_g": 455}
    page = open_page(browser, dev, "#status")
    trays = page.locator(".unit .tray")
    expect(trays.nth(1)).to_have_attribute("title", re.compile("#2"))
    expect(trays.nth(1)).to_contain_text("800 g")
    trays.nth(0).click()
    dialog = page.locator("dialog")
    expect(dialog.get_by_role("heading", name="A1")).to_be_visible()
    picks = dialog.locator(".pick")
    expect(picks).to_have_count(3)
    expect(picks.nth(0)).to_contain_text("#3 PETG")           # matching material first
    expect(picks.nth(2)).to_contain_text("in A2")        # those already in a slot last
    expect(dialog.get_by_text("Anderes Material")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-slot.png")
    dialog.get_by_role("searchbox").fill("blau regal")
    expect(picks).to_have_count(1)
    dialog.get_by_role("searchbox").fill("")
    picks.nth(0).click()
    expect(page.locator("dialog")).to_have_count(0)
    expect(page.get_by_text("A1: Zugeordnet, die Werte gehen an den Drucker.")).to_be_visible()
    assert dev.posts[-1] == ("/api/ams/assign", {"slot": 0, "spool_id": 3}), dev.posts[-1]
    expect(trays.nth(0)).to_contain_text("455 g")
    page.screenshot(path=f"{OUT}/flow-status-weight.png")
    page.get_by_role("button", name="A1: Andere Spule zuweisen").click()
    expect(dialog.locator(".current")).to_contain_text("noch 455 g")
    page.screenshot(path=f"{OUT}/flow-slot-filled.png")
    dialog.get_by_role("button", name="Zuordnung aufheben").click()
    expect(page.locator("dialog")).to_have_count(0)
    assert dev.posts[-1] == ("/api/ams/assign", {"slot": 0, "spool_id": 0}), dev.posts[-1]
    expect(trays.nth(0)).not_to_contain_text("455 g")
    # Without a spool there is nothing to exchange: the tile itself opens the list.
    expect(page.get_by_role("button", name="A1: Andere Spule zuweisen")).to_have_count(0)
    # A spool that lies in an AMS HT without being fed: shown like any other, with a note instead of its color.
    dev.tray_more = {3: {"loaded": False, "present": False, "unfed": True, "spool_id": 2, "spool_g": 800, "spool_full": 1000, "spool_color": "Blau"}}
    expect(trays.nth(3)).to_contain_text(re.compile(r"800 g\s*PETG\s*nicht eingefädelt"), timeout=6000)
    page.screenshot(path=f"{OUT}/flow-slot-unfed.png")
    dev.tray_more = {3: {"loaded": False, "present": False, "spool_id": 2}}      # assigned, but not inserted yet
    expect(trays.nth(3)).to_contain_text("leer", timeout=6000)
    dev.tray_more = {}
    # Tapping a spool edits it right here; closing or saving leads back to the status.
    trays.nth(1).click()
    expect(page.get_by_label("Farbname")).to_have_value("Blau")
    expect(dialog.get_by_role("heading", name="Spule 2")).to_contain_text("A2")
    page.screenshot(path=f"{OUT}/flow-slot-edit.png")
    dialog.get_by_role("button", name="Schließen").click()
    expect(page.locator("dialog")).to_have_count(0)
    expect(trays.nth(1)).to_be_visible()
    trays.nth(1).click()
    page.get_by_label("Farbname").fill("Nachtblau")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.locator("dialog")).to_have_count(0)
    expect(page.get_by_text("A2: Die Werte gehen an den Drucker.")).to_be_visible()
    assert dev.posts[-1][0] == "/api/spool/save" and dev.posts[-1][1]["id"] == 2 and dev.posts[-1][1]["color_name"] == "Nachtblau", dev.posts[-1]
    expect(page.get_by_role("button", name="Status")).to_have_class(re.compile("active"))
    assert page.url.endswith("#status"), page.url
    # Deleted elsewhere in the meantime: a message instead of an empty dialog.
    dev.deleted = {2}
    trays.nth(1).click()
    expect(page.get_by_text("Spule nicht gefunden.")).to_be_visible()
    dev.deleted = set()
    # Phone with many spools: header and close button stay visible, the list scrolls.
    dev.spools += [dev.spools[2] | {"id": i, "color_name": "Dunkelgrau mit langem Namen", "note": "Test"} for i in range(4, 24)]
    phone = open_page(browser, dev, "#status", viewport={"width": 390, "height": 780})
    # The weight and its unit share one line inside the spool, long values too.
    dev.tray_more = {0: {"spool_g": 1000, "spool_full": 1000}, 2: {"spool_g": 1000, "spool_full": 1000, "spool_est": True}, 3: {"remain_pct": 100}}
    for nr, text in enumerate(("1000 g", "800 g", "≈1000 g", "100 %")):
        inside = phone.locator(".unit .tray .inside").nth(nr)
        expect(inside).to_have_text(text, timeout=6000)
        w, h = inside.evaluate("e => { const r = document.createRange(); r.selectNodeContents(e); const b = r.getBoundingClientRect(); return [b.width, b.height]; }")
        assert w <= 46 and h < 24, f"{text}: {w} x {h}"
    phone.locator(".units").scroll_into_view_if_needed()
    phone.locator(".units").screenshot(path=f"{OUT}/flow-slot-tiles-phone.png")
    phone.get_by_role("button", name="A2: Andere Spule zuweisen").click()
    expect(phone.locator(".pick")).to_have_count(22)
    phone.locator(".pick").last.scroll_into_view_if_needed()
    expect(phone.locator("dialog").get_by_role("button", name="Schließen")).to_be_in_viewport()
    phone.screenshot(path=f"{OUT}/flow-slot-phone.png")


# Header: the dot shows the state, an update from another browser is visible on every page.
def test_safe_mode(browser):
    # After several crashes: a bar on every page says so, leads to the log and restarts the device.
    dev = Device()
    dev.live["safe"] = True
    dev.link = "offline"
    page = open_page(browser, dev, "#inventory", {"width": 390, "height": 844})
    bar = page.locator("header .bar")
    expect(bar).to_contain_text("Abgesicherter Modus. Das Gerät ist mehrmals", timeout=6000)
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.screenshot(path=f"{OUT}/flow-safe-mode-phone.png")
    bar.get_by_role("link", name="Log lesen").click()
    expect(page.locator("pre")).to_be_visible()
    expect(bar).to_be_visible()
    bar.get_by_role("button", name="Normal starten").click()
    expect(bar.get_by_role("button", name="Normal starten")).to_be_disabled()
    assert dev.posts[-1][0] == "/api/reboot", dev.posts
    dev.live["safe"] = False
    expect(bar).to_have_count(0, timeout=6000)


def test_update_bar(browser):
    dev = Device()
    page = open_page(browser, dev, "#overview")
    lamp = page.locator("header .lamp")
    expect(lamp).to_have_attribute("title", "Drucker: verbunden")
    expect(lamp).to_have_class(re.compile("ok"))
    dev.link = "offline"
    expect(lamp).to_have_class(re.compile("off"), timeout=6000)
    dev.link = "online"
    bar = page.locator("header .bar")
    # A newer version was found: announced with a way to the update page, and it can be dismissed.
    dev.live["new_version"] = "9.9.8"
    expect(bar).to_contain_text("Version 9.9.8 ist verfügbar", timeout=6000)
    expect(bar.get_by_role("link", name="Zum Update")).to_have_attribute("href", "#settings/update")
    bar.get_by_role("button", name="Schließen").click()
    expect(bar).to_have_count(0)
    del dev.live["new_version"]
    dev.live["update"] = {"phase": "writing", "percent": 40, "version": "9.9.9"}
    expect(bar).to_contain_text("Update auf Version 9.9.9 läuft", timeout=6000)
    expect(bar).to_contain_text("40 %")
    expect(lamp).to_have_class(re.compile("update"))
    page.screenshot(path=f"{OUT}/flow-update-bar.png")
    dev.live["update"] |= {"phase": "restarting", "percent": 100}
    expect(bar).to_contain_text("startet mit Version 9.9.9 neu")
    dev.gone = True
    pause(page, 3500)
    expect(bar).to_contain_text("startet mit Version 9.9.9 neu")     # silence is normal now
    dev.live = {"version": "9.9.9", "uptime_s": 7}
    dev.gone = False
    with page.expect_navigation(timeout=8000):                        # reloads by itself
        expect(bar).to_contain_text("Version 9.9.9 läuft jetzt")
    expect(lamp).to_have_class(re.compile("ok"))
    expect(bar).to_have_count(0)


# Unsaved input is not lost: after the update there is only a button. Errors are visible and can be dismissed.
def test_update_bar_input(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/general")
    page.get_by_label("Neues Passwort").fill("dummy-pass-2")
    bar = page.locator("header .bar")
    dev.live["update"] = {"phase": "failed", "percent": 10, "version": "9.9.9", "error": "verify"}
    expect(bar).to_contain_text("Die Firmware ist beschädigt", timeout=6000)
    page.screenshot(path=f"{OUT}/flow-update-error.png")
    bar.get_by_role("button", name="Schließen").click()
    expect(bar).to_have_count(0)
    dev.live = {"version": "9.9.9", "uptime_s": 7}
    expect(bar.get_by_role("button", name="Neu laden")).to_be_visible(timeout=6000)
    pause(page, 2500)
    expect(page.get_by_label("Neues Passwort")).to_have_value("dummy-pass-2")
    dev.gone = True
    expect(page.locator("header .lamp")).to_have_class(re.compile("lost"), timeout=12000)


# What was saved is no longer unsaved input: the page reloads by itself, even while the form is still open.
def test_update_bar_saved(browser):
    dev = Device()
    page = open_page(browser, dev, "#settings/apis")
    page.get_by_role("link", name="Home Assistant").click()
    address = page.get_by_label("Adresse von Home Assistant")
    save = page.locator("form").filter(has=address).get_by_role("button", name="Speichern")
    bar = page.locator("header .bar")
    address.fill("ha test")
    save.click()   # refused: still unsaved
    expect(page.get_by_text("Diese Adresse geht nicht.")).to_be_visible()
    pause(page, 4500)
    dev.live = {"version": "9.9.8", "uptime_s": 7}
    expect(bar.get_by_role("button", name="Neu laden")).to_be_visible(timeout=6000)
    address.fill("ha.test:8123")
    with page.expect_navigation(timeout=8000):
        save.click()   # saved: nothing to lose any more
    expect(bar).to_have_count(0)
    address.fill("192.0.2.10")
    save.click()
    expect(page.get_by_text("Adresse gespeichert: 192.0.2.10:8123")).to_be_visible()
    pause(page, 4500)
    with page.expect_navigation(timeout=8000):
        dev.live = {"version": "9.9.9", "uptime_s": 7}


def test_first_setup(browser):
    dev = Device(password_set=False)
    page = open_page(browser, dev)
    page.get_by_label("Neues Passwort").fill("dummy-pass-1")
    page.screenshot(path=f"{OUT}/flow-first-setup.png", full_page=True)
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    path, body = dev.posts[0]
    assert path == "/api/config" and body["web_password"] == "dummy-pass-1" and "wifi_ssid" in body and "printer_host" in body, sorted(body)
    assert body["timezone_name"] == "America/New_York" and body["timezone"].startswith("EST5EDT"), body["timezone"]
    assert "web_open" not in body and "screen_off" not in body, sorted(body)


def test_setup_code(browser):
    # Wi-Fi came over USB: without a password only the code on the display opens the setup.
    dev = Device(password_set=False)
    dev.setup_code = "ab3cd4ef"
    page = open_page(browser, dev)
    expect(page.get_by_role("heading", name="Ersteinrichtung")).to_be_visible()
    page.get_by_label("Code vom Display").fill("falsch22")
    page.get_by_role("button", name="Weiter").click()
    expect(page.get_by_text("Der Code stimmt nicht.")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-setup-code.png")
    page.get_by_label("Code vom Display").fill("ab3cd4ef")
    page.get_by_role("button", name="Weiter").click()
    expect(page.get_by_label("Neues Passwort")).to_be_visible()
    # The link of the install page and the QR code carry it; afterwards it is gone from the address.
    dev.signed_in = False
    page = open_page(browser, dev, "#setup=ab3cd4ef")
    expect(page.get_by_label("Neues Passwort")).to_be_visible()
    assert "ab3cd4ef" not in page.url, page.url


def test_status(browser):
    dev = Device()
    page = open_page(browser, dev, "#status")
    # Two nozzles and a spool that will not last.
    expect(page.get_by_text("Filament reicht nicht")).to_have_count(0)
    dev.printer_more = {"loaded": {"right": 2, "left": 0}, "short": [
        {"spool": 7, "slot": 2, "where": "A3", "missing_g": 85, "reserve_g": 20, "refill": False},
        {"spool": 9, "slot": 0, "where": "A1", "missing_g": 12, "reserve_g": 640, "refill": True}]}
    expect(page.get_by_text("Spule #7 (A3) reicht nicht: Es fehlen etwa 85 g.")).to_be_visible(timeout=6000)
    expect(page.get_by_text("Gleiches Filament im AMS: 20 g, das reicht nicht. Der Drucker hält an")).to_be_visible()
    expect(page.get_by_text("Der Drucker wechselt von selbst")).to_be_visible()
    expect(page.get_by_title("Düse rechts")).to_have_text("R")
    expect(page.get_by_title("Düse links")).to_have_text("L")
    # Header of the printer: state and temperatures, without a box for a print that does not exist.
    expect(page.locator(".facts")).to_contain_text(re.compile(r"Düse L 31°\s*Düse R 30°\s*Bett 28°\s*Kammer 27°"))
    # What is heating shows its target, too; 0 or missing means that the heater is off.
    more = dev.printer_more
    dev.printer_more = more | {"targets": {"nozzle_right": 220, "bed": 55}}
    expect(page.locator(".facts")).to_contain_text(re.compile(r"Düse L 31°\s*Düse R 30 / 220°\s*Bett 28 / 55°\s*Kammer 27°"), timeout=6000)
    dev.printer_more = more
    expect(page.locator(".head .state")).to_have_text("bereit")
    expect(page.locator(".job")).to_have_count(0)
    # Slots: how full, number and weight, name of the color; without a spool the way to assign one.
    dev.assigned = [{"spool_id": 2, "slot": 1, "name": "A2"}]
    tray = page.locator(".unit .tray").nth(1)
    expect(tray).to_contain_text(re.compile(r"800 g\s*PETG\s*Blau"), timeout=6000)
    expect(tray).to_have_attribute("title", re.compile(r"Spule bearbeiten \(#2\).*80 %"))
    expect(tray).not_to_contain_text("#")      # the number is only in the tooltip and in the dialog
    expect(page.locator(".unit .tray").first).to_contain_text("zuweisen")
    dev.job, dev.printer_more = "RUNNING", dev.printer_more | {"job_name": "Halterung", "percent": 42, "layer": 12, "total_layers": 80, "remaining_min": 72}
    expect(page.locator(".job")).to_contain_text("Schicht 12 / 80 · Rest 1 h 12 min", timeout=6000)
    dev.job = "FINISH"
    expect(page.locator(".head .state")).to_have_text("fertig: Halterung", timeout=6000)
    dev.job = "RUNNING"
    expect(page.locator(".job")).to_be_visible(timeout=6000)
    page.screenshot(path=f"{OUT}/flow-status.png", full_page=True)


def test_theme(browser):
    dev = Device()
    page = open_page(browser, dev, "#overview")
    dark = "rgb(16, 20, 24)"
    light = "rgb(242, 244, 246)"
    expect(page.locator("body")).to_have_css("background-color", dark)
    page.get_by_role("button", name="Design: dunkel").click()
    expect(page.locator("body")).to_have_css("background-color", light)
    # Everything that is written must stay readable on the page and on the cards.
    ratios = page.evaluate("""() => {
      const css = getComputedStyle(document.documentElement), get = (n) => css.getPropertyValue(n).trim().replace(/^#(.)(.)(.)$/, '#$1$1$2$2$3$3');
      const lum = (h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16) / 255).map((c) => (c <= 0.03928 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4))
        .reduce((a, c, i) => a + c * [0.2126, 0.7152, 0.0722][i], 0);
      const ratio = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + 0.05) / (y + 0.05); };
      return ['--fg', '--dim', '--acc', '--bad', '--ok', '--warn'].flatMap((c) => ['--bg', '--card'].map((b) => [c, b, ratio(get(c), get(b))]));
    }""")
    assert all(r[2] >= 4.5 for r in ratios), ratios
    for name in ("Inventar", "Lager", "Status", "Einstellungen"):
        page.get_by_role("navigation").get_by_role("button", name=name).click()
        page.wait_for_timeout(300)
        page.screenshot(path=f"{OUT}/flow-light-{name.lower()}.png", full_page=True)
    page.reload()
    expect(page.locator("body")).to_have_css("background-color", light)   # remembered
    page.get_by_role("button", name="Design: hell").click()
    page.emulate_media(color_scheme="dark")
    expect(page.locator("body")).to_have_css("background-color", dark)
    page.emulate_media(color_scheme="light")
    expect(page.locator("body")).to_have_css("background-color", light)
    page.get_by_role("button", name="Design: wie das System").click()
    expect(page.locator("body")).to_have_css("background-color", dark)


# Width of the pages: chosen in the settings, applies at once, remembered per browser. With enough room all AMS stand in one row.
def test_width(browser):
    dev = Device()
    tray = lambda slot, name: {"id": slot % 4, "slot": slot, "name": name, "loaded": True, "present": True, "material": "PETG", "color": "#f26a1b"}
    unit = lambda id, slots: {"id": id, "temp_c": 24.5, "humidity_pct": 25, "trays": slots, "dry": {"temp": 45, "hours": 12, "min_temp": 45, "max_temp": 65}}
    dev.printer_more = dev.printer_more | {"units": [unit(u, [tray(u * 4 + i, f"{'ABC'[u]}{i + 1}") for i in range(4)]) for u in range(3)] + [unit(128, [tray(128, "HT-A")])]}
    page = open_page(browser, dev, "#settings/general/web", {"width": 1920, "height": 900})
    wide = lambda: page.evaluate("document.querySelector('main').getBoundingClientRect().width")
    rows = lambda: page.evaluate("[...new Set([...document.querySelectorAll('.unit')].map((e) => Math.round(e.getBoundingClientRect().y)))].length")
    inside = lambda: page.evaluate("""[...document.querySelectorAll('.unit')].every((u) => { const b = u.getBoundingClientRect();
      return [...u.querySelectorAll('button, .ring, .mat')].every((e) => { const r = e.getBoundingClientRect(); return r.left >= b.left && r.right <= b.right; }); })""")
    choice = page.get_by_label("Breite der Seite")
    expect(choice).to_have_value("normal")
    assert wide() == 1100, wide()
    before = len(dev.posts)
    choice.select_option("wide")
    assert wide() == 1600, wide()
    page.screenshot(path=f"{OUT}/flow-width-settings.png", full_page=True)
    choice.select_option("full")
    assert wide() == 1920, wide()
    choice.select_option("wide")
    assert len(dev.posts) == before, dev.posts   # nothing for the device
    expect(page.locator(".savebar").get_by_text("nicht gespeichert")).to_have_count(0)
    page.get_by_role("navigation").get_by_role("button", name="Status").click()
    expect(page.locator(".unit")).to_have_count(4)
    assert rows() == 1 and inside(), rows()
    page.screenshot(path=f"{OUT}/flow-width-status.png", full_page=True)
    page.reload()
    expect(page.locator(".unit")).to_have_count(4)
    assert wide() == 1600, wide()   # remembered
    for size, n in ((1500, 2), (1280, 2), (1000, 2), (700, 4), (390, 4)):   # less room: two next to each other as before, one below the other on a phone
        page.set_viewport_size({"width": size, "height": 900})
        page.wait_for_timeout(100)
        assert rows() == n and inside(), (size, rows())
        assert page.evaluate("document.documentElement.scrollWidth") <= size, size


# The X puts the messages of the printer away in this browser, until there is a new one or one comes back.
def test_hide_messages(browser):
    dev = Device()
    msg = lambda code, level="serious", **k: {"code": code, "level": level, "url": "https://e.bambulab.com/"} | k
    camera, feed, new = msg("0500_0600_0002_0005"), msg("0700_2100_0002_0025", where="A2"), msg("0300_0100_0001_0001", "fatal")
    report = lambda *hms, error=None: setattr(dev, "printer_more", {"hms": list(hms), "print_error": error, "job_name": "Halterung", "percent": 7, "layer": 2, "total_layers": 315, "remaining_min": 324})
    dev.job = "RUNNING"
    dev.auto = {"on": True, "due": 0, "queued": 0, "stuck": 0, "cooling": 1, "ready": False, "plan": "off"}
    dev.auto_unit = {"phase": "cooling", "goal": 30, "pass": 1}
    report(camera, feed)
    page = open_page(browser, dev, "#status")
    box = page.locator(".hms")
    put_away = page.get_by_role("button", name="Ausblenden, bis eine neue Meldung kommt")
    expect(box.locator("a.mono")).to_have_count(2)
    # Print, messages, AMS, note about drying: in this order, at the same distance.
    gaps = page.evaluate("""(() => { const r = ['.job', '.hms', '.units', '.callout.auto', 'details'].map((q) => document.querySelector(q).getBoundingClientRect());
      return r.slice(1).map((x, i) => Math.round(x.top - r[i].bottom)); })()""")
    assert all(10 <= g <= 16 for g in gaps), gaps
    page.screenshot(path=f"{OUT}/flow-messages.png", full_page=True)
    before = len(dev.posts)
    put_away.click()
    expect(box).to_have_count(0)
    page.reload()
    expect(page.locator(".job")).to_be_visible()
    expect(box).to_have_count(0)   # remembered
    report(camera, feed, new)
    expect(box.locator("a.mono")).to_have_count(1, timeout=6000)   # only the new one
    expect(box).to_contain_text("0300_0100_0001_0001")
    report(camera, feed)
    expect(box).to_have_count(0, timeout=6000)
    report(camera)
    pause(page, 5000)
    report(camera, feed)
    expect(box).to_contain_text("0700_2100_0002_0025", timeout=6000)   # was gone and is back
    expect(box.locator("a.mono")).to_have_count(1)
    report(camera, feed, error="0700_8028")
    expect(box).to_contain_text("0700_8028", timeout=6000)
    put_away.click()
    expect(box).to_have_count(0)
    page.get_by_text("Technische Details").click()
    expect(page.get_by_text("0500_0600_0002_0005, 0700_2100_0002_0025, 0700_8028")).to_be_visible()
    page.get_by_role("button", name="Wieder zeigen").click()
    expect(box.locator("a.mono")).to_have_count(2)
    expect(page.get_by_text("Ausgeblendete Meldungen")).to_have_count(0)
    assert len(dev.posts) == before, dev.posts   # nothing for the device
    page.set_viewport_size({"width": 390, "height": 844})
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    page.screenshot(path=f"{OUT}/flow-messages-phone.png", full_page=True)


def test_price(browser):
    dev = Device()
    dev.spools[1]["price"] = 24.5
    page = open_page(browser, dev, "#settings/general/language")
    page.get_by_label("Währung").fill("CHF")
    page.get_by_label("Währung").press("Enter")
    expect(page.get_by_text("Gespeichert.")).to_be_visible()
    assert dev.store["views"]["currency"] == "CHF", dev.store
    page.screenshot(path=f"{OUT}/flow-language.png", full_page=True)
    page.get_by_label("Sprache", exact=True).select_option("en")   # applies at once, also for the display
    expect(page.get_by_role("heading", name="Language", exact=True).first).to_be_visible()
    settle(page, lambda: dev.posts[-1:] == [("/api/config", {"lang": "en"})])
    page.get_by_label("Language", exact=True).select_option("de")
    page.get_by_role("button", name="Statistik").click()
    expect(page.get_by_text("19,60 CHF")).to_be_visible()   # 800 of 1000 g
    expect(page.get_by_text("2 ohne Preis")).to_be_visible()
    page.get_by_role("button", name="Inventar").click()
    page.get_by_role("searchbox").fill("preis>20")
    expect(page.locator("table.inv tbody tr")).to_have_count(1)
    page.get_by_role("button", name="Bearbeiten").click()
    price = page.get_by_label("Preis", exact=True)
    expect(price).to_have_value("24,50")
    price.fill("zwanzig")
    page.get_by_role("button", name="Speichern", exact=True).click()   # the browser refuses it
    page.wait_for_timeout(200)
    assert not any(p[0] == "/api/spool/save" for p in dev.posts), dev.posts
    price.fill("19,9")
    page.get_by_role("button", name="Speichern", exact=True).click()
    expect(price).to_have_count(0)
    assert dev.posts[-1][1]["price"] == 19.9, dev.posts[-1]
    # What a print costs
    dev.usage_current = {"active": True, "name": "Teil", "source": "file", "percent": 40, "layers": "none", "lines": [
        {"slot": 0, "slot_name": "A1", "spool": 2, "grams": 100.0, "live_g": 40.0, "cost": 2.45},
        {"slot": 1, "slot_name": "A2", "spool": 1, "grams": 10.0, "live_g": 4.0}]}
    dev.history = [{"time": 1767600000, "name": "Altes Teil", "outcome": "finished", "source": "layers", "percent": 100, "items": [
        {"spool": 2, "g": 50.0, "cost": 1.23}, {"spool": 3, "g": 10.0, "cost": 0.4}]}]
    page.get_by_role("button", name="Status").click()
    expect(page.get_by_role("row").filter(has_text="zusammen")).to_contain_text("2,45 CHF")
    expect(page.get_by_text("1,63 CHF")).to_be_visible()


def pdf_pages(page):
    """Pages of what would be printed, as (width, height) in mm."""
    data = page.pdf(prefer_css_page_size=True, print_background=True)
    boxes = re.findall(rb"/MediaBox\s*\[\s*0\s+0\s+([\d.]+)\s+([\d.]+)", data)
    return [(round(float(w) / 72 * 25.4), round(float(h) / 72 * 25.4)) for w, h in boxes]


def test_labels(browser):
    dev = Device()
    dev.spools = [dev.spools[0] | {"id": i, "color_name": f"Farbe {i}", "nozzle_min_c": 200, "nozzle_max_c": 220} for i in range(1, 27)]
    page = open_page(browser, dev, "#inventory")
    page.evaluate("void (window.print = () => { window.printed = (window.printed ?? 0) + 1; })")
    page.get_by_role("button", name="Etiketten").click()
    dlg = page.get_by_role("dialog")
    expect(dlg.get_by_text("Spulen: 26 von 26 ausgewählt")).to_be_visible()
    expect(dlg.get_by_role("img", name="http://spulwart.local/#spool=1", exact=True)).to_be_visible()
    expect(dlg.get_by_text("26 Seiten")).to_be_visible()
    page.screenshot(path=f"{OUT}/flow-labels.png")
    dlg.get_by_role("button", name="Keine").click()
    expect(dlg.get_by_role("button", name="Drucken")).to_be_disabled()
    for i in (3, 5):
        dlg.get_by_role("checkbox", name=re.compile(f"^#{i} ")).check()
    dlg.get_by_label("Größe").select_option(label="62 × 29 mm")
    dlg.get_by_label("Düsentemperatur").uncheck()
    dlg.get_by_role("button", name="Drucken").click()
    page.wait_for_function("window.printed === 1")
    assert pdf_pages(page) == [(62, 29)] * 2, pdf_pages(page)
    assert dev.store["views"]["label"] == {"kind": "roll", "w": 62, "h": 29, "sheet": "a24", "fields": ["qr", "number", "material", "brand", "color"]}, dev.store
    page.evaluate("dispatchEvent(new Event('afterprint'))")
    expect(page.locator(".print-labels")).to_have_count(0)
    assert page.evaluate("document.body.className") == ""
    # A sheet that is used in part: 26 labels from the 23rd place on need three sheets.
    dlg.get_by_role("button", name="Alle").click()
    dlg.get_by_label("Papier").select_option(label="Bogen DIN A4")
    dlg.get_by_label("Schon benutzte Etiketten").fill("23")
    expect(dlg.get_by_text("3 Seiten")).to_be_visible()
    dlg.get_by_role("button", name="Drucken").click()
    page.wait_for_function("window.printed === 2")
    assert pdf_pages(page) == [(210, 297)] * 3, pdf_pages(page)
    page.evaluate("dispatchEvent(new Event('afterprint'))")
    dlg.get_by_role("button", name="Schließen").last.click()
    expect(page.get_by_role("dialog")).to_have_count(0)
    # From the spool itself, with the settings of last time
    page.get_by_role("row").filter(has_text="Farbe 7").get_by_role("button", name="Bearbeiten").click()
    page.get_by_role("button", name="Etikett", exact=True).click()
    one = page.get_by_role("dialog").last
    expect(one.get_by_role("heading", name="Etikett #7")).to_be_visible()
    expect(one.get_by_label("Papier")).to_have_value("sheet")
    one.get_by_label("Papier").select_option(label="Rolle, ein Etikett pro Seite")
    one.get_by_label("Größe").select_option(label="eigene Größe")
    one.get_by_label("Breite mm").fill("25")
    one.get_by_label("Höhe mm").fill("40")
    page.screenshot(path=f"{OUT}/flow-label-one.png")
    one.get_by_role("button", name="Drucken").click()
    page.wait_for_function("window.printed === 3")
    assert pdf_pages(page) == [(25, 40)], pdf_pages(page)


# Labels through Home Assistant: set it up, choose, preview from the device, print, errors.
def test_ha_labels(browser):
    dev = Device()
    dev.spools = [dev.spools[0] | {"id": i, "color_name": f"Farbe {i}"} for i in range(1, 27)]
    page = open_page(browser, dev, "#inventory")
    page.get_by_role("button", name="Etiketten").click()
    dlg = page.get_by_role("dialog")
    expect(dlg.get_by_text("Spulen: 26 von 26 ausgewählt")).to_be_visible()
    expect(dlg.get_by_label("Papier").locator("option")).to_have_count(2)   # not set up: not offered
    dlg.get_by_role("button", name="Schließen").last.click()
    page.get_by_role("button", name="Einstellungen").click()
    page.get_by_role("link", name="APIs").click()
    page.get_by_role("link", name="Home Assistant").click()
    code = page.get_by_label("Automation für Home Assistant")
    hook = re.search(r'webhook_id: "(spulwart-[0-9a-f]{32})"', code.text_content()).group(1)
    expect(page.get_by_role("button", name="Test senden")).to_have_count(0)
    page.reload()
    expect(code).to_contain_text(hook)   # may be in Home Assistant already
    address = page.get_by_label("Adresse von Home Assistant")
    save = page.locator("form").filter(has=address).get_by_role("button", name="Speichern")
    address.fill("ha test")
    save.click()
    expect(page.get_by_text("Diese Adresse geht nicht.")).to_be_visible()
    address.fill("ha.test:8123")
    expect(address).to_have_attribute("maxlength", "255")
    assert address.get_attribute("type") != "password"   # the ID stands readable above it anyway
    save.click()
    expect(page.get_by_text("Adresse gespeichert: ha.test:8123")).to_be_visible()
    assert dev.posts[-1] == ("/api/label", {"url": f"ha.test:8123/api/webhook/{hook}"}), dev.posts[-1]
    expect(address).to_have_value("")
    page.get_by_role("button", name="Test senden").click()
    expect(page.get_by_text("Kommt kein Etikett")).to_be_visible()
    assert dev.posts[-1] == ("/api/label/test", {}), dev.posts[-1]
    page.screenshot(path=f"{OUT}/flow-ha-labels.png", full_page=True)
    page.reload()
    expect(page.get_by_text("Adresse gespeichert")).to_be_visible()
    expect(code).to_contain_text("DEINE-KENNUNG")   # the stored one is never shown again
    expect(page.get_by_text("Die Kennung bleibt")).to_be_visible()
    address.fill("192.0.2.10")   # only the address changes: no new ID, the device keeps its own
    save.click()
    expect(page.get_by_text("Adresse gespeichert: 192.0.2.10:8123")).to_be_visible()
    assert dev.posts[-1] == ("/api/label", {"url": "192.0.2.10:8123"}), dev.posts[-1]
    expect(code).to_contain_text("DEINE-KENNUNG")
    # Print: more than 20 at once are refused, the size and the fields go along.
    page.get_by_role("button", name="Inventar", exact=True).click()
    page.get_by_role("button", name="Etiketten").click()
    dlg.get_by_label("Papier").select_option(label="Etikettendrucker über Home Assistant")
    expect(dlg.get_by_text("Höchstens 20 Spulen auf einmal.")).to_be_visible()
    expect(dlg.get_by_role("button", name="Drucken")).to_be_disabled()
    dlg.get_by_role("button", name="Keine").click()
    for i in (3, 5):
        dlg.get_by_role("checkbox", name=re.compile(f"^#{i} ")).check()
    expect(dlg.get_by_role("img", name="Vorschau")).to_contain_text("#3")
    dlg.get_by_label("Größe").select_option(label="40 × 20 mm")
    dlg.get_by_label("Farbname").check()
    dlg.get_by_label("Druckdichte").select_option("4")
    dlg.get_by_label("Exemplare").fill("2")
    page.wait_for_timeout(400)
    page.screenshot(path=f"{OUT}/flow-ha-label-print.png")
    dlg.get_by_role("button", name="Drucken").click()
    expect(dlg.get_by_text("An Home Assistant gesendet: 2")).to_be_visible()
    sent = [b for p, b in dev.posts if p == "/api/label/print"][-1]
    assert sent == {"spools": [3, 5], "copies": 2, "format": {"w": 40, "h": 20, "density": 4, "fields": ["qr", "number", "material", "color"]}}, sent
    page.wait_for_function("true")
    assert dev.store["views"]["label"]["kind"] == "ha" and dev.store["views"]["label"]["w"] == 50, dev.store   # the roll for the browser stays
    dev.label_error = "label_connect"
    dlg.get_by_role("button", name="Drucken").click()
    expect(dlg.get_by_text("Unter dieser Adresse antwortet kein Home Assistant.")).to_be_visible()
    dlg.get_by_label("Größe").select_option(label="eigene Größe")
    dlg.get_by_label("Breite mm").fill("60")   # wider than the printer
    dlg.get_by_role("button", name="Drucken").click()
    page.wait_for_timeout(200)
    assert len([1 for p, _ in dev.posts if p == "/api/label/print"]) == 2
    dlg.get_by_role("button", name="Schließen").last.click()
    # Next time it is chosen again; removed, it is no longer offered.
    page.get_by_role("row").filter(has_text="Farbe 7").get_by_role("button", name="Bearbeiten").click()
    page.get_by_role("button", name="Etikett", exact=True).click()
    one = page.get_by_role("dialog").last
    expect(one.get_by_label("Papier")).to_have_value("ha")
    expect(one.get_by_label("Größe")).to_have_value("40x20")
    dev.label |= {"on": False, "url_set": False}
    page.reload()
    page.get_by_role("button", name="Etiketten").click()
    expect(dlg.get_by_text("Spulen: 26 von 26 ausgewählt")).to_be_visible()
    expect(dlg.get_by_label("Papier")).to_have_value("roll")


def test_font(browser):
    """Without Apple's system font the page takes the font of the device, not whatever the system offers."""
    dev = Device()
    page = open_page(browser, dev, "#inventory")
    expect(page.get_by_role("button", name="Etiketten")).to_be_visible()
    page.evaluate("document.fonts.ready")
    assert len(dev.fonts) == 1, dev.fonts   # one file for all weights
    web = open("firmware/main/web.cpp", encoding="utf-8").read()
    assert '"' + dev.fonts[0].removeprefix(HOST) + '", HTTP_GET, get_font' in web, "the device serves another address"
    cdp = page.context.new_cdp_session(page)
    cdp.send("DOM.enable"), cdp.send("CSS.enable")
    root = cdp.send("DOM.getDocument")["root"]["nodeId"]
    for place in ("header h1", "table th", "button"):
        node = cdp.send("DOM.querySelector", {"nodeId": root, "selector": place})["nodeId"]
        used = cdp.send("CSS.getPlatformFontsForNode", {"nodeId": node})["fonts"]
        assert used and all(f["isCustomFont"] and "Inter" in f["familyName"] for f in used), (place, used)
        assert page.locator(place).first.evaluate("e => getComputedStyle(e).textRendering") == "geometricprecision", place   # even spacing on Linux


browser = None   # one per process, with a fresh context for every page


def run(test):
    global browser
    try:
        if browser is None:
            browser = sync_playwright().start().chromium.launch()
        test(browser)
    except Exception:
        return test.__name__, traceback.format_exc()
    finally:
        for context in browser.contexts if browser else ():
            context.close()
    return test.__name__, None


def main():
    os.makedirs(OUT, exist_ok=True)
    failed = 0
    tests = {n: f for n, f in globals().items() if n.startswith("test_")}
    if wrong := set(sys.argv[1:]) - set(tests):
        sys.exit(f"FAILED unknown tests: {', '.join(sorted(wrong))}")
    chosen = [f for n, f in tests.items() if n in sys.argv[1:]] or tests.values()   # names given: only these
    with ProcessPoolExecutor(6) as pool:
        for name, error in pool.map(run, chosen):
            print(f"FAILED {name}\n{error}" if error else f"ok {name}")
            failed += error is not None
    sys.exit(f"{failed} of {len(chosen)} flows failed" if failed else 0)


if __name__ == "__main__":
    main()
