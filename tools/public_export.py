"""Assembles a public version and checks it. Does not upload anything.

  python3 tools/public_export.py                 creates .cache/public/spulwart-<version>/
  python3 tools/public_export.py --check FOLDER  checks a folder with source code or images
  python3 tools/public_export.py --selftest

The folder contains source/ (last commit without the Git history), firmware/ (images freshly built
from it, with checksums and licenses, can be flashed with tools/flash_app.py --full) and
release/ (the same images as ZIP, the app alone as BIN, checksums).

It checks for keys, addresses, names of this computer and forbidden files. A finding is only
reported with file, line and kind, never with its value.
"""
import getpass
import hashlib
import ipaddress
import math
import os
import re
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import zipfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TMP = f"{ROOT}/.cache/tmp"
TARGET = f"{ROOT}/.cache/public"

REQUIRED = ("LICENSE", "THIRD-PARTY.txt", "README.md", "README.de.md", "tools/fonts/OFL.txt", "tools/fonts/Inter-OFL.txt",
            *(f"docs/{l}/{f}.md" for l in ("en", "de") for f in ("guide", "scan-flow", "features", "architecture")))
IMAGES = ("spulwart.bin", "ota_data_initial.bin", "bootloader/bootloader.bin", "partition_table/partition-table.bin", "flash_args")
# sha256 of the license text from polyformproject.org (version 1.0.0), without our required notice line above it
LICENSE_TEXT = "c0ea4a896d2c8c394b29f9427589996db826cd501c512279ff0ed3ef48fabbe5"

FORBIDDEN = re.compile(r"(^|/)(\.env[^/]*|\.secrets|KONZEPT\.md|CLAUDE\.md|id_[a-z0-9]+)$|\.(pem|key|crt|cer|crl|p12|pfx|der|log|pcapng?|bin|elf)$", re.I)
# Third-party license texts name copyright holders with email addresses; that is part of the notice.
LICENSE_FILE = re.compile(r"(^|/)(THIRD-PARTY\.txt|licenses\.txt|(Inter-)?OFL\.txt|LICENSE)$|(^|/)license_texts/")
# Checksums of the package managers
LOCK_FILE = re.compile(r"(^|/)(package-lock\.json|dependencies\.lock)$")
# Harmless values that would otherwise be flagged: start of the value's sha256 -> what it is
KNOWN = {
    "3671f96cb937826c": "checksum of the license text (above)",
    "537c67924183a658": "test value from RFC 5869, A.1",
    "537673f2478782f4": "test value from RFC 7914, section 11",
    "efaada0008fc50c0": "calculated test value, test_pbkdf2 in tests/core",
    "382de396056540da": "calculated test value, test_pbkdf2 in tests/core",
    "7c80b0be3471fd03": "calculated test value, test_pbkdf2 in tests/core",
    "5bcc2fca405d9922": "calculated test value, test_pbkdf2 in tests/core",
    "b8b75c54a20561a4": "calculated test value, test_pbkdf2 in tests/core",
    "cd3f0fa27b0def79": "calculated test value, test_pbkdf2 in tests/core",
    "7d7c9e2623362519": "calculated test value, test_pbkdf2 in tests/core",
    "b9274dd6e4151bad": "calculated test value, test_pbkdf2 in tests/core",
    "bedfbc17dfedc3a7": "digit table 00 to 99 of the C++ library (in the image)",
    "f808a94bbf769f6f": "made-up key with one byte too many",
    "282683b69c412f5a": "checksum of the package in tools/install_page.py",
    "d140bf3b57bc2e10": "checksum of the font file in tools/gen_webfont.sh",
    "e045303fac5e4fe1": "public key of the built-in update source (firmware/main/update_default.hpp)",
    "13a73667d708c004": "public key of the built-in update source (firmware/main/update_default.hpp)",
}

# A public key is no secret, but its Base64 lines are still reported unless they are in KNOWN.
PEM = re.compile(r"-----BEGIN (?!PUBLIC KEY-)[A-Z0-9 ]+-----(?:\\n|\s|\"|')*[A-Za-z0-9+/]{30,}")
MAC = re.compile(r"(?<![0-9A-Fa-f:])[0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5,}(?![0-9A-Fa-f:])")
IP = re.compile(r"(?<![\w.])\d{1,3}(?:\.\d{1,3}){3}(?![\w.]*\d)")
MAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}")
HOME = re.compile(r"(?:/home/|/Users/|/media/psf/|[A-Z]:\\\\Users\\\\)(?!cache\b)[A-Za-z0-9_.-]+|[\w-]+\.home\.local\b")
HEX = re.compile(r"(?<![0-9A-Za-z])[0-9A-Fa-f]{32,}(?![0-9A-Za-z])")
B64 = re.compile(r"(?<![0-9A-Za-z+/=_-])[A-Za-z0-9+/]{40,}={0,2}(?![0-9A-Za-z+/=_-])")


