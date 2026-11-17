# Reference digest: Bloodlines-MacOS-Metal → PS Vita retarget

Source: `reference/Bloodlines-MacOS-Metal` (read-only). All paths below are relative to it
unless prefixed `SR/` (= `third_party/SR/`). `LOG:N` = `PORTING_LOG.md` line N.
Statements are from the reference files. Lines marked **→ Vita** are our conclusions
for the retarget, not claims made by the reference project.

Scope of the reference: 27 x86 PE32 DLLs of VTMB (GOG + Unofficial Patch 11.1), ~11.7 MB of
x86 code (LOG:8-10), statically translated SRW → llasm → LLVM IR → arm64 Mach-O objects,
linked into one executable together with a native runtime that implements the Win32,
D3D9, DirectSound, DirectInput imports (README.md:13-25). No emulator/JIT at run time.

---------------------------------------------------------------------------------------

## 1. Pipeline (exact commands and flags)

Host requirements (README.md:31-41): Apple silicon, macOS 26, Xcode, Homebrew LLVM
(`$LLVM`, default `/opt/homebrew/opt/llvm/bin`), `ldc2` (D compiler for llasm), python3
(+numpy/Pillow only for tex/prop tools). Top-level (README.md:43-53):

```sh
sh tools/build_tools.sh                        # SRW + llasm  -> build/tools/
sh tools/rebuild_all.sh "/path/to/Bloodlines"  # translate all DLLs (~15 min)
sh tools/build_runtime.sh                      # -> build/runtime/libbl_runtime.a
sh tools/link_boot.sh                          # -> build/tests/boot
CODEGEN_ONLY=1 sh tools/rebuild_all.sh ...     # redo only opt/llc (~1 min)
cd build/tests && BL_WINDOW=1 ./boot "/path/to/Bloodlines"
```
Every script sources `tools/build_lock.sh` (one build at a time on `build/`; uses BSD
`stat -f %m`, build_lock.sh:18).

### 1.0 Tool build — `tools/build_tools.sh`
1. Copy `SR/SRW` → `build/tools/srw-src`, add `tools/compat/malloc.h` (macOS has no
   `<malloc.h>`) (build_tools.sh:13-15).
2. Switch output mode: `sed -i '' 's/OUTPUT_TYPE  OUT_X86/OUTPUT_TYPE  OUT_LLASM/' SR_defs.h`
   (build_tools.sh:16-17; BSD sed syntax). SRW README: OUT_X86/OUT_LLASM/OUT_X64 selected
   in `SR_defs.h` (SR/SRW/README.md).
3. Apply three local SRW patches (build_tools.sh:18-23):
   - `tools/srw-macos.patch` — ordinal imports named `<dll>_ord<N>` (patch:32-44); code
     past VirtualSize inside raw data kept for code sections (patch:12-21); SRW continues
     after region errors 5-7 and reports all (patch:65-80); `cmp r32,[import]` (patch:91-103,
     300-314); new `cmovcc r32,r/m32` (patch:111-190); `cmpsd`/`rep cmpsd` via
     `bl_repe_cmpsd`/`bl_repne_cmpsd` (patch:191-248); flags forced by
     `instruction_flags.sci` are not fused with the jcc (patch:256-260); `fs:` prefix allowed
     (patch:272-277); disassembly stops at section end (patch:284-291, 346-371).
   - `tools/srw-layout.patch` — data inside code sections keeps original offsets (gaps filled
     with original bytes, no `dalign`) (patch:9-52).
   - `tools/srw-x87-store.patch` — FST/FSTP m32, FIST(P) m32/m16, FNSTSW/FNSTCW m16 copy the
     value to tmp1 before the scaled-index address calc clobbers tmp0 (patch:7-66).
4. `clang -O2 -w -DHAVE_STRING_H=1 -Iudis86-1.7.2 -Icompat` every `*.c` + udis86, `clang++
   -std=c++20 container_helpers.cpp`, link `SRW` (build_tools.sh:26-32).
5. `ldc2 -O2 SR/llasm/llasm.d --of=llasm` (build_tools.sh:35).

### 1.1 Per-module translation — `tools/rebuild_all.sh` → `tools/recompile_module.sh`
`rebuild_all.sh <game dir> [module...]`: for each name in `modules/modules.txt`, find
`<m>.dll` or `<m>.asi` under the game dir whose SHA-256 is pinned in `modules/hashes.txt`
(first listed hash wins), run `recompile_module.sh <dll> <name>`, log to
`build/logs/<m>.log`, stop on first failure (rebuild_all.sh:22-43; uses `shasum -a 256`).

`recompile_module.sh <dll> <name>` in `build/<name>/` (step → line):
1. Hash check against `modules/hashes.txt` (L20-25).
2. `cp <dll> <name>.pe`; `python3 tools/widen_sections.py <name>.pe` — widen each
   section's VirtualSize to SizeOfRawData (never past next section) (L31-32;
   widen_sections.py:1-34).
3. Copy hand-written `modules/<name>/*.sci` into the work dir (L33-35).
4. Append `loc_<ImageBase+EntryRVA>,<name>_DllEntry` to `global_aliases.manual.sci` (L37-41).
5. `python3 tools/crt_sigs.py scan <name>.pe .` — find statically linked MSVC CRT routines by
   masked SHA-256 (`crt/signatures.txt`: sqrt, log, memcpy, strnicmp, stricmp) and emit
   `external_procedures.sci` (`loc_X,bl_crt_*`) + `ignored_areas.sci` (L43-44;
   crt_sigs.py:1-16, 157-180). Uses `llvm-objdump` (crt_sigs.py:28).
6. SRW fixed-point loop, max 16 passes (L46-59):
   - `python3 tools/fix_region_flags.py build/tools/SRW <name>.pe <name>.llasm .`, which
     runs **`SRW <name>.pe <name>.llasm` with cwd = work dir** (fix_region_flags.py:987),
     parses errors and regenerates `instruction_flags.sci`, `instruction_replacements.sci`,
     `global_aliases.sci` (merging `*.manual.sci`) until SRW is clean
     (fix_region_flags.py:1-24). Fix kinds: flag pairs, llasm re-compares for fused
     cmp/jcc, `SPECIAL` instructions → runtime calls (`cpuid`, `rdtsc`, x87 `fldl2e fldl2t
     fldpi f2xm1 fscale frndint fxtract fprem fprem1 fpatan fxam ftst fincstp fdecstp
     fsincos`; `fclex/fnclex/fwait/wait/ffree` dropped) (L55-65), `jecxz`/`loop` (L60-62),
     80-bit `fld/fstp tbyte` and x87 env ops (L137-139), MMX → `bl_mmx` interpreter
     (L203-214), other SIMD → `bl_simd_trap` (LOG:200-202), CRT helpers returning ZF
     (L512-540).
   - `python3 tools/seed_code_pointers.py <name>.pe .` — data labels in executable sections
     that look like function starts become `fixup_interpret_as_code.sci` seeds; exit 10 =
     rerun SRW (seed_code_pointers.py:1-17, 70-85).
7. `python3 tools/append_section_tail.py <name>.pe .` — append section bytes SRW dropped
   after the import directory (with `dlabel`/`daddr` from relocs) (L61; script:1-10).
