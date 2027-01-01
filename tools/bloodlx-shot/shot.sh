#!/bin/bash
# Draws the BloodLX pages offscreen at 1180 x 780, the narrow-* pictures at the minimum 880 x 580, and writes each as a PNG. See README.md.
# usage: tools/bloodlx-shot/shot.sh [OUT_DIR]     (default /tmp/bloodlx-shots/shot)
# The page code is app/bloodlx/shot/main.blood (bloodlx_shot.main); the sizes 1180 x 780 and 880 x 580 must match bloodlx.WINDOW_W x WINDOW_H and WIN_MIN_W x WIN_MIN_H in app/bloodlx/theme.blood (shot_tests checks them).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
out=${1:-/tmp/bloodlx-shots/shot}
export PATH="$HOME/.blood/bin:$PATH"
if [ -z "${BLOOD_CC:-}" ] && [ -x /usr/bin/clang-19 ]; then export BLOOD_CC=/usr/bin/clang-19; fi
mkdir -p "$out"
out=$(cd "$out" && pwd)
# Old pictures go first, so a failed run cannot leave a picture that looks current.
rm -f "$out/library.png" "$out/play-lyric.png" "$out/play-lyric-large.png" "$out/play-stage.png" "$out/play-stage-steps.png" "$out/play-stage-tilt.png" "$out/play-up-next.png" "$out/play-cover.png" "$out/play-lyric-online.png" "$out/play-lyric-no-match.png" "$out/play-lyric-glide-0.png" "$out/play-lyric-glide-100.png" "$out/play-lyric-glide-250.png" "$out/play-cover-online.png" "$out/play-cover-stale.png" "$out/play-lyric-fly-0.png" "$out/play-lyric-fly-mid.png" "$out/play-lyric-fly-rest.png" "$out/play-cover-lyric.png" "$out/play-cover-fly-mid.png" "$out/play-cover-fly-rest.png" "$out/play-wall.png" "$out/play-wall-online.png" "$out/charts.png" "$out/lists.png" "$out/lists-open.png" "$out/settings.png" "$out/settings-remote.png" "$out/settings-storage.png" "$out/settings-keys.png" "$out/settings-play.png" "$out/settings-eq.png" "$out/sources.png" "$out/sources-import.png" "$out/sources-result.png" "$out/library-en.png" "$out/play-lyric-en.png" "$out/charts-en.png" "$out/lists-en.png" "$out/settings-en.png" "$out/sources-import-en.png"
rm -f "$out/love.png" "$out/search.png" "$out/search-loading.png" "$out/search-start.png" "$out/square.png" "$out/song-menu.png" "$out/new-playlist.png" "$out/batch.png" "$out/toasts.png" "$out"/narrow-*.png
raw=$(mktemp -d "${TMPDIR:-/tmp}/bloodlx-shot.XXXXXX")
trap 'rm -rf "$raw"' EXIT
(cd "$repo" && FONTCONFIG_FILE="$here/fonts.conf" blood run bloodlx_shot.main -- "$raw" "$here/fixtures")
for frame in "$raw"/*.bgra; do
    name=$(basename "$frame" .bgra)
    # The narrow-* pictures are drawn at the minimum window size; the rest at the start size.
    w=1180; h=780
    case "$name" in narrow-*) w=880; h=580 ;; esac
    python3 -I "$here/png.py" "$frame" "$w" "$h" "$out/$name.png"
done
