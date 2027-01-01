#!/bin/sh
# Play in this worktree's own Vita3K profile with pictures between the game's frames:
#   play.sh [eboot.bin] [pictures a second]
# Needs a Wayland desktop: on X11 the emulator presents through a path that stops at 60-170 a second.
set -eu
cd "$(dirname "$0")/../../.."
eboot=${1:-build/bench/warp5/eboot.bin} hz=${2:-180} box=$PWD/build/emu
[ -n "${WAYLAND_DISPLAY:-}" ] || { echo "no Wayland session" >&2; exit 1; }
cp --remove-destination "$eboot" "$box/profile/ux0/app/VTMB00001/eboot.bin"
c=$box/profile/ux0/data/vtmb/config.txt; rm -f "$c"
cat > "$c" <<C
BL_GAMEOS=0
BL_GXM=1
BL_SKIP_INTRO=1
BL_GAME_MOD=Unofficial_Patch_RU
BL_FONT_CODEPAGE=1251
BL_BULK_WORKERS=1
BL_ASYNC_IMAGES=1
BL_RENDER_BATCH=16
BL_VITA_USER_MB=251
BL_DYNAMIC_LIGHTS=0
BL_SHADOW_LEVEL=1
BL_RING_MB=3
BL_VS_REUSE=1
BL_CACHE_SLOTS=64
BL_DIRECT_UNIFORMS=1
BL_WARP=$hz
C
sed -i 's/^v-sync: .*/v-sync: false/' "$box/home/.config/Vita3K/config.yml"
v=${VITA3K:-$HOME/.local/bin/vita3k}
export HOME=$box/home XDG_CONFIG_HOME=$box/home/.config XDG_CACHE_HOME=$box/home/.cache XDG_DATA_HOME=$box/home/.local/share
export SDL_VIDEODRIVER=wayland SDL_VIDEO_DRIVER=wayland
cd "$box" && exec "$v" --frontend sdl -r VTMB00001 -l 3
