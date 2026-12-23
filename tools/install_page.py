#!/usr/bin/env python3
"""Assembles the page that installs the firmware from the browser over USB (GitHub Pages). Does not upload anything.

  python3 tools/public_export.py     first: builds the images from the last commit
  python3 tools/install_page.py      creates .cache/public/pages/

The page is installer/ plus the images, the manifests for ESP Web Tools and ESP Web Tools itself
(https://github.com/esphome/esp-web-tools, Apache-2.0). The package comes from npm in a fixed version
with a fixed checksum and is part of the page, so that a visitor loads nothing from other servers.
"""
import base64
import hashlib
import io
import json
import os
import shutil
import sys
import tarfile
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PUBLIC = f"{ROOT}/.cache/public"
TARGET = f"{PUBLIC}/pages"
PACKAGE = "https://registry.npmjs.org/esp-web-tools/-/esp-web-tools-10.5.2.tgz"
PACKAGE_SHA512 = "i5qsHv1bnrb/9gmKEN7qIaDTMOMy6OctrgFVXStrU2s79erY2Z7IKydveNk0eDhQTarfwyR4eXspOUIF6kYawg=="


def package():
    """The package from npm, kept in the cache. Without the right checksum nothing is used."""
    path = f"{ROOT}/.cache/{os.path.basename(PACKAGE)}"
    data = open(path, "rb").read() if os.path.exists(path) else urllib.request.urlopen(PACKAGE, timeout=60).read()
    if base64.b64encode(hashlib.sha512(data).digest()).decode() != PACKAGE_SHA512:
        sys.exit(f"{os.path.basename(PACKAGE)}: wrong checksum")
    with open(path, "wb") as f:
        f.write(data)
    return tarfile.open(fileobj=io.BytesIO(data))


def images(folder):
    """Address and file of every image, from the build's flash_args; checked against SHA256SUMS."""
    sums = dict(reversed(line.split()) for line in open(f"{folder}/SHA256SUMS"))
    r = []
    for line in open(f"{folder}/flash_args").read().splitlines()[1:]:
        if line.strip():
            address, name = line.split()
            if hashlib.sha256(open(f"{folder}/{name}", "rb").read()).hexdigest() != sums[name]:
                sys.exit(f"{name}: does not match SHA256SUMS")
            r.append((int(address, 0), name))
    if [a for a, _ in r] != [0x0, 0x8000, 0x19000, 0x20000]:
        sys.exit("Unexpected addresses in flash_args")
    return r


def main():
    version = open(f"{ROOT}/firmware/version.txt").read().strip()
    firmware = f"{PUBLIC}/spulwart-{version}/firmware"
    if not os.path.exists(f"{firmware}/SHA256SUMS"):
        sys.exit("No images for this version, run tools/public_export.py first")
    if os.path.exists(TARGET):
        shutil.rmtree(TARGET)            # created by this tool, located in the cache
    shutil.copytree(f"{ROOT}/installer", TARGET)
    tools = f"{TARGET}/esp-web-tools"
    os.makedirs(tools)
    os.replace(f"{TARGET}/THIRD-PARTY.txt", f"{tools}/THIRD-PARTY.txt")
    with package() as t:
        for m in t.getmembers():
            if m.isfile() and (m.name == "package/LICENSE" or (m.name.startswith("package/dist/web/") and m.name.endswith(".js"))):
                with open(f"{tools}/{os.path.basename(m.name)}", "wb") as f:
                    f.write(t.extractfile(m).read())
    # One folder per version: a cached manifest never points to images of another version.
    parts = []
    os.makedirs(f"{TARGET}/{version}")
    for address, name in images(firmware):
        path = f"{version}/{os.path.basename(name)}"
        shutil.copyfile(f"{firmware}/{name}", f"{TARGET}/{path}")
        parts.append({"path": path, "offset": address})
    for n in ("LICENSE", "THIRD-PARTY.txt"):
        shutil.copyfile(f"{firmware}/{n}", f"{TARGET}/{n}")
    manifest = {"name": "Spulwart", "version": version,
                "builds": [{"chipFamily": "ESP32-S3", "parts": parts}]}
    # Without new_install_prompt_erase the whole device is erased first. For the update see installer/page.js.
    # After the first installation the page asks for Wi-Fi (firmware/main/improv.cpp); it waits up to 20 s for
    # the device, which has to format its storage first. After an update Wi-Fi is already set: no waiting.
    # The firmware reports another name than this manifest, otherwise the page would offer an update.
    for name, more in (("manifest.json", {"new_install_improv_wait_time": 20}),
                       ("update.json", {"new_install_improv_wait_time": 0, "new_install_prompt_erase": True})):
        with open(f"{TARGET}/{name}", "w", encoding="utf-8") as f:
            json.dump(manifest | more, f, indent=2)
            f.write("\n")
    open(f"{TARGET}/.nojekyll", "w").close()
    print(f"Done, nothing uploaded: {os.path.relpath(TARGET, ROOT)} (version {version})")


if __name__ == "__main__":
    main()
