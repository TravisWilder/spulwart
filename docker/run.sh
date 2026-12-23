#!/usr/bin/env bash
# Builds the firmware natively (arm64 or amd64) in the official ESP-IDF container.
#   docker/run.sh build            build web app and firmware (firmware/build/)
#   docker/run.sh web              build only the web app (webapp/ -> firmware/main/web/index.html.gz)
#   docker/run.sh webcheck         check the web app (svelte-check)
#   docker/run.sh webtest          tests of the web app (node --test)
#   docker/run.sh weball           build, check and test the web app
#   docker/run.sh fw               build only the firmware (with the existing web app)
#   docker/run.sh dev              firmware with developer APIs (firmware/build-dev/), never for release
#   docker/run.sh licenses [--check]  collect or check the license notices of third-party parts
#   docker/run.sh size             size overview
#   docker/run.sh clean            delete the build directory
#   docker/run.sh shell            interactive shell in the container
#   docker/run.sh idf <args...>    any idf.py call
# Flashing is deliberately not part of this script (see README.md).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
IMAGE=${IMAGE:-espressif/idf:v6.1.1}
CACHE=${CACHE:-$ROOT/.cache}   # tools/public_export.py builds elsewhere with the same cache
mkdir -p "$CACHE/ccache" "$CACHE/components" "$CACHE/home"

run() {
  local tty=()
  [ -t 0 ] && tty=(-it)
  docker run --rm "${tty[@]}" \
    -u "$(id -u):$(id -g)" \
    -e HOME=/cache/home \
    -e IDF_CCACHE_ENABLE=1 \
    -e CCACHE_DIR=/cache/ccache \
    -e IDF_COMPONENT_CACHE_PATH=/cache/components \
    -v "$ROOT":/work \
    -v "$CACHE":/cache \
    -w /work/firmware \
    "$IMAGE" "$@"
}

NODE_IMAGE=${NODE_IMAGE:-node:22-alpine}
web() {
  mkdir -p "$CACHE/npm"
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/cache/home -e npm_config_cache=/cache/npm \
    -v "$ROOT":/work -v "$CACHE":/cache -w /work/webapp "$NODE_IMAGE" \
    sh -c '
      # Only fetch packages again if the lock file or Node has changed.
      want=$( (cat package-lock.json; node --version) | sha256sum)
      if [ "$(cat node_modules/.spulwart-lock 2>/dev/null)" != "$want" ]; then
        npm ci --no-audit --no-fund && echo "$want" > node_modules/.spulwart-lock || exit 1
      fi
      for s in "$@"; do npm run "$s" || exit 1; done' _ "$@"
}

cmd=${1:-build}
[ $# -gt 0 ] && shift
case "$cmd" in
  build) web build && run idf.py build ;;
  web)   web build ;;
  webcheck) web check ;;
  webtest) web test ;;
  weball) web build check test ;;
  fw)    run idf.py build ;;
  dev)
    # Separate directory and configuration so that build/ stays unchanged.
    mkdir -p "$ROOT/firmware/build-dev"
    sed 's/^# CONFIG_SPULWART_DEV_API is not set$/CONFIG_SPULWART_DEV_API=y/' "$ROOT/firmware/sdkconfig" > "$ROOT/firmware/build-dev/sdkconfig"
    run idf.py -B build-dev -D SDKCONFIG=build-dev/sdkconfig build ;;
  licenses) run python3 ../tools/licenses.py "$@" ;;
  size)  run idf.py size ;;
  clean) run idf.py fullclean ;;
  shell) run bash ;;
  idf)   run idf.py "$@" ;;
  addr)  elf=$1; shift; run xtensa-esp32s3-elf-addr2line -pfiaC -e "/work/$elf" "$@" ;;   # resolve crash addresses
  *) echo "unknown command: $cmd" >&2; exit 2 ;;
esac
