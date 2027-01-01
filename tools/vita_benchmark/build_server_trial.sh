#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
base=$PWD/build
dir="$base/bench/server-pair"
if [ "${1:-}" != --link ]; then
    sh "$base/bench/laneA/tools/native/server_pair.sh" "$base" "$dir"
    mkdir "$base/guestServer46"
    mkdir "$base/guestServer46/vita"
    for obj in "$base"/guest46/vita/*.o; do
        if [ "${obj##*/}" = vampire.o ]; then obj="$dir/build/server_pair/vita/vampire.o"; fi
        ln -s "$obj" "$base/guestServer46/vita/"
    done
fi
python3 - <<'PY'
from pathlib import Path
src=Path('build/guest46/vita')
dst=Path('build/guestServer46/vita')
if {p.name for p in src.glob('*.o')} != {p.name for p in dst.glob('*.o')}:
    raise SystemExit('module list changed')
if {p.name for p in src.glob('*.o') if not p.samefile(dst/p.name)} != {'vampire.o'}:
    raise SystemExit('expected only Vampire to change')
hooks=Path('build/native/vita/vampire.hooks')
new=(dst/'vampire.o').resolve().parents[2]/'native/vita/vampire.hooks'
if set(hooks.read_text().split()) | {'1003BAD0','1003BDD0'} != set(new.read_text().split()):
    raise SystemExit('unexpected server hook set')
PY
CPU46_RUNTIME=1 PROFILE_ELF_ONLY=1 JOBS=3 X87_OUT=guestServer46 sh tools/vita_benchmark/build.sh server46
