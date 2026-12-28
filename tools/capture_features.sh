#!/usr/bin/env bash
# Captures the docs images for the EQs of all tracks, spectral bands and the
# zoom: docs/images/eq-all-eqs.{png,gif}, eq-all-eqs-copy.gif, eq-spectral.gif, eq-zoom.gif. Same
# needs as tools/capture_screenshots.sh.
#
# Usage: tools/capture_features.sh [build-dir] [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
host="${1:-build}/tests/AdvancedEQDocShotHost"
out="${2:-docs/images}"
[ -x "$host" ] || { echo "missing $host (build target AdvancedEQDocShotHost)"; exit 1; }
mkdir -p "$out"
work="$(mktemp -d)"
W=1100 H=660

export DISPLAY=:$((90 + RANDOM % 100)) ADVANCED_EQ_DISABLE_OPENGL=1 DOC_SHOT_SECONDS=120
Xvfb "$DISPLAY" -screen 0 ${W}x${H}x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
host_pid=
trap 'kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"' EXIT
sleep 1

park() { xdotool mousemove $((W - 1)) 30; }
start() { "$host" "$1" >/dev/null 2>&1 & host_pid=$!; sleep 4; }
stop() { kill $host_pid; wait $host_pid 2>/dev/null || true; host_pid=; }
record() {
    rec_name=$1
    ffmpeg -loglevel error -y -f x11grab -framerate 12 -video_size ${W}x${H} -t "$2" -i "$DISPLAY" \
        -c:v libx264rgb -crf 0 -preset ultrafast "$work/$1.mkv" &
    rec_pid=$!
    sleep 0.3
}
endrec() {
    wait $rec_pid
    ffmpeg -loglevel error -y -i "$work/$rec_name.mkv" \
        -vf "fps=12,scale=800:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96:stats_mode=diff[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" \
        "$out/$rec_name.gif"
    echo "  $out/$rec_name.gif ($(du -h "$out/$rec_name.gif" | cut -f1))"
}
glide() { for i in $(seq 1 "$5"); do xdotool mousemove $(( $1 + ($3 - $1) * i / $5 )) $(( $2 + ($4 - $2) * i / $5 )); sleep 0.05; done; }

cat > "$work/guitar.scene" <<'S'
band_00_active=1
band_00_type=3
band_00_freq=80
band_00_slope_db=18
band_01_active=1
band_01_freq=2500
band_01_gain=4
band_01_q=1.2
S
cat > "$work/spectral.scene" <<'S'
band_00_active=1
band_00_freq=880
band_00_q=0.5
band_00_dyn_on=1
band_00_dyn_auto=0
band_00_dyn_thresh=-34
band_00_dyn_range=-15
band_00_bypass=1
S

echo "capturing:"

# 1. The EQs of all tracks; the vocal's 3 kHz bell is moved from the guitar's window
DOC_SHOT_TRACKS=1 start "$work/guitar.scene"
xdotool mousemove 635 645 click 1; park; sleep 5
import -window root "$out/eq-all-eqs.png"; echo "  $out/eq-all-eqs.png"
record eq-all-eqs 7
sleep 0.5; xdotool mousemove 611 175; sleep 0.5; xdotool mousedown 1
glide 611 175 560 235 25; sleep 0.4
glide 560 235 600 130 25; sleep 0.4
glide 600 130 611 175 20; xdotool mouseup 1; park
endrec

# The vocal's EQ is copied to the synth pad, which then gets a preset from its menu
record eq-all-eqs-copy 12
sleep 0.4; glide 700 400 540 250 12; sleep 0.3; xdotool key ctrl+c; sleep 1
glide 540 250 180 480 15; sleep 0.3; xdotool key ctrl+v; sleep 1.6
glide 180 480 216 316 10; xdotool click 1; sleep 0.8
glide 216 316 250 373 8; sleep 0.8; glide 250 373 400 373 8; sleep 0.8
glide 400 373 530 375 8; sleep 0.8; xdotool click 1; sleep 0.3; glide 530 375 700 460 10
endrec
stop

# 2. A spectral band on the drum loop's 880 Hz whistle: bypassed, then on
cat > "$work/apply.tmp" <<'S'
band_00_bypass=0
band_00_spectral_on=1
S
export DOC_SHOT_APPLY="$work/apply.scene"
start "$work/spectral.scene"
xdotool mousemove 604 288 click 1; park; sleep 1
record eq-spectral 6
sleep 2; mv "$work/apply.tmp" "$DOC_SHOT_APPLY"
endrec

# 3. Zoom: drag on the frequency scale, then double-click to see everything
record eq-zoom 6
sleep 0.4; xdotool mousemove 583 535; sleep 0.3; xdotool mousedown 1
glide 583 535 583 400 30; sleep 0.3; glide 583 400 440 400 20; sleep 0.3; xdotool mouseup 1; sleep 0.4
xdotool mousemove 583 535 click --repeat 2 --delay 80 1; park
endrec

echo "done"
