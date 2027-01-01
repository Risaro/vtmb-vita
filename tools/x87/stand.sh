#!/bin/sh
# One city map on the Linux stand with modules of build/$X87_OUT/linux64, others from $BASE (a populated checkout):
#   X87_OUT=chk BASE=<checkout> stand.sh <map> [seconds]
# Read-only assets, no network, no sound; correctness run, not a benchmark.
set -eu
cd "$(dirname "$0")/../.."
out=$PWD/build/stand-$X87_OUT; mkdir -p "$out"
if [ -z "${NOLINK:-}" ]; then
    for m in $(grep -v '^#' reference/Bloodlines-MacOS-Metal/modules/modules.txt); do
        [ -e "build/$X87_OUT/linux64/$m.x64.o" ] || ln -s "$BASE/build/x87d/linux64/$m.x64.o" "build/$X87_OUT/linux64/$m.x64.o"
    done
    clang -O2 -DSTAND_WARMUP=400 -Iruntime -c tools/native/stand_play.c -o "$out/play.o"
    clang -O2 -c tools/x87/stand_regs.c -o "$out/regs.o"
    TARGET=linux64 X87=1 OUT_DIR="$out" EXTRA_LDFLAGS="$out/play.o $out/regs.o -Wl,--wrap=pin_frame" sh tools/link.sh > "$out/link.log" 2>&1 || { tail "$out/link.log"; exit 1; }
fi
d=$out/$1; mkdir -p "$d/user"; ln -sfn "$BASE/build/user/fonts" "$d/user/fonts"
printf 'cpu warm\nwait %s\ncpu idle\n' "${FRAMES:-238}" > "$d/play"
timeout -k 2 "${2:-110}" bwrap --die-with-parent --unshare-net --ro-bind / / --dev-bind /dev /dev --proc /proc --tmpfs /tmp \
    --bind "$d" "$d" --chdir "$d" env HOME="$d" XDG_CACHE_HOME="$d/cache" BL_GAME_MOD=Unofficial_Patch BL_FRAMES="$d" BL_FRAME_EVERY="${CAPTURE:-0}" \
    BL_USER_DIR="$d/user" BL_SKIP_INTRO=1 BL_DYNAMIC_LIGHTS=0 BL_AUDIO=0 BL_RENDER_BATCH=16 BL_SHADOW_LEVEL=1 PLAY="$d/play" \
    "$out/vtmb" "$(realpath "$BASE/game")" "-game Unofficial_Patch -heapsize 24576 +map $1 +fps_max 1000" > "$d/launch.log" 2>&1 || echo "exit $?"
grep -E '^\[(budget|cpu|play|regs)\]' "$d/launch.log" | head -60
