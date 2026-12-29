"""Collects the license notices of the third-party parts in the image (usage: docker/run.sh licenses [--check]).

The starting point is what the linker really included (firmware/build/spulwart.map).
Each object file leads via compile_commands.json to its source file and that file's header
(license identifier, copyright holders), and from there to a part in PARTS. Anything that cannot be
assigned or has an unknown license is an error. That way a new library gets noticed.

  no option   writes THIRD-PARTY.txt
  --check     writes nothing, reports differences
  --selftest  checks that unknown parts and differences are noticed

Runs in the ESP-IDF container (original texts come from there) and needs firmware/build/ and
webapp/node_modules/. Texts that ESP-IDF only refers to are in tools/license_texts/.
"""
import collections
import glob
import json
import os
import re
import sys
import textwrap

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = f"{ROOT}/firmware/build"
IDF = os.environ.get("IDF_PATH", "/opt/esp/idf")
MC = f"{ROOT}/firmware/managed_components"
TEXTS = f"{ROOT}/tools/license_texts"
OUTPUTS = ("THIRD-PARTY.txt",)
OWN = "own"


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def aus_copyright_rst(start, end):
    t = read(f"{IDF}/docs/en/COPYRIGHT.rst")
    t = t[t.index(start):t.index(end)]
    return re.sub(r"^=+\n", "", t.split("\n", 1)[1], flags=re.M).strip()


APACHE = f"{IDF}/components/esp_wifi/lib/LICENSE"
BSD3 = f"{TEXTS}/BSD-3-Clause.txt"
OFL = f"{ROOT}/tools/fonts/OFL.txt"
INTER = f"{ROOT}/tools/fonts/Inter-OFL.txt"

