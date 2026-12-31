#!/bin/sh
# Runs the linux32 stand with a time limit and reports peak RSS.
#   tools/run_stand.sh <seconds> <log> [command line]     (BL_* env passes through)
HERE="$(cd "$(dirname "$0")/.." && pwd)"
T="$1"; LOG="$2"; shift 2
BL_USER_DIR="${BL_USER_DIR:-$HERE/build/user}" BL_AUDIO="${BL_AUDIO:-0}" \
    timeout "$T" "$HERE/build/${STAND_TARGET:-linux32}/vtmb" "$HERE/game" "$@" > "$LOG" 2>&1 &
P=$!
peak=0
while kill -0 $P 2>/dev/null; do
    C=$(pgrep -P $P | head -1)
    r=$(awk '/VmRSS/{print $2}' /proc/${C:-0}/status 2>/dev/null)
    [ -n "$r" ] && [ "$r" -gt "$peak" ] && peak=$r
    sleep 2
done
wait $P
echo "rc=$? peak RSS $((peak / 1024)) MB"
