#!/bin/sh
# Build the PoC as a PS Vita VPK (run tests/poc/run.sh first). Writes ux0:data/vtmb/poc.txt on the console.
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
SUP="$HERE/reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support"
B="$HERE/build/poc"
VITASDK="${VITASDK:-$HOME/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
cd "$B"
arm-vita-eabi-gcc -O2 -w -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm -I"$SUP" -Wl,-q \
    -o poc_vita.elf "$HERE/tests/poc/host.c" "$SUP"/llasm_float.c imports.o invoke.o "$HERE/build/testdll/testdll.o" -lm
vita-elf-create poc_vita.elf poc_vita.velf > /dev/null
vita-make-fself -s poc_vita.velf eboot.bin
vita-mksfoex -s TITLE_ID=VTMB00001 "VTMB recompiler PoC" param.sfo
vita-pack-vpk -s param.sfo -b eboot.bin vtmb_poc.vpk
ls -la "$B/vtmb_poc.vpk"
