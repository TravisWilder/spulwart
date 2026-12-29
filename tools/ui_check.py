"""Opens the web UI in a browser (Playwright), takes a screenshot of every
view and collects the page's errors.

Once: pip install --target .cache/pwlib playwright==1.66.0 (in the same image).
Usage (web access without password must be enabled):
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e PYTHONPATH=/work/.cache/pwlib -v "$PWD":/work -w /work \
      mcr.microsoft.com/playwright/python:v1.66.0-noble \
      python3 tools/ui_check.py <host> .cache/ui

With a third argument (path to webapp/dist/index.html) the locally built web app
is loaded instead of the device's page; the API is still the device's.
This way the UI can be checked without an update.

Before each screenshot, text fields, <code>, elements with data-private and IPv4 and MAC addresses are replaced by
placeholders (only on screen, nothing is saved), so that pages can be checked without real values.
UI_TABS=Einstellungen,Lager limits the run to these tabs. UI_DEMO=1 adds Bambu spools to /api/ams, a Home Assistant
section (/api/ha), and sample printer messages and a weigh list to /api/status.

UI_SPOOL=17 adds the history of this spool and the pictures of the spool types in its window (changes nothing).

UI_WATCH=70 takes no pictures: it keeps the pages open for that many seconds and prints every change of the bar
about an update and every reload, to see on the device what an open browser shows during an update.

The images can still show the device's address and network name (e.g. the
Status tab): do not pass them on.
"""
import os
import sys
import time

from playwright.sync_api import Error, sync_playwright

TABS = ["Inventar", "Lager", "Statistik", "Status", "Einstellungen"]
# Sub-tabs (links in the bars below the header, "A/B" = B inside A); each one gets its own screenshot.
SUBTABS = {"Einstellungen": ["Allgemein/Web", "Allgemein/Display", "Allgemein/Sprache", "Netzwerk", "Drucker", "Waage", "APIs/API", "APIs/Home Assistant",
                             "APIs/Regallicht", "Sicherung", "Update"]}
# Dialogs that are opened in addition (and closed without saving).
DIALOGS = {"Inventar": "Neue Spule", "Lager": "Neuer Ort"}

# Replaces displayed values with placeholders (does not change any app state).
# Runs as an init script: a MutationObserver masks every change again at once
# (the app polls continuously and writes real values back while doing so).
MASK_INIT = r"""(() => {
  const ip = /\b\d{1,3}(\.\d{1,3}){3}\b/g, mac = /\b[0-9a-f]{2}([:-][0-9a-f]{2}){5}\b/gi;
  const skip = ['checkbox', 'radio', 'color', 'number', 'range', 'file', 'password'];
  let busy = false;
  window.__mask = () => {
    if (busy || !document.body) return;
    busy = true;
    for (const el of document.querySelectorAll('input, textarea')) {
      if (!skip.includes(el.type) && el.value && el.value !== 'Beispiel') el.value = 'Beispiel';
    }
    for (const el of document.querySelectorAll('code:not([data-private])')) {
      if (el.textContent !== 'ab12cd34…ef56ab78') el.textContent = 'ab12cd34…ef56ab78';
      el.removeAttribute('title');
    }
    for (const el of document.querySelectorAll('[data-private]')) {
      if (el.textContent !== 'Beispiel') el.textContent = 'Beispiel';
      el.removeAttribute('title');
    }
    const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    for (let n = w.nextNode(); n; n = w.nextNode()) {
      const v = n.nodeValue.replace(ip, '0.0.0.0').replace(mac, '00:00:00:00:00:00');
      if (v !== n.nodeValue) n.nodeValue = v;
    }
    busy = false;
  };
  // Checks whether anything real would still be visible (to delete the picture in that case).
  window.__leak = () => {
    const txt = document.body.innerText;
    if (/\b\d{1,3}(\.\d{1,3}){3}\b/.test(txt.replace(/0\.0\.0\.0/g, ''))) return true;
    for (const el of document.querySelectorAll('input, textarea')) {
      if (!skip.includes(el.type) && el.value && el.value !== 'Beispiel') return true;
    }
    return false;
  };
  const start = () => {
    new MutationObserver(() => window.__mask()).observe(document.body, { subtree: true, childList: true, characterData: true });
    window.__mask();
  };
  if (document.body) start(); else document.addEventListener('DOMContentLoaded', start);
})()"""


