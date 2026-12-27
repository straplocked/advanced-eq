#!/usr/bin/env bash
# Captures the docs images for EQ Match and the analyzer menu:
# docs/images/eq-match.{png,gif} and eq-analyzer-menu.png. Same needs as
# tools/capture_screenshots.sh.
#
# Usage: tools/capture_match.sh [build-dir] [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
host="${1:-build}/tests/AdvancedEQDocShotHost"
out="${2:-docs/images}"
[ -x "$host" ] || { echo "missing $host (build target AdvancedEQDocShotHost)"; exit 1; }
mkdir -p "$out"
work="$(mktemp -d)"
W=1100 H=660

export DISPLAY=:$((90 + RANDOM % 100)) ADVANCED_EQ_DISABLE_OPENGL=1 DOC_SHOT_SECONDS=120 DOC_SHOT_TRACKS=1
Xvfb "$DISPLAY" -screen 0 ${W}x${H}x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
host_pid=
trap 'kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"' EXIT
sleep 1
"$host" >/dev/null 2>&1 & host_pid=$!
sleep 4

park() { xdotool mousemove $((W - 1)) 30; }
click() { xdotool mousemove "$1" "$2" click 1; }
shot() { import -window root "$out/$1.png"; echo "  $out/$1.png"; }
glide() { for i in $(seq 1 "$5"); do xdotool mousemove $(( $1 + ($3 - $1) * i / $5 )) $(( $2 + ($4 - $2) * i / $5 )); sleep 0.06; done; }

echo "capturing:"

# 1. The analyzer menu with the tilts open
click 579 645; xdotool mousemove 610 623; sleep 0.8
shot eq-analyzer-menu
xdotool key Escape; xdotool key Escape; click 330 18; sleep 0.5

# 2. The guitar takes the tone of the vocal; both are heard first
click 748 645; sleep 1
click 480 428; sleep 0.8; click 448 526; park; sleep 16

ffmpeg -loglevel error -y -f x11grab -framerate 12 -video_size ${W}x${H} -t 9 -i "$DISPLAY" \
    -c:v libx264rgb -crf 0 -preset ultrafast "$work/match.mkv" &
rec_pid=$!
sleep 1.5; click 540 480; sleep 1
x=$(( 335 + 90 )); xdotool mousemove $x 480 mousedown 1
glide $x 480 350 480 15; sleep 0.5; glide 350 480 480 480 30; sleep 0.8; xdotool mouseup 1
shot eq-match
park
wait $rec_pid
ffmpeg -loglevel error -y -i "$work/match.mkv" \
    -vf "fps=12,scale=800:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96:stats_mode=diff[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" \
    "$out/eq-match.gif"
echo "  $out/eq-match.gif ($(du -h "$out/eq-match.gif" | cut -f1))"
echo "done"
