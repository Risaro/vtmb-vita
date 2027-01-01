#!/bin/sh
# The game in this worktree's Vita3K profile with CPU46's benchmark settings:
#   game.sh <eboot.bin> CITY|BEACH <label> <last frame> [NAME=value ...]
set -eu
cd "$(dirname "$0")/../../.."
eboot=$1 scene=$2 label=$3 end=$4; shift 4
box=$PWD/build/emu out=$PWD/build/present/$label; mkdir -p "$out"
case $scene in CITY) map=sm_hub_1;; BEACH) map=sm_pier_1;; *) exit 2;; esac
mod=$box/profile/ux0/vtmb/Unofficial_Patch_RU data=$box/profile/ux0/data/vtmb seed=$PWD/../vtmb-vita/build/emulator/isolated
python3 - "$seed/profile/ux0/vtmb/Unofficial_Patch_RU/maps/$map.bsp" "$mod/maps/$map.bsp" "$scene" <<'P'
import os, shutil, sys
sys.path.insert(0, 'tools/vita_benchmark')
from spawn import fixture
d = fixture(open(sys.argv[1], 'rb').read(), sys.argv[3]); os.unlink(sys.argv[2]); open(sys.argv[2], 'wb').write(d)
shutil.copystat(sys.argv[1], sys.argv[2])  # a newer map makes the game rebuild its node graph
P
# FADE=<pixels>: with the static props' fade distances of tools/map_fade.py
[ -z "${FADE:-}" ] || { build/pyenv/bin/python tools/map_fade.py "$seed/profile/ux0/vtmb" "$mod/maps/$map.bsp" "$out/map.bsp" "$FADE"
    touch -r "$mod/maps/$map.bsp" "$out/map.bsp"; mv -f "$out/map.bsp" "$mod/maps/$map.bsp"; }
rm -f "$mod/cfg/warp_turn.cfg"
{ cat <<C
BL_GAMEOS=0
BL_GXM=1
BL_SKIP_INTRO=1
BL_FRAME_STATS=1
BL_BENCH=1
BL_BENCH_MODE=production
BL_GAME_MOD=Unofficial_Patch_RU
BL_FONT_CODEPAGE=1251
BL_BULK_WORKERS=1
BL_ASYNC_IMAGES=1
BL_RENDER_STREAMS=0
BL_MESH_WORKERS=0
BL_RENDER_BATCH=16
BL_VITA_USER_MB=251
BL_DATA_DIR=ux0:data/vtmb/warp_test
BL_DYNAMIC_LIGHTS=0
BL_SHADOW_LEVEL=1
BL_RING_MB=3
BL_VS_REUSE=1
BL_CACHE_SLOTS=64
BL_DIRECT_UNIFORMS=1
BL_CMDLINE=-game Unofficial_Patch_RU -heapsize 24576 +map $map +fps_max 240
C
for v; do echo "$v"; done; } > "$out/config.txt"
cp --remove-destination "$out/config.txt" "$data/config.txt"
cp --remove-destination "$eboot" "$box/profile/ux0/app/VTMB00001/eboot.bin"
sh research/claude/present/emu.sh VTMB00001 vtmb/log.txt "\[gxm\] frame $end:\|\[crash\]" "${SECS:-100}" "$out" "${CFG:-}"
