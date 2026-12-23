"""Reads /api/log in parts (called by tools/log.sh) and prints it masked.

  python3 -I tools/log_mask.py selftest
"""
import json
import os
import re
import subprocess
import sys

RULES = [
    (re.compile(r"\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\b"), "<mac>"),
    (re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b"), "<ip>"),
    (re.compile(r"\b(?:[0-9A-Fa-f]{1,4}:){3,7}[0-9A-Fa-f]{1,4}\b"), "<ip6>"),
    (re.compile(r"(?i)\b(connected with|connecting to|join(?:ed|ing)?)( )([^,]+)"), r"\1\2<masked>"),   # the Wi-Fi driver names the network
    (re.compile(r"(?i)\b(ssid|network|hostname|host|user|serial|sn)(\s*[=:]\s*|\s+)('[^']*'|\"[^\"]*\"|\S+)"), r"\1\2<masked>"),
    (re.compile(r"\b(?=[0-9A-Z]{12,}\b)(?=[0-9A-Z]*[A-Z])(?=[0-9A-Z]*[0-9])[0-9A-Z]+\b"), "<serial>"),
    (re.compile(r"\b[0-9a-fA-F]{24,}\b"), "<hex>"),
]


def mask(line):
    for rule, to in RULES:
        line = rule.sub(to, line)
    return line


def selftest():
    assert mask("I (1) net: got ip 192.0.2.20, gw 192.0.2.1") == "I (1) net: got ip <ip>, gw <ip>"
    assert mask("wifi: bssid 00:01:02:03:04:05 rssi -60") == "wifi: bssid <mac> rssi -60"
    assert mask("I (2) net: ssid 'Home Net' channel 6") == "I (2) net: ssid <masked> channel 6"
    assert mask("I (9) wifi:connected with My Net.5, aid = 4, channel 6") == "I (9) wifi:connected with <masked>, aid = 4, channel 6"
    assert mask("printer 01P00A123456789 online") == "printer <serial> online"
    assert mask("key 0123456789abcdef0123456789abcdef") == "key <hex>"
    assert mask("I (3) usage: slot 2 -> 5 at layer 89, 12.5 g") == "I (3) usage: slot 2 -> 5 at layer 89, 12.5 g"
    assert mask("version 0.37.3 heap 114000") == "version 0.37.3 heap 114000"
    print("ok")


def main():
    base, jar = os.environ["BASE"], os.environ["JAR"]
    since, want = int(os.environ.get("SINCE") or 0), os.environ.get("FILTER") or ""
    keep = re.compile(want) if want else None
    for _ in range(40):
        out = subprocess.run(["curl", "-sS", "-f", "--max-time", "15", "-b", jar, f"{base}/api/log?since={since}"],
                             capture_output=True, text=True, errors="replace")
        if out.returncode != 0:
            sys.exit("no answer from the device")
        part = json.loads(out.stdout)
        for line in part["text"].splitlines():
            if keep is None or keep.search(line):
                print(mask(line))
        since = part["next"]
        if since >= part["end"]:
            break
    print(f"-- next line: {since} (oldest kept: {part['first']})")


if __name__ == "__main__":
    selftest() if sys.argv[1:] == ["selftest"] else main()