# Part: name, license, URL, text (file or function), note.
# Order = order in the output.
Part = collections.namedtuple("Part", "name license url text note", defaults=("",))
PARTS = {
    "idf": Part("ESP-IDF 6.1.1", "Apache-2.0", "https://github.com/espressif/esp-idf", APACHE),
    "wlan": Part("ESP-IDF, precompiled Wi-Fi, PHY and coexistence libraries", "Apache-2.0; parts BSD-2-Clause",
                 "https://github.com/espressif/esp32-wifi-lib", f"{TEXTS}/freebsd-net80211.txt",
                 "Binary libraries by Espressif under the Apache License 2.0. They contain parts of FreeBSD net80211:"),
    "espressif": Part("Espressif components: mqtt, mdns, esp_lvgl_port, esp_lcd_st7796, esp_lcd_touch, "
                      "esp_lcd_touch_ft5x06, cmake_utilities", "Apache-2.0", "https://components.espressif.com", APACHE),
    "freertos": Part("FreeRTOS kernel", "MIT", "https://www.freertos.org",
                     f"{IDF}/components/freertos/FreeRTOS-Kernel/LICENSE.md"),
    "lwip": Part("lwIP", "BSD-3-Clause", "https://savannah.nongnu.org/projects/lwip/", f"{IDF}/components/lwip/lwip/COPYING"),
    "mbedtls": Part("Mbed TLS and TF-PSA-Crypto", "Apache-2.0 (chosen from Apache-2.0 OR GPL-2.0-or-later)",
                    "https://github.com/Mbed-TLS/mbedtls", APACHE),
    "wpa": Part("wpa_supplicant", "BSD-3-Clause", "https://w1.fi/wpa_supplicant/", f"{IDF}/components/wpa_supplicant/README"),
    "httpparser": Part("http_parser", "MIT", "https://github.com/nodejs/http-parser", f"{IDF}/components/http_parser/LICENSE.txt"),
    "fatfs": Part("FatFs", "BSD-1-Clause style", "http://elm-chan.org/fsw/ff/", None),
    "sdmmc": Part("SD/MMC driver, derived from OpenBSD", "ISC", "https://www.openbsd.org", None),
    "tlsf": Part("TLSF allocator (used by ESP-IDF and LVGL)", "BSD-3-Clause", "https://github.com/mattconte/tlsf", f"{TEXTS}/tlsf.txt"),
    "ubsan": Part("UBSan runtime", "BSD-2-Clause", "https://github.com/espressif/esp-idf", None),
    "xtensa": Part("Xtensa HAL and headers", "MIT", "https://github.com/espressif/esp-idf",
                   lambda: aus_copyright_rst("Xtensa libhal MIT License", "TinyBasic Plus MIT License")),
    "mqttmsg": Part("MQTT message library", "BSD-3-Clause", "https://github.com/espressif/esp-mqtt", BSD3),
    "picolibc": Part("picolibc (C library)", "BSD style, several", "https://github.com/picolibc/picolibc",
                     lambda: picolibc_text()),
    "gcc": Part("libstdc++ and libgcc (GCC runtime)", "GPL-3.0-or-later WITH GCC-exception-3.1", "https://gcc.gnu.org",
                lambda: read(glob.glob("/opt/esp/tools/xtensa-esp-elf/*/xtensa-esp-elf/share/licenses/gcc/COPYING.RUNTIME")[0]),
                "Runtime libraries of the compiler. The exception below allows combining them with programs "
                "under any license. The GPL itself: https://www.gnu.org/licenses/gpl-3.0.txt"),
    "arduinojson": Part("ArduinoJson", "MIT", "https://arduinojson.org", f"{MC}/bblanchon__arduinojson/LICENSE.txt"),
    "esplittlefs": Part("esp_littlefs", "MIT", "https://github.com/joltwallet/esp_littlefs", f"{MC}/joltwallet__littlefs/LICENSE"),
    "littlefs": Part("littlefs", "BSD-3-Clause", "https://github.com/littlefs-project/littlefs",
                     f"{MC}/joltwallet__littlefs/src/littlefs/LICENSE.md"),
    "lvgl": Part("LVGL", "MIT", "https://lvgl.io", f"{MC}/lvgl__lvgl/LICENCE.txt"),
    "qrcodegen": Part("QR Code generator library", "MIT", "https://www.nayuki.io/page/qr-code-generator-library",
                      f"{MC}/lvgl__lvgl/src/libs/qrcode/LICENSE.txt"),
    "sprintf": Part("printf implementation in LVGL", "MIT", "https://github.com/mpaland/printf",
                    f"{MC}/lvgl__lvgl/src/stdlib/builtin/LICENSE_SPRINTF.txt"),
    "montserrat": Part("Montserrat (font)", "OFL-1.1", "https://github.com/JulietaUla/Montserrat", OFL,
                       "Used as bitmap fonts on the display."),
    "inter": Part("Inter (font, web app)", "OFL-1.1", "https://github.com/rsms/inter", INTER,
                  "Reduced to the characters and weights the web app uses."),
    "fontawesome": Part("Font Awesome 5 Free (symbols in LVGL's fonts)", "OFL-1.1 (fonts)", "https://fontawesome.com",
                        f"{TEXTS}/font-awesome.txt", "The text of the SIL Open Font License 1.1 is printed under Montserrat."),
    "mozilla": Part("CA certificates from Mozilla", "MPL-2.0", "https://curl.se/docs/caextract.html", None,
                    "List of public certificate authorities, taken from the Mozilla source tree and converted by the curl "
                    "project and ESP-IDF. Source form at the address above, license text: https://www.mozilla.org/MPL/2.0/"),
    "svelte": Part("Svelte (web app)", "MIT", "https://svelte.dev", f"{ROOT}/webapp/node_modules/svelte/LICENSE.md"),
    "esmenv": Part("esm-env (web app)", "MIT", "https://github.com/benmccann/esm-env", f"{ROOT}/webapp/node_modules/esm-env/LICENSE"),
}
# Without an object file of their own in the image: only headers, data or parts of the web app.
ALWAYS = ("arduinojson", "montserrat", "inter", "fontawesome", "mozilla", "svelte", "esmenv")
WEB_PACKAGES = {"svelte", "esm-env"}

