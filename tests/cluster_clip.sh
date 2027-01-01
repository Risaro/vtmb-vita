#!/bin/sh
# Read local maps only, placing generated fixtures and objects under build/a02.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/a02
flags="-std=c11 -O2 -Wall -Werror -fno-strict-aliasing -ffp-contract=off -Itools/native"
"${CC:-cc}" $flags tests/cluster_clip.c -o build/a02/cluster
for m in sm_hub_1 sm_pier_1; do
    source="${MAPS:-game/Unofficial_Patch/maps}/$m.bsp"
    sha256sum "$source"
    python3 tools/native/cluster_clip.py "$source" >build/a02/"$m".prefixes
    build/a02/cluster <build/a02/"$m".prefixes
done
export PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
arm-vita-eabi-gcc $flags -mcpu=cortex-a9 -mfpu=neon -marm -mfloat-abi=hard -DBL_VITA \
    -c tests/cluster_clip.c -o build/a02/cluster.o
arm-vita-eabi-nm --size-sort --print-size build/a02/cluster.o
arm-vita-eabi-objdump -dr build/a02/cluster.o >build/a02/cluster.asm