def demo_status(route):
    """UI_DEMO=1: sample messages and weigh list in /api/status, to see how they look
    without a real printer error (made-up values)."""
    resp = route.fetch()
    data = resp.json()
    pr = data.setdefault("printer", {})
    wiki = "https://e.bambulab.com/index.php?s=device_hms&lang=de&e="
    pr["hms"] = [
        {"code": "0700_2300_0002_0025", "level": "serious", "url": wiki + "0700230000020025", "where": "A4"},
        {"code": "0300_0100_0004_0002", "level": "info", "url": wiki + "0300010000040002"},
    ]
    pr["print_error"] = "0700_8010"
    data.setdefault("inventory", {})["weigh"] = 3
    route.fulfill(response=resp, json=data)


def demo_ams(route):
    """UI_DEMO=1: one unknown and one recognized Bambu spool in /api/ams (made-up values)."""
    resp = route.fetch()
    data = resp.json()
    trays = [t for u in data.get("units", []) for t in u.get("trays", [])]
    ids = [a["spool_id"] for a in data.get("assigned", [])][:2]
    free = next((t for t in trays if not t.get("spool")), None)
    if free is not None:
        free.update(loaded=True, material=free.get("material") or "PLA", color=free.get("color") or "#f0f0f0")
        free["bambu"] = {"material": "PLA", "subtype": "Basic", "series": "PLA Basic", "weight_g": 1000,
                         "color": "#f0f0f0", "spool_id": 0, "offer": True, "candidates": ids}
    taken = next((t for t in trays if t.get("spool")), None)
    if taken is not None:
        taken["bambu"] = {"material": "PLA", "subtype": "Matte", "series": "PLA Matte", "weight_g": 1000,
                          "color": "#202020", "spool_id": taken["spool"]["id"], "offer": False}
    route.fulfill(response=resp, json=data)


def demo_ha(route):
    """UI_DEMO=1: Home Assistant section with a made-up connection (even without /api/ha on the device)."""
    if route.request.method != "GET":
        return route.fulfill(json={"ok": True})
    route.fulfill(json={"host": "broker.example", "port": 1883, "user": "spulwart", "pass_set": True,
                        "prefix": "homeassistant",
                        "status": {"link": "connected", "error": "", "published": 42, "connects": 1,
                                   "since_s": 120, "node": "spulwart_abc123", "base": "spulwart/abc123"}})


def watch(browser, host, local_index, seconds):
    """UI_WATCH: what does an open page show while an update is installed?"""
    began, last, pages = time.monotonic(), {}, {}

    def say(name, text):
        print(f"{time.monotonic() - began:6.1f} s  {name:9} {text}", flush=True)

    ctx = browser.new_context(viewport={"width": 1280, "height": 900}, locale="de-DE")
    ctx.add_init_script(MASK_INIT)
    html = open(local_index, "rb").read() if local_index else None
    for name, place in (("inventory", "#inventory"), ("status", "#status"), ("update", "#settings/update")):
        page = pages[name] = ctx.new_page()
        if html:
            page.route(f"http://{host}/", lambda route: route.fulfill(body=html, content_type="text/html; charset=utf-8"))
            page.route(f"http://{host}/inter-*.woff2", lambda route: route.fulfill(path="firmware/main/web/inter.woff2", content_type="font/woff2"))
        page.on("pageerror", lambda e, n=name: say(n, f"page error: {e}"))
        page.on("load", lambda _, n=name: say(n, "page loaded"))
        page.goto(f"http://{host}/{place}")
    while time.monotonic() - began < seconds:
        for name, page in pages.items():
            try:
                now = page.evaluate("""() => { const b = document.querySelector('header .bar'), l = document.querySelector('header .lamp');
                    return (l ? l.className.replace(/svelte-\\S+/g, '').trim() : 'no header') + ' | ' + (b ? b.innerText.replace(/\\s+/g, ' ') : '-')
                        + (document.querySelector('main input[type=password]') && !location.hash.startsWith('#settings') ? ' | sign-in' : ''); }""")
            except Exception:   # is just being reloaded
                continue
            if now != last.get(name):
                last[name] = now
                say(name, now)
        pages["status"].wait_for_timeout(400)
    ctx.close()


