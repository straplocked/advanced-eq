#!/usr/bin/env bash
# Captures the docs images for the EQ graph's mouse/keyboard modifiers
# (docs/images/eq-modifiers-*). Same harness as capture_screenshots.sh:
# the real editor on a private Xvfb display, driven with xdotool.
# On Linux "Cmd" is Ctrl, so the recordings hold Ctrl.
#
# Usage: tools/capture_modifiers.sh [build-dir] [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build}"
out="${2:-docs/images}"
host="$build/tests/AdvancedEQDocShotHost"
[ -x "$host" ] || { echo "missing $host (build target AdvancedEQDocShotHost)"; exit 1; }
mkdir -p "$out"
work="$(mktemp -d)"
W=1100 H=660

disp=:$((90 + RANDOM % 100))
Xvfb "$disp" -screen 0 ${W}x${H}x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
export DISPLAY=$disp
export ADVANCED_EQ_DISABLE_OPENGL=1
export DOC_SHOT_APPLY="$work/apply.scene" DOC_SHOT_QUIT="$work/quit" DOC_SHOT_SECONDS=300
host_pid=
cleanup() { touch "$work/quit"; sleep 0.5; kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"; }
trap cleanup EXIT
sleep 1

park() { xdotool mousemove $((W - 1)) 30; }
shot() { sleep "${2:-1.0}"; import -window root -crop ${W}x545+0+0 "$out/$1.png"; echo "  $out/$1.png"; }
record() {
    rec_name=$1
    ffmpeg -loglevel error -y -f x11grab -framerate 12 -video_size ${W}x545 -t "$2" -i "$disp" \
        -c:v libx264rgb -crf 0 -preset ultrafast "$work/$1.mkv" &
    rec_pid=$!
    sleep 0.3
}
endrec() {
    wait $rec_pid
    ffmpeg -loglevel error -y -i "$work/$rec_name.mkv" \
        -vf "fps=12,scale=800:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=128:stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle" \
        "$out/$rec_name.gif"
    echo "  $out/$rec_name.gif ($(du -h "$out/$rec_name.gif" | cut -f1))"
}
# glide x0 y0 x1 y1 steps : move with the button already down
glide() { for i in $(seq 1 "$5"); do xdotool mousemove $(( $1 + ($3 - $1) * i / $5 )) $(( $2 + ($4 - $2) * i / $5 )); sleep 0.05; done; }
wheel() { for i in $(seq 1 "$2"); do xdotool click "$1"; sleep 0.12; done; }

# High-pass 40 Hz, +5 dB bell at 2.5 kHz, +3 dB high shelf at 9 kHz
cat > "$work/base.scene" <<'S'
band_00_active=1
band_00_type=3
band_00_freq=40
band_00_slope=3
band_01_active=1
band_01_type=0
band_01_freq=2500
band_01_gain=5
band_01_q=1.2
band_02_active=1
band_02_type=2
band_02_freq=9000
band_02_gain=3
S
park
"$host" "$work/base.scene" >"$work/host.log" 2>&1 &
host_pid=$!
sleep 5

BX=745 BY=246   # the bell's dot at 1100x660, 30 dB range
echo "capturing:"

# 1. Wheel and modifier drags on one band
record eq-modifiers-wheel-drag 17
xdotool mousemove $BX $BY click 1; sleep 0.6
wheel 4 6; sleep 0.4; wheel 5 3; sleep 0.5                         # wheel: Q
xdotool keydown ctrl; sleep 0.5; wheel 4 5; sleep 0.4; xdotool keyup ctrl  # Ctrl/Cmd + wheel: gain
BY=$((BY - 33)); sleep 0.5
xdotool mousemove $BX $BY; sleep 0.2; xdotool mousedown 1; xdotool keydown alt; sleep 0.3
glide $BX $BY $((BX - 180)) $((BY + 25)) 30                       # Alt/Opt-drag: frequency only
sleep 0.4; xdotool mouseup 1; xdotool keyup alt; BX=$((BX - 180)); sleep 0.5
xdotool mousemove $BX $BY; sleep 0.2; xdotool keydown ctrl; xdotool mousedown 1; sleep 0.3
glide $BX $BY $BX $((BY + 90)) 30                                  # Ctrl/Cmd-drag: Q
sleep 0.3; glide $BX $((BY + 90)) $BX $((BY - 40)) 30
sleep 0.4; xdotool mouseup 1; xdotool keyup ctrl; sleep 0.5
xdotool mousemove $BX $BY; sleep 0.2; xdotool keydown shift; xdotool mousedown 1; sleep 0.3
glide $BX $BY $((BX + 120)) $((BY + 120)) 30                       # Shift-drag: fine
sleep 0.4; xdotool mouseup 1; xdotool keyup shift
endrec

# 2. Live hint while a modifier is held
xdotool mousemove $BX $BY; xdotool keydown ctrl; sleep 0.3; xdotool mousemove $((BX + 1)) $BY
shot eq-modifiers-hint
xdotool keyup ctrl

# 3. Rubber-band select and move several bands at once
record eq-modifiers-multiselect 6
xdotool mousemove 120 60; sleep 0.3; xdotool mousedown 1
glide 120 60 1000 420 25; sleep 0.4; xdotool mouseup 1; sleep 0.4
xdotool mousemove 917 262; sleep 0.2; xdotool mousedown 1
glide 917 262 917 200 20; sleep 0.2; glide 917 200 917 300 20
sleep 0.3; xdotool mouseup 1
endrec
xdotool key Escape; sleep 0.3

# 4. Typed values on double-click
cat "$work/base.scene" > "$work/apply.tmp"; mv "$work/apply.tmp" "$DOC_SHOT_APPLY"; sleep 0.8
xdotool mousemove 745 246; sleep 0.2; xdotool click --repeat 2 --delay 80 1; sleep 0.4
xdotool type "A4"; sleep 0.2; xdotool key Tab
shot eq-modifiers-value-entry
xdotool key Escape; park

# 5. The cheat sheet
xdotool mousemove 960 50 click 1; sleep 0.3
shot eq-modifiers-cheat-sheet
xdotool click 1; park

echo "done"
