#!/bin/sh
# Usage: PYTHON=build/a02/env/bin/python sh tests/particle_fast.sh
# Requires the local CPU46 ELF, SR headers, VitaSDK and Unicorn 2.1.4.
set -eu
cd "$(dirname "$0")/.."
export PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
mkdir -p build/particle_test
support="${REFERENCE:-reference}/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support"
out=build/particle_test
arm-vita-eabi-gcc -std=gnu2x -O2 -Wall -Werror -fno-strict-aliasing \
    -mcpu=cortex-a9 -mfpu=neon -marm -mfloat-abi=hard -I"$support" -nostdlib \
    -Wl,-Ttext=0x800000,-e,bl_particle_fast,--defsym,nat_guest_return=0x82c3bec8 \
    runtime/bl_particle_fast.c -o "$out/particle.elf"
arm-vita-eabi-objcopy -j .text -O binary "$out/particle.elf" "$out/particle.bin"
"${PYTHON:-python3}" tests/particle_fast.py "${CPU46_ELF:-build/bench/cpu46/vtmb.elf}" "$out/particle.bin"
