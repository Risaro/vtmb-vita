#!/bin/sh
# Recompile every game module listed in the reference modules.txt for ARMv7.
#   rebuild_all.sh [game_dir]   (default: game/, the innoextract output of the GOG installer)
# A module file is picked by sha256 from modules/hashes.txt, so the right copy wins
# when the game ships several (Bin/ vs Unofficial_Patch/). Small modules run in
# parallel; the four big ones one at a time to stay within host RAM.
# Per-module log: build/<name>/build.log; summary: build/rebuild.log.
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
GAME="$(cd "${1:-$HERE/game}" && pwd)"
LOG="$HERE/build/rebuild.log"
BIG="vampire engine client MaterialSystem"
mkdir -p "$HERE/build"
: > "$LOG"

find_module() {
    for sum in $(awk -v n="$1" '$2 == n { print $1 }' "$REF/modules/hashes.txt"); do
        find "$GAME" -type f \( -iname "$1.dll" -o -iname "$1.asi" \) -print | while read -r f; do
            [ "$(sha256sum "$f" | cut -d' ' -f1)" = "$sum" ] && { echo "$f"; break; }
        done
    done | head -1
}

build_one() {
    name="$1"
    src="$(find_module "$name")"
    if [ -z "$src" ]; then echo "MISSING $name" >> "$LOG"; return; fi
    mkdir -p "$HERE/build/$name"
    start=$(date +%s)
    if sh "$HERE/tools/recompile_module.sh" "$src" "$name" > "$HERE/build/$name/build.log" 2>&1; then
        size=$(llvm-size "$HERE/build/$name/$name.o" | awk 'NR==2 { print $1 "+" $2 "+" $3 }')
        echo "OK $name $(( $(date +%s) - start ))s text+data+bss=$size" >> "$LOG"
    else
        echo "FAIL $name $(( $(date +%s) - start ))s (build/$name/build.log)" >> "$LOG"
    fi
}

small=""
for m in $(grep -v '^#' "$REF/modules/modules.txt"); do
    case " $BIG " in *" $m "*) ;; *) small="$small $m" ;; esac
done
JOBS=${JOBS:-4}
export HERE GAME REF LOG
for m in $small; do
    build_one "$m" &
    while [ "$(jobs -p | wc -l)" -ge "$JOBS" ]; do sleep 1; done
done
wait
for m in $BIG; do build_one "$m"; done
echo "DONE $(grep -c '^OK' "$LOG") ok, $(grep -c '^FAIL' "$LOG") fail, $(grep -c '^MISSING' "$LOG") missing" >> "$LOG"
