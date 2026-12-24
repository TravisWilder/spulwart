# Shows GET /api/diag in readable form: tools/api.sh /api/diag | python3 tools/diag_view.py
import sys, json
d = json.JSONDecoder().raw_decode(sys.stdin.read())[0]
print("uptime_ms", d["uptime_ms"], "heap", d["heap"])
ev = [(m["t"], "M", m["name"], "free", m["free"], m["min"]) for m in d["marks"]]
ev += [(x["t"], "D", "", "largest", x["largest"], x["min"]) for x in d["drops"]]
for t, k, n, lbl, a, b in sorted(ev):
    print(f"{t:7d} {k} {n:15s} {lbl}={a:6d} min={b:6d}")
print("last_ota", d.get("last_ota"))
if c := d.get("crash"):   # resolve addresses: docker/run.sh addr <ELF> <addresses>
    print("CRASH", c["version"], "after", c["uptime_ms"], "ms:", c["reason"], "core", c["core"], "tasks", c["tasks"])
    print("  ", " ".join(hex(a) for a in c.get("pc", [])))
if i := d.get("idle"):   # the task watchdog triggers after 5000 ms
    print("Idle: longest gap per core", i["longest_ms"], "ms; from 300 ms:",
          " ".join(f"{g['t']}:{g['ms']}ms/C{g['core']}" for g in i["gaps"]) or "none")
if s := d.get("scrolling"):
    print(f"Scrolling on the display: {s['pictures']} pictures, {s['avg_us'] / 1000:.1f} ms each, longest {s['max_us'] / 1000:.1f} ms")
load = d.get("load") or {}
if load.get("tasks"):
    print(f"CPU time over {load['window_ms']} ms (percent of one core), smallest free stack:")
    for t in load["tasks"]:
        print(f"  {t['name']:16s} {t['pct']:5.1f} %  stack free {t['stack_free']:6d}")
