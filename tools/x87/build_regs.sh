#!/bin/sh
# Modules with guest registers in SSA values (guest_state.h), otherwise as in CPU46:
#   X87_OUT=regs1 [X87_REGS=1|check|poison] build_regs.sh vita|linux64 module...
# Needs build/ir/ext.txt (summaries.sh). Modules not named keep the objects of another build (link them yourself).
set -eu
cd "$(dirname "$0")/../.."
T=$1; shift
mkdir -p "build/$X87_OUT"
export X87_REGS=${X87_REGS:-1} X87_REGS_EXT="$PWD/build/ir/ext.txt" X87_VERIFY=1 LLC_JOBS=${LLC_JOBS:-2}
test -s "$X87_REGS_EXT"
for m; do
    unset X87_COLD_TRAPS X87_REP_TAIL
    [ "$m" != engine ] || export X87_COLD_TRAPS=1
    [ "$m" != shaderapidx9 ] || export X87_REP_TAIL=1
    # <m>.facts: what the pass found out about each function (read by diff_arm.py)
    X87_REGS_DUMP=1 sh tools/x87/build_x87.sh "$T" "$m" 2>"build/$X87_OUT/$m.facts" | cut -c1-${WIDTH:-330}
done
