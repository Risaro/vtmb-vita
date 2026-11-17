# Vita memory, textures, shaders, performance: what the earlier ports actually showed

These are facts taken from liksa's earlier PS Vita work, collected for planning `vtmb-vita`.
Every number below was found in a file or a transcript and has a source next to it. When nothing
was found, the text says **not found**. It was collected read-only on 2026-11-14.

## Sources and abbreviations

| Tag | What it is |
|---|---|
| **VCS** | `~/Documents/vcs-vita/src`: GTA VCS, PS2 → C++ static recompilation (PS2Recomp) + vitaGL RHI. This is the **closest analogue to vtmb-vita**: a huge generated-code ELF and a native runtime. It was run on the console from 2026-11-08 to 2026-11-11. |
| **LCS** | `~/Documents/lcs-ru/src/port`: reLCS 01.19, a source port by fauxrougee. liksa built it from source and changed it (Russian, perf, post-FX). The memory and vitaGL setup came from upstream, but the measurements were made on liksa's console. |
| **VL** | `~/Documents/pkgj_vdb/loader`: vloader, the Android .so loader (GitHub Risaro/vloader). |
| **MGS3**, **NFS** | Translation/patch work on closed ports (`mgs3-vita-ru`, `nfsmw-ru`, `output-nfs-169`). Memory facts are few. NFS is a third-party binary: liksa only patched it. |
| **BK** | `~/Documents/vita_backup_2026-11-12`: a backup of the console's `ux0:data` (real on-device logs). |
| **S-A** | Claude Code transcript `~/.claude/projects/-home-liksa/990f3fe3-d4be-4cf4-9530-bfc67dd0d24f.jsonl` (MGS3 → NFS → LCS → VCS, 2026-11-01..11-10 UTC). `S-A#N` = 0-based JSONL line N. |
| **S-D** | `~/.claude/projects/-home-liksa-Documents-pkgj-vdb/931f4cff-…jsonl` (vloader design, 2026-11-12). |
| **MEM-VCS**, **MEM-LCS**, **MEM-VL** | Claude Code memory notes: `~/.claude/projects/-home-liksa/memory/vcs-vita-port.md`, `…/lcs-vita-russian.md`, `~/.claude/projects/-home-liksa-Documents-pkgj-vdb/memory/vloader-project.md` (+ `vita-elf-gap.md`). |

---

## 1. Memory budget seen in practice

### 1.1 The process memory map (measured on liksa's console, VCS trace)

VCS writes `sceKernelGetFreeMemorySize()` (user / cdram / phycont) at every boot stage to
`ux0:data/vcs/trace.log` (`vcs-vita/src/vita/vita_glue.cpp:21-35`). The logs are kept in
`vcs-vita/logs/run*/trace.log` and in `BK/ux0/data/vcs/trace.log`:

| Build | newlib heap | ELF image | free **user** at `start` | free **CDRAM** | free **phycont** | after `vglInit` |
|---|---|---|---|---|---|---|
| 0.1–0.3 (runs 3–17, `-O2`, text ≈65 MB + data 9 MB) | 200 MB | ~74 MB | **80 MB** (81920 KB) | **112 MB** (114688 KB) | **26 MB** (26624 KB) | user 7 MB (threshold 8 MB) → 48 MB (threshold 48 MB); CDRAM 0, phycont 0 |
| 0.4+ (runs 18–34, `-Os`, text ≈42 MB) | 200 MB (224 MB from 0.8b) | ~52 MB | **102 MB** (104448 KB) | 112 MB | 26 MB | user 48 MB, CDRAM 0, phycont 0 |

Sources: `vcs-vita/logs/run14/trace.log` (7168 KB left after `runtime initialised`),
`run16`/`run18`/`run34` (48128/49152 KB); `BK/ux0/data/vcs/trace.log`.

What these numbers mean:

- **Total user RW budget with extended memory is ≈365–370 MB.** Two builds add up the same way.
  0.1–0.3: 200 heap + 8 libc heap + 8 main stack + ~74 image + 80 free ≈ 370 MB.
  0.4+: 200 + 8 + 8 + ~52 + 102 ≈ 370 MB. This matches the "≈256 MB normal, ≈365 MB extended"
  figure stated in S-A#19730 (2026-11-08 17:12) and `vtmb-vita/docs/PLAN.md:41-42`.