def main():
    host, out = sys.argv[1], sys.argv[2]
    local_index = sys.argv[3] if len(sys.argv) > 3 else None
    tabs = [t for t in os.environ.get("UI_TABS", "").split(",") if t] or TABS
    os.makedirs(out, exist_ok=True)
    problems = []
    with sync_playwright() as p:
        # Otherwise the replaced page counts as "public" and may not query the device on the local network.
        browser = p.chromium.launch(args=["--disable-features=BlockInsecurePrivateNetworkRequests,PrivateNetworkAccessChecks,LocalNetworkAccessChecks"])
        if os.environ.get("UI_WATCH"):
            watch(browser, host, local_index, int(os.environ["UI_WATCH"]))
            browser.close()
            return
        for name, viewport in (("desktop", {"width": 1280, "height": 900}), ("phone", {"width": 390, "height": 844})):
            ctx = browser.new_context(viewport=viewport, locale="de-DE")
            ctx.add_init_script(MASK_INIT)
            page = ctx.new_page()
            page.on("console", lambda m: m.type in ("error", "warning") and problems.append(f"{name} console {m.type}: {m.text}"))
            page.on("pageerror", lambda e: problems.append(f"{name} pageerror: {e}"))
            page.on("response", lambda r: r.status >= 400 and problems.append(f"{name} HTTP {r.status} {r.url.split('/', 3)[-1]}"))
            current = {"tab": "Start"}
            page.on("requestfailed", lambda r: problems.append(f"{name} [{current['tab']}] aborted: {r.url.split('/', 3)[-1]} ({r.failure})"))
            if local_index:
                html = open(local_index, "rb").read()
                page.route(f"http://{host}/", lambda route: route.fulfill(body=html, content_type="text/html; charset=utf-8"))
                page.route(f"http://{host}/inter-*.woff2", lambda route: route.fulfill(path="firmware/main/web/inter.woff2", content_type="font/woff2"))
            if os.environ.get("UI_DEMO"):
                page.route(f"http://{host}/api/status", demo_status)
                page.route(f"http://{host}/api/ams", demo_ams)
                page.route(f"http://{host}/api/ha", demo_ha)
            page.goto(f"http://{host}/", wait_until="networkidle")
            for tab in tabs:
                btn = page.get_by_role("button", name=tab, exact=True)
                if btn.count() == 0:
                    problems.append(f"{name}: tab {tab} not found")
                    continue
                current["tab"] = tab
                btn.first.click()
                page.wait_for_timeout(300)
                for sub in SUBTABS.get(tab, [""]):
                    missing = None
                    for step in [x for x in sub.split("/") if x]:
                        link = page.get_by_role("link", name=step, exact=True)
                        try:
                            link.first.wait_for(timeout=2000)   # the inner bar appears after the click on the outer one
                        except Error:
                            missing = step
                            break
                        link.first.click()
                    if missing:
                        problems.append(f"{name}: sub-tab {missing} not found")
                        continue
                    if sub:
                        current["tab"] = f"{tab}/{sub}"
                    page.wait_for_timeout(1500)
                    page.evaluate("window.__mask()")
                    path = os.path.join(out, "-".join(x.lower().replace(" ", "-").replace("/", "-") for x in (name, tab, sub) if x) + ".png")
                    page.screenshot(path=path, full_page=True)
                    os.chmod(path, 0o600)
                    if page.evaluate("window.__leak()"):
                        os.remove(path)
                        problems.append(f"{name} [{current['tab']}]: masking incomplete, picture deleted")
                    if page.evaluate("document.documentElement.scrollWidth > innerWidth"):
                        problems.append(f"{name} [{current['tab']}]: page wider than the screen")
                if tab in DIALOGS:
                    page.get_by_role("button", name=DIALOGS[tab], exact=True).first.click()
                    page.wait_for_timeout(800)
                    page.evaluate("window.__mask()")
                    dpath = os.path.join(out, f"{name}-{tab.lower()}-dialog.png")
                    page.screenshot(path=dpath, full_page=False)
                    os.chmod(dpath, 0o600)
                    page.keyboard.press("Escape")
                    page.wait_for_timeout(300)
            if os.environ.get("UI_SPOOL"):
                current["tab"] = "Verlauf"
                page.goto(f"http://{host}/#spool={int(os.environ['UI_SPOOL'])}")
                page.get_by_role("tab", name="Verlauf").click()
                page.locator("dialog .list li, dialog .msg").first.wait_for(timeout=5000)
                page.wait_for_timeout(500)
                page.evaluate("window.__mask()")
                path = os.path.join(out, f"{name}-history.png")
                page.screenshot(path=path)
                os.chmod(path, 0o600)
                page.get_by_role("tab", name="Angaben").click()
                by_photo = page.get_by_role("button", name="Spulenart nach Bild wählen")
                if by_photo.count():
                    current["tab"] = "Spulenart nach Bild"
                    by_photo.click()
                    page.locator(".pics").scroll_into_view_if_needed()
                    page.wait_for_function("[...document.querySelectorAll('.pics img')].every((i) => i.complete && i.naturalWidth > 0)", timeout=10000)
                    page.evaluate("window.__mask()")
                    path = os.path.join(out, f"{name}-type-by-photo.png")
                    page.screenshot(path=path)
                    os.chmod(path, 0o600)
            ctx.close()
        browser.close()
    print("\n".join(problems) if problems else "no errors")


if __name__ == "__main__":
    main()
