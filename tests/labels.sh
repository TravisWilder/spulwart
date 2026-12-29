#!/usr/bin/env bash
# Labels through Home Assistant: the real labels.cpp with the ESP-IDF HTTP client on the PC, against a mock
# Home Assistant. Without network, in the ESP-IDF container; takes about 15 s after the first build.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
mkdir -p "$ROOT/.cache/ccache" "$ROOT/.cache/home" "$ROOT/.cache/tests/labels"
docker run --rm -i --network none -u "$(id -u):$(id -g)" -e HOME=/cache/home -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache \
  -e IDF_COMPONENT_MANAGER=0 -v "$ROOT":/work -v "$ROOT/.cache":/cache -w /work/tests/labels --entrypoint bash "$IMAGE" -s <<'IN'
set -euo pipefail
. /opt/esp/idf/export.sh > /dev/null 2>&1
B=/cache/tests/labels
idf.py --preview -B $B -DSDKCONFIG=$B/sdkconfig -DIDF_TARGET=linux build > $B/build.log 2>&1 || { grep -E "error|Error" $B/build.log | head -20; tail -5 $B/build.log; exit 1; }
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=other.example -keyout $B/tls.key -out $B/tls.crt 2> /dev/null   # only for this run
cat $B/tls.crt $B/tls.key > $B/tls.pem
rm -f $B/server.log   # else the "ready" of the last run can be taken for that of this one
python3 -I fake_ha.py $B/messages.jsonl $B/tls.pem > $B/server.log 2>&1 &
trap 'kill %1' EXIT
for i in $(seq 150); do grep -q ready $B/server.log && break; sleep 0.1; done
timeout 60 $B/labels_test.elf
IN