8. `python3 tools/gen_extern.py . <name>.llasm <name> <name>.pe` — rename symbols:
   export X → `<module>_<enc X>` (C entry `c_<module>_...`), import from recompiled module →
   exporter's symbol, import from system DLL → `imp_<enc X>`; writes `extern.llinc`,
   `<name>_exports.c` (module registration via `__attribute__((constructor))`), and
   `<name>_aliases.txt` (ld64 alias list) (L64; gen_extern.py:1-16, 116-144).
9. **llasm**: `build/tools/llasm -m64 -ptrofs -O -I . -I SR/SR/llasm-support -I runtime/llasm
   <name>.llasm -o <name>.ll` (L66-69).
10. `python3 tools/table_init_pointers.py <name>.ll` — turn llasm's one-block
    `@initialize_pointers(i64 %ptrofs)` (up to 236,660 stores, LOG:261-263) into table+loop
    (L76; script:1-23).
11. `sed 's/define private fastcc void @loc_/define internal .../'` keeps `loc_<VA>` symbols
    for crash traces (L77-80).
12. `llvm-split -j $NPROC -o <name>.part <name>.ll`, then per part (L81-93):
    `opt -O2 -mtriple=arm64-apple-macos26 --data-layout="$ARM64_DL" part -o part.bc`
    `llc -O2 -mtriple=arm64-apple-macos26 -filetype=obj part.bc -o part.o`
    with `ARM64_DL='e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-Fn32'`
    (L18). Optional `SR_INLINE=1`: `llvm-link --only-needed --internalize part
    build/runtime/sr_inline.bc` first (L82-91; off by default, LOG:579-598, 2160-2171).
13. `ld -r -arch arm64 -o <name>.o <name>.part*.o` (L94).
14. `clang -std=c2x -O2 -arch arm64 -mmacosx-version-min=26.0 -DPTROFS_64BIT=1
    -c <name>_exports.c` (L96-97).

SRW input files per module (modules/README.md:1-12; fix scripts): `external_procedures.sci`
(`loc_X,bl_native`), `ignored_areas.sci` (`loc_X,len`), `global_aliases[.manual].sci`
(`loc_X,name`), `instruction_replacements[.manual].sci` (`loc_X,len,;orig|llasm|...`),
`instruction_flags.sci`, `fixup_interpret_as_code.sci`. SRW output: `<name>.llasm` +
`seg*_*.llinc` / `seg*_data.llinc` (gen_extern.py:166; seed_code_pointers.py:62).

### 1.2 Runtime — `tools/build_runtime.sh`
1. `gen_imports.py runtime/imports.def imports.llasm imports_names.h` — one llasm thunk
   `imp_<enc name>` per import: loads N stack args, calls `<handler>_c`, `mov eax,tmp0`,
   `Call_Asm_Return <pops>` (stdcall pops N) or traps with the name if handler `-`
   (L19; gen_imports.py:31-60).
2. `gen_com.py runtime/d3d9/com.def com.llasm com_gen.c com_gen.h` — COM vtables built in
   guest heap; slot thunk `com_<I>_<M>` → `bl_<I>_<M>_c(this, ...)`, weak trapping defaults
   (L20; gen_com.py:1-11, 86-92).
3. Embed compass Python as C string (L21-29).
4. `clang -std=c2x -O2 -arch arm64 -mmacosx-version-min=26.0 -Wall -DPTROFS_64BIT=1` all
   `runtime/*.c`, `runtime/d3d9/*.c`; `-fobjc-arc` for `*.m` (L33-39).
5. Copy SR's `llasm_*.c` helpers, apply `tools/sr-x87-flags.patch` (`CLEAR_X87_FLAGS` →
   no-op), compile (L41-46).
6. `sr_inline_prep.py` + `clang -emit-llvm` → `sr_inline.bc` (L47-50).
7. Each `runtime/llasm/*.llasm` + generated: `llasm -m64 -ptrofs -O` → `opt -O2
   -mtriple=arm64-apple-macos26 --data-layout=$ARM64_DL` → `llc -O2` (L52-59).
8. `ar rcs libbl_runtime.a` (L61-63).

### 1.3 Link — `tools/link_boot.sh`
`clang -std=c2x -g -O2 -arch arm64 ... tests/boot.c <all module .o + _exports.o>
-Wl,-export_dynamic -Wl,-force_load,runtime/libbl_runtime.a -Wl,-alias_list,tests/aliases.txt
-framework Metal MetalFX QuartzCore AppKit CoreGraphics CoreText AudioToolbox
GameController ImageIO AVFoundation CoreMedia CoreVideo -lcompression -lz` (L43-45).
FSR4 symbols weak-undefined via `-Wl,-U,...` (L25-40).

### 1.4 Boot — `tests/boot.c`
`bl_vm_init()`; `bl_cpu_new(1 MiB)`; `bl_win32_init(gamedir, cmdline)`; `bl_loader_init()`;
`bl_load_module("launcher.dll")` (runs DllMains of deps first); `bl_module_export(...,
"LauncherMain")`; `bl_call_guest(cpu, LauncherMain, BL_CDECL, 0, 4, {hInst, 0, cmdline,
SW_SHOWNORMAL})` (boot.c:28-52). Default cmdline `-window`, plus `-game Unofficial_Patch` if
present; `-dev` deliberately omitted (boot.c:9-12, 33-35).

### 1.5 How upstream SR targets 32-bit ARM (the template for Vita)
- llasm without `-m64` emits `target datalayout = "e-p:32:32-f64:32:64-n32"`; with `-m64`
  `"e-p:64:64-f64:64:64-n32:64"` (SR/llasm/llasm.d:4993-4999). `-ptrofs` requires `-m64`
  (llasm.d:3736-3737, 3858).
- `@initialize_pointers(i64 %ptrofs)` is only emitted when `pointers_with_offset`
  (llasm.d:5319-5324); without it data pointers are plain link-time relocations.
- `llasm_cpu.h` without `PTROFS_64BIT`: `REG2PTR(x) = (void*)(uintptr_t)x` (identity)
  (SR/SR/llasm-support/llasm_cpu.h:74-81).
- Upstream armv7 hard-float (Pyra) build: `LLASMFLAGS='-inline-idiv'`,
  `LLVMFLAGS='-mtriple=thumbv7a-unknown-linux-eabi -mcpu=cortex-a15 -float-abi=hard'`,
  CC `-march=armv7ve+simd -mcpu=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=hard -mthumb`
  (SR/games/Albion/SR-Main/SConstruct:287-299); builder `llasm $SRC -O $LLASMFLAGS | opt -O3 |
  llc -O=3 -filetype=obj $LLVMFLAGS` (SR/games/Albion/SR-Main/llasm/SConscript:43).
- **→ Vita**: llasm 32-bit (no `-m64 -ptrofs`), opt/llc with an armv7 triple and
  `-mcpu=cortex-a9 -float-abi=hard` (+NEON/VFPv3), objects linked by vitasdk's
  `arm-vita-eabi` toolchain. Guest address == host address, so `bl_g2h/bl_h2g` become casts.

---------------------------------------------------------------------------------------

## 2. Game modules

From `modules/modules.txt:1-28` (27 recompiled) and `modules/hashes.txt:29-67`. Sizes from
LOG:8-10, roles from LOG and modules/README.md. "Native" = parts replaced by runtime code via
`external_procedures.sci`/`ignored_areas.sci`; the rest is translated.

