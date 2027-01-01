# CPU46 execution architecture

## Scope and artifacts

The release reference stays on `baseline/cpu46`. The two English and two Russian diagnostic VPKs have separate application IDs. See [the device instructions](DEVICE.md) and [the manifest](optimization-state.json). Physical timing, memory headroom, gameplay and thermal stability remain unverified. Emulator-only losses do not disqualify an ARM experiment on the device. All new runs are excluded from release rankings.

| Build | Guest | Text bytes | Data bytes | BSS bytes |
|---|---|---:|---:|---:|
| CPU46 | archived objects | 46,763,992 | 34,844,480 | 4,091,636 |
| device46 | same objects | 46,767,192 | 34,844,480 | 4,091,780 |
| iterator46 | two guarded call sites in Vampire | 46,767,330 | 34,844,480 | 4,091,780 |

Both instrumented builds reuse the engine's own timestamps. No per-function probes or tree sampling are enabled. The game thread reports six phase totals every 60 presents, queries its own thread info and samples power and clocks. The render thread reads its own scheduler counters. Four rotating frames per 60 time the whole DrawModel callback. Existing queue, GXM and memory counters still run. Total instrumentation cost on hardware is unknown. A zero or nonmonotone scheduler clock produces an unavailable value. Clock counts are not converted to CPU milliseconds without a verified unit.

## Serial cost

[Host_RunFrame call sites and shared state](../tools/native/server-architecture.md) establish an ordered dependency chain on the game thread. The authoritative simulation can mutate live entity handles and globals. Client stages and rendering consume those updates in order. Server packing can call back into live send proxies. Sharing a guest CPU, caching a next entity across a callback, or running the client on a second CPU object would not preserve these dependencies. An isolated immutable snapshot plus a validated event publication barrier would be necessary before overlapping those phases. The existing render worker remains the only GXM submitter.

The control eboot completed the BEACH Vita3K smoke run with 913.59 draws and 184,687 triangles per frame. Presents 361–600 averaged 109.50 ms. Engine phases for 360–599 total 109.46 ms. One frame of offset follows from the position of Present.

| Scope | Elapsed ms/frame |
|---|---:|
| Input and wait | 0.43 |
| Server | 20.99 |
| Client stage | 1.45 |
| Screen | 86.08 |
| Sound stages | 0.48 |
| Tail | 0.02 |
| DrawModel within screen, 16 sampled frames | 23.48 |
| Draw callbacks on the concurrent render lane | 11.68 |

Queue drain waits averaged 0.0055 ms, queue space and frame waits were zero, and no segment wait was reported. Thread run clocks were zero on this emulator. The draw callbacks overlap game work. No GPU execution duration is inferred. This identifies a serial constraint in the measured workload. It does not show that the engine is intrinsically single-threaded.

Even perfect overlap of just the measured client and server stages would remove at most 1.45 ms in this run. Reaching 33.3 ms would require removing about 76 ms. The screen stage alone exceeds that budget. Halving all DrawModel work could save roughly 11.74 ms if the sample is representative. Material passes, particle simulation and visibility callbacks outside the measured model scope still require separate evidence before replacement.

## Direct execution across an ABI boundary

The [production ARM audit](arm-sites.json) and [server audit](../tools/native/server-architecture.md) show that native translation alone leaves callback dispatch in place. All 19 direct calls in GameFrame target guest transition helpers. An earlier two-function substitution retained the indirect entity walk. A separate prototype now shortens the complete path from a native iterator through guest dispatch, native getter and guest return. Exact target checks preserve overrides. No entity result is cached across simulation calls.

[ARM replay](iterator-metrics.json) compared the entire ordinary successor call with the original object. Both results, CPU state and guest stack agreed across 1,024 helper cases and five complete traversal fixtures. One ordinary successor produced the following dynamic observations. Instruction hooks include conditionally suppressed instructions. Memory counts are transferred bytes recorded by Unicorn. They are neither cache misses nor cycles.

| Observation | CPU46 | Iterator |
|---|---:|---:|
| ARM instruction hooks | 98 | 78 |
| Guest round trips | 2 | 0 |
| Indirect BLX calls | 2 | 0 |
| Guest return trampolines | 2 | 0 |
| CPU state read + write | 72 B | 24 B |
| ARM stack read + write | 112 B | 48 B |
| Guest stack read + write | 16 B | 8 B |

A mismatched getter adds four instructions before fallback. The head path is unchanged. The final ELF retains the original helper for the head and contains both guarded sites. The live hit rate and per-frame milliseconds of this chain are unknown. This is a feasibility demonstration for eliminating guest transitions. It does not support a whole-game gain or a second wave of isolated getter rewrites.

