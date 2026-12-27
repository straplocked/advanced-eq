#!/usr/bin/env bash
# Captures the documentation screenshots and GIFs in docs/images/overnight-*.
#
# Runs the real editor + processor (tests/DocShotHost.cpp, target
# AdvancedEQDocShotHost) on a private Xvfb display, feeds it a synthetic
# drum loop over pink noise, drives the mouse with xdotool and grabs the
# screen with ImageMagick `import` (stills) and ffmpeg x11grab (GIFs).
#
# Usage: tools/capture_screenshots.sh [build-dir] [out-dir]
# Needs: a build with -DADVANCED_EQ_BUILD_TESTS=ON (then
#        `cmake --build <build-dir> --target AdvancedEQDocShotHost`),
#        Xvfb, xdotool, ImageMagick and ffmpeg.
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
export ADVANCED_EQ_DISABLE_OPENGL=1          # GL output is not grabbable under Xvfb
export DOC_SHOT_APPLY="$work/apply.scene" DOC_SHOT_QUIT="$work/quit" DOC_SHOT_SECONDS=300
host_pid=
cleanup() { touch "$work/quit"; sleep 0.5; kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"; }
trap cleanup EXIT
sleep 1

park() { xdotool mousemove $((W - 1)) 30; }   # keep hover previews out of the shots
apply() { cat > "$work/apply.tmp"; mv "$work/apply.tmp" "$DOC_SHOT_APPLY"; sleep 0.6; }
shot() { sleep "${2:-1.5}"; import -window root "$out/$1.png"; echo "  $out/$1.png"; }
# record <name> <seconds> : start a screen grab in the background; finish with endrec
record() {
    rec_name=$1
    ffmpeg -loglevel error -y -f x11grab -framerate 12 -video_size ${W}x${H} -t "$2" -i "$disp" \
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
# drag x0 y0 x1 y1 steps : smooth press-move-release
drag() {
    xdotool mousemove "$1" "$2"; sleep 0.3; xdotool mousedown 1
    for i in $(seq 1 "$5"); do
        xdotool mousemove $(( $1 + ($3 - $1) * i / $5 )) $(( $2 + ($4 - $2) * i / $5 )); sleep 0.04
    done
    sleep 0.2; xdotool mouseup 1
}

# Three bands: 24 dB/oct high-pass at 40 Hz, +5 dB bell at 2.5 kHz, +3 dB high shelf at 9 kHz
cat > "$work/base.scene" <<'S'
band_00_active=1
band_00_type=3
band_00_freq=40
band_00_slope_db=24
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

# Node positions at the default 1100x660 size and 30 dB display range
BELL_X=745 BELL_Y=246

echo "capturing:"
xdotool mousemove $BELL_X $BELL_Y click 1; park
shot overnight-eq-bands

record overnight-eq-drag 6.5
sleep 0.5
drag $BELL_X $BELL_Y 520 150 40
sleep 0.3
drag 520 150 640 400 40
sleep 0.3
drag 640 400 $BELL_X $BELL_Y 30
park
endrec

apply < "$work/base.scene"
echo "process_mode=2" | apply          # Linear Phase
xdotool mousemove $BELL_X $BELL_Y click 1; park
shot overnight-eq-linear-phase
xdotool mousemove 275 645 click 1      # open the processing-mode menu
sleep 0.3; xdotool mousemove 275 700 2>/dev/null || true
shot overnight-eq-linear-phase-menu
xdotool key Escape; park

# Dynamic band: 250 Hz bell, 0 dB static, cuts up to 9 dB above -40 dB
apply <<'S'
process_mode=0
band_03_active=1
band_03_type=0
band_03_freq=250
band_03_gain=0
band_03_q=1.4
band_03_dyn_on=1
band_03_dyn_auto=0
band_03_dyn_thresh=-40
band_03_dyn_range=-9
band_03_dyn_attack=5
band_03_dyn_release=120
S
DYN_X=434 DYN_Y=288
xdotool mousemove $DYN_X $DYN_Y click 1; park
shot overnight-eq-dynamic-band 3

# On a display and with a setting of its own
libs/pfs-core/tools/capture_text_size.sh "$host" "$work/base.scene" "$out/text-size.png" $W $H 773 18

echo "done"