# Source file -> part, the first match wins.
PATHS = [
    (r"^{ROOT}/firmware/(main|components)/", OWN),
    (r"/lvgl__lvgl/src/libs/qrcode/", "qrcodegen"),
    (r"/lvgl__lvgl/src/stdlib/builtin/lv_tlsf", "tlsf"),
    (r"/lvgl__lvgl/src/stdlib/builtin/lv_sprintf", "sprintf"),
    (r"/lvgl__lvgl/src/libs/", None),              # other embedded libraries: assign them first
    (r"/lvgl__lvgl/", "lvgl"),
    (r"/joltwallet__littlefs/src/(littlefs/|lfs_config\.c$)", "littlefs"),
    (r"/joltwallet__littlefs/", "esplittlefs"),
    (r"/espressif__mqtt/.*/mqtt_msg\.c$", "mqttmsg"),
    (r"/espressif__[a-z0-9_]+/", "espressif"),
    (r"^{IDF}/components/freertos/FreeRTOS-Kernel/", "freertos"),
    (r"^{IDF}/components/(lwip|esp_netif/lwip/netif)/", "lwip"),
    (r"^{IDF}/components/mbedtls/mbedtls/", "mbedtls"),
    (r"^{IDF}/components/wpa_supplicant/", "wpa"),
    (r"^{IDF}/components/http_parser/", "httpparser"),
    (r"^{IDF}/components/fatfs/", "fatfs"),
    (r"^{IDF}/components/sdmmc/", "sdmmc"),
    (r"^{IDF}/components/heap/tlsf/", "tlsf"),
    (r"^{IDF}/components/esp_system/ubsan\.c$", "ubsan"),
    (r"^{IDF}/components/xtensa/", "xtensa"),
    (r"^{IDF}/components/", "idf"),
    (r"^{BUILD}/", OWN),                         # generated during the build (web app, certificate list: see ALWAYS)
]
# Archives without source code in the project.
ARCHIVES = {
    "libphy": "wlan", "libnet80211": "wlan", "libpp": "wlan", "libbtbb": "wlan", "libespnow": "wlan", "libmesh": "wlan",
    "libcore": "wlan", "libxt_hal": "xtensa", "libstdc++": "gcc", "libgcc": "gcc", "libc": "picolibc",
}
# License identifiers a part may carry besides its own. "" = file without an identifier.
IDENTIFIERS = {
    "idf": {"Apache-2.0", "Apache-2.0 OR MIT"}, "espressif": {"Apache-2.0"},
    "freertos": {"MIT", "Apache-2.0"}, "lwip": {"", "BSD-3-Clause", "Apache-2.0"},
    "mbedtls": {"Apache-2.0 OR GPL-2.0-or-later", "Apache-2.0"}, "wpa": {"", "BSD-3-Clause", "Apache-2.0"},
    "httpparser": {""}, "fatfs": {"", "Apache-2.0"}, "sdmmc": {"", "Apache-2.0"}, "tlsf": {"", "BSD-3-Clause"},
    "ubsan": {""}, "xtensa": {"", "MIT", "Apache-2.0"}, "mqttmsg": {"BSD-3-Clause"}, "esplittlefs": {""},
    "littlefs": {"BSD-3-Clause"}, "lvgl": {"", "MIT"}, "qrcodegen": {""}, "sprintf": {""},
}
GRANT = re.compile(r"Redistribution|Permission (is hereby granted|to use)|Licensed under", re.I)
HOLDER = re.compile(r"copyright\s*(\(c\)|©|\d{4}|the \w+ \w+ contributors)|\(c\)\s*\d{4}|SPDX-FileCopyrightText|\(C\)ChaN", re.I)


def included(text):
    """Archive -> object files from the section of included archive members."""
    part = text.split("Discarded input sections")[0]
    r = collections.defaultdict(set)
    for m in re.finditer(r"^(?:\S+/)?(lib[\w+.-]+)\.a\(([^)\s]+)\)", part, re.M):
        r[m[1]].add(m[2])
    return r


