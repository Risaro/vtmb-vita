#!/bin/sh
# Link the game: every recompiled module + the runtime.
#   TARGET=linux32 tools/link.sh   -> build/linux32/vtmb   (run: build/linux32/vtmb game)
#   TARGET=vita    tools/link.sh   -> build/vita/vtmb.velf, eboot.bin, vtmb.vpk
#   GAMEOS=1 on both build_runtime.sh and link.sh -> build/vita-gameos/
#   GAMEOS_BUNDLE=0                omit installer files when GameOS is already installed
#   NATIVE=1                       client and vampire from tools/native/build_native.sh
#   X87=1                          the modules from tools/x87/build_x87.sh (client, vampire native too); X87_OUT=<dir> as there
#   SKIP="Mss32 binkw32"           leave modules out (their imports then trap)
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
TARGET="${TARGET:-vita}"
VITASDK="${VITASDK:-$HOME/vitasdk}"
B="$HERE/build"
SUF=""
[ "$TARGET" = linux32 ] && SUF=".x86"
[ "$TARGET" = linux64 ] && SUF=".x64"
OUT="${OUT_DIR:-$B/$TARGET}"  # OUT_DIR: link somewhere else, leaving the last build alone
RUNTIME="$B/runtime-$TARGET"
DIALOG=-lSceCommonDialog_stub
GAMEOS_LIBS=""
if [ "${GAMEOS:-0}" = 1 ]; then
    [ "$TARGET" = vita ] || { echo "GAMEOS=1 requires TARGET=vita" >&2; exit 1; }
    OUT="${OUT_DIR:-$B/vita-gameos}"
    RUNTIME="$RUNTIME-gameos"
    [ -f "$RUNTIME/libbl_runtime.a" ] || { echo "Run GAMEOS=1 sh tools/build_runtime.sh first" >&2; exit 1; }
    # GameOS has no CommonDialog. The SDK only uses it on stock firmware.
    DIALOG=-lSceCommonDialog_stub_weak
    GAMEOS_LIBS="-L$RUNTIME/sdk -lgameos_sdk -lSceKernelModulemgr_stub -lSceKernelThreadMgr_stub -lSceSysmem_stub"
fi
mkdir -p "$OUT"
objs=""
: > "$OUT/defsyms.txt"
for m in $(grep -v '^#' "$REF/modules/modules.txt"); do
    case " $SKIP " in *" $m "*) echo "link: $m skipped" >&2; continue ;; esac
    if [ -f "$B/$m/$m$SUF.o" ] && [ -f "$B/$m/${m}_exports$SUF.o" ]; then
        mo="$B/$m/$m$SUF.o"
        [ -n "$NATIVE" ] && [ -f "$B/native/$TARGET/$m$SUF.o" ] && mo="$B/native/$TARGET/$m$SUF.o" && echo "link: $m native" >&2
        [ -n "$X87" ] && [ -f "$B/${X87_OUT:-x87}/$TARGET/$m$SUF.o" ] && mo="$B/${X87_OUT:-x87}/$TARGET/$m$SUF.o" && echo "link: $m x87opt" >&2
        if [ "$TARGET" = vita ] && [ -n "$X87" ]; then  # runtime/hooks.def: guest functions replaced here, without translating again
            cat "$HERE/runtime/hooks.def" > "$OUT/hooks.def"
            if [ "${CALL_TIME:-0}" = 1 ]; then cat "$HERE/runtime/calltime.def" >> "$OUT/hooks.def"; fi
            sh "$HERE/tools/hook_guest.sh" "$m" "$mo" "$OUT/hooks.def" "$OUT/$m.hooked.o"
            if [ -f "$OUT/$m.hooked.o" ]; then mo="$OUT/$m.hooked.o"; fi
        fi
        objs="$objs $mo $B/$m/${m}_exports$SUF.o"
        [ -f "$B/$m/${m}_aliases.txt" ] && sed 's/^_\([^ ]*\) _\(.*\)$/-Wl,--defsym=\2=\1/' "$B/$m/${m}_aliases.txt" >> "$OUT/defsyms.txt"
    else
        echo "link: $m is not built for $TARGET ($B/$m/$m$SUF.o)" >&2
        exit 1
    fi
done
DEFSYMS="$(tr '\n' ' ' < "$OUT/defsyms.txt")"
if [ "$TARGET" = linux32 ] || [ "$TARGET" = linux64 ]; then
    M32=""; [ "$TARGET" = linux32 ] && M32="-m32"
    # shellcheck disable=SC2086
    clang $M32 -no-pie -g -o "$OUT/vtmb" $objs -Wl,--whole-archive "$B/runtime-$TARGET/libbl_runtime.a" -Wl,--no-whole-archive \
        $DEFSYMS -lEGL -lGLESv2 -lz -lpthread -lm $EXTRA_LDFLAGS
    echo "built: $OUT/vtmb"
