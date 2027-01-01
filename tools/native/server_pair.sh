#!/bin/sh
# Build the two-hook Vampire experiment under a new directory. No relink.
# Usage: sh tools/native/server_pair.sh /path/to/original/build /path/to/new-dir
set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
base=$(cd "${1:?original build directory}" && pwd)
mkdir "${2:?fresh output directory}"
out=$(cd "$2" && pwd)
cd "$out"
mkdir -p build/tools build/native tools/native tools/x87
cfg=${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config | tail -1)}
export PATH="$("$cfg" --bindir):$PATH"
for file in build.sh build_native.sh bridge.cpp deny.txt patch_ll.py; do
    cp "$src/tools/native/$file" tools/native/
done
cp "$src/tools/x87/build_x87.sh" "$src/tools/x87/hot.txt" tools/x87/
ln -s "$base/vampire" build/vampire
ln -s "$base/native/vampire" build/native/vampire
cp "$base/native/vampire.tab" build/native/
export X87OPT="${X87OPT:-$base/tools/x87opt}"
test -x "$X87OPT"
printf '%s  %s\n' a01dfb52b9c6f3b23a66d48dcce72ef2c18a3397382e41cd7bbb2f7f77ca7646 \
    build/vampire/vampire.ll | sha256sum -c -
sh tools/native/build.sh
python3 "$src/tools/native/test_server_pair.py" "$base" build/tools/bridge
unset BRIDGE_NODIRECT BRIDGE_CHECK
unset X87_COLD_TRAPS X87_REP_TAIL X87_COV X87_PROF X87_NOFP X87_NOMERGE X87_NOALIAS X87_NOCALL X87_THUMB X87_RANGE X87_NOTOPRANGE X87_HOT X87_FP X87_SINCOS
KEEP_H=1 BRIDGE_SERVER_PE="$base/vampire/vampire.pe" sh tools/native/build_native.sh vampire vita
{ cat "$base/native/vita/vampire.hooks"; printf '%s\n' 1003BAD0 1003BDD0; } | LC_ALL=C sort > expected.hooks
LC_ALL=C sort build/native/vita/vampire.hooks > actual.hooks
diff -u expected.hooks actual.hooks
export X87_OUT=server_pair X87_VERIFY=1 LLC_JOBS=${LLC_JOBS:-2}
sh tools/x87/build_x87.sh vita vampire
sha256sum build/server_pair/vita/vampire.o