| Module (PE) | Role | Status | Notes |
|---|---|---|---|
| zlib1.dll | zlib 1.2.1 | recompiled, 8 exports replaced | compress2/uncompress/inflate*/deflate* → host zlib (`bl_zlib.c`, `runtime/llasm/zlib.llasm`; modules/README.md:27-32; LOG:5626-5630). Pilot module, 82/82 checks (LOG:154-155) |
| tier0.dll | Source platform/dbg | recompiled | 22 flag pairs, 15 re-compares, rdtsc/cpuid (LOG:139) |
| vstdlib.dll | Source stdlib | recompiled | CRT `_CIsqrt`/`sqrt` replaced (modules/README.md:14-16); 35 fld tbyte + 102 fstp tbyte (LOG:140) |
| FileSystem_Stdio.dll | filesystem, VPK packs | recompiled, matcher replaced | wildcard matcher 0x10007C40 (584 B) → `bl_fs_FindMatch` sorted index (modules/README.md:18-25; LOG:5620-5625) |
| launcher.dll | `LauncherMain` entry | recompiled | called by tests/boot.c; Vampire.exe itself not used |
| engine.dll | Source engine (1.5 MB) | recompiled + hooks | console/subtitle pause fixes (modules/README.md:93-107); MMX sound mixer 0x201369f0 → `bl_mmx` (LOG:443); UP res whitelist in section slack (LOG:317-327) |
| MaterialSystem.dll | materials/textures | recompiled | uses zlib inflate for textures (bl_zlib.c header) |
| StudioRender.dll | model rendering (0.4 MB) | recompiled | |
| shaderapidx9.dll | only D3D9 user (COM) | recompiled, 1 routine replaced | texture memory estimate 0x2A026250 (481 B) → `bl_shaderapi_TextureMemory` returning 0x7F000000 (modules/README.md:109-114; LOG:1100-1150) |
| stdshader_dx6/dx7 | fixed-function shader DLLs | recompiled | FF paths (LOG:20-21) |
| stdshader_dx8/dx9 | SM1.x-2.0 shader DLLs | recompiled | bytecode → MSL at runtime |
| stdshader_dbg | debug shaders | recompiled | |
| vgui2.dll | VGUI | recompiled | |
| vguimatsurface.dll | VGUI surface | recompiled | Win32Font via GDI GetGlyphOutline (LOG:383-385) |
| vphysics.dll | Havok-based physics (0.8 MB) | recompiled | |
| vaudio_miles.dll | engine↔Miles audio | recompiled | stream vtable aliases (modules/README.md:234-237) |
| voice_miles.dll | voice codec glue | recompiled | |
| vampire_python21.dll | embedded Python 2.1 (0.45 MB) | recompiled | stdout via anonymous pipe (LOG:294-295) |
| Mss32.dll | Miles Sound System | recompiled | stdcall-decorated exports renamed (LOG:209-210); output through runtime dsound |
| mssmp3.asi | Miles MP3 provider | recompiled | loader maps `.asi` like `.dll` (LOG:442); 11 bad x87 stores fixed (LOG:487) |
| binkw32.dll | Bink 1 video | recompiled | draws intros through GDI StretchBlt/BitBlt from a DIB section (LOG:613-621, 888-930) |
| msvcrt.dll | the game's own MSVC CRT | recompiled | other modules import it; 4 memcpy/memmove jump tables hand-fixed (modules/msvcrt/instruction_replacements.manual.sci:1-4; LOG:375-378) |
| GameUI.dll | menus/options | recompiled + many hooks | RichText GetCursorLine → binary search; options reskin (modules/README.md:34-91) |
| client.dll (cl_dlls) | client game DLL (1.9 MB) | recompiled + hooks | Hor+ FOV, HUD/menu/dialog reskin, font set (modules/README.md:116-173) |
| vampire.dll (Vampire/dlls) | server game DLL (4.3 MB) | recompiled + hooks | vtmb-tweaks, Griffith/History/Protean fixes (modules/README.md:175-232) |

Not recompiled:
- `mssvoice.asi` — hash pinned (hashes.txt:58) but SRW fails ("output not found"); left out
  (LOG:442).
- `Vampire.exe` — replaced by `tests/boot.c`; `vampire.exe.12` has SecuROM sections (LOG:13-14).
- UP 12.0 `Loader.exe` + `Bin/loader/*.vtm` plugins — not run; the needed fixes were redone as
  instruction replacements against 11.1 DLLs (LOG:1087-1091, 2577-2680).
- System DLLs (kernel32, user32, gdi32, advapi32, winmm, ole32, oleaut32, shell32, shlwapi,
  wsock32/ws2_32, dbghelp "Loader.dll", d3d9, dinput8, dsound) — replaced by the runtime
  (`runtime/imports.def`).

Versions: 11.1 DLLs preferred, 12.0 DLLs accepted (hashes.txt:30-67). Decision: 12.0 content
(maps/python/vpk) on 11.1 DLLs, because 12.0 moved code fixes into Loader.exe
(LOG:1131-1156). Facts that matter for any target: all modules have `.reloc`, no TLS
directory, many share base 0x10000000 (LOG:11-12); modules loaded with LoadLibrary +
CreateInterface (LOG:15-18); ~600 distinct imports (LOG:25-26).

---------------------------------------------------------------------------------------

## 3. Runtime API surface to reimplement

Mechanics: `runtime/imports.def` lines `<dll>!<name> <nargs> <cdecl|stdcall> <handler|-> [ret]`
(imports.def:1-8). Totals counted from the file: ~449 entries; per DLL (entries / trapping):
kernel32 200/17, user32 89/1, winmm 45/1, gdi32 35/13, msvcrt 17/11, wsock32 16/0,
"loader" (dbghelp) 10/6, advapi32 9/1, oleaut32 8/8 (all ordinals), ole32 6/4, ws2_32 5/3,
dsound 3/0, shell32 3/3, shlwapi 1/0, d3d9 1/0, dinput8 1/0. LOG:214 at M3: 446 imports, 356
implemented. Handlers receive guest uint32 values. COM interfaces via `runtime/d3d9/com.def`.

Runtime file inventory (lines; `wc -l`):

