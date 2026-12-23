"""Signs a firmware image for an update source (format: core/update.hpp): your own, or the
releases of the public repository, whose public key is built into the firmware.

  python3 tools/release.py keygen FOLDER
      creates a key pair: update-private.pem (keep it secret, never put it into the project) and
      update-public.pem (enter it in Spulwart under Settings -> Update)
  python3 tools/release.py sign PRIVATE.pem IMAGE.bin FOLDER [--notes TEXT] [--name FILE.bin]
      puts spulwart.bin and update.json into FOLDER; publish both together.
      --name: file name of the image there (for a release: the name of the BIN that is already in FOLDER)
  python3 tools/release.py verify PUBLIC.pem FOLDER
  python3 tools/release.py selftest

Needs the openssl program. The private key is only passed to openssl.
"""
import argparse
import base64
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

# Temporary files inside the project, not in /tmp
tempfile.tempdir = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), ".cache", "tmp")
os.makedirs(tempfile.tempdir, exist_ok=True)


def signed_text(version, size, sha256, notes):
    """Exactly these bytes are signed by core::update::signed_text()."""
    return f"spulwart-update-1\n{version}\n{size}\n{sha256}\n{notes}".encode()


def describe(image):
    """Version from the image's app description (esp_app_desc_t from byte 32)."""
    desc = image[32:32 + 256]
    if len(desc) < 256 or image[0] != 0xE9 or desc[:4] != bytes.fromhex("3254cdab"):
        sys.exit("This is not an ESP-IDF image.")
    text = lambda at: desc[at:at + 32].split(b"\0")[0].decode()
    version, project = text(16), text(48)
    if project != "spulwart":
        sys.exit("This image is not from Spulwart.")
    return version


def openssl(*args, data=None):
    r = subprocess.run(["openssl", *args], input=data, capture_output=True)
    if r.returncode != 0:
        sys.exit("openssl: " + r.stderr.decode(errors="replace").strip().splitlines()[-1])
    return r.stdout


def keygen(folder):
    private, public = (os.path.join(folder, f"update-{n}.pem") for n in ("private", "public"))
    if os.path.exists(private):
        sys.exit("There is already a key there, nothing changed.")
    os.makedirs(folder, exist_ok=True)
    old = os.umask(0o077)
    openssl("genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", private)
    os.umask(old)
    openssl("pkey", "-in", private, "-pubout", "-out", public)
    print(f"Secret: {private}\nPublic: {public}")


def sign(private, image_path, folder, notes, name="spulwart.bin"):
    image = open(image_path, "rb").read()
    version, sha = describe(image), hashlib.sha256(image).hexdigest()
    if len(notes.encode()) > 1000 or any(ord(c) < 32 and c != "\n" for c in notes):
        sys.exit("Notes: at most 1000 bytes, no control characters.")
    sig = openssl("dgst", "-sha256", "-sign", private, data=signed_text(version, len(image), sha, notes))
    if os.path.basename(name) != name or not name.endswith(".bin"):
        sys.exit("--name: a file name ending in .bin, without a folder.")
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, name)
    if os.path.abspath(target) != os.path.abspath(image_path):
        shutil.copyfile(image_path, target)
    with open(os.path.join(folder, "update.json"), "w") as f:
        json.dump({"version": version, "url": name, "size": len(image), "sha256": sha, "notes": notes,
                   "signature": base64.b64encode(sig).decode()}, f, ensure_ascii=False, indent=2)
    print(f"Version {version}, {len(image)} bytes, in {folder}")


def verify(public, folder):
    m = json.load(open(os.path.join(folder, "update.json")))
    image = open(os.path.join(folder, m["url"]), "rb").read()
    if len(image) != m["size"] or hashlib.sha256(image).hexdigest() != m["sha256"] or describe(image) != m["version"]:
        sys.exit("Image and details do not match.")
    with tempfile.NamedTemporaryFile() as sig:
        sig.write(base64.b64decode(m["signature"]))
        sig.flush()
        openssl("dgst", "-sha256", "-verify", public, "-signature", sig.name,
                data=signed_text(m["version"], m["size"], m["sha256"], m["notes"]))
    print(f"Signature valid, version {m['version']}")


def selftest():
    # same case as test_update in tests/core/test_core.cpp
    assert signed_text("1.2.3", 2000, "a" * 64, "Neu\nDazu") == b"spulwart-update-1\n1.2.3\n2000\n" + b"a" * 64 + b"\nNeu\nDazu"
    desc = bytes.fromhex("3254cdab") + bytes(12) + b"1.2.3".ljust(32, b"\0") + b"spulwart".ljust(32, b"\0")
    image = b"\xe9" + bytes(31) + desc.ljust(256, b"\0") + os.urandom(1000)
    with tempfile.TemporaryDirectory() as d:
        keygen(d + "/k")
        assert os.stat(d + "/k/update-private.pem").st_mode & 0o077 == 0
        open(d + "/i.bin", "wb").write(image)
        sign(d + "/k/update-private.pem", d + "/i.bin", d + "/out", "Neu\nDazu")
        verify(d + "/k/update-public.pem", d + "/out")
        # as for a release: the image is already there under its own name
        sign(d + "/k/update-private.pem", d + "/out/spulwart.bin", d + "/out", "", "spulwart.bin")
        shutil.copyfile(d + "/i.bin", d + "/out/spulwart-1.2.3.bin")
        sign(d + "/k/update-private.pem", d + "/out/spulwart-1.2.3.bin", d + "/out", "Neu\nDazu", "spulwart-1.2.3.bin")
        verify(d + "/k/update-public.pem", d + "/out")
        m = json.load(open(d + "/out/update.json"))
        assert m["url"] == "spulwart-1.2.3.bin"
        m["notes"] = "anders"
        json.dump(m, open(d + "/out/update.json", "w"))
        try:
            verify(d + "/k/update-public.pem", d + "/out")
        except SystemExit:
            print("ok")
        else:
            raise AssertionError("changed details were accepted")


p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
s = p.add_subparsers(dest="cmd", required=True)
a = s.add_parser("keygen"); a.add_argument("folder")
a = s.add_parser("sign"); a.add_argument("private"); a.add_argument("image"); a.add_argument("folder"); a.add_argument("--notes", default=""); a.add_argument("--name", default="spulwart.bin")
a = s.add_parser("verify"); a.add_argument("public"); a.add_argument("folder")
s.add_parser("selftest")
o = p.parse_args()
if o.cmd == "keygen": keygen(o.folder)
elif o.cmd == "sign": sign(o.private, o.image, o.folder, o.notes, o.name)
elif o.cmd == "verify": verify(o.public, o.folder)
else: selftest()
