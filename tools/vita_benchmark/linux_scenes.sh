#!/bin/sh
# Linux x86-64 stand: link existing translated x87d modules to the scripted
# frame wrapper, then run serially with read-only assets and fresh user dirs.
# Usage: tools/vita_benchmark/linux_scenes.sh [populated checkout]
# Set OUT_DIR to a new directory. No GameOS emulation, no audio output.
set -eu
cd "$(dirname "$0")/../.."
base=$(realpath "${1:-.}")
out=$(realpath -m "${OUT_DIR:-build/linux-scenes-$(date +%Y%m%d-%H%M%S)}")
mkdir -p "$(dirname "$out")"
mkdir "$out"
test -f "$base/build/user/fonts/LiberationSans-Regular.ttf"
test -f "$base/build/runtime-linux64/libbl_runtime.a"
for mod in $(grep -v '^#' "$base/reference/Bloodlines-MacOS-Metal/modules/modules.txt"); do
    test -f "$base/build/x87d/linux64/$mod.x64.o" || {
        echo "Missing x87d object for $mod" >&2
        exit 1
    }
done
clang -O2 -Iruntime -c tools/native/stand_play.c -o "$out/play.o"
TARGET=linux64 X87_OUT=x87d X87=1 OUT_DIR="$out" \
    EXTRA_LDFLAGS="$out/play.o -Wl,--wrap=pin_frame" \
    sh "$base/tools/link.sh" >"$out/link.log" 2>&1 || { cat "$out/link.log" >&2; exit 1; }
sha256sum "$out/vtmb" >"$out/binary.sha256"
printf 'cpu warm\nwait 238\ncpu idle\n' >"$out/idle.play"

scene() {
    d="$out/$1"
    mkdir -p "$d/user"
    ln -s "$base/build/user/fonts" "$d/user/fonts"
    echo "Running $1 in $d"
    timeout -k 2 "${SCENE_TIMEOUT:-180}" bwrap --die-with-parent --unshare-net \
        --ro-bind / / --dev-bind /dev /dev --proc /proc --tmpfs /tmp \
        --bind "$d" "$d" --chdir "$d" env HOME="$d" XDG_CACHE_HOME="$d/cache" \
        BL_USER_DIR="$d/user" BL_SKIP_INTRO=1 BL_DYNAMIC_LIGHTS=0 BL_AUDIO=0 \
        BL_RENDER_BATCH=16 BL_SHADOW_LEVEL=1 PLAY="$out/idle.play" \
        "$out/vtmb" "$base/game" "-game Unofficial_Patch -heapsize 24576 +fps_max 1000 +map $1" \
        >"$d/launch.log" 2>&1 || { tail -20 "$d/launch.log" >&2; return 1; }
    grep -E '^\[(budget|gl|cpu|play)\]' "$d/launch.log"
    grep -q '^\[budget\] stand 240 frames' "$d/launch.log" && grep -q '^\[play\] end' "$d/launch.log"
}
status=0
scene sm_hub_1 || status=1
scene sm_pier_1 || status=1
exit "$status"