def source_files():
    """(target, object name) -> source file, plus object name -> all source files."""
    by_target, by_name = {}, collections.defaultdict(set)
    for c in json.loads(read(f"{BUILD}/compile_commands.json")):
        output = c.get("output") or re.search(r" -o (\S+)", c["command"])[1]
        m = re.search(r"CMakeFiles/(?:__idf_)?([\w+.-]+)\.dir/(.+)$", output)
        if m:
            name = os.path.basename(m[2])
            source = c["file"].replace("/work/", ROOT + "/", 1) if c["file"].startswith("/work/") else c["file"]
            by_target["lib" + m[1], name] = source
            by_name[name].add(source)
    return by_target, by_name


def file_header(path):
    """License identifier, copyright lines and (if there is no identifier) the license text from a source file's header."""
    t = read(path)[:9000]
    blocks = re.findall(r"/\*.*?\*/|(?:^//[^\n]*\n)+", t, re.S | re.M)
    identifier = re.search(r"SPDX-License-Identifier:\s*([^\n*]+)", t)
    holders, texts = [], []
    for b in blocks:
        if not HOLDER.search(b):
            continue
        lines = [re.sub(r"^\s*(/\*+|\*+/|\*+|//+|/)?[ \t]?|\s*(\*+/|-+\*?/|\*|\s{2,}/)?\s*$", "", z) for z in b.splitlines()]
        lines = [z for z in lines if not re.fullmatch(r"[-=/*\s]{4,}", z)]
        for z in lines:
            if HOLDER.search(z) and not re.match(r"\s*(this|the above|\d\.|notice)", z, re.I):
                holders.append(re.sub(r"\s+", " ", z.replace("SPDX-FileCopyrightText:", "Copyright (c)")).strip(" .*"))
        if not identifier and GRANT.search(b):
            texts.append(re.sub(r"\n{3,}", "\n\n", "\n".join(lines)).strip())
    if not identifier and texts and all("Licensed under the Apache License, Version 2.0" in x for x in texts):
        return "Apache-2.0", holders, []
    return (identifier[1].strip() if identifier else ""), holders, texts


def terms(text):
    """Form of a license text for comparison: only the terms, without copyright holders, line breaks and additions."""
    m = re.search(r"(Redistribution and use|Permission is hereby|Permission to use).*", text, re.S)
    t = re.split(r"(?<=SUCH DAMAGE)\.", m[0])[0] if m else text
    return re.sub(r"\W+", "", t).lower()


def merged(holders):
    """Merges the same holders with different years into one line, with the first and last year."""
    years, rest = collections.defaultdict(set), set()
    for u in holders:
        m = re.fullmatch(r"copyright\s*(?:\(c\)|©)?\s*((?:\d{4}[-, ]*)+)(\D.*)", u, re.I)
        if m:
            years[m[2].strip()].update(re.findall(r"\d{4}", m[1]))
        else:
            rest.add(u)
    for holder, j in years.items():
        rest.add(f"Copyright (c) {min(j)}{'-' + max(j) if len(j) > 1 else ''} {holder}")
    return sorted(rest, key=str.lower)