- Extended mode was requested with **`-d ATTRIBUTE2=12`** in `vita-mksfoex`:
  `vcs-vita/src/CMakeLists.txt:133` and `lcs-ru/src/port/vita/CMakeLists.txt:234`. It was
  evidently granted: 200 MB heap + 74 MB image + 80 MB free does not fit in 256 MB.
- **Every byte of code is a byte less of heap.** Moving the generated code from `-O2` to `-Os`
  (text 65 → 42 MB) raised the free user memory from 80 to 102 MB.
- **CDRAM is 112 MB free at process start**, not 128 MB. **phycont is 26 MB.**
- **vitaGL takes everything that is left.** `vglInitExtended(pool, w, h, ram_threshold, msaa)`
  calls `vglInitWithCustomThreshold(..., ram_threshold, cdram_threshold=0, phycont_threshold=0, ...)`.
  It sizes its pools as *free − threshold* for user RAM, all of CDRAM and all of phycont
  (`pkgj_vdb/loader/lib/vitagl/source/vgl.c:547-570`). The `ram_threshold` argument is the user RAM
  left over for everything allocated after init: thread stacks, late `malloc` that is not from newlib, kernel objects.

### 1.2 `_newlib_heap_size_user` and related symbols used

| Project | heap | `sceLibcHeapSize` | main stack | Source |
|---|---|---|---|---|
| VCS | 200 MB → **224 MB** (0.8b+) | 8 MB | **8 MB** | `vcs-vita/src/vita/vita_glue.cpp:331-333`; MEM-VCS:35 |
| LCS game.bin | **256 MB** | – | **4 MB** ("default 256 KB is too small") | `lcs-ru/src/port/src/skel/vita/vita.cpp:27,30` |
| LCS launcher (intro movie) | 64 MB | – | 256 KB | `lcs-ru/src/port/vita/launcher/main.cpp:19-20` |
| LCS updater | 32 MB | – | 256 KB | `lcs-ru/src/port/vita/updater/main.cpp:12-13` |
| VL (vloader) | 256 MB | – | – | `pkgj_vdb/loader/source/main.c:12` |
| PS2Recomp upstream Vita runtime (reference only) | 96 MB | – | – | `vcs-vita/src/third_party/PS2Recomp/ps2xRuntime/src/lib/ps2_vita_runtime.cpp:8` |

Pitfall: **`--gc-sections` dropped `sceUserMainThreadStackSize`**. The main thread got the
default stack and crashed with 0x10006 (stack overflow). VCS's `main` frame alone was 636 KB,
because the runtime object sat on the stack. The fix was `__attribute__((used))` plus
`-Wl,--undefined=sceUserMainThreadStackSize -Wl,--undefined=sceLibcHeapSize -Wl,--undefined=_newlib_heap_size_user`
(`vcs-vita/src/CMakeLists.txt:129`; S-A compaction summary at line ≈21273, 2026-11-08 19:23).

### 1.3 vitaGL init parameters actually used

| Project | Call | Other settings | Source |
|---|---|---|---|
| VCS | `vglInitExtended(0, 960, 544, 48 MB, MSAA_NONE)` | `vglSetupRuntimeShaderCompiler(SHARK_OPT_UNSAFE, fastmath=1, fastprecision=0, fastint=0)`, `vglUseCachedMem(GL_TRUE)`, `vglSetParamBufferSize(32 MB)`, `vglSetVertexBufferSize(4 MB)`, `vglSetFragmentBufferSize(2 MB)`, `vglSetVDMBufferSize(512 KB)`, `vglSetUSSEBufferSize(128 KB)`, `vglSetVertexAttribPoolSize(2 MB, 512 KB)`, `vglSetupGarbageCollector(prio 0x10000100, core 1)` | `vcs-vita/src/src/rhi/vitagl/rhi_vitagl.cpp:1370-1379` |
| LCS | `vglInitExtended(0, 960, 544, 16 MB, MSAA from ini: 0/2/4)` | `VITA_GL_RAM_THRESHOLD`. `__wrap_invoke_splashscreen` stops vitaGL's splash thread so the first draw does not wait | `lcs-ru/src/port/src/skel/vita/glfw_vita.cpp:22,207`; `vita.cpp:35-39` |
| VL | `vglInitExtended(0, 960, 544, 6 MB, MSAA_4X)` | – | `pkgj_vdb/loader/source/utils/glutil.c:41` |

