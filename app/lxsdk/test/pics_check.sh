#!/bin/bash
# Checks the picture job of qjs_lx.c against a server on this computer: many pictures at once, pictures that fail without harm to the
# others, addresses that try to be more than an address, curls too old for the options, a server that never answers, a stop, and a request
# of the SDK's job beside a batch. Prints one line per failed check, then a summary.
# usage: test/pics_check.sh   (run from app/lxsdk, after: clang -std=c17 -O2 -Ivendor/include -Inative -o /tmp/pics_tool test/pics_tool.c native/*.c vendor/lib/libqjs.a -lm -lpthread)
set -euo pipefail
cd "$(dirname "$0")/.."
tool=${PICS_TOOL:-/tmp/pics_tool}
fail=0
pass=0
check() {
  if [ "$1" = "$2" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $3"; echo "  want $2"; echo "  got  $1"; fi
}
under() {
  if [ "$1" -lt "$2" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $3: $1 ms, not under $2 ms"; fi
}
dir=$(mktemp -d)
python3 -I test/pics_server.py > "$dir/port" &
server=$!
trap 'kill $server 2>/dev/null; rm -rf "$dir"' EXIT
until [ -s "$dir/port" ]; do sleep 0.05; done
at=http://127.0.0.1:$(cat "$dir/port")
echo secret > "$dir/secret"

# One batch with 24 good pictures between everything that can go wrong. Only the good ones may leave a file.
batch() {
  local out=$1 list=() i
  mkdir "$out"
  list+=("$at/gone" gone "$at/large" large "$at/large-unsaid" large-unsaid "$at/cut" cut "$at/to?file://$dir/secret" to-file "file://$dir/secret" file)
  for i in $(seq 12); do list+=("$at/late/$i" "p$i"); done
  list+=("$at/pic/a\"b[1-2]{c,d}" marks "$at/pic/a b" space "$at/pic/a"$'\n'"output = \"pwned\""$'\n'"-o pwned" newline "-o pwned" dash "--output=pwned" dashes "" empty)
  for i in $(seq 13 24); do list+=("$at/late/$i" "p$i"); done
  list+=("$at/to?$at/pic/moved" moved)
  "$tool" get "$out" "${list[@]}"
}
good() {
  local out=$1 name=$2 i missing=
  for i in $(seq 24); do [ "$(cat "$out/p$i" 2>/dev/null)" = "/late/$i" ] || missing="$missing $i"; done
  check "$missing" "" "$name: all good pictures are there"
  check "$(cat "$out/moved" 2>/dev/null)" "/pic/moved" "$name: a redirect to a web address is followed"
  check "$(cat "$out/marks" 2>/dev/null)" '/pic/a"b[1-2]{c,d}' "$name: a quote and brackets in an address are sent as they are"
  # Some curls refuse a space and a line break in an address, others send them: either way nothing but their own file may come of it.
  rm -f "$out/space" "$out/newline"
  check "$(cd "$out" && ls | grep -v '^p[0-9]*$' | tr '\n' ' ')" "marks moved " "$name: what failed left no file, and no address became an option"
}
# How many of the late pictures were asked for at the same time since the last time this was asked.
at_once() {
  local most
  most=$(curl -s "$at/most")
  if [ "$most" -gt 8 ]; then echo "$most"; elif [ "$most" -gt 1 ]; then echo several; else echo one; fi
}
batch "$dir/new"
good "$dir/new" "curl"
check "$(at_once)" several "no more than 8 at once, and more than one"

# A curl that ends with 2 when it is given an option it does not know.
older() {
  local name=$1 unknown=$2
  mkdir "$dir/bin $name"
  cat > "$dir/bin $name/curl" <<OLD
#!/bin/bash
for a in "\$@"; do case "\$a" in $unknown) exit 2;; esac; done
exec $(command -v curl) --remove-on-error "\$@"
OLD
  chmod +x "$dir/bin $name/curl"
  PATH="$dir/bin $name:$PATH" batch "$dir/$name"
  good "$dir/$name" "$name"
}
older "curl before 7.83" "--remove-on-error"
check "$(at_once)" several "a curl before 7.83 still loads more than one at once"
older "curl before 7.66" "--remove-on-error|--parallel*"
check "$(at_once)" one "a curl before 7.66 loads one after the other"

# A folder that is not there: the batch ends, and nothing is written.
"$tool" get "$dir/none" "$at/pic/x" x
check "$(test -e "$dir/none" && echo made || echo absent)" absent "no folder, no file"

# A server that takes the request and never answers it does not hold up the next batch for long.
mkdir "$dir/hang"
SECONDS=0
"$tool" get "$dir/hang" "$at/hang" hang "$at/pic/x" x
under $((SECONDS * 1000)) 9000 "a batch with a picture that never comes"
check "$(ls "$dir/hang")" x "a picture that never comes leaves no file"

# A stop returns at once and ends the batch, though the server still holds one answer back; that one did not hold up the next.
mkdir "$dir/stop"
read -r call end < <("$tool" stop "$dir/stop" "$at/slow" slow "$at/pic/x" x)
under "$call" 20 "the stop itself"
under "$end" 500 "the end of a stopped batch"
check "$(ls "$dir/stop")" x "a slow picture does not hold up the next one, and leaves no file when it is stopped"

# The SDK's own request beside a batch does not wait for it.
mkdir "$dir/beside"
under "$("$tool" beside "$dir/beside" "$at/slow" "$at/pic/x" 20)" 2000 "a request beside a slow batch"

check "$(grep -ls "$at" /tmp/lx-probe-* || true)" "" "no config file is left"
echo "passed $pass, failed $fail"
[ "$fail" -eq 0 ]
