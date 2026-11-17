#!/bin/sh
# Link the game: every recompiled module + the runtime.
#   TARGET=linux32 tools/link.sh   -> build/linux32/vtmb   (run: build/linux32/vtmb game)
#   TARGET=vita    tools/link.sh   -> build/vita/vtmb.velf, eboot.bin, vtmb.vpk
#   SKIP="Mss32 binkw32"           leave modules out (their imports then trap)
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
TARGET="${TARGET:-vita}"
VITASDK="${VITASDK:-$HOME/vitasdk}"
B="$HERE/build"
SUF=""
[ "$TARGET" = linux32 ] && SUF=".x86"
OUT="$B/$TARGET"
mkdir -p "$OUT"
objs=""
: > "$OUT/defsyms.txt"
for m in $(grep -v '^#' "$REF/modules/modules.txt"); do
    case " $SKIP " in *" $m "*) echo "link: $m skipped" >&2; continue ;; esac
    if [ -f "$B/$m/$m$SUF.o" ] && [ -f "$B/$m/${m}_exports$SUF.o" ]; then
        objs="$objs $B/$m/$m$SUF.o $B/$m/${m}_exports$SUF.o"
        [ -f "$B/$m/${m}_aliases.txt" ] && sed 's/^_\([^ ]*\) _\(.*\)$/-Wl,--defsym=\2=\1/' "$B/$m/${m}_aliases.txt" >> "$OUT/defsyms.txt"
    else
        echo "link: $m is not built for $TARGET ($B/$m/$m$SUF.o)" >&2
        exit 1
    fi
done
DEFSYMS="$(tr '\n' ' ' < "$OUT/defsyms.txt")"
if [ "$TARGET" = linux32 ]; then
    # shellcheck disable=SC2086
    clang -m32 -no-pie -g -o "$OUT/vtmb" $objs -Wl,--whole-archive "$B/runtime-linux32/libbl_runtime.a" -Wl,--no-whole-archive \
        $DEFSYMS -lEGL -lGLESv2 -lz -lpthread -lm $EXTRA_LDFLAGS
    echo "built: $OUT/vtmb"
else
    export PATH="$VITASDK/bin:$PATH"
    # shellcheck disable=SC2086
    arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -Wl,-q -Wl,-z,nocopyreloc -o "$OUT/vtmb.elf" $objs \
        -Wl,--whole-archive "$B/runtime-vita/libbl_runtime.a" -lpthread -Wl,--no-whole-archive $DEFSYMS \
        -lvitaGL -lvitashark -lstdc++ -lSceShaccCgExt -ltaihen_stub -lSceShaccCg_stub -lmathneon -lz -lm \
        -lSceDisplay_stub -lSceGxm_stub -lSceCtrl_stub -lSceTouch_stub -lSceAudio_stub -lScePower_stub \
        -lSceAppMgr_stub -lSceAppUtil_stub -lSceCommonDialog_stub -lSceSysmodule_stub -lSceKernelDmacMgr_stub \
        -lSceIofilemgr_stub -lSceRtc_stub $EXTRA_LDFLAGS
    arm-vita-eabi-size "$OUT/vtmb.elf"
    vita-elf-create "$OUT/vtmb.elf" "$OUT/vtmb.velf" > "$OUT/elf-create.log"
    vita-make-fself -c -at 0x0E "$OUT/vtmb.velf" "$OUT/eboot.bin"
    # Two bubbles from one eboot: English (Unofficial_Patch) and Russian (Unofficial_Patch_RU,
    # chosen at start by the title id in plat_vita.c). They share ux0:data/vtmb/game.
    vita-mksfoex -s TITLE_ID=VTMB00001 -d ATTRIBUTE2=12 "Vampire: Bloodlines" "$OUT/param.sfo"
    vita-pack-vpk -s "$OUT/param.sfo" -b "$OUT/eboot.bin" "$OUT/vtmb.vpk"
    vita-mksfoex -s TITLE_ID=VTMB00002 -d ATTRIBUTE2=12 "Vampire: Bloodlines (RU)" "$OUT/param_ru.sfo"
    vita-pack-vpk -s "$OUT/param_ru.sfo" -b "$OUT/eboot.bin" "$OUT/vtmb_ru.vpk"
    ls -la "$OUT/eboot.bin" "$OUT/vtmb.vpk" "$OUT/vtmb_ru.vpk"
fi
