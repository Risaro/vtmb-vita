#!/bin/sh
# Usage: [X87_OUT=x87cpu35] [JOBS=2] sh tools/vita_benchmark/build.sh [unique-label]
# Rebuild only the native runtime, using pretranslated Vita modules from build/.
# Fail if link.sh would silently fall back to an older or generic guest object.
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
export TARGET=vita GAMEOS=1 X87=1 GAMEOS_BUNDLE=1 JOBS="${JOBS:-2}"
export X87_OUT="${X87_OUT:-x87cpu35}" VITASDK="${VITASDK:-$HOME/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
unset SKIP NATIVE NO_VPK EXTRA_LDFLAGS PYTHONOPTIMIZE
if [ "${PROFILE_ELF_ONLY:-0}" = 1 ]; then
    test -n "${PROFILE_A:-}${PROFILE_C:-}${TREE_PROFILE:-}${ENGINE_TRIAL:-}${CPU46_RUNTIME:-}"
    export NO_VPK=1
fi
commit=$(git rev-parse HEAD)
label=${1:-$(date -u +%Y%m%dT%H%M%SZ)-$(git rev-parse --short HEAD)}
for name in "$label" "$X87_OUT"; do
    case "$name" in ''|.|..|*[!A-Za-z0-9._-]*) echo "Invalid build name: $name" >&2; exit 2;; esac
done
mkdir -p build/bench
export OUT_DIR="$root/build/bench/$label"
mkdir "$OUT_DIR"
echo "Building $OUT_DIR (see build.log)" >&2
trap 'rc=$?; if [ "$rc" -ne 0 ]; then tail -n 25 "$OUT_DIR/build.log" >&2; fi' EXIT
(
    printf 'commit=%s\nX87_OUT=%s\nJOBS=%s\nVITASDK=%s\n' "$commit" "$X87_OUT" "$JOBS" "$VITASDK" > "$OUT_DIR/build.info"
    printf 'VITA_MACRO_ROOT=%s\n' "${VITA_MACRO_ROOT:-.}" >> "$OUT_DIR/build.info"
    git status --porcelain -- runtime third_party tools >> "$OUT_DIR/build.info"
    printf 'ENGINE_TRIAL=%s\nTREE_PROFILE=%s\n' "${ENGINE_TRIAL:-0}" "${TREE_PROFILE:-0}" >> "$OUT_DIR/build.info"
    printf 'WARP_DEVICE=%s\n' "${WARP_DEVICE:-0}" >> "$OUT_DIR/build.info"
    printf 'ARCH_BENCH=%s\n' "${ARCH_BENCH:-0}" >> "$OUT_DIR/build.info"
    arm-vita-eabi-gcc --version
    llc --version | head -n 3
    work=$OUT_DIR/source
    mkdir -p "$work/build" "$work/tools"
    if [ "${CPU46_RUNTIME:-0}" = 1 ]; then
        base=$(git rev-parse --verify '830ae91^{commit}')
        printf 'runtime=%s\n' "$base" >> "$OUT_DIR/build.info"
        git archive "$base" runtime third_party tools/build_runtime.sh > "$work/runtime.tar"
        tar -xf "$work/runtime.tar" -C "$work"
        rm "$work/runtime.tar"
    elif [ "${BASELINE:-0}" = 1 ]; then
        base=$(git rev-parse --verify '897d55f^{commit}')
        probe=$(git rev-parse --verify 'b9c5ebb^{commit}')
        printf 'runtime=%s\nprobe=%s\n' "$base" "$probe" >> "$OUT_DIR/build.info"
        git archive "$base" runtime third_party > "$work/runtime.tar"
        tar -xf "$work/runtime.tar" -C "$work"
        rm "$work/runtime.tar"
        for file in runtime/d3d9/d3d9_bench.h runtime/d3d9/d3d9_render_gxm.c; do
            git show "$probe:$file" > "$work/$file"
        done
    else
        cp -R runtime third_party "$work/"
    fi
    if [ -n "${PROFILE_A:-}" ]; then
        for file in runtime/d3d9/d3d9_draw_profile.h runtime/d3d9/d3d9_render_gxm.c; do
            git show "$PROFILE_A:$file" > "$work/$file"
        done
        printf 'PROFILE_A=%s\n' "$(git rev-parse "$PROFILE_A")" >> "$OUT_DIR/build.info"
    fi
    if [ -n "${PROFILE_C:-}" ]; then
        git show "$PROFILE_C:runtime/bl_studio.c" > "$work/runtime/bl_studio.c"
        printf 'PROFILE_C=%s\n' "$(git rev-parse "$PROFILE_C")" >> "$OUT_DIR/build.info"
    fi
    if [ ! -f "$work/tools/build_runtime.sh" ]; then
        cp tools/build_runtime.sh "$work/tools/"
    fi
    cp tools/link.sh tools/pack_gameos.py tools/hook_entries.py "$work/tools/"
    ln -s "$root/reference" "$work/reference"
    ln -s "$root/build/tools" "$work/build/tools"
    ln -s "$root/build/$X87_OUT" "$work/build/$X87_OUT"
    # Share the pinned, hash-checked installer cache with normal builds.
    mkdir -p build/gameos
    ln -s "$root/build/gameos" "$work/build/gameos"
    files=reference/Bloodlines-MacOS-Metal/modules/modules.txt
    modules=$(grep -v '^#' "$files")
    for m in $modules; do
        ln -s "$root/build/$m" "$work/build/$m"
        test -f "build/$m/$m.o" || { echo "Missing base module $m"; exit 1; }
        sha256sum "build/$X87_OUT/vita/$m.o" "build/$m/${m}_exports.o"
        aliases=build/$m/${m}_aliases.txt
        if test -f "$aliases"; then sha256sum "$aliases"; fi
    done > "$OUT_DIR/modules.sha256"
    (cd "$work" && find runtime third_party tools -type f -print0 | sort -z | xargs -0 sha256sum) > "$OUT_DIR/source.sha256"
    sh "$work/tools/build_runtime.sh"
    sh "$work/tools/link.sh"
    sha256sum -c "$OUT_DIR/modules.sha256"
    if [ -n "${NO_VPK:-}" ]; then
        cd "$OUT_DIR"
        sha256sum vtmb.elf vtmb.velf eboot.bin > artifacts.sha256
        exit 0
    fi
    release=$(python3 -c 'from tools.pack_gameos import installer; print(installer())')
    python3 tests/check_gameos_vpk.py "$OUT_DIR" "$release"
    cd "$OUT_DIR"
    sha256sum vtmb.elf vtmb.velf eboot.bin vtmb.vpk vtmb_ru.vpk > artifacts.sha256
) > "$OUT_DIR/build.log" 2>&1
echo "$OUT_DIR"
