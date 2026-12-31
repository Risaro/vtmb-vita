# vtmb-vita

Port of Vampire: The Masquerade – Bloodlines (Troika, 2004) to PS Vita by static
recompilation: the game's own 32-bit x86 Windows DLLs are translated to 32-bit ARMv7
(SRW → llasm → LLVM), and a native runtime replaces Win32 / D3D9 / DirectSound /
DirectInput with vitasdk + vitaGL.

No game code or data lives in this repo. You need your own copy of the game
(GOG version + Unofficial Patch, pinned by sha256 in
`reference/Bloodlines-MacOS-Metal/modules/hashes.txt`). Built objects contain the
game's code and must never be distributed.

## Credits

Based on [Bloodlines-MacOS-Metal](https://github.com/Alyx-ML/Bloodlines-MacOS-Metal) by Alyx-ML:
the recompilation pipeline and the Win32/D3D9 runtime this port builds on come from that project.
The PS Vita port (vitasdk/vitaGL/GXM backend, memory layout, input, packaging, Russian version)
is by Risaro.

## Layout

- `tools/build_tools.sh` — builds SRW (llasm output, with the reference patches) and
  llasm on Linux into `build/tools/`.
- `tools/recompile_module.sh <dll> <name>` — one module: x86 PE → `build/<name>/<name>.o`
  (ARMv7, cortex-a9, NEON, hard float, ARM mode, guest pointer == host pointer).
- `tests/poc/` — end-to-end proof of the pipeline on a test DLL.
- `docs/reference-digest.md` — what the macOS port does and what changes for Vita.
- `docs/PLAN.md` — stages, risks, next steps.
- `reference/` (not tracked) — `Bloodlines-MacOS-Metal` (with `third_party/SR`), `SR`, `resource`.

## Requirements (Linux host)

- vitasdk in `~/vitasdk` (`VITASDK` overrides)
- clang/LLVM with `opt`, `llc`, `llvm-split`, `ld.lld` (system, 22.x)
- LDC (D compiler) for llasm: `~/.local/opt/ldc2-*` (`LDC2` overrides)
- for the PoC: `i686-w64-mingw32-gcc`, `clang -m32`, zig (`~/.local/opt/zig-*`),
  `qemu-arm-static` (`~/.local/opt/qemu/usr/bin`)

## Run

For the optional PSP2-GameOS build, see [Vita installation and GameOS](docs/VITA_INSTALL.md).
The standard build has no GameOS SDK dependency.

```sh
git clone --recursive https://github.com/Alyx-ML/Bloodlines-MacOS-Metal reference/Bloodlines-MacOS-Metal
sh tools/build_tools.sh
sh tests/poc/run.sh     # x86 DLL -> ARM, run in qemu, compare with native x86: "POC PASS"
sh tests/poc/vita.sh    # same PoC as build/poc/vtmb_poc.vpk; on the console writes ux0:data/vtmb/poc.txt
```