def picolibc_text():
    """Only the sections of COPYING.picolibc that concern included files, and their license texts."""
    objects = {re.sub(r"\.o$", "", o) for o in included(read(f"{BUILD}/spulwart.map"))["libc"]}
    paragraphs = re.split(r"\n\n(?=\S)", read(f"{IDF}/components/esp_libc/COPYING.picolibc"))
    files, licenses, wanted = [], {}, set()
    for a in paragraphs:
        if a.startswith("Files:"):
            fields = re.split(r"\n(?=\S)", a)
            paths = fields[0][6:].split()
            matches = [p for p in paths if p == "*" or re.sub(r"^newlib/", "", p).replace("/", "_") in objects]
            if matches:
                rest = "\n".join(fields[1:])
                files.append("Files: " + "\n ".join("all others" if p == "*" else p for p in matches) + "\n" + rest)
                wanted.add(re.search(r"^License:\s*(\S+)", rest, re.M)[1])
        elif a.startswith("License:"):
            licenses[a.split()[1]] = a
    missing = wanted - set(licenses)
    if missing or any("GPL" in g for g in wanted):
        raise SystemExit(f"picolibc: unexpected licenses {sorted(wanted)}")
    lines = [re.sub(r"^ \.$", "", z) for g in sorted(wanted) for z in (licenses[g] + "\n").split("\n")]
    return "\n\n".join(files) + "\n\n" + "\n".join(lines).strip()


def evaluate(archives, by_target, by_name, archive_parts=None, web_packages=None):
    """-> (part -> {holders, texts, files}), list of errors"""
    archive_parts = ARCHIVES if archive_parts is None else archive_parts
    paths = [(re.compile(p.format(ROOT=re.escape(ROOT), IDF=re.escape(IDF), BUILD=re.escape(BUILD))), t) for p, t in PATHS]
    found = collections.defaultdict(lambda: {"holders": set(), "texts": {}, "files": 0})
    errors = []
    for archive, objects in sorted(archives.items()):
        for o in sorted(objects):
            source = by_target.get((archive, o))
            if source is None and archive not in archive_parts:
                # Combined from several build targets (TF-PSA-Crypto): the object name must be unique.
                candidates = {q for q in by_name.get(o, ()) if "/mbedtls/" in q} if archive.startswith("libtfpsa") else set()
                source = next(iter(candidates)) if len(candidates) == 1 else None
            if source is None:
                part = archive_parts.get(archive)
                if part is None:
                    errors.append(f"{archive}.a({o}): not assigned to any part")
                else:
                    found[part]["files"] += 1
                continue
            part = next((t for p, t in paths if p.search(source)), None)
            if part is None:
                errors.append(f"{archive}.a({o}): source {os.path.relpath(source, ROOT)} not assigned to any part")
                continue
            if part == OWN:
                continue
            identifier, holders, texts = file_header(source) if os.path.exists(source) else ("", [], [])
            if identifier not in IDENTIFIERS[part]:
                errors.append(f"{archive}.a({o}): license '{identifier or 'without identifier'}' not expected for '{PARTS[part].name}'")
            f = found[part]
            f["files"] += 1
            f["holders"].update(holders)
            for t in texts:
                f["texts"].setdefault(terms(t), t)
    unknown = (used_web_packages() if web_packages is None else web_packages) - WEB_PACKAGES
    errors += [f"Web app: package {p} not assigned to any part" for p in sorted(unknown)]
    for t in ALWAYS:
        found[t]
    return found, errors


def used_web_packages():
    """Packages the web app includes at runtime: its own imports and those of Svelte in the browser."""
    r = set()
    files = glob.glob(f"{ROOT}/webapp/src/**/*", recursive=True)
    sv = f"{ROOT}/webapp/node_modules/svelte/src"
    for d in ("internal/client", "internal/shared", "reactivity", "store", "events"):
        files += glob.glob(f"{sv}/{d}/**/*.js", recursive=True)
    for d in files:
        if d.endswith((".js", ".svelte")):
            for m in re.finditer(r"^\s*(?:import|export)\b[^;'\"]*?from\s+['\"]([^.'\"/#][^'\"]*)['\"]", read(d), re.M):
                r.add("/".join(m[1].split("/")[:2]) if m[1].startswith("@") else m[1].split("/")[0])
    return r


