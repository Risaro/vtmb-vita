#!/bin/sh
# What other modules may assume about helpers, import thunks and shared modules: build/ir/ext.txt for X87_REGS_EXT.
# usage: summaries.sh [build root with <m>/<m>.ll and runtime-vita-gameos]
set -eu
cd "$(dirname "$0")/../.."
B=${1:-build}; O=build/ir; mkdir -p $O/sum; X=${X87OPT:-build/tools/x87opt}; RT=$B/runtime-vita-gameos
python3 -I tools/x87/helpers.py $O/helpers.txt runtime/*.c runtime/plat/*.c runtime/d3d9/*.c runtime/*.h runtime/d3d9/*.h $RT/sr-src/*.c
one() { X87_REGS=1 X87_REGS_EXT=$1 X87_REGS_SUMMARY=$O/sum/$3.txt "$X" "$2" /dev/null >$O/sum/$3.log 2>$O/sum/$3.err || { echo "$3 failed"; head -3 $O/sum/$3.err; exit 1; }; }
for f in client com crt filesystem imports mp3 shaderapi vampire vgui zlib; do one $O/helpers.txt $RT/$f.ll rt_$f; done
cat $O/helpers.txt $O/sum/rt_*.txt > $O/ext0.txt
# Shared modules: twice, the second time knowing each other.
for pass in 1 2; do
    cp $O/ext0.txt $O/in.txt; [ $pass = 1 ] || cat $O/sum/m_*.txt >> $O/in.txt
    pids=; for m in tier0 vstdlib vampire_python21 msvcrt; do one $O/in.txt $B/$m/$m.ll m_$m & pids="$pids $!"; done; for p in $pids; do wait $p; done
done
cat $O/ext0.txt $O/sum/m_*.txt > $O/ext.txt; wc -l < $O/ext.txt
