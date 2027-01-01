#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
module=${1:-shaderapidx9}
case "$module" in ''|*[!0-9a-zA-Z_]*) exit 2;; esac
export PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
export X87OPT="${X87OPT:-$PWD/build/tools/x87opt}" LLC_JOBS="${LLC_JOBS:-2}" X87_VERIFY=1
dir=$(mktemp -d build/top.XXXXXXXX)
echo "$dir"
for side in before after; do
    if [ "$side" = before ]; then export X87_NOTOPRANGE=1; else unset X87_NOTOPRANGE; fi
    X87_OUT="${dir#build/}/$side" sh tools/x87/build_x87.sh vita "$module"
    obj="$dir/$side/vita/$module.o"
    arm-vita-eabi-size "$obj"
    arm-vita-eabi-nm -g --format=posix "$obj" | awk '{ print $1, $2 }' | sort > "$dir/$side.symbols"
    arm-vita-eabi-objdump -dr "$obj" > "$dir/$side.asm"
    grep -Ec '^ +[0-9a-f]+:[[:space:]]+[0-9a-f]{8}[[:space:]]+[a-z]' "$dir/$side.asm"
done
diff -u "$dir/before.symbols" "$dir/after.symbols"