Quirk: **`vglInitExtended` returns false on success.** The true return means "resolution reduced".
VCS first logged this as "vglInitExtended failed" (MEM-VCS:23; `rhi_vitagl.cpp:1379-1380`).

### 1.4 Runtime free memory observed in game

- **LCS, in game (Portland), log `lcs-ru/perf/log_baseline.txt` and `BK/ux0/data/reLCS/log.txt`:**
  `free: vitaGL RAM ≈29.7 MB, CDRAM 71–74 MB, PHYCONT 26.6 MB (untouched), newlib heap 228–240 MB free of 256`.
  A full play-through left at least **13 MB of "video memory"** free (S-A#14553, 2026-11-07 13:41).
  The heap peaked at about 52 MB used of 256 (S-A#13776). LCS is small: text 5.2 MB, bss 5.5 MB
  (`arm-vita-eabi-size dist/reLCS-01.19-intro-complete-game.elf`). Its 256 MB heap was mostly unused.
- **VCS, in the city (`BK/ux0/data/vcs/vcs.log`, build 0.7b, 2026-11-11 01:59 local):** free user
  RAM ≈47–52 MB, newlib heap 162–197 MB used of 200 MB. It then died with **`std::bad_alloc`**
  (`[alloc] new 1 KB … FAILED`, `[gs-stage] command failed: std::bad_alloc`).
- **Third-party data point:** OpenMW (Morrowind) on the same console, `BK/ux0/data/openmw/debug.log`
  and `config/openmw.log`. Its heap is 268 MB. `[VitaMem]` shows 200–206 MB used on interior loads,
  with as little as 82 KB free. A PC game from 2002 with a 256 MB spec already runs at the edge of a 268 MB heap.

### 1.5 OOM crashes and how they were fixed

| Symptom | Cause | Fix | Source |
|---|---|---|---|
| VCS crash when world streaming starts (first disc read of the world) | vitaGL threshold 8 MB → 7 MB user RAM left. Each new thread needs a 2 MB stack (forced by `__wrap_pthread_create`). The streaming thread is created late and found no memory | `ram_threshold` 8 → **48 MB**. Confirmed: the world loads from run16 on | MEM-VCS:23; `vita_glue.cpp:386-406`; `run14` vs `run16` trace |
| VCS `std::bad_alloc` in the city | Heap at 121 MB in the menu and 185+ MB in the city. The GS command ring was **64 MB**, and RSL world recordings were unbounded | Ring → 16 MB on Vita; recordings evicted after 3–6 s and capped at 32 MB; heap 200 → 224 MB (0.8b/0.8c; **not confirmed on console**) | MEM-VCS:31-35; `third_party/PS2Recomp/ps2xRuntime/src/lib/ps2_render_worker.cpp:89-91` |
| MGS3 crash loading the first level after translation | Suspected memory for larger `.gcx` scripts (+50 KB); later found to be the eboot **re-signature** missing the original SELF parameters, then writes into a read-only segment | Never re-sign; patch through a taiHEN plugin that hooks the font loader | S-A#1130 (2026-11-01 05:25), S-A#2858; `mgs3-vita-ru/README.md` |
| VPKGJ image grid crash/hang | Too many decoded images | Decode-time downscale, 56 → **40 MB** image budget, evict after 4 s off screen, retry on OOM | S-A#8296 (2026-11-03 17:55) |
| VL Android game abort | It asked for "−12 bytes" (4294967284) | Logging of the failed allocation size | S-D (2026-11-12, "minus 12" message) |

Diagnostics that worked (VCS, reusable as is):
- A trace of free user/CDRAM/phycont per boot stage written with direct `sceIo` and no buffering
  (`vita_glue.cpp:21-35`).
- `-Wl,--wrap=malloc,calloc,realloc,memalign` and a replaced `operator new`, which log every
  allocation ≥1 MB and every failure with its caller address (`vita_glue.cpp:340-427`). Caller
  addresses are resolved with `arm-vita-eabi-addr2line` on the ELF. The module load slide is
  checked against a known marker address printed in `crash.log` (MEM-VCS:33).
- A kubridge exception handler (`kuKernelRegisterExceptionHandler`) writes `ux0:data/vcs/crash.log`
  with pc/lr/sp/far/fsr, registers and stack words, so no coredump is needed (`vita_glue.cpp:75-112`;
  S-A#21263).
- After a crash, wait about a minute before switching to USB, or the dump stays `.psp2dmp.tmp`
  (MEM-VCS:23).

### 1.6 kubridge, extended memory, direct memblocks

- **kubridge** was used only for (a) the VCS crash handler (`kubridge_stub_weak`,
  `vcs-vita/src/CMakeLists.txt:131`) and (b) RWX code memory in VL (`so_util.c:159-253`:
  `kuKernelAllocMemBlock(... USER_RW, opt)` for text/data, `sceKernelAllocMemBlockForVM`).
  It was **not used to gain RAM**. kubridge "extended memory" beyond ATTRIBUTE2=12: **not found**.
- Direct `sceKernelAllocMemBlock`: only `USER_CDRAM_RW` display buffers in the LCS launcher and
  updater for the intro movie and the update UI (`launcher/main.cpp:30`, `updater/ui.cpp:32`).
  Everything else goes through newlib or vitaGL. `USER_MAIN_PHYCONT_NC_RW` use by liksa's own code:
  **not found** (only vitaGL's pool and vendored SDL code).
- `SceSysmem` limits beyond the numbers above: **not found**.

---

## 2. Textures

- **Formats:**
  - VCS uploads everything as **RGBA8 uncompressed** (`glTexImage2D(..., GL_RGBA, GL_UNSIGNED_BYTE)`,
    `rhi_vitagl.cpp:238,350`). This was fine because PS2 GS memory is 4 MB.
  - LCS uses librw's GL3 backend. The game converts textures once into `models/txd.img` + `DATA/CAPS.DAT`
    ("Converting textures to optimal format"), and librw has a DXT1/3/5 path (`vendor/librw/src/gl/gl3raster.cpp:37-40,283`).
    Which format the PSP-sourced LCS textures actually end up in was **not verified**.
  - vitaGL advertises DXT1/3/5 and PVRTC 2/4 bpp (`lib/vitagl/source/get_info.c:632-639`).
  - ETC/ASTC: **not found** (GXM has no ASTC).
- **Preconverted cache:** LCS ships the converted `txd.img`/`txd.dir` in the data zip
  (`~/Documents/lcs-ru/cache/`) so players skip the slow first-run conversion. **`CAPS.DAT` must
  ship too**, or the conversion runs again (S-A#14491, 2026-11-07 13:31; MEM-LCS:15).
- **Compression or downscaling tools for Vita:** **not found**. No DXT/PVRTC encoder scripts exist
  in these repos. The texture tools present are for translation work: MGS3 `.ctxr` (8-bit indexed,
  256×RGBA palette, Morton/Y-first swizzle; `mgs3-vita-ru/tools/vtex.py`) and NFS font `.raw`
  swizzle (`nfsmw-ru/tex/*_unswz.png`). Savings achieved: **not found** (none was measured).
- **Placement:** liksa's code never chose a pool. vitaGL owns all of CDRAM and phycont after init.
  In LCS, CDRAM held ≈38–41 MB of the 112 MB in game. With `vglUseCachedMem(GL_TRUE)`, VCS's
  RAM-pool resources use cached memory.
- **vitaGL texture/FBO limits that were hit:** at most **256 framebuffers**. VCS cached FBOs
  without limit and had to cap them with an LRU of 160 (`rhi_vitagl.cpp:27,848`). See §5 for the
  per-draw vertex limit.

---

## 3. Shaders

- **Runtime compilation only.** All three of liksa's vitaGL projects use **libshacccg.suprx at runtime
  through vitaShaRK** (`SceShaccCgExt`, `vitashark` linked; `lcs-ru/src/port/vita/README.md:21`;
  VCS `rhi_vitagl.cpp:1370`). Both check for `ur0:data/libshacccg.suprx` or
  `ur0:data/external/libshacccg.suprx` and print an error naming ShaRKF00D/ShaRKBR33D
  (`lcs vita.cpp:68-70`; `rhi_vitagl.cpp:1364-1369`). Offline `.gxp` compilation with psp2cgc:
  **not found**.
- **VCS writes shaders in Cg** (HLSL ported by hand, 64 source strings). They must be created as
  `GL_CG_VERTEX_SHADER_EXT`/`GL_CG_FRAGMENT_SHADER_EXT`; treating them as GLSL crashed in
  `glLinkProgram` (`rhi_vitagl.cpp:898`). `glBindAttribLocation` on an attribute that does not
  exist **crashes**, so bind only real attributes (`rhi_vitagl.cpp:976`; MEM-VCS:23).
- **First-boot compile cost:** VCS has 14 variants of one big GS shader plus a few small ones.
  It showed a spinning vitaGL logo for **several minutes** on first boot (S-A ≈2026-11-08 18:0x).
  After caching, boot past the logo took about 1 s (user: "перестал крутиться vitagl за секунду").
- **Caches:**
  - vitaGL's built-in `.gxp` cache is `ux0:data/shader_cache/<TITLEID>/<XXH3(source)>.gxp`
    (`lib/vitagl/source/custom_shaders.c:1761,2139`). The binaries are **identical across consoles**,
    so a warmed cache can ship in the data pack. If every shader hits, libshacccg is not touched at
    all. The cache is keyed by source text, so any change to a shader invalidates that entry
    (S-A#20925, 2026-11-08 18:11).
  - LCS has its own program-binary cache: `glGetProgramBinary`/`glProgramBinary`, CRC-checked, with
    an atomic tmp+rename write (`lcs-ru/src/port/src/skel/vita/vita_shader_cache.cpp:50-101`).
    A hit costs **0.0–0.5 ms** per program (`perf/log_baseline.txt`).
  - A cache written while the SD card was corrupting data gave a black screen and missing roads.
    Deleting it fixed this (S-A#13776).
- **Cheap shader-side optimisations that helped:** an alpha-test-free variant when alpha test is
  off (LCS `docs/VITA-PERFORMANCE.md:38-41`, VCS `PS2X_VGL_NODISCARD`); hardware bilinear instead
  of manual taps; specialised variants; a per-program uniform cache that compares bits (both ports).

---

## 4. Executable size, threads, clocks, performance

### 4.1 ELF and eboot size

| Build | `.text` | `.bss` | eboot.bin (compressed SELF) | Notes |
|---|---|---|---|---|
| VCS 0.1–0.3 (`-O2`/`-O3` effective) | ≈65 MB (+9 MB data) | – | 30.2 MB | `output-vcs/eboot-0.1..0.3*.bin`; S-A#19730 |
| VCS 0.4 | – | – | 25.8 MB | |
| VCS 0.5–0.8a (generated code `-Os`) | ≈42 MB | – | **20.1 MB** | `-Os` halves code; Cortex-A9 I-cache is 32 KB (`docs/PS2RECOMP_PATCHES.md:245`) |
| VCS 0.8c (inline guest dispatch) | **49.5 MB** | 9.2 MB | 23.0 MB | `arm-vita-eabi-size build/vita/ps2EntryRunner`; LOAD RX 0x30131b0 at 0x81000000 |
| LCS game.bin | 5.2 MB | 5.5 MB | – (vpk 165 MB with intro VTM ≈187 MB raw) | `dist/*-game.elf` |
| NFS (third-party) | – | – | 2.6 MB | `output-nfs-169/README.txt` |

- A **50 MB text segment loaded and ran** (`UNSAFE` self, `-Wl,-q` relocs kept). Load time was
  **not measured**.
- **vita-elf-create "segment 1 overlaps"** happens when the gap between the RX and RW segments is
  too small for SCE import data, and it depends on code size. The fixes in use:
  `vcsVitaSegmentPad[8192]` (`vita_glue.cpp:19,409`), a linker script
  `. = ALIGN(0x1000) + 0x2000; INSERT BEFORE .init_array` (`lcs-ru/src/port/vita/sce-metadata-gap.ld`),
  and `elf_segment_gap_pad` in VPKGJ (`memory/vita-elf-gap.md`).
- **VitaShell refused to install the 28 MB VCS vpk** (error 0xFFFFFFFF), while a 165 MB LCS vpk
  installed fine. The workaround was a 31 KB stub vpk followed by copying `eboot.bin` into
  `ux0:app/REVCS0001/` (MEM-VCS:23). Root cause: **not found** (the fake SD card is a suspect).
- Compile cost: the VCS full rebuild took 1.5 h, and 2.5–3 h with inline dispatch, on a 4-core
  i5-6300HQ. `register_functions.cpp` had to be built at `-O0` and `vu1_compiled.cpp` at `-O1`,
  because GCC at `-O2` ran for hours (`vcs-vita/src/CMakeLists.txt:135-141`; MEM-VCS:21,35).
- Relocation counts: **not found** for the earlier ports.
- Splitting into processes: the LCS launcher (64 MB heap) plays the intro and then calls
  `sceAppMgrLoadExec("app0:game.bin")` (`vita/launcher/main.cpp:115-118`), so the game process
  starts with clean memory.

### 4.2 Threads

- VCS forces **every pthread to at least a 2 MB stack** (`__wrap_pthread_create`,
  `vita_glue.cpp:386-406`). It also logs free memory on every thread creation: 6 threads cost about
  10 MB (`run34/trace.log`: 49 → 39 MB).
- Core pinning: GameThread → core 0, GsStage → core 1, RenderWorker → core 2, Main/SoundClock →
  any core (`vita_glue.cpp:52-63`). vitaGL's GC thread was moved to core 1 (`rhi_vitagl.cpp:1378`).
  The core-3 experiment (`PS2X_SOUND_CORE3=1`) has **no recorded result**.
- `libpthread` must be linked `--whole-archive`, or `std::thread` throws "Enable multithreading"
  (`CMakeLists.txt:130`). **`std::call_once` throws on Vita** ("fatal exception: Unknown error")
  and was replaced. newlib `printf` does not understand `%zu` (MEM-VCS:23,31).

### 4.3 Clocks and frame pacing

- Both ports set **ARM 444 / bus 222 / GPU 222 / GPU xbar 166 MHz** (`lcs vita.cpp:51-54`, logged
  "actual MHz=444/222/222/166"; `vcs-vita/src/src/platform/platform_vita.cpp:84-87`). VL sets
  444/222 (`source/utils/init.c:55-57`).
- NFS (third-party), from its README: 444 MHz gives 15–21 fps in a race, and a 500 MHz overclock
  plugin gives 20–26 fps (`nfsmw-ru/src/port/README.md:108`). It offers 960×544, 720×408, 640×368
  and 480×272 render sizes and 30/60 fps.
- VCS defaults to `display.fps` 30 on Vita. LCS runs uncapped with vsync and has no software limiter.

### 4.4 Measured performance

- **LCS (native source port):** 43 fps on average (23 ms), dips to 25. The main thread was 96% busy
  and the GPU waited only 0.2 ms per frame. There were about 900 draw calls and 900 texture binds
  per frame (S-A JSONL line 15862, 2026-11-07 15:48). The September benchmark gave Portland 35.8 fps
  (GPU 26 ms), night rain 25 fps and mayhem 24.8 fps, with 1670–1959 draw calls in dense views
  (`docs/VITA-PERFORMANCE.md:12-20`). **On Vita the bottleneck is CPU-side GL submission.**
- **VCS (static recompilation):** the guest game code took 150–200 ms per frame on Vita against
  4.8 ms on PC, so **~30× slower per core**. The render prep thread took 240–400 ms, and vitaGL/GPU
  only about 15 ms. The game reached ~1.5 fps (S-A JSONL line 21568, 2026-11-08 19:56: "game code
  alone caps at 5–6 fps"). After a night of work the city ran at 3.4–3.8 fps, with 265–295 ms per
  frame, RenderWorker at 86% and 1274–1529 draws/76–85k vertices per frame
  (`BK/ux0/data/vcs/vcs.log`; MEM-VCS:33). The fitted cost model was **game code ≈80 ms + 72 µs per
  draw call**, and about 64 ms + 58 µs after inline dispatch (estimate, MEM-VCS:35). Projected:
  6–8 fps with far clip at 300 m (not verified).
- What moved VCS numbers:
  - `-Os` with forced inlining of hot accessors.
  - Scalar GPR access instead of NEON lane extracts (every NEON→ARM transfer stalls the A9).
  - Relaxed atomics instead of acquire, which put a `dmb` in every guest call.
  - Inline dispatch, which replaced about 90 instructions through a veneer per guest call.
  - A GL state, scissor and attribute cache: vitaGL draws a mask on every `glScissor`.
  - Static meshes kept in VBOs.
  - Far clip from 2000 to 300 m, which took draws from about 1300 to 500–800.
  - A fix for the VBlank/EE clock interaction (`docs/PS2RECOMP_PATCHES.md:245-249`; MEM-VCS:25-35).

---

## 5. Vita pitfalls seen that apply to a big PC port

1. **The vitaGL RAM threshold is your thread-stack and late-allocation budget.** Keep ≥48 MB, or
   threads created later fail silently or crash (§1.5).
2. **Code size is heap.** On a ~370 MB budget, every MB of `.text`/`.bss` comes straight out of the
   game heap. Prefer `-Os` for bulk generated code and `-O2` for the hand-written runtime.
3. **The vitaGL per-draw limit is 49152 vertices.** Split larger batches. The FBO limit is 256:
   cache with an LRU (§2).
4. **Depth is not preserved across render-target switches** unless vitaGL is built with
   `STORE_DEPTH_STENCIL`: it resets depth to 1.0. VCS rendered no city at all until depth was
   inverted (`vglPos p.w − 2z`, mirrored compares, `glClearDepthf(1−v)`, `rhi_vitagl.cpp:456`;
   MEM-VCS:29). Watch any D3D9 pass that draws into an RT and then returns to the backbuffer with depth.
5. **vitaGL rebuilds the vertex format only when attribute enable/disable state changes.** A
   too-clever attribute cache gave a black screen (MEM-VCS:29). LCS's version keeps arrays enabled
   but refreshes the pointers every time (`docs/VITA-PERFORMANCE.md:31-34`).
6. `vglInitExtended` returns false on success. Cg shaders must use the `GL_CG_*` shader types.
   `glBindAttribLocation` on a missing attribute crashes. vitaGL's splash thread delays the first
   draw: LCS wraps `invoke_splashscreen`.
7. `--gc-sections` drops the `sceUserMainThreadStackSize`/heap symbols. Pthread needs
   whole-archive. `std::call_once` throws. There is no `%zu`.
8. **vita-elf-create segment-gap failures** on big ELFs: keep an explicit pad between RX and RW.
9. A **static recompilation costs ~30× per core versus a desktop x86**, even at 444 MHz with `-O3`.
   Draw calls cost 50–70 µs each on the CPU. On VCS no GPU or API change could fix this: only less
   work did (S-A JSONL line 21568).
10. Deployment hygiene, which wasted many hours:
    - Liksa's SD card is fake: only 33 GB of 512 GB is real. Mark the dead zone
      (`lcs-ru/tools/mark_deadzone.py`).
    - The VPKGJ daemon writes to the card while USB mode is on and corrupts freshly copied files.
      Turn it off before copying.
    - Verify md5 only after re-mounting, because the PC page cache lies.
    - Error codes C1-2722-3, C1-6703-6 and C1-14738-3 meant a **corrupted eboot**, not code bugs
      (MEM-VCS:29; `memory/vita-sd-card-suspect.md`).
11. Never re-sign or patch a retail eboot. MGS3 crashed from the missing SELF parameters. Writing
    into RX/RO segments (even through `taiInjectData`) crashed with C2-12828-1. Hook functions instead (S-A#2858).
12. Make every optimisation switchable at runtime: VCS reads `ux0:data/vcs/env.txt`
    (`vita_glue.cpp:126`, `output-vcs/env-0.8c.txt`). Keep a PC build of the same code as a test
    bench (VCS `tools/bench.py`).

---

## 6. Recommendations for vtmb-vita

These are derived from the measurements above. Numbers marked *target* are planning values, not measurements.

### 6.1 Memory plan (ATTRIBUTE2=12, ~368 MB user + 112 MB CDRAM + 26 MB phycont)

| Item | Budget | Basis |
|---|---|---|
| ELF image (ARM text 25–40 MB + rodata/data/bss) | **50–60 MB** | VCS 0.8c: 49.5 MB text + 9.2 MB bss. Build recompiled code with `-Os` |
| Main stack | 8 MB | VCS (`main` frame 636 KB happened) |
| `sceLibcHeapSize` | 8 MB | VCS |
| vitaGL `ram_threshold` (thread stacks, late allocations) | **48 MB** | VCS fix; Source spawns several threads (2 MB stacks → ~10–20 MB) |
| vitaGL RAM pool (whatever is left) | 20–40 MB | Used for overflow textures, VBOs and param buffers when CDRAM is full |
| **newlib / guest heap** | **≈200–220 MB** (*target*) | 368 − 60 − 8 − 8 − 48 − ~30 |
| CDRAM (vitaGL takes all) | ≈105 MB usable | 112 MB free − 960×544 colour ×3 + depth ≈7 MB |
| phycont | 26 MB | vitaGL pool. Use it for vertex/param buffers |

- **The guest heap must fall from 700–850 MiB (macOS) to ≈200 MB, about a 4× cut.** No earlier
  project ran a workload that large: VCS died at 197/200 MB with a PS2-sized game. Measure first:
  port the VCS `--wrap=malloc` ≥1 MB logger and the per-stage free-memory trace on day one,
  before the renderer.
- **Do not keep CPU copies of textures.** D3D9 `MANAGED` pool semantics (a system-memory shadow)
  must not be honoured. Upload to vitaGL and free the guest copy, then re-read from VPK on device
  loss, which does not happen on Vita. This is probably the single biggest saving (*target*,
  unmeasured).
- **Textures:**
  - Keep DXT1/DXT5 as they are. Bloodlines VTFs are mostly DXT, and vitaGL accepts S3TC directly.
  - Drop the top mip of every texture over 256² at load time. That is 4× less, with no offline
    tool needed, and fits the 960×544 screen.
  - Convert any remaining RGBA8/BGRA8 to DXT offline. No tool for this exists yet: one must be written.
  - Aim for ≤90 MB of resident textures so they fit in CDRAM and do not spill into the RAM pool
    (*target*).
- Bink intros: a separate small launcher process like LCS's (64 MB heap + `sceAppMgrLoadExec`),
  or skip them.
- Do not plan on kubridge for extra RAM. It was never used for that. Use it for the crash handler
  and, if needed, RWX.

### 6.2 Shaders

- Runtime compilation of ~900+ combos is ruled out: 14 variants already took minutes. Either
  precompile `.gxp` offline (never done by liksa, needs tooling) or ship a **warmed vitaGL
  `shader_cache/<TITLEID>`** produced on liksa's console. The latter is proven to work, and the
  binaries are portable across consoles.
- Write the generated shaders in **Cg** (as VCS did), create them as `GL_CG_*`, and bind only the
  attributes that exist. Add alpha-test-free variants.

### 6.3 CPU and executable

- Expect recompiled game code to run **~30× slower than on a desktop x86 per core** (VCS
  measurement). The M4 Pro's 5–6 ms idle frame could become 150+ ms. Hot-path work in order:
  1. Inline x87 helpers.
  2. No NEON↔core-register transfers in scalar paths.
  3. No acquire/`dmb` in per-call code.
  4. Direct BL calls without veneers or dispatch tables where possible.
  5. `-Os` for the bulk of the code (I-cache).
- Cap draw calls: at about 50–70 µs per call, **≤400–600 draws per frame for 30 fps** (*target*).
  Cut draw distance and LOD aggressively, make the far clip a setting, and fix the frame rate at 30 fps.
- Clocks: 444/222/222/166 at boot. Pin the main, render and audio threads to cores 0–2. Hand
  vitaGL's GC thread to core 1.
- Keep a segment-gap pad in the linker script from the start. Keep `-Wl,-q`. Expect hours-long
  GCC builds on giant translation units: split them, and build table files at `-O0`.
- Distribution: if VitaShell rejects the vpk, ship a small stub vpk plus a separate eboot copy.

### 6.4 Not found / open

Relocation-count limits, eboot load time, kubridge extended RAM, PVRTC/ETC use, any texture
downscaling tool, offline `.gxp` builds, and `SceSysmem` limits beyond `sceKernelGetFreeMemorySize`
were all **not found** in liksa's earlier ports. Measure them on the console during vtmb Stage 0.
