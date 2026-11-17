#!/bin/sh
# Rebuild only the named modules with rebuild_all.sh's module lookup, one at a time.
#   rebuild_big.sh vampire engine client MaterialSystem
HERE="$(cd "$(dirname "$0")/.." && pwd)"
sed -n '/^find_module()/,/^}/p;/^build_one()/,/^}/p' "$HERE/tools/rebuild_all.sh" > "$HERE/build/.fns.sh"
for m in "$@"; do
    REF="$HERE/reference/Bloodlines-MacOS-Metal" GAME="$HERE/game" LOG="$HERE/build/rebuild.log" HERE="$HERE" \
        sh -c ". '$HERE/build/.fns.sh'; build_one $m"
done
