#!/usr/bin/env bash
# Captures docs/images/eq-track-clashes.png: the clash panel with four tracks
# playing. Same needs as tools/capture_screenshots.sh (no ffmpeg).
#
# Usage: tools/capture_clashes.sh [build-dir] [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
host="${1:-build}/tests/AdvancedEQDocShotHost"
out="${2:-docs/images}"
[ -x "$host" ] || { echo "missing $host (build target AdvancedEQDocShotHost)"; exit 1; }

export DISPLAY=:$((90 + RANDOM % 100))
export ADVANCED_EQ_DISABLE_OPENGL=1 DOC_SHOT_TRACKS=1 DOC_SHOT_SECONDS=60
Xvfb "$DISPLAY" -screen 0 1100x660x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
sleep 1
"$host" >/dev/null 2>&1 &
host_pid=$!
trap 'kill $host_pid $xvfb_pid 2>/dev/null || true' EXIT
sleep 4
xdotool mousemove 690 645 click 1; sleep 7      # Clashes
xdotool mousemove 900 140 click 1               # the worst one
xdotool mousemove 1099 30; sleep 1
import -window root "$out/eq-track-clashes.png"
echo "$out/eq-track-clashes.png"
