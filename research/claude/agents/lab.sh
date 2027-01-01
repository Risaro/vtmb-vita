#!/bin/bash
# One queue for everything heavy on this machine (4 cores). Waits for its turn, so start it in the background.
#   lab.sh build <worktree> <label> [NAME=value ...]     game eboot -> <worktree>/build/bench/<label>/eboot.bin
#   lab.sh game  <eboot> CITY|BEACH <label> <last frame> [NAME=value ...]   -> build/present/<label>/log.txt of the main worktree
set -eu
M=/home/liksa/Documents/vtmb/vtmb-claude
what=$1; shift
exec 8>>$M/build/agents/lab.lock; flock 8
case $what in
build) cd "$1"; l=$2; shift 2
    env ENGINE_TRIAL=0 PROFILE_ELF_ONLY=1 JOBS=3 X87_OUT=guest46 "$@" nice timeout 600 sh tools/vita_benchmark/build.sh "$l" 8>&- ;;
game) export HOME_VITA3K=$HOME/.local/bin/vita3k SECS=${SECS:-80}
    timeout 200 sh $M/research/claude/present/game.sh "$(realpath "$1")" "$2" "$3" "$4" "${@:5}" 8>&- ;;
esac