## Host reference and layout

The [Linux solver fixture](linux-solver.json) runs the original checked i386 code through its thiscall entry, translated x86-64 code and an independently written native implementation. The input includes chained constraints and shared endpoints. Each median uses seven shuffled trials of 393,216 edges including point resets.

| Implementation | Host CPU ns/edge | Differing floats of 8,192 |
|---|---:|---:|
| Original i386, 53-bit precision | 20.64 | 0 |
| Original i386, 64-bit precision | 21.27 | 0 |
| Original i386, 24-bit precision | 20.07 | 3,381 |
| Raw x86-64 translation | 117.93 | 0 |
| x87opt x86-64 translation | 30.97 | 0 |
| Native x86-64 | 23.13 | 0 |

The original game's active x87 precision is unknown. The native solver removed 25.3% of optimized translation time in this isolated test. The earlier full-scene native trial did not show a gain. Neither the host solver nor the Linux renderer establishes a Cortex-A9 speed ratio.

The [compiler audit](../tools/native/backend-audit.md) traces the size policy to instruction-cache and memory pressure and documents an ordering issue for freshly split IR. In [eight offline Cortex-A9 builds](arm-layout.json) of the solver, changing optsize alone yielded identical objects at each matched allocator and layout. Greedy allocation with block placement used 2,544 text bytes and zero explicit SP-relative sites. Basic allocation used 2,576 bytes and four such sites. Disabling placement reduced the greedy object to 2,536 bytes. No register allocator or compiler policy was changed in the benchmark VPKs. The older [inlining experiment](ENGINE.md) remains available separately.

## Backend controls

Vita3K v0.2.1 4836-51b2c0be5 uses Dynarmic A32 JIT on this PC. Both the translated guest engine and the native ARM implementation pass through this backend. The test changes cpu-opt in isolated copies of the emulator configuration. It checks the startup log and the guest eboot digest. The switch changes optimization and direct guest memory access together. Neither setting bypasses emulation. The difference between x86-64 Linux, Vita3K and a physical Vita cannot be assigned to one cause using these measurements.

The planned interval was presents 361–480. The disabled run reached its first active camera at 228.53 seconds. At frame 240, before the next 120 frames were collected, a fallback of presents 241–360 was selected for both runs if the 480-second launch limit prevented completion. The original window status must remain in the report. Require active camera before the window, no loading or crash, complete consecutive frames, unchanged configuration except cpu-opt and at most 5% difference in draws, triangles and sampled model calls. Require AC and a 2.5 GHz floor in the sampled host clocks. The timer for the next replay is 900 seconds.

## Reproduction limits

The physical screen is 960 × 544. The emulator tests staged the RU patch at 854 × 480 with the original 3 MiB segment size, 64 model visit slots and a disposable data folder. The emulator ran the package eboot under the existing VTMB00001 sandbox title, with the RU game and font explicitly selected. The SFOs and payloads of both languages passed the packaged file comparison. The emulator did not test the GameOS installer or new bubble IDs. No upload or deployment to a physical device occurred.

The two Linux paths answer different questions. The solver is an identical input comparison with the i386 original. The stand uses precompiled x87d modules, a different runtime, English patch, unmodified map spawn, OpenGL ES on the GTX 950M and no audio output. Its main-thread time uses CLOCK_THREAD_CPUTIME_ID. It is not a matched baseline for Vita3K or the ARM target. Keep the CPU46 stable build and all hardware experiments separate.

| Local kit | SHA-256 |
|---|---|
| VTMB-Architecture-RU.zip | `c73cec3745921189f591c07d8387ae8efc546037b6f771d259d51a47c202b372` |
| VTMB-Architecture-EN.zip | `5396d809480e3b2456f9c4763480f749850da6a1cc14e4b7f1f5110dba864699` |

### Rejected Dynarmic comparison

[The mode pair](backend-pair.json) has identical eboot and game settings. The logs confirm the same Vita3K version and double-buffer memory mapping, with CPU optimisation true and false respectively. The false run recorded through present 420 before the launcher timeout. The original 361–480 window is incomplete. Both fallback windows have 120 consecutive gameplay frames. Average draws were 914.77 and 911.74. Both sampled 235 model calls per frame and had mains power. The false run reached 2,400 MHz on the host, below the 2,500 MHz screen. The raw mean intervals are 102.70 and 1,028.53 ms. The comparison was rejected. No gain, ratio, absolute JIT tax or hardware prediction is assigned. Both modes use Dynarmic. Run `python3 tools/vita_benchmark/backend_pair.py --start 240 --end 360` to reproduce the rejection from the preserved logs.

