#!/bin/bash
# Checks lx_curl_config.c against curl itself: the config line curl reads back is the URL it was given, and a line break in a URL
# cannot start another option. Prints one line per check, then a summary.
# usage: test/curl_config_check.sh   (run from app/lxsdk, after: clang -std=c17 -O2 -o /tmp/curl_config_tool test/curl_config_tool.c native/lx_curl_config.c)
set -euo pipefail
cd "$(dirname "$0")/.."
tool=${CURL_CONFIG_TOOL:-/tmp/curl_config_tool}
fail=0
pass=0
check() {
  if [ "$1" = "$2" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $3"; echo "  want $2"; echo "  got  $1"; fi
}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
printf payload > "$dir/x"
printf payload > "$dir/a\"b\\c"

# The line itself: a plain URL, then the characters that must be escaped.
check "$("$tool" 'http://u:p@h/a.wav')" 'url = "http://u:p@h/a.wav"' "plain url"
check "$("$tool" 'http://h/a"b\c')" 'url = "http://h/a\"b\\c"' "quote and backslash"
check "$("$tool" "$(printf 'http://h/a\nb\rc')")" 'url = "http://h/a\nb\rc"' "line breaks"

# curl reads back the file whose name has a quote and a backslash.
got=$(curl -sS -K <("$tool" "file://$dir/a\"b\\c"))
check "$got" "payload" "curl reads the URL back"

# A line break in a URL must not start another option: no output file may be written.
"$tool" "$(printf 'file://%s/x\n-o %s/pwned' "$dir" "$dir")" > "$dir/cfg"
curl -sS -K "$dir/cfg" >/dev/null 2>&1 || true
check "$(test -e "$dir/pwned" && echo written || echo absent)" "absent" "a line break cannot add -o"

# The control: the same option on its own line does write the file, so the check above can fail.
printf 'url = "file://%s/x"\n-o %s/pwned_control\n' "$dir" "$dir" > "$dir/raw"
curl -sS -K "$dir/raw" >/dev/null 2>&1 || true
check "$(test -e "$dir/pwned_control" && echo written || echo absent)" "written" "control: a raw line break injects -o"

echo "passed $pass, failed $fail"
[ "$fail" -eq 0 ]
