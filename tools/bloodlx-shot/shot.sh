#!/bin/bash
# Draws the four BloodLX pages offscreen at 1180 x 760 and writes each as a PNG. See README.md.
# usage: tools/bloodlx-shot/shot.sh [OUT_DIR]     (default /tmp/bloodlx-shots/shot)
# The page code is app/bloodlx/shot/main.blood (bloodlx_shot.main); the size 1180 x 760 must match bloodlx.WINDOW_W x WINDOW_H in app/bloodlx/theme.blood (shot_tests checks it).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
out=${1:-/tmp/bloodlx-shots/shot}
export PATH="$HOME/.blood/bin:$PATH"
if [ -z "${BLOOD_CC:-}" ] && [ -x /usr/bin/clang-19 ]; then export BLOOD_CC=/usr/bin/clang-19; fi
mkdir -p "$out"
out=$(cd "$out" && pwd)
# Old pictures go first, so a failed run cannot leave a picture that looks current.
rm -f "$out/library.png" "$out/play-lyric.png" "$out/play-lyric-large.png" "$out/play-stage.png" "$out/play-stage-steps.png" "$out/play-stage-tilt.png" "$out/play-up-next.png" "$out/play-cover.png" "$out/play-lyric-online.png" "$out/play-lyric-no-match.png" "$out/play-lyric-glide-0.png" "$out/play-lyric-glide-100.png" "$out/play-lyric-glide-250.png" "$out/play-cover-online.png" "$out/play-cover-stale.png" "$out/play-lyric-fly-0.png" "$out/play-lyric-fly-mid.png" "$out/play-lyric-fly-rest.png" "$out/play-cover-lyric.png" "$out/play-cover-fly-mid.png" "$out/play-cover-fly-rest.png" "$out/play-wall.png" "$out/play-wall-online.png" "$out/charts.png" "$out/lists.png" "$out/lists-open.png" "$out/settings.png" "$out/settings-playback.png" "$out/settings-lyric.png" "$out/settings-remote.png" "$out/settings-keys.png" "$out/settings-eq.png" "$out/sources.png" "$out/sources-import.png" "$out/sources-result.png" "$out/library-en.png" "$out/play-lyric-en.png" "$out/charts-en.png" "$out/lists-en.png" "$out/settings-en.png" "$out/sources-import-en.png"
raw=$(mktemp -d "${TMPDIR:-/tmp}/bloodlx-shot.XXXXXX")
trap 'rm -rf "$raw"' EXIT
(cd "$repo" && FONTCONFIG_FILE="$here/fonts.conf" blood run bloodlx_shot.main -- "$raw" "$here/fixtures")
for frame in "$raw"/*.bgra; do
    name=$(basename "$frame" .bgra)
    python3 -I "$here/png.py" "$frame" 1180 760 "$out/$name.png"
done