| Group | File (lines) | Surface / how mac did it | → Vita |
|---|---|---|---|
| VM core | bl_vm.c (423), bl_vm.h (58) | 4 GiB guest window at `bl_ptrofs`, guest heap (size classes, never returned), CPU state + guest stacks, `bl_call_cdecl`, `bl_call_guest` (setjmp/longjmp) | rewrite (see §4) |
| loader | bl_loader.c (226), bl_win32.h (109) | module registry, LoadLibraryA/GetProcAddress/GetModuleHandleA/GetModuleFileNameA, fake "MZ" HMODULE, per-thread TIB for `fs:`, int3/in/out/NULL-page traps (bl_loader.c:18-222) | reuse |
| kernel32 | bl_kernel32.c (1597) | files (CreateFileA maps `C:\VTMB`, bl_win32.h:113-118), Find*, heaps (one shared guest heap behind all handles, :702-726), VirtualAlloc (:804), TLS 64 slots (:831-876), time/QPC (1 GHz, :1102-1115), locale/cp1252, env, GlobalMemoryStatus (reports 1 GiB phys, :1506-1513), console stubs | reuse; replace Darwin bits |
| kernel32 W | bl_kernel32w.c (183) | wide entry points narrow to ANSI | reuse |
| threads/sync | bl_thread.c (572) | CreateThread → pthread (8 MiB host stack, guest stack ≥1 MiB), CRITICAL_SECTION → recursive pthread mutex table (MAX_CS 8192), events, mutexes, semaphores, Interlocked*, Sleep, WaitFor*, ExitThread via longjmp (:20-52, 480-554) | reuse on vitasdk pthreads |
| SEH | bl_seh.c (132) | RaiseException walks fs:[0] chain; RtlUnwind; only software exceptions (C++ throw); guest faults abort (:1-9, 78-131) | reuse |
| CRT natives | bl_crt.c (85), bl_msvcrt.c (107), bl_format.c (244), llasm/crt.llasm | sqrt/log/memcpy/str(n)icmp natives; msvcrt malloc/free/_errno/_initterm; MSVC printf with guest va_list | reuse (drop dladdr backtrace) |
| x86 helpers | bl_special.c (397), llasm/bl_special.llinc | cpuid (P4, FPU/TSC/CX8/CMOV, no MMX/SSE, :13-30), rdtsc, x87 transcendental/80-bit/env ops, MMX interpreter, `bl_simd_trap` | reuse |
| codepage | bl_codepage.c (23) | cp1252 ↔ UTF-16 | reuse |
| registry (advapi32) | bl_registry.c (361) | in-memory, persisted to `<data dir>/registry.txt` (:1-5; LOG:752-760) | reuse |
| user32 | bl_window.c (704), bl_user32.c (60), bl_misc.c (229) | window classes/procs, message queue (1024), focus/capture/cursor bookkeeping; messages fed by bl_cocoa.m (bl_window.c:1-5; LOG:419-425) | reuse; feed from SceCtrl/touch |
| gdi32 | bl_gdi.c (608) | memory DCs, CreateFontA, 32-bit DIB sections, metrics, ABC widths, GetGlyphOutline GGO_GRAY8 on **Core Text**, ExtTextOut; Marlett glyphs drawn as shapes (bl_gdi.c:1-5; LOG:1184-1189); StretchBlt/BitBlt DIB→window used by Bink (LOG:613-621) | rewrite text backend (e.g. FreeType); keep DC logic |
| winmm | bl_misc.c | timeGetTime/timeBegin/EndPeriod, waveOut*/midiOut*/mixer*/aux*/joy* mostly "no device" (bl_misc.c:1-3; LOG:218) | reuse |
| ole32/oleaut32/shell32/shlwapi | bl_misc.c, imports.def | CoInitialize/OleInitialize ok; CoCreateInstance, oleaut32 ordinals, shell32 trap | reuse |
| ws2_32/wsock32 | bl_misc.c, imports.def:440-461 | WSAStartup reports no network; socket calls fail (LOG:221) | reuse |
| dbghelp ("loader") | imports.def | SymInitialize etc. stubs; StackWalk64 traps | reuse |
| display | bl_display.c (84) | desktop size + mode list from CoreGraphics | rewrite: fixed 960x544 (+ maybe 4:3 modes) |
| D3D9 COM | d3d9/d3d9_adapter.c (223), d3d9_device.c (663), d3d9_objects.c (236), d3d9_resources.c (541), d3d9_state.c (79), com.def (308) | IDirect3D9 (one adapter, SM2.0 Radeon-9800-like caps, formats incl. DXT1/3/5, G16R16, R16F; depth formats not texturable, d3d9_adapter.c:1-2, 92-110), Device9 state store, SwapChain, textures/surfaces/VB/IB/decls/shaders/queries/stateblocks **in guest memory**, Lock returns guest pointers (d3d9_resources.c:1-3) | reuse COM/state layer |
| shader translator | d3d9/d3d9_shader.c (1962), d3d9_shader.h (221) | D3D9 bytecode vs_1_1–vs_2_x, ps_1_1–ps_2_x → MSL; fixed-function VS/PS generated from FVF/decl and texture stage states (LOG:299-301, 458-469); vertex consts `[[buffer(20)]] c[256]`, pixel `c[224]` (d3d9_shader.h:1-8) | reuse parser/IR; new GLSL/CG backend for vitaGL |
| renderer | d3d9/metal_render.m (12413) + mtl4.m (409) | everything Metal: pipelines/caches, DXT upload, MSAA, present, all effects | rewrite on vitaGL (small core only) |
| DirectInput 8 | d3d9/dinput8.c (287), bl_input.h (13) | keyboard + mouse, immediate + buffered (GetDeviceState/GetDeviceData, :155-283) | reuse; feed from SceCtrl |
| DirectSound | d3d9/dsound.c (491) | registered as module `dsound.dll` (engine + Miles LoadLibrary it); all buffers software in guest memory; one mixer, linear resample, volume/pan → 44.1 kHz float stereo → AudioUnit (dsound.c:1-12, :38, :160-171); DirectSoundCaptureCreate fails | reuse mixer; output via sceAudioOut |
| window/input (mac) | bl_cocoa.m (653), bl_cocoa.h (33), bl_gamecontroller.m (182) | NSWindow+CAMetalLayer, AppKit event pump (also pumped from QPC/GetTickCount, LOG:562), GCController pad mapped to default binds | rewrite |
| diagnostics | bl_crash.c (123), bl_hitch.c (128) | Darwin signal/ucontext crash reporter, Mach thread sampling | rewrite/drop |
| game-code natives | bl_client.c (275), bl_vampire.c (372), bl_console.c (189), bl_subtitle.c (417), bl_filesystem.c (210), bl_shaderapi.c (17), bl_vgui.c (517), bl_zlib.c (225) + `runtime/llasm/*.llasm` entry thunks | replacements referenced from modules/*/*.sci | reuse (portable C) |
| UI reskin (optional) | bl_gothic.c (230), bl_menu.c (252), bl_options.c (1453), bl_dialog.c (360), bl_hud.c (296), bl_compass.c (544) + compass*.py | gothic menus/HUD/dialog/compass; need Cinzel/Cormorant fonts, renderer hooks (`bl_metal_hud_image`) | optional; if dropped, remove their hooks from modules/client, modules/GameUI .sci |
| Mac-only enhancements | bl_bsp.c (624), bl_props.c (591), d3d9/{gi_probes.m 926, lm_bake.m 1068, tex_detail.m 767, tex_hires.m 296, map_levels.m 186, movie_hires.m 191, char_remodel.c 337, prop_remodel.c 431, prop_smooth.c 257} | AO/SSR/GI/rebake/upscaled textures etc. | drop |

Bink / Miles / Python are **not** reimplemented: they are recompiled game modules
(binkw32, Mss32, mssmp3, vaudio_miles, voice_miles, vampire_python21). Their system-side needs
are GDI blits (Bink), DirectSound (Miles, engine) and pipes/msvcrt (Python).

---------------------------------------------------------------------------------------

## 4. arm64 / macOS / 64-bit assumptions to change for 32-bit ARMv7 Vita

### 4.1 Address model (biggest change, mostly simplifications)
1. Guest window + offset: `uint64_t bl_ptrofs`, `bl_g2h = guest + bl_ptrofs`,
   `bl_h2g = host - bl_ptrofs` (runtime/bl_vm.h:3-5, 14, 20-21). **→ Vita:** ptrofs = 0;
   g2h/h2g are identity casts (as SR's non-PTROFS `REG2PTR`, llasm_cpu.h:80-81).
2. `-DPTROFS_64BIT=1` everywhere: tools/build_runtime.sh:33, recompile_module.sh:96-97,
   runtime_unit.sh:11, and hard `#define PTROFS_64BIT 1` in runtime/bl_vm.c:14. `_cpu` then
   carries `_pointer_offset` (llasm_cpu.h:33-37). **→ Vita:** remove all.
3. llasm `-m64 -ptrofs`: recompile_module.sh:67, build_runtime.sh:56. With ptrofs every guest
   access does `add i64 addr, ptrofs` (llasm.d:1381-1387, 1419-1425). **→ Vita:** drop both
   (32-bit datalayout `e-p:32:32-f64:32:64-n32`, llasm.d:4998); memory ops get cheaper.
4. Window setup from the Mach-O image: `_dyld_get_image_header`, `LC_SEGMENT_64`,
   `ptrofs = (lo - 16 MiB) & ~0xFFFF`, image must fit within 2 GiB of window
   (bl_vm.c:47-74). Heap = every free ≥64 MiB range in the 4 GiB window via hinted `mmap`
   (bl_vm.c:76-101; 1.6 GB in 4-7 ranges, LOG:365-366); earlier blocked by dyld shared cache
   at 0x180000000 (LOG:95-96). **→ Vita:** replace with one or a few
   `sceKernelAllocMemBlock` blocks (or newlib malloc) sized for the budget; `LOW_GUARD`
   (bl_vm.c:21) is moot because SRW already routes absolute accesses below 0x10000 to
   `X86_Read/WriteMemProcedure` (bl_loader.c:209-222).
5. `ptr_initialize_pointers(bl_ptrofs)` at init (bl_vm.c:28, 104) and
   `tools/table_init_pointers.py` (hard-codes `i64 %ptrofs`, `align 8` ptr loads,
   table_init_pointers.py:21, 61-70). **→ Vita:** not emitted without `-ptrofs`
   (llasm.d:5319-5324); script exits 0 when the function is absent (table_init_pointers.py:29-32).
   Instead ~150k–236k absolute data relocations are resolved by the linker / velf (§8).
6. The `_cpu` must be at a guest-addressable address because `x87_fstp_double` returns `&ST0`
   as a 32-bit value (bl_vm.c:293-296; LOG:309-312). **→ Vita:** automatically true.
7. `bl_guest_heap_has` / plausibility checks (bl_vm.c:218-227; LOG:2920-2923) keep working.
8. Natives must never read game globals at original DLL VAs: data is not at the DLL's
   addresses; use procs returning the label address (`client_HudPlayer` etc.,
   modules/client/instruction_replacements.manual.sci:18; LOG:4457-4471). Same on Vita.

### 4.2 Codegen / ABI
9. Triple + datalayout: `-mtriple=arm64-apple-macos26`, `ARM64_DL='e-m:o-...-n32:64-S128-Fn32'`
   (recompile_module.sh:18, 92-93; build_runtime.sh:13, 57-58). **→ Vita:** armv7 triple
   (upstream pyra used `thumbv7a-unknown-linux-eabi -mcpu=cortex-a15 -float-abi=hard`,
   SConstruct:296), cortex-a9, and an ARM EABI datalayout passed to `opt --data-layout`.
10. llasm's 32-bit datalayout says `f64:32:64` (llasm.d:4998) while ARM AAPCS aligns double to
    8. `%_cpu = { 12 x i32, [8 x double], i64 }` (llasm.d:5001) is 8-aligned anyway (48-byte
    prefix), but C side `_cpu` adds `int64_t _st_result; void *stack_bottom, *stack_top`
    (llasm_cpu.h:29-40) whose offsets/sizes change on 32-bit. **→ Vita:** override the
    datalayout like mac does, `_Static_assert` C vs IR offsets (the mac port hit an 8-byte
    struct misalignment once, LOG:4411-4436).
11. `sr_inline_prep.py` exists because clang passes a 4-byte union as i64 on arm64
    (sr_inline_prep.py:1-6). AAPCS32 passes it in a core register as i32; re-check if
    SR_INLINE is ever used (off by default; measured no gain, LOG:2160-2171).
12. `ld -r -arch arm64` (recompile_module.sh:94), `clang -arch arm64 -mmacosx-version-min=26.0`
    (recompile_module.sh:96, build_runtime.sh:33, link_boot.sh:33,43, build_tests.sh:17,49).
    **→ Vita:** `arm-vita-eabi-ld -r`, vitasdk gcc/clang flags.
13. Link-time aliases: gen_extern.py writes ld64 `-alias_list` lines with Mach-O leading
    underscores (gen_extern.py:141-144; link_boot.sh:44). **→ Vita:** emit GNU ld
    `--defsym=a=b` or assembler `.set`, no underscore prefix.
14. `-Wl,-export_dynamic -Wl,-force_load` (link_boot.sh:44) → `--whole-archive`.
    `-Wl,-U,_fsr4mtl_*` weak undefined (link_boot.sh:29) → drop FSR4.
15. Module registration by `__attribute__((constructor))` (gen_extern.py:138) and llasm's own
    `@llvm.global_ctors` (llasm.d:5312-5317) — verify init_array runs in Vita ELF startup.
16. Thumb vs ARM (our inference, not in reference): guest code holds host code addresses
    (vtables, `bl_h2g((const void*)com_X)`, gen_com.py:91; `daddr` of procs). Thumb function
    pointers have bit 0 set; any guest code that masks/aligns code pointers or compares them
    to section bounds could break. Consider `-marm` for translated modules or verify.

### 4.3 Stack, threads, TLS, SEH
17. Guest stacks live in the guest heap with a 64 KiB `mprotect(PROT_NONE)` guard
    (bl_vm.c:283-313; LOG:313-316). Main guest stack 1 MiB (boot.c:30), thread stacks ≥1 MiB
    reserve (bl_thread.c:529-533). **→ Vita:** no `mprotect` on heap memory; allocate stacks
    as separate memblocks or drop guards; budget N threads × 1 MiB.
18. Host thread stack 8 MiB per guest thread (bl_thread.c:502). **→ Vita:** far too large;
    host stack need is small because translated code is tail calls only (bl_vm.c:368-371);
    measure depth of nested `bl_call_guest` (max 256 invocations, bl_vm.c:342).
19. `_Thread_local` used for last error (bl_kernel32.c:38), TLS slot values
    (bl_kernel32.c:837), TIB (bl_loader.c:145), thread CPU (bl_vm.c:281), invocation stack
    with `jmp_buf` (bl_vm.c:347-348), MMX regs (bl_special.c:301), thread id/current
    (bl_thread.c:458, 478), crash alt stack (bl_crash.c:93). **→ Vita:** verify vitasdk TLS
    support; otherwise move into a per-thread struct reachable from `_cpu`.
20. `fs:` segment = per-thread TIB in guest heap (0x00 SEH head = -1, 0x04/0x08 stack,
    0x18 self, 0x30 PEB) via `X86_ReadFsDword/WriteFsDword` (bl_loader.c:143-184) — portable.
21. SEH: `bl_call_guest` uses `_setjmp/_longjmp` to let an outer invocation take over when a
    C++ catch continues past a nested host→guest call (bl_vm.c:341-383; bl_seh.c:1-9;
    LOG:222-227). Portable; leaks a few host frames per throw in throw loops (LOG:239-241).
22. Guest faults are fatal (bl_seh.c:8-9); crash reporter uses Darwin `ucontext`
    `uc_mcontext->__ss.__pc/__lr` + sigaltstack (bl_crash.c:40-50, 92-118). **→ Vita:**
    rewrite with Vita exception handler / coredump, or drop.

### 4.4 x87 / FPU
23. x87 stack is `double _st[8]` in `_cpu` (llasm_cpu.h:31-32): 80-bit loads/stores are
    rounded to double (LOG:117, 162-163); control word init 0x037F (bl_vm.c:308). Every x87
    op is an out-of-line helper call (`llasm_float.c`) — 15% of game-thread time in steady
    play, ~25% in a busy scene, ~40% in level start (LOG:2157-2159, 5606, 2144-2146).
    **→ Vita:** same helpers compile for VFPv3 double; expect a larger share on Cortex-A9.
24. Required fixes regardless of target: `sr-x87-flags.patch` (C0-C3 preserved across
    fst/fxch/...; LOG:521-551) and `srw-x87-store.patch` (LOG:471-519).
25. cpuid hides MMX/SSE so the game takes x87 paths (bl_special.c:13-30); MMX that is used
    without a cpuid check (engine mixer) is interpreted by `bl_mmx` (LOG:443). Keep.
26. (Our inference) Cortex-A9 NEON is flush-to-zero; keep x87 helpers on VFP (non-RunFast)
    or results with denormals (the mac port saw 1e-42 values as a symptom, LOG:473) may
    differ. Verify FPSCR settings.

### 4.5 Memory layout assumptions in data
27. `GlobalMemoryStatus` reports 1 GiB physical / 2 GiB virtual (bl_kernel32.c:1506-1513);
    `bl_shaderapi_TextureMemory` reports 0x7F000000 texture memory (modules/README.md:109-114).
    **→ Vita:** report Vita-realistic values so the engine/material system picks smaller
    budgets (needs testing).
28. Unaligned access: SRW annotates loads with alignment 1/2/4 (srw-macos.patch:175);
    `initialize_pointers` stores use `align 1` (table_init_pointers.py:73). x86 code relies on
    unaligned access; upstream armv7 builds define `ALLOW_UNALIGNED_MEMORY_ACCESS=1`
    (SConstruct:299). **→ Vita:** ensure LLVM never emits LDRD/LDM/VLDR on unaligned guest
    addresses (llc respects `align 1`), check Vita SCTLR.A.

### 4.6 macOS-only APIs in otherwise portable files
29. `bl_kernel32.c`: `#include <copyfile.h>` (:3, saves copied with copyfile, LOG:668-669),
    `clock_gettime_nsec_np(CLOCK_UPTIME_RAW)` + `bl_cocoa_pump_if_idle()` in QPC
    (:1102-1108). **→ Vita:** `sceKernelGetProcessTimeWide`, own copy routine.
30. `os_unfair_lock` / `dispatch_*` / GCD: bl_gamecontroller.m:36-81, d3d9/tex_hires.m:76-291,
    d3d9/tex_detail.m:138-532, early shader compiles on GCD (LOG:952-964). Mach
    `thread_get_state ARM_THREAD_STATE64` in bl_hitch.c:35-40, 115-117. `dladdr` in
    bl_msvcrt.c:63, 105. CoreGraphics in bl_display.c, Core Text in bl_gdi.c.
31. Saves/config redirected to `~/Library/Application Support/...` (`BL_DATA_DIR`,
    README.md:73-75; LOG:661-669); `nul` → `/dev/null` (LOG:664). **→ Vita:** `ux0:data/...`.
32. Host build scripts are BSD/macOS-flavoured: `sed -i ''` (build_tools.sh:16), `shasum -a 256`
    (rebuild_all.sh:27; recompile_module.sh:21), `stat -f %m` (build_lock.sh:18),
    `getconf _NPROCESSORS_ONLN`, `xcrun --show-sdk-path` (build_runtime.sh:50), LLVM path
    `/opt/homebrew/opt/llvm/bin` (recompile_module.sh:13; crt_sigs.py:28;
    seed_code_pointers.py:25; fix_region_flags.py:33). **→ Vita host (Linux):** GNU
    equivalents; set `LLVM=`.

---------------------------------------------------------------------------------------

## 5. Hard problems and their solutions (PORTING_LOG)

Translation / tooling
- **Flags live across region starts** (MSVC reuses flags after jumps): automatic
  instruction_flags pairs or llasm re-compares; tier0 22+15, MaterialSystem 14+466
  (LOG:56-59, 137-141, 275-276; fix_region_flags.py:1-24).
- **Function pointers emitted as data** (vtables, `zcalloc`): seed as code and rerun SRW
  until stable (LOG:60-62).
- **SRW stopped at first error / 5,000-iteration limit**: patch to report all; one fix per
  error per run; build times engine 2m40, client 87 s, vampire 7 min (LOG:247-273).
- **llc minutes on initialize_pointers** (236,660 stores in one block): table+loop
  (LOG:261-263). Not applicable without ptrofs.
- **Name clashes** (every Source DLL exports CreateInterface, MSVC mangled names): injective
  encoding + module prefixes (LOG:91-94, 105-111).
- **Import by ordinal unsupported in SRW**: `<dll>_ord<N>` names (srw-macos.patch:32-44).
- **Data past import directory / section slack** (UP engine resolution whitelist at
  0x20195dd0 → screen 2x177): `widen_sections.py` + `append_section_tail.py` (LOG:317-327).
- **Code-section data packed by SRW** broke label-relative tables (msvcrt memmove negative
  indices): `srw-layout.patch` (LOG:369-374); four msvcrt jump tables fixed by hand
  (LOG:375-378).
- **CRT routines returning ZF across calls** (`_CIacos` crash): fixer reads operand via esp
  (LOG:379-382); CRT signature replacement (crt_sigs.py).
- **x87 store with scaled index wrote the index** (black NPCs, 95 stores): srw-x87-store.patch
  (LOG:471-519).
- **x87 C0-C3 cleared by fst** (lightmaps all 255, game logic changed): sr-x87-flags.patch
  (LOG:521-551).
- **Unsupported instructions** (cpuid, rdtsc, tbyte x87, transcendental x87, bt* mem,
  jecxz/loop, cmov, rep cmpsd, MMX): runtime helpers (LOG:115-124, 187-202, 443).
- **Replaced `call` loses its return label; jump targets reached only from replaced jumps
  are dropped**: continue at `<site>_after`, name targets in global_aliases (LOG:2604).
- **UP 12.0 byte patches**: data built into objects → full re-translation of changed modules
  (LOG:1065-1081).

Runtime / VM
- **CPU state outside guest window** (ASLR, truncated &ST0): allocate in guest heap (LOG:309-312).
- **Silent guest stack overflow** into executable data (64 MB): guard page (LOG:313-316).
- **Guest heap exhaustion**: multi-range heap, quarter-step size classes (LOG:365-368); UP 12.0
  texture memory probe created ~10,000 256x256 textures until failure → routine replaced
  (LOG:1100-1111).
- **SEH/C++ exceptions** across host↔guest nesting: setjmp/longjmp hand-back (LOG:222-227).
- **Natives clobbering/assuming registers** (bus error in options): read ecx etc. before
  calling into game (LOG:2779-2781); natives return decisions on the guest stack so registers
  stay intact (LOG:2646).
- **Natives reading globals at original VA** (HUD crash): label-address procs (LOG:4457-4471).
- **Intermittent startup hang** (all threads waiting, main in WaitForSingleObject):
  unresolved; `BL_WAIT_TRACE` added (LOG:999-1001, 1164-1167, 1193-1197).
- **"Not Responding"** during loads: pump events from QPC/GetTickCount/timeGetTime
  (LOG:560-562).

Game behaviour / renderer (target-independent findings)
- **Textures rewritten with LockRect between draws in one frame** (menu particle flicker):
  give the rewritten texture a new GPU object, reuse spares >3 frames old; same for static
  VBs, after 8 rewrites treat as dynamic (LOG:1202-1218, 3952-3954).
- **ps_1_x co-issue temporaries redefined**: number across the shader; 4520 distinct shaders
  × 5 variants = 22600 compile clean (LOG:449-456).
- **Shader length**: walk instructions, don't search end token (LOG:3960-3962).
- **Fixed-function draws**: generate VS/PS from FVF/declaration and stage states (LOG:458-469).
- **Widescreen**: game projection always 4:3; vert- fix by scaling y, later Hor+ hook in client
  (LOG:769-779; modules/README.md:123-127).
- **Bink intros through GDI** (no DirectDraw): StretchBlt/BitBlt from 32-bit DIB to window
  presents pixels; clear on geometry change (LOG:613-621, 886-911).
- **vgui RichText O(n²)** with `-dev`: binary-search replacement (LOG:827-848).
- **Missing Marlett font**: draw glyphs as shapes (LOG:1184-1189).
- **Node graph rebuilt every load** when `.bsp` newer than `.ain` (copy lost mtimes): preserve
  mtimes when installing data (LOG:1176-1181).
- **Python "SystemError ... without exception set"** at map load is original behaviour
  (LOG:431).
- **Slow file searches** (86,000 FindFirst/Next calls, 188 M steps): sorted index
  (LOG:5620-5625). **Translated zlib slow**: native zlib (LOG:5626-5631).
- **Struct layout mismatch C vs shader** (8 bytes, NaN frames): `_Static_assert` (LOG:4411-4436).
- **Cache keyed by object address reused after free**: key by serial (LOG:2686).

---------------------------------------------------------------------------------------

## 6. Measured numbers (all on Apple M-series; mostly M4 Pro)

Memory
- Guest heap reserved: 1.6 GB in 4-7 ranges; **map load uses ~700-850 MiB** of guest heap
  (LOG:365-368).
- Process max RSS on sm_hub_1, 1500 frames: 714 MB (warm, early compile off) to 761 MB (cold,
  early on); early shader compile costs ~34 MB (LOG:967-976). Includes Metal objects.
- Texture/resource data is stored in guest memory (Lock returns guest pointers) and also
  uploaded to the GPU (d3d9_resources.c:1-3) → double residency.
- Game creates 1431 shaders while loading (LOG:956); 898 shaders up to the main menu
  (LOG:299-301, 3962); 4520 distinct combos in shaders/*.vcs (LOG:452).
- Shadow atlas 1024x1024 RT, 256/128 squares, ≤7 lights per character (LOG:2218-2229).
- Engine audio: one primary buffer (44.1 kHz 16-bit stereo) + one 64 KB streaming secondary
  (LOG:441).
- (Mac enhancements, irrelevant to Vita: PBR maps 1.5 GB uncompressed / 0.45 GB BC7,
  LOG:4726-4731.)

CPU / frame time
- Game self-caps ~63 fps by spinning (`fps_max`); physics/scripts expect 60 (LOG:796, 2153).
- Uncapped, effects off, sm_hub_1: game thread **5.4-6.1 ms/frame**; split: translated code
  68%, x87 helpers 15%, renderer ~8% (LOG:2153-2171).
- Busy gameplay: 16-50 ms/frame scene+AI logic, CPU-bound at 100% of one core (LOG:577).
- sm_beachhouse_1 in rain: 17-37 ms/frame, 250-340 draws; translated code ~½ (x87 helpers ~¼:
  fld_float 8%, fstp 4%, fmul 3%, faddp 2%); renderer DrawIndexedPrimitive ~19% ≈ 16 µs/draw;
  present 3% (LOG:5603-5611).
- Headless sp_theatre frames 500-1500 uncapped: 230-232 fps (helpers as calls) vs 217-218 fps
  (inlined) (LOG:589-596). Window: 120 fps uncapped at 61% of a core, 60 fps at 43%
  (LOG:570-575).
- First seconds of a level: 30-90 ms frames, ~40% in x87 helpers (LOG:2144-2146).
- Draw counts: sp_theatre street 124/frame, sm_hub_1 dialogue 77 (LOG:681-682); sm_hub_2 walk
  304 on a turn (LOG:4721).
- Turn hitches 36-106 ms on first sight of props/textures (LOG:4718-4721, 4788).
- GPU base (game passes only, 1080p): ~1.75-4.1 ms (LOG:1256, 2138).

Loading
- Startup before movies 10.4 s → 1.0 s after native FS matcher + CRT sigs; slowest load frame
  6.3 → 1.0 s; loading screen → playing ~12 → ~6 s (LOG:2119-2123).
- Program start → first world frame: 7.7 s sm_hub_2, 11.8 s sm_hub_1 (LOG:4732).
- Menu Load Game → first world frame 5.8 → 4.6 s (native zlib + FS index); loading screen is
  ~210 frames × ~19 ms of game work; QPC called millions of times (~6%) (LOG:5615-5635).
- Cold shader compile hitch: 755 ms for 24 shaders (sp_theatre), 789 ms (sm_hub_1); warm ~2 ms
  (LOG:941-948).

Build (host)
- Full translation ~15-17 min; vampire 524-537 s, engine 147-182 s, client 100-108 s, most
  <30 s; codegen-only 70 s for all 27 (LOG:402-404, 509-517, 587, 1097-1098). The four big
  modules were built one at a time "to stay within memory" (LOG:182-184).

---------------------------------------------------------------------------------------

## 7. Reusable as-is vs must be rewritten (→ Vita)

Reusable as-is (host-side, target-independent)
- `third_party/SR` SRW + llasm sources and all three SRW patches (`srw-macos.patch` is
  misnamed: its content is translator fixes, not macOS-specific), `sr-x87-flags.patch`.
- `tools/`: widen_sections.py, crt_sigs.py + `crt/signatures.txt`, fix_region_flags.py,
  seed_code_pointers.py, append_section_tail.py, gen_imports.py, gen_com.py, rebuild_all.sh
  logic, `modules/hashes.txt`, `modules/modules.txt`.
- `modules/*/*.sci` — address-based, independent of host arch. Keep zlib1, FileSystem_Stdio,
  GameUI GetCursorLine, shaderapidx9, msvcrt, vstdlib entries at minimum.
- `runtime/imports.def`, `runtime/d3d9/com.def`, `runtime/llasm/*.llasm|*.llinc`.

Reusable with small edits
- gen_extern.py (alias file format for GNU ld; L141-144), recompile_module.sh /
  build_runtime.sh / link_boot.sh (flags, triples, `-m64 -ptrofs` removal, linker).
- Portable C runtime: bl_loader.c, bl_seh.c, bl_thread.c (pthread; stack sizes), bl_kernel32.c
  (copyfile, clock), bl_kernel32w.c, bl_format.c, bl_codepage.c, bl_registry.c, bl_crt.c,
  bl_msvcrt.c (drop dladdr), bl_special.c, bl_zlib.c, bl_filesystem.c, bl_window.c,
  bl_user32.c, bl_misc.c, bl_vgui.c, bl_client.c, bl_vampire.c, bl_console.c, bl_subtitle.c,
  bl_shaderapi.c (change returned texture budget), d3d9_adapter.c (modes/caps), d3d9_device.c,
  d3d9_objects.c (drop dlfcn), d3d9_resources.c, d3d9_state.c, dinput8.c, dsound.c (mixer;
  replace AudioUnit), d3d9_shader.c front end (bytecode parsing, FF generation logic).
- tests/runtime_unit.c, tests/zlib_pilot.c, tests/fs_smoke.c, tests/boot.c (good bring-up
  ladder: zlib pilot → fs_smoke → boot to Direct3DCreate9 → menu).

Must be rewritten
- bl_vm.c (window/heap/stack guards) — Vita memblocks, smaller allocator with return to OS
  or arena reset per map.
- Renderer: metal_render.m (12,413 lines) + mtl4.m → vitaGL/GXM backend; shader backend MSL →
  what vitaGL compiles (and an offline cache, see §8).
- bl_cocoa.m, bl_gamecontroller.m (→ SceCtrl/SceTouch mapped to DirectInput/window messages),
  bl_display.c (→ fixed 960x544 + modes), bl_gdi.c text backend (Core Text → FreeType or
  pre-rendered), dsound output (→ sceAudioOut), bl_crash.c, bl_hitch.c.
- Data dir paths (`BL_DATA_DIR`), env-var configuration (README.md:77-164) → config file.

Drop
- All enhancement code: gi_probes, lm_bake, tex_detail, tex_hires, map_levels, movie_hires,
  char_remodel, prop_remodel, prop_smooth, bl_bsp, bl_props, FSR4/MetalFX, tools/tex_*,
  tools/prop_*, tools/blender, tools/bodies, tools/heads, tools/hair, colab_*.
- Optional UI reskin (bl_gothic/menu/options/dialog/hud/compass) — if dropped, also remove the
  matching hooks from modules/client and modules/GameUI `*.manual.sci` (they call `bl_menu_*`,
  `bl_options_*`, `bl_dialog_*`, `bl_hud_*`), otherwise link fails.

---------------------------------------------------------------------------------------

## 8. Open questions / risks for Vita

1. **RAM budget.** Mac map load uses ~700-850 MiB of guest heap (LOG:368) and ~714-761 MB RSS
   (LOG:967-972); Vita has 512 MB RAM + 128 MB CDRAM total. Unknown how much is game data vs
   allocator waste (quarter-step classes, never returned, bl_vm.c:107-108) vs D3D resources
   kept in guest memory *and* GPU (d3d9_resources.c:1-3). Measure with `BL_HEAP_TRACE`-style
   accounting before anything else; consider freeing guest copies of managed textures after
   upload, lower texture LOD (engine budget via `bl_shaderapi_TextureMemory`,
   GlobalMemoryStatus), smaller VPK caches.
2. **Executable size.** 11.7 MB of x86 (LOG:8) becomes one ARM ELF plus ~150k-236k data
   relocations (LOG:262); text+data size on ARMv7 not measured in the reference. Check Vita
   eboot/velf limits and load-time relocation cost.
3. **CPU.** Mac game thread 5.5 ms/frame idle-ish, 16-50 ms busy on M4 Pro (LOG:2154, 577);
   Cortex-A9 @ ≤444 MHz is far slower (our assessment). The 60 fps physics cap (LOG:796) means
   lower frame rates must still tick correctly; check `host_framerate`/fps_max behaviour. x87
   helper cost is structural (stack in `_cpu`, LOG:596-598, 5606); llasm `-inline-float`
   options exist (llasm.d:3740-3741) but were not tried by the mac port.
4. **Translation build host.** LLVM opt/llc of vampire/engine/client needed one-at-a-time
   builds for memory on the Mac (LOG:182-184); same on Linux host.
5. **Shader compilation.** 898-1431 shaders created per session (LOG:299, 956); mac relies on
   the OS shader cache and background compiles. vitaGL runtime compilation would be slow;
   plan an offline pre-translation/precompile of all 4520 combos (LOG:452) keyed by bytecode
   hash.
6. **Same-frame texture rewrites** (LOG:1202-1218): vitaGL also defers draws; needs the same
   renaming scheme or particle textures will flicker.
7. **TLS / threads.** Heavy `_Thread_local` use (§4.3 item 19); per-thread 8 MiB host + ≥1 MiB
   guest stacks; FileSystem worker, sound mixer, Miles, game threads. Count threads at runtime.
8. **Intermittent startup hang** (WaitForSingleObject, LOG:1164-1167, 1193-1197) unresolved
   on Mac; may be timing-dependent and more likely on a slower CPU.
9. **Thumb bit / unaligned access / FPU flush-to-zero** (§4.2 item 16, §4.5 item 28, §4.4
   item 26) — none exercised by the reference (arm64 has none of these issues).
10. **datalayout / `_cpu` layout** between llasm IR and C on 32-bit (§4.2 item 10).
11. **Bink intros** go through GDI StretchBlt of a 32-bit DIB (LOG:613-621) — needs a present
    path on vitaGL; Bink decode itself is translated x86 (CPU cost unknown on Vita).
12. **Audio**: Miles + mssmp3 decode in translated code with x87; mixer writes 44.1 kHz float
    stereo (dsound.c:38) → convert to S16 for sceAudioOut. Voice chat absent (mssvoice not
    translated, LOG:442).
13. **Resolution/UI**: game's 2D layouts are 4:3 (LOG:1003-1028); font sets 640-1600 (+UP 1920+)
    chosen by screen size (modules/README.md:116-122); 960x544 is 16:9 — decide pillarbox vs
    Hor+ (client hook exists, modules/README.md:123-127).
14. **UP version**: reference standardises on 11.1 DLLs + 12.0 content (LOG:1144-1150); Vita
    port should pin the same hashes to reuse every `.sci` address.
15. **Input**: game uses window messages in menus and DirectInput in play (LOG:427); mouse look
    expects relative deltas via SetCursorPos recentring (LOG:421) — map right stick/touch.
16. **Not verified even on Mac**: much of the late gameplay (LOG passim "Not verified in the
    game"), SEH loops, `-dev` speed, 12.0 fixes in play. Treat the mac port as reaching menus,
    character creation and the Santa Monica/Asylum/Downtown maps, not a full playthrough.
