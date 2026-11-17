#!/bin/sh
# Lays out what goes on the memory card under build/ux0/data/vtmb (hard links: no copy).
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
D="$HERE/build/ux0/data/vtmb"
mkdir -p "$D/fonts" "$D/game"
cp "$HERE"/third_party/fonts/*.ttf "$D/fonts/"
for d in Bin Vampire Unofficial_Patch; do
    [ -d "$HERE/game/$d" ] && cp -al "$HERE/game/$d" "$D/game/" 2>/dev/null || cp -a "$HERE/game/$d" "$D/game/"
done
# The game root's own files too: Miles loads its providers (mssmp3.asi, mssvoice.asi)
# from there; without them the first MP3 (menu music) jumps to a null codec entry.
for f in "$HERE"/game/*.dll "$HERE"/game/*.asi "$HERE"/game/*.exe "$HERE"/game/Version.inf; do
    case "$(basename "$f")" in loader.*|dbghelp.dll|MSVCRTD.DLL) continue ;; esac
    ln -f "$f" "$D/game/" 2>/dev/null || cp -a "$f" "$D/game/"
done
du -sh "$D"
