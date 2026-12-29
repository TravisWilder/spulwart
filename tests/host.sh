# For the tests on the PC, sourced inside the ESP-IDF container (its host g++ is sufficient): compiles in parallel, and
# only what has changed, headers included. The core logic is compiled once for all tests.
#   compile <folder> "<flags>" <source>...   -> objects in OBJS
#   core                                     -> objects of components/core in CORE
#   run_test <name> "<flags>" <source>...    -> builds .cache/tests/<name>/<name>_test with the core and runs it
AJ=firmware/managed_components/bblanchon__arduinojson/src
[ -d $AJ ] || { echo "ArduinoJson is missing: run docker/run.sh build first" >&2; exit 1; }
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all"
INC="-I firmware/components/core/include -isystem $AJ"
# -Wno-maybe-uninitialized: false positive in ArduinoJson templates that get inlined with the sanitizers.
STRICT="-std=gnu++20 $SAN -Wall -Wextra -Werror -Wno-maybe-uninitialized $INC"

compile_one() {   # source, object
  if [ -f "$2" ] && [ -f "$2.d" ]; then
    local new=0 d
    for d in "$1" $(sed -e 's/^[^:]*://' -e 's/\\$//' "$2.d"); do [ -e "$d" ] && [ ! "$d" -nt "$2" ] || { new=1; break; }; done
    [ $new = 1 ] || return 0
  fi
  case $1 in *.c) local cc=gcc ;; *) local cc=g++ ;; esac
  $cc $FLAGS -MMD -MF "$2.d" -c "$1" -o "$2.new" && mv "$2.new" "$2"
}
export -f compile_one

compile() {
  local dir=$1 f key; export FLAGS=$2; shift 2
  mkdir -p "$dir"; OBJS=()
  key=$( (echo "$FLAGS $(g++ -dumpfullversion)"; cat firmware/dependencies.lock) | sha256sum)
  [ "$(cat "$dir/key" 2>/dev/null || true)" = "$key" ] || { rm -f "$dir"/*.o "$dir"/*.o.d; echo "$key" > "$dir/key"; }
  for f in "$@"; do OBJS+=("$dir/${f//\//_}.o"); done   # path in the name: main/ and core/ have files with the same name
  for f in "$dir"/*.o; do [[ " ${OBJS[*]} " == *" $f "* ]] || rm -f "$f" "$f.d"; done   # source deleted or renamed
  paste <(printf '%s\n' "$@") <(printf '%s\n' "${OBJS[@]}") | xargs -P "$(nproc)" -L1 bash -c 'compile_one "$1" "$2"' _
}

core() {
  mkdir -p .cache/tests/lib
  { flock 9; compile .cache/tests/lib "$STRICT" firmware/components/core/src/*.cpp; } 9> .cache/tests/lib.lock   # one at a time
  CORE=("${OBJS[@]}")
}

run_test() {
  local name=$1 flags=$2 o=.cache/tests/$1; shift 2
  core
  compile "$o/obj" "$flags" "$@"
  g++ -fsanitize=address,undefined -o "$o/${name}_test" "${OBJS[@]}" "${CORE[@]}" -lpthread
  timeout 60 "$o/${name}_test"
}
