#!/bin/sh
# Re-run only opt/llc for already translated modules, for another target.
#   TARGET=linux32 tools/codegen_all.sh [module...]   (default: every module with a .ll)
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
mods="$*"
[ -z "$mods" ] && mods="$(grep -v '^#' "$REF/modules/modules.txt")"
for m in $mods; do
    d="$HERE/build/$m"
    if [ ! -s "$d/$m.ll" ] || [ ! -f "$d/$m.o" ]; then echo "skip $m (not translated)"; continue; fi
    start=$(date +%s)
    if CODEGEN_ONLY=1 FROM_LLASM=$FROM_LLASM NO_HASH_CHECK=1 sh "$HERE/tools/recompile_module.sh" "$d/$m.pe" "$m" > "$d/codegen-$TARGET.log" 2>&1; then
        echo "OK $m $TARGET $(( $(date +%s) - start ))s"
    else
        echo "FAIL $m $TARGET (build/$m/codegen-$TARGET.log)"
    fi
done