def render(found):
    parts = [k for k in PARTS if k in found]
    z = ["SPULWART: LICENSES OF THIRD-PARTY PARTS / LIZENZEN DER FREMDEN TEILE", "",
         read(f"{ROOT}/LICENSE").split("\n")[0], "",       # the required notice line of our own license
         "Spulwart itself is licensed under the PolyForm Noncommercial License 1.0.0 (file LICENSE,",
         "https://polyformproject.org/licenses/noncommercial/1.0.0). The parts listed here are built into",
         "the firmware image or the web app and keep their own licenses, printed below.", "",
         "Spulwart selbst steht unter der PolyForm Noncommercial License 1.0.0. Die hier genannten Teile",
         "stecken im Firmware-Image oder in der Web-App und behalten ihre eigenen, unten abgedruckten Lizenzen.", ""]
    width = 74
    for i, k in enumerate(parts, 1):
        z.append(f"{i:3}. {PARTS[k].name}  [{PARTS[k].license}]")
    printed = {}
    for i, k in enumerate(parts, 1):
        t, f = PARTS[k], found[k]
        z += ["", "", "=" * width, f"{i}. {t.name}", f"License: {t.license}", t.url, "=" * width]
        if t.note:
            z += ["", t.note]
        holders = merged(f["holders"])
        if holders:
            z += ["", "Copyright notices from the source files used:"] + [f"  {u}" for u in holders]
        text = t.text() if callable(t.text) else read(t.text) if t.text else ""
        if k == "xtensa":
            f["texts"] = {}       # same MIT text as in the section, copyright holders are listed above
        f["texts"].pop(terms(text), None)
        for x in ([text.strip("\n")] if text else []) + [f["texts"][s] for s in sorted(f["texts"])]:
            if x in printed:
                z += ["", f"License text: see {printed[x]}."]
            else:
                printed[x] = f"{i}. {t.name}"
                z += ["", x]
    # Wrap overlong lines so that the file stays readable on a phone too; the wording stays the same.
    lines = [u for s in "\n".join(z).split("\n") for u in (textwrap.wrap(s, 100, break_long_words=False) if len(s) > 104 else [s.rstrip()])]
    return "\n".join(lines) + "\n"


def selftest(archives, by_target, by_name):
    ok = evaluate(archives, by_target, by_name)[1] == []
    foreign = {**archives, "libnew": {"new.c.obj"}}
    without = {k: v for k, v in ARCHIVES.items() if k != "libphy"}
    cases = {
        "everything assigned": ok,
        "new archive is noticed": any("libnew" in f for f in evaluate(foreign, by_target, by_name)[1]),
        "missing assignment is noticed": any("libphy" in f for f in evaluate(archives, by_target, by_name, without)[1]),
        "new web package is noticed": any("examplepackage" in f for f in
                                        evaluate(archives, by_target, by_name, web_packages={"svelte", "examplepackage"})[1]),
    }
    old = IDENTIFIERS["httpparser"]
    IDENTIFIERS["httpparser"] = {"MIT"}
    cases["different license is noticed"] = any("http_parser" in f for f in evaluate(archives, by_target, by_name)[1])
    IDENTIFIERS["httpparser"] = old
    for n, r in cases.items():
        print("ok     " if r else "FAILED ", n)
    return all(cases.values())


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode not in ("", "--check", "--selftest"):
        sys.exit(__doc__)
    archives = included(read(f"{BUILD}/spulwart.map"))
    by_target, by_name = source_files()
    if mode == "--selftest":
        sys.exit(0 if selftest(archives, by_target, by_name) else 1)
    found, errors = evaluate(archives, by_target, by_name)
    if errors:
        print("\n".join(errors[:40]))
        sys.exit(f"{len(errors)} errors: add the assignment in tools/licenses.py")
    text = render(found)
    for name in OUTPUTS:
        target = f"{ROOT}/{name}"
        same = os.path.exists(target) and read(target) == text
        if mode == "--check":
            if not same:
                sys.exit(f"{name} is out of date: docker/run.sh licenses")
        elif not same:
            with open(target, "w", encoding="utf-8") as f:
                f.write(text)
    print(f"{len(found)} parts, {sum(f['files'] for f in found.values())} built-in files, {len(text.encode())} bytes")


main()