def entropy(s):
    return -sum(s.count(c) / len(s) * math.log2(s.count(c) / len(s)) for c in set(s))


def is_pattern(hex_value):
    """Made-up values: equal or consecutive bytes, consecutive digits (0123… or 0123…ABCDEF)."""
    b = bytes.fromhex(hex_value[: len(hex_value) // 2 * 2])
    z = [int(c, 16) for c in hex_value]
    if all(y - x in (1, -9, -15) for x, y in zip(z, z[1:])):
        return True
    steps = {(y - x) % 256 for x, y in zip(b, b[1:])}
    return len(set(b)) <= 2 or len(steps) == 1


def local_names():
    """Names of this computer and its user, determined at runtime so that they are not written down anywhere."""
    r = {socket.gethostname().split(".")[0], getpass.getuser()}
    for k in ("user.name", "user.email"):
        r.add(subprocess.run(["git", "-C", ROOT, "config", k], capture_output=True, text=True).stdout.strip())
    return [re.compile(rf"(?<![\w]){re.escape(n)}(?![\w])", re.I) for n in r if len(n) >= 5]


def find(text, name, names):
    """-> list of (position in the text, kind)"""
    is_license, is_lock_file = LICENSE_FILE.search(name), LOCK_FILE.search(name)
    r = [(m.start(), "key or certificate (PEM)") for m in PEM.finditer(text)]
    for m in MAC.finditer(text):
        if not is_pattern(m[0].replace(":", "")):
            r.append((m.start(), "device address (MAC)", m[0]))
    for m in IP.finditer(text):
        try:
            ip = ipaddress.ip_address(m[0])
        except ValueError:
            continue
        if all(int(x) < 10 for x in m[0].split(".")):     # version and section numbers
            continue
        is_documentation = any(ip in ipaddress.ip_network(n) for n in ("192.0.2.0/24", "198.51.100.0/24", "203.0.113.0/24"))
        if not (is_documentation or ip.is_loopback or ip.is_unspecified or m[0] in ("192.168.4.1", "255.255.255.255")):
            r.append((m.start(), "IP address", m[0]))
    if not is_license:
        for m in MAIL.finditer(text):
            if not re.search(r"@example\.|\.(test|example|invalid)$", m[0]):
                r.append((m.start(), "e-mail address", m[0]))
    r += [(m.start(), "home folder or computer name", m[0]) for m in HOME.finditer(text)]
    for n in names:
        r += [(m.start(), "name of this computer or user", m[0]) for m in n.finditer(text)]
    if not is_lock_file:
        r += [(m.start(), "long hex sequence", m[0]) for m in HEX.finditer(text) if not is_pattern(m[0])]
        for m in B64.finditer(text):
            s = m[0].rstrip("=")
            if re.search(r"\d", s) and re.search(r"[a-z]", s) and re.search(r"[A-Z]", s) and entropy(s) > 4.2 and "ABCDEFGH" not in s:
                r.append((m.start(), "long Base64 sequence", m[0]))
    return [x[:2] for x in r if len(x) < 3 or hashlib.sha256(x[2].encode()).hexdigest()[:16] not in KNOWN]


def check_text(text, name, names):
    return sorted({f"{name}:{text.count(chr(10), 0, i) + 1}: {kind}" for i, kind in find(text, name, names)})


def png_extras(data):
    """Text fields and camera data of a PNG."""
    i, r = 8, []
    while i + 8 <= len(data):
        n, kind = int.from_bytes(data[i:i + 4], "big"), data[i + 4:i + 8]
        if kind in (b"tEXt", b"iTXt", b"zTXt", b"eXIf"):
            r.append(kind.decode())
        i += 12 + n
    return r


def check_binary(data, name, names):
    """Readable strings of an image, plus the contents of compressed parts (web app, licenses)."""
    findings = []
    strings = "\n".join(m[0].decode() for m in re.finditer(rb"[\x20-\x7e]{6,}", data))
    findings += [f"{name}: {kind}" for _, kind in find(strings, name, names)]
    for m in re.finditer(rb"\x1f\x8b\x08", data):
        try:
            t = zlib.decompressobj(31).decompress(data[m.start():]).decode()
        except (zlib.error, UnicodeDecodeError):
            continue
        inner = "licenses.txt" if t.startswith("SPULWART: LICENSES") else "index.html"
        findings += [f"{name} ({inner}): {kind}" for _, kind in find(t, inner, names)]
    return sorted(set(findings))


def check_folder(folder, names, is_source=True):
    findings = []
    for d, subfolders, files in os.walk(folder):
        subfolders[:] = sorted(u for u in subfolders if u != ".git")
        for f in sorted(files):
            path = os.path.join(d, f)
            name = os.path.relpath(path, folder)
            data = open(path, "rb").read()
            if is_source and (FORBIDDEN.search(name) or os.path.islink(path)):
                findings.append(f"{name}: file must not be included")
            if data[:8] == b"\x89PNG\r\n\x1a\n":
                findings += [f"{name}: extra data in the image ({a})" for a in png_extras(data)]
            elif b"\0" in data[:4096]:
                findings += check_binary(data, name, names)
            else:
                findings += check_text(data.decode("utf-8", "replace"), name, names)
    if is_source:
        findings += [f"{p}: missing" for p in REQUIRED if not os.path.exists(f"{folder}/{p}")]
        findings += check_license(folder)
    return findings


def check_license(folder):
    try:
        head, text = open(f"{folder}/LICENSE", encoding="utf-8").read().split("\n\n", 1)
    except (OSError, ValueError):
        return ["LICENSE: unexpected structure"]
    r = []
    if not head.startswith("Required Notice: Copyright "):
        r.append("LICENSE: required notice is missing")
    if hashlib.sha256(text.encode()).hexdigest() != LICENSE_TEXT:
        r.append("LICENSE: wording differs from the original")
    if os.path.exists(f"{folder}/THIRD-PARTY.txt") and head not in open(f"{folder}/THIRD-PARTY.txt", encoding="utf-8").read():
        r.append("THIRD-PARTY.txt: required notice is out of date (docker/run.sh licenses)")
    return r


def git(*a):
    return subprocess.run(["git", "-C", ROOT, *a], check=True, capture_output=True).stdout


def report(findings):
    if findings:
        print("\n".join(findings[:60]))
        sys.exit(f"{len(findings)} findings, nothing released")


def assemble():
    if git("status", "--porcelain").strip():
        sys.exit("There are uncommitted changes. Only what is committed gets published.")
    version = git("show", "HEAD:firmware/version.txt").decode().strip()
    target = f"{TARGET}/spulwart-{version}"
    if os.path.exists(target):
        shutil.rmtree(target)            # created by this tool, located in the cache
    source, firmware = f"{target}/source", f"{target}/firmware"
    os.makedirs(source)
    os.makedirs(TMP, exist_ok=True)
    with tempfile.TemporaryFile(dir=TMP) as f:
        f.write(git("archive", "HEAD"))
        f.seek(0)
        with tarfile.open(fileobj=f) as t:
            t.extractall(source, filter="data")
    names = local_names()
    report(check_folder(source, names))
    print("Source checked, building the image from it ...", flush=True)

    # Build in a copy so that the source stays clean.
    build_dir = tempfile.mkdtemp(prefix="public-", dir=TMP)
    try:
        shutil.copytree(source, build_dir, dirs_exist_ok=True)
        with open(f"{target}/build.txt", "w", encoding="utf-8") as log:
            env = {**os.environ, "CACHE": f"{ROOT}/.cache"}
            if subprocess.run([f"{build_dir}/docker/run.sh", "build"], env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode:
                sys.exit(f"Build failed, see {target}/build.txt")
        for n in IMAGES:
            os.makedirs(os.path.dirname(f"{firmware}/{n}"), exist_ok=True)
            shutil.copyfile(f"{build_dir}/firmware/build/{n}", f"{firmware}/{n}")
    finally:
        shutil.rmtree(build_dir, ignore_errors=True)
    os.remove(f"{target}/build.txt")
    for n in ("LICENSE", "THIRD-PARTY.txt"):
        shutil.copyfile(f"{source}/{n}", f"{firmware}/{n}")
    report(check_folder(firmware, names, is_source=False))
    sums = {n: hashlib.sha256(open(f"{firmware}/{n}", "rb").read()).hexdigest() for n in IMAGES}
    with open(f"{firmware}/SHA256SUMS", "w", encoding="utf-8") as f:
        f.writelines(f"{s}  {n}\n" for n, s in sums.items())
    # Files for a release: everything for the first installation, and the app alone for the update in the browser.
    release, name = f"{target}/release", f"spulwart-{version}"
    os.makedirs(release)
    with zipfile.ZipFile(f"{release}/{name}.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for n in (*IMAGES, "LICENSE", "THIRD-PARTY.txt", "SHA256SUMS"):
            z.write(f"{firmware}/{n}", f"{name}/{n}")
    shutil.copyfile(f"{firmware}/spulwart.bin", f"{release}/{name}.bin")
    with open(f"{release}/SHA256SUMS", "w", encoding="utf-8") as f:
        for n in (f"{name}.bin", f"{name}.zip"):
            f.write(f"{hashlib.sha256(open(f'{release}/{n}', 'rb').read()).hexdigest()}  {n}\n")
    own = f"{ROOT}/firmware/build/spulwart.bin"
    same = os.path.exists(own) and hashlib.sha256(open(own, "rb").read()).hexdigest() == sums["spulwart.bin"]
    print(f"Image {sums['spulwart.bin'][:16]}…, {'same as' if same else 'NOT the same as'} firmware/build/spulwart.bin")
    print(f"Done, nothing uploaded: {os.path.relpath(target, ROOT)}")


def selftest():
    """Artificial findings must be noticed but must not appear in the message."""
    os.makedirs(TMP, exist_ok=True)
    noise = lambda n: hashlib.sha512(b"spulwart-selftest").hexdigest()[:n]
    mac = ":".join(noise(12)[i:i + 2] for i in range(0, 12, 2))
    b64 = "Zk3" + "q8Rt+Lw2/Xv9BnYc5HsJd7Gf1PmTa4KeUo6"[:35] + "Vi0Nz"
    cases = {
        "key": ("a.txt", "-----BEGIN PRIVATE KEY-----\n" + b64 + "\n", b64),
        "key in a line of code": ("a.c", '"-----BEGIN CERTIFICATE-----\\n' + b64 + '"', b64),
        "unknown public key": ("k.hpp", '"-----BEGIN PUBLIC KEY-----\\n"\n"' + b64 + '\\n"', b64),
        "MAC": ("b.md", f"address {mac}\n", mac), "IP": ("c.cpp", 'connect("10.' + '20.30.40")', "10." + "20.30.40"),
        "e-mail": ("d.md", "contact: someone" + "@company.de", "someone" + "@company.de"),
        "home folder": ("e.py", 'p = "/home/' + 'someone/x"', "someone"),
        "Hex": ("f.py", f'k = "{noise(64)}"', noise(64)), "Base64": ("g.py", f'k = "{b64}"', b64),
        "name of the user": ("h.md", "by " + getpass.getuser(), None),
        "forbidden file": ("x/secret.pem", "nothing", None), "environment file": (".env", "A=1", None),
        "image": ("i.bin", "\0\1\2" + "/home/" + "someone/source.c\0", "someone"),
    }
    names = local_names() + ([re.compile(re.escape(getpass.getuser()))] if len(getpass.getuser()) < 5 else [])
    ok = True
    for what, (name, content, value) in cases.items():
        with tempfile.TemporaryDirectory(dir=TMP) as d:
            os.makedirs(os.path.dirname(f"{d}/{name}"), exist_ok=True)
            with open(f"{d}/{name}", "w", encoding="utf-8") as f:
                f.write(content)
            messages = [m for m in check_folder(d, names) if m.startswith(name)]
        good = bool(messages) and (value is None or not any(value in m for m in messages))
        ok &= good
        print("ok     " if good else "FAILED ", what, "is noticed")
    harmless = 'placeholder="-----BEGIN PRIVATE KEY-----" http://192.168.4.1 00:01:02:03:04:05 a@example.com 1.2.3 ' + "ab" * 32
    good = check_text(harmless, "z.txt", names) == []
    print("ok     " if good else "FAILED ", "placeholders and sample values stay allowed")
    return ok and good


if len(sys.argv) == 1:
    assemble()
elif sys.argv[1] == "--selftest":
    sys.exit(0 if selftest() else 1)
elif sys.argv[1] == "--check" and len(sys.argv) == 3:
    report(check_folder(sys.argv[2], local_names(), is_source=os.path.exists(f"{sys.argv[2]}/README.md")))
    print("no findings")
else:
    sys.exit(__doc__)
