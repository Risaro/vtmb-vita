#!/bin/bash
# prof.sh <eboot> <scene> <label> <seconds> [NAME=value]: a game run sampled from frame 240 on
S=/tmp/claude-1000/s/915117357052/scratchpad/a02; D=/home/liksa/Documents/vtmb/vtmb-claude
e=$1 sc=$2 l=$3 t=$4; shift 4; o=$S/$l; mkdir -p $o
export PERF_BUILDID_DIR=$o
$D/build/agents/lab.sh game $e $sc $l 600 "$@" & q=$!
while kill -0 $q 2>/dev/null; do
  [ -f $D/build/present/$l/emulator.log ] && grep -q "\[gxm\] frame 240" $D/build/emu/profile/ux0/data/vtmb/log.txt 2>/dev/null && {
    p=$(ls -t $o/perf-*.map 2>/dev/null | head -1 | sed 's/.*perf-\([0-9]*\).map/\1/'); [ -n "$p" ] && { $S/samp $p $t $o/s.txt; cp /proc/$p/maps $o/maps; echo $p > $o/pid; for x in /proc/$p/task/*; do echo "${x##*/} $(cat $x/comm)"; done > $o/threads; break; }; }
  sleep .3; done
wait $q; uptime