else
    export PATH="$VITASDK/bin:$PATH"
    # vita-elf-create puts about 4 KB of its own after the read-only segment and fails when that ends just below a 64 KB
    # boundary: then link again with some room added.
    PAD=""
    link_vita() {
    # shellcheck disable=SC2086
    arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -Wl,-q -Wl,-z,nocopyreloc -o "$OUT/vtmb.elf" $objs $PAD \
        -Wl,--whole-archive "$RUNTIME/libbl_runtime.a" -lpthread -Wl,--no-whole-archive $DEFSYMS $GAMEOS_LIBS \
        -lvitaGL -lvitashark -lstdc++ -lSceShaccCgExt -ltaihen_stub -lSceShaccCg_stub -lmathneon -lz -lm \
        -lSceDisplay_stub -lSceGxm_stub -lSceCtrl_stub -lSceTouch_stub -lSceAudio_stub -lScePower_stub \
        -lSceAppMgr_stub -lSceAppUtil_stub "$DIALOG" -lSceSysmodule_stub -lSceKernelDmacMgr_stub \
        -lSceIofilemgr_stub -lSceRtc_stub -lScePerf_stub $EXTRA_LDFLAGS
    }
    link_vita
    gap() { arm-vita-eabi-readelf -lW "$OUT/vtmb.elf" | awk '$1=="LOAD"{print $3,$6}' | { read -r a n; read -r b _; echo $((b - a - n)); }; }
    if [ "$(gap)" -lt 8192 ]; then
        echo '.section .rodata.pad,"a",%progbits; .space 16384' | arm-vita-eabi-as -o "$OUT/pad.o" -
        PAD="$OUT/pad.o"; link_vita; echo "link: room added, gap now $(gap)"
    fi
    arm-vita-eabi-size "$OUT/vtmb.elf"
    vita-elf-create "$OUT/vtmb.elf" "$OUT/vtmb.velf" > "$OUT/elf-create.log"
    vita-make-fself -c -at 0x0E "$OUT/vtmb.velf" "$OUT/eboot.bin"
    if [ -n "$NO_VPK" ]; then ls -la "$OUT/eboot.bin"; exit 0; fi  # NO_VPK=1: only the eboot, for a console that has the bubbles
    # Two bubbles from one eboot: English (Unofficial_Patch) and Russian (Unofficial_Patch_RU,
    # chosen at start by the title id in plat_vita.c). They share ux0:vtmb.
    if [ "${ARCH_BENCH:-0}" = 1 ]; then
        vita-mksfoex -s TITLE_ID=VTMB00461 -d ATTRIBUTE2=12 "VTMB CPU46 Bench" "$OUT/param.sfo"
        vita-mksfoex -s TITLE_ID=VTMB00462 -d ATTRIBUTE2=12 "VTMB CPU46 Bench (RU)" "$OUT/param_ru.sfo"
    elif [ "${WARP_DEVICE:-0}" = 1 ]; then
        vita-mksfoex -s TITLE_ID=VTMB00471 -d ATTRIBUTE2=12 "VTMB Smooth 60" "$OUT/param.sfo"
        vita-mksfoex -s TITLE_ID=VTMB00472 -d ATTRIBUTE2=12 "VTMB Smooth 60 (RU)" "$OUT/param_ru.sfo"
    else
        vita-mksfoex -s TITLE_ID=VTMB00001 -d ATTRIBUTE2=12 "Vampire: Bloodlines" "$OUT/param.sfo"
        vita-mksfoex -s TITLE_ID=VTMB00002 -d ATTRIBUTE2=12 "Vampire: Bloodlines (RU)" "$OUT/param_ru.sfo"
    fi
    if [ "${GAMEOS:-0}" = 1 ] && [ "${GAMEOS_BUNDLE:-1}" = 1 ]; then
        python3 "$HERE/tools/pack_gameos.py" "$OUT"
    else
        vita-pack-vpk -s "$OUT/param.sfo" -b "$OUT/eboot.bin" "$OUT/vtmb.vpk"
        vita-pack-vpk -s "$OUT/param_ru.sfo" -b "$OUT/eboot.bin" "$OUT/vtmb_ru.vpk"
    fi
    ls -la "$OUT/eboot.bin" "$OUT/vtmb.vpk" "$OUT/vtmb_ru.vpk"
fi
