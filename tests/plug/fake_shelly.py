"""Mock Shelly Plugs for tests/plug.sh, following the public API documentation.
8001 Gen1, 8002 Gen1 with password (Basic), 8003 Gen2, 8004 Gen2 with password (Digest, SHA-256),
8005 other device, 8006 accepts the connection and stays silent, 8007 Gen1 that does not switch.
/test/drop: the next n connections end without an answer."""
import base64, hashlib, json, socket, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

PASS = "dummy-pass-1"
REALM = "shellyplug-test"
sha = lambda s: hashlib.sha256(s.encode()).hexdigest()


class Plug(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a): pass

    def answer(self, code, data, headers=()):
        body = data.encode() if isinstance(data, str) else json.dumps(data).encode()
        self.send_response(code)
        for k, v in headers: self.send_header(k, v)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def signed_in(self):
        auth = self.headers.get("Authorization", "")
        if self.server.kind == "gen1auth":
            return auth == "Basic " + base64.b64encode(f"admin:{PASS}".encode()).decode()
        if self.server.kind != "gen2auth": return True
        if not auth.startswith("Digest "): return False
        f = dict(p.strip().split("=", 1) for p in auth[7:].split(","))
        f = {k: v.strip('"') for k, v in f.items()}
        want = sha(":".join((sha(f"admin:{REALM}:{PASS}"), f["nonce"], f["nc"], f["cnonce"], f["qop"], sha(f"GET:{self.path}"))))
        return f["response"] == want and f["uri"] == self.path and f["username"] == "admin"

    def do_GET(self):
        s, u = self.server, urlsplit(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        gen1 = s.kind.startswith("gen1")
        if s.kind == "other": return self.answer(200, {"name": "etwas anderes"})
        if u.path == "/test/press":
            s.on = q["on"] == "1"
            return self.answer(200, {})
        if u.path == "/test/slow":   # from now on every reply to /status takes this long
            s.slow = int(q["ms"]) / 1000
            return self.answer(200, {})
        if u.path == "/test/drop":
            s.drop = int(q["n"])
            return self.answer(200, {})
        if s.drop > 0:
            s.drop -= 1
            self.close_connection = True
            return
        if u.path == "/shelly":
            return self.answer(200, {"type": "SHPLG-S", "mac": "TEST", "auth": s.kind == "gen1auth", "fw": "test"} if gen1 else
                               {"id": "test", "gen": 3, "auth_en": s.kind == "gen2auth", "app": "PlugSG3"})
        if not self.signed_in():
            how = f'Basic realm="{REALM}"' if gen1 else f'Digest qop="auth", realm="{REALM}", nonce="60dc2c6f", algorithm=SHA-256'
            return self.answer(401, "", [("WWW-Authenticate", how)])
        watts = 21.82 if s.on else 0
        if gen1 and u.path == "/status":
            time.sleep(s.slow)
            return self.answer(200, {"wifi_sta": {"connected": True}, "relays": [{"ison": s.on, "has_timer": False, "overpower": False}],
                                     "meters": [{"power": watts, "is_valid": True}], "temperature": 30.1, "overtemperature": False, "fill": "x" * 1200})
        if gen1 and u.path == "/relay/0":
            if s.kind == "gen1stuck": return self.answer(500, {})
            if "turn" in q: s.on = q["turn"] == "on"
            return self.answer(200, {"ison": s.on})
        if not gen1 and u.path == "/rpc/Switch.GetStatus" and q.get("id") == "0":
            return self.answer(200, {"id": 0, "source": "http", "output": s.on, "apower": watts, "voltage": 230.1, "temperature": {"tC": 30}})
        if not gen1 and u.path == "/rpc/Switch.Set" and q.get("id") == "0" and q.get("on") in ("true", "false"):
            was, s.on = s.on, q["on"] == "true"
            return self.answer(200, {"was_on": was})
        self.answer(404, {"code": 404})


for port, kind in ((8001, "gen1"), (8002, "gen1auth"), (8003, "gen2"), (8004, "gen2auth"), (8005, "other"), (8007, "gen1stuck")):
    srv = ThreadingHTTPServer(("127.0.0.1", port), Plug)
    srv.kind, srv.on, srv.slow, srv.drop = kind, True, 0, 0
    threading.Thread(target=srv.serve_forever, daemon=True).start()
quiet = socket.create_server(("127.0.0.1", 8006))
print("ready", flush=True)
threading.Event().wait()
