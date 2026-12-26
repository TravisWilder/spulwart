"""Mock Home Assistant for tests/labels.sh. 8001 answers every webhook with 200, as the real one does even for
unknown IDs; /api/webhook/refuse 405, /api/webhook/moved a redirect, /api/webhook/closing ends the connection after each
answer without saying so, /api/webhook/short announces content that never comes. 8002 accepts the connection and stays silent. 8003 is the same with https and a certificate for another
name (made by labels.sh, given as second argument).
Every message is written to the file given on the command line, one JSON per line."""
import json, socket, ssl, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

out = open(sys.argv[1], "w", buffering=1)


class Hook(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a): pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"])).decode()
        out.write(json.dumps({"path": self.path, "type": self.headers["Content-Type"], "port": self.server.server_port, "from": self.client_address[1], "body": json.loads(body)}) + "\n")
        name = self.path.rsplit("/", 1)[-1]
        if name == "slow": time.sleep(0.4)
        self.send_response({"refuse": 405, "moved": 302}.get(name, 200))
        if name == "moved": self.send_header("Location", "http://127.0.0.1:8001/api/webhook/elsewhere")
        self.send_header("Content-Length", "50" if name == "short" else "0")   # short: announces more than it sends
        self.end_headers()
        if name == "closing": self.close_connection = True


class Quiet(ThreadingHTTPServer):
    def handle_error(self, *a): pass   # refused handshakes


for port in (8001, 8003):
    server = Quiet(("127.0.0.1", port), Hook)
    if port == 8003:
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(sys.argv[2])
        server.socket = tls.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
quiet = socket.create_server(("127.0.0.1", 8002))
print("ready", flush=True)
threading.Event().wait()
