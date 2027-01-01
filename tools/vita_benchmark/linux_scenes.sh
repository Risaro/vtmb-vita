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
warmup=${WARMUP:-400}
case "$warmup" in ''|0*|*[!0-9]*) exit 2;; esac
test "$warmup" -le 100000
clang -O2 -DSTAND_WARMUP="$warmup" -Iruntime -c tools/native/stand_play.c -o "$out/play.o"
TARGET=linux64 X87_OUT=x87d X87=1 OUT_DIR="$out" \
    EXTRA_LDFLAGS="$out/play.o -Wl,--wrap=pin_frame" \
    sh "$base/tools/link.sh" >"$out/link.log" 2>&1 || { cat "$out/link.log" >&2; exit 1; }
sha256sum "$out/vtmb" >"$out/binary.sha256"
printf 'cpu warm\nwait 238\ncpu idle\n' >"$out/idle.play"

game="$base/game"
mod=Unofficial_Patch
cap=1000
if [ "${MATCH_FIXTURE:-0}" = 1 ]; then
    game="$base/build/emulator/isolated/profile/ux0/vtmb"
    mod=Unofficial_Patch_RU
    cap=240
    export BL_FONT_CODEPAGE=1251
fi

scene() {
    level=$1
    d="$out/$level"
    mkdir -p "$d/user"
    ln -s "$base/build/user/fonts" "$d/user/fonts"
    echo "Running $1 in $d"
    set --
    if [ "$mod" = Unofficial_Patch_RU ]; then
        source_map="$game/$mod/maps/$level.bsp"
        python3 - "$source_map" "$d/map.bsp" <<'PYMAP' || return 1
from pathlib import Path
import sys
sys.path.insert(0, "tools/vita_benchmark")
from spawn import fixture
src, target = map(Path, sys.argv[1:])
target.write_bytes(fixture(src.read_bytes(), {"sm_hub_1":"CITY","sm_pier_1":"BEACH"}[src.stem]))
PYMAP
        set -- --ro-bind "$d/map.bsp" "$source_map"
    fi
    timeout -k 2 "${SCENE_TIMEOUT:-180}" bwrap --die-with-parent --unshare-net \
        --ro-bind / / --dev-bind /dev /dev --proc /proc --tmpfs /tmp \
        --bind "$d" "$d" "$@" --chdir "$d" env HOME="$d" XDG_CACHE_HOME="$d/cache" \
        BL_GAME_MOD="$mod" BL_FRAMES="$d" BL_FRAME_EVERY="${CAPTURE_EVERY:-0}" \
        BL_USER_DIR="$d/user" BL_SKIP_INTRO=1 BL_DYNAMIC_LIGHTS=0 BL_AUDIO=0 \
        BL_RENDER_BATCH=16 BL_SHADOW_LEVEL=1 PLAY="$out/idle.play" \
        "$out/vtmb" "$game" "-game $mod -heapsize 24576 +map $level +fps_max $cap" \
        >"$d/launch.log" 2>&1 || { tail -20 "$d/launch.log" >&2; return 1; }
    grep -E '^\[(budget|gl|cpu|play)\]' "$d/launch.log"
    grep -q '^\[budget\] stand 240 frames' "$d/launch.log" && grep -q '^\[play\] end' "$d/launch.log"
}
status=0
scene sm_hub_1 || status=1
scene sm_pier_1 || status=1
exit "$status"