## Whole-scene validation

The Iterator CITY smoke run completed 600 presents. The final 240 averaged 71.17 ms with 469.4 draws. Screen processing accounted for 44.60 ms, server simulation 23.04 ms and client stages 2.46 ms. The model callback averaged 15.62 ms across 16 sampled frames. One draw took 264.42 ms. The coarse 98-tile image test against the archived CITY reference flagged no changed regions. This run lacked a paired control and host frequency capture. A screenshot cannot validate event ordering or exclude intermittent faults.

### What the ARM counts establish

[The collision fixture](guest-trace.json) follows a point hit through three guest routines. The inner clip performed 896 predicate-passing ARM instructions, including 318 memory instructions and 104 VFP conversions. Only 191 of those memory instructions addressed the simulated guest region. This is a different kind of work from the server iterator where two round trips can be removed entirely. The full-frame split among register traffic, memory helpers, dispatch, ABI transitions and bookkeeping remains unknown. Analysing sampled wrapper times as if they were transition costs would include their engine callees. No percentage of frame time is assigned to these overlapping categories.

### Linux workload checks

[The original stand run](linux-scenes.json) completed both maps on the Linux x86-64 build. CITY used the stock start and averaged 5.25 ms of main-thread CPU time. BEACH averaged 17.74 ms. These are exploratory host timings. They exclude loading from the window only by a fixed warmup and have no camera evidence. The second setup mounts copies of both RU maps with the emulator spawn fixture in a private namespace. The frame 400 image still showed a graph rebuild message in CITY. The shell was edited during that preliminary run and returned a parsing error after both game processes completed. The run is excluded.

[The warmed RU run](linux-camera.json) used 1,200 warmup frames and 240 timed frames per scene. Both fixture files matched the corresponding emulator sandbox BSP byte for byte. The frame 1150 screenshots show the expected street and tunnel without loading overlays. Linux exhibits different lighting, textures and character poses. The outer command session ended with signal 15 during BEACH. The sandboxed child continued independently, wrote the complete timing window and reached the scripted end marker. Its exit code was unavailable. The report was recovered from the logs. Both scenes remain diagnostic only.

| Linux x86-64 | Main thread CPU ms | FPS | p95 ms | p99 ms | Worst ms |
|---|---:|---:|---:|---:|---:|
| CITY | 12.84 | 72.8 | 17.86 | 28.04 | 112.42 |
| BEACH | 18.15 | 48.7 | 45.76 | 49.72 | 54.83 |

The same Linux host already shows longer CPU time and uneven pacing on BEACH without Vita3K. This warrants keeping the scene in native replay tests. Different code generation, rendering paths, asset state and timing prevent subtracting these numbers from the Vita3K frames.

### Matched BEACH diagnostics

[One emulator pair](iterator-beach.json) used the same emulator settings, active camera, RU command line, 240-frame window and graphics configuration. AC was present and minimum host frequency was 2,700 MHz in both runs. Median frequency was 2,800 and 2,700 MHz respectively. All 98 coarse image regions passed. Both builds sampled 235 model calls per frame.

| Metric | Instrumented CPU46 | Iterator |
|---|---:|---:|
| Mean frame, ms | 109.50 | 108.32 |
| FPS | 9.13 | 9.23 |
| 1% low FPS | 7.11 | 7.05 |
| p95 / p99, ms | 124.81 / 137.94 | 119.80 / 131.78 |
| Worst frame, ms | 145.14 | 153.88 |
| Server, ms | 20.99 | 20.90 |
| Screen, ms | 86.08 | 85.04 |
| Draws | 913.59 | 912.42 |
| Triangles | 184,687 | 184,659 |
| Peak newlib, KiB | 10,187 | 10,191 |
| Peak CDRAM pool, KiB | 58,510 | 58,558 |

The observed 1.18 ms difference (1.08%) lies mostly in screen time, outside the modified server traversal. Server time differed by just 0.098 ms. The candidate had a worse 1% low and a longer worst frame. The minimum free user and CDRAM values were unchanged at 3,072 and 1,024 KiB under the emulator's 251 MiB configuration. This single comparison provides no evidence of a substantial server gain. Keep the hardware candidate separate. Do not extend these getter substitutions.

The next decision depends on physical timings. If the screen stage dominates there too, the first boundary to isolate is the complete client render callback including particle traversal and studio pass preparation. It accounts for work beyond the individual arithmetic kernels. Preserve material callbacks, child spawning, RNG consumption and entity order when recording a replay. The measured server and client dependency chain rules out simply running both on independent guest CPU objects.
