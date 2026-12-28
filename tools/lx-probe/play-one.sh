#!/bin/bash
# Spike: resolves one song through an LX source script (QuickJS), downloads the link it gives, and plays the file
# on the default output with the playback benchmark. Nothing is kept: the download is deleted after playing.
# usage: play-one.sh SOURCE.js REQUEST_JSON_OR_FILE PLAYBACK_BENCH
# shortcut: downloads the whole file before playing, so it is not streamed; upgrade with the song-streaming path.
set -euo pipefail
cd "$(dirname "$0")"
script=$1
request=$2
bench=$3
# The request is JSON, or the path of a file that holds it.
if [ -f "$request" ]; then request=$(cat "$request"); fi
# Without interval the script skips its length check and can accept a short trial clip.
printf '%s' "$request" | grep -q '"interval"' || echo "warning: request has no interval; a trial clip would pass" >&2

answer=$(./lx_probe "$script" "$request")
url=$(printf '%s' "$answer" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if not r.get("ok"):
    sys.exit("resolve failed: " + str(r.get("error")))
v = r["value"]
print(v if isinstance(v, str) else v.get("url", ""))
')
[ -n "$url" ] || { echo "no link in the answer: $answer" >&2; exit 1; }
echo "link: ${url%%\?*}"

ext=$(python3 -c 'import sys, urllib.parse as u; p = u.urlparse(sys.argv[1]).path; print(p.rsplit(".", 1)[-1] if "." in p else "bin")' "$url")
dir=$(mktemp -d "${TMPDIR:-/tmp}/lx-spike.XXXXXX")
trap 'rm -rf "$dir"' EXIT
file="$dir/song.$ext"
curl -sSL --max-time 120 -o "$file" "$url"
echo "downloaded $(wc -c < "$file") bytes"
"$bench" device "$file" 0
