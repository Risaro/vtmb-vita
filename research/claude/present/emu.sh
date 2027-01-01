#!/bin/sh
# Run a title in this worktree's own Vita3K profile, under the shared benchmark lock:
#   emu.sh <title> <log below ux0:data> <marker that ends the run> <seconds> <outdir> [config sed expression]
set -eu
cd "$(dirname "$0")/../../.."
box=$PWD/build/emu seed=${SEED:-$PWD/../vtmb-vita/build/emulator/isolated}
title=$1 log=$box/profile/ux0/data/$2 mark=$3 secs=$4 out=$(realpath -m "$5"); mkdir -p "$out"
if [ ! -e "$box/profile" ]; then
    mkdir -p "$box"; cp -a --reflink=auto "$seed/home" "$seed/profile" "$box/"
    sed -i "s|^pref-path: .*|pref-path: $box/profile|" "$box/home/.config/Vita3K/config.yml"
fi
h=$out/home; rm -rf "$h"; cp -a --reflink=auto "$box/home" "$h"   # the run's own config and caches
sed -i "${6:-}" "$h/.config/Vita3K/config.yml"; grep -q "pref-path: $box/profile" "$h/.config/Vita3K/config.yml"
rm -f "$log"
exec 9>>/tmp/vtmb-vita-benchmark.lock; flock -w 60 9
x=
if [ -z "${REAL:-}" ]; then  # REAL=1: a window on the user's screen
d=${DISP:-:97}; : > "$out/auth"; export XAUTHORITY=$out/auth; xauth add $d . "$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')"
"$seed/usr/bin/Xvfb" $d -auth "$out/auth" -screen 0 1024x600x24 -nolisten tcp 9>&- >/dev/null 2>&1 & x=$!
sleep 1
unset WAYLAND_DISPLAY
export DISPLAY=$d
else [ -n "$DISPLAY" ]; fi
export HOME=$h XDG_CONFIG_HOME=$h/.config XDG_CACHE_HOME=$h/.cache XDG_DATA_HOME=$h/.local/share
export SDL_VIDEODRIVER=x11 SDL_VIDEO_DRIVER=x11 XDG_SESSION_TYPE=x11 SDL_AUDIODRIVER=dummy SDL_AUDIO_DRIVER=dummy
(cd "$box" && exec "$HOME_VITA3K" --frontend sdl -r "$title" -l ${LVL:-3}) 9>&- > "$out/emulator.log" 2>&1 & p=$!
trap 'kill $p $x ${q:-} 2>/dev/null || true' EXIT
if [ -n "${SHOTS:-}" ]; then  # SHOTS=<text in the log>: then six pictures, one a second
    rm -f "$out"/s?.png; (until grep -q "$SHOTS" "$log" 2>/dev/null; do sleep .5; done; for n in 1 2 3 4 5 6; do sleep 1; magick import -window root -resize 50% "$out/s$n.png" || break; done) 9>&- 2>/dev/null & q=$!
fi
i=0; while [ $i -lt $((secs * 2)) ] && kill -0 $p 2>/dev/null; do sleep .5; i=$((i + 1)); grep -q "$mark" "$log" 2>/dev/null && break; done
[ -z "${SHOT:-}" ] || magick import -window root "$out/screen.png" || true
kill $p 2>/dev/null || true; sleep 1; kill -9 $p 2>/dev/null || true
[ ! -f "$log" ] || cp "$log" "$out/log.txt"
