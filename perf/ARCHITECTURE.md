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

Vita3K v0.2.1 4836-51b2c0be5 uses Dynarmic A32 JIT on this PC. Both the translated guest engine and the native ARM implementation pass through this backend. The test changes cpu-opt in isolated copies of the emulator configuration. It checks the startup log and underlying executable digest. The switch changes optimization and direct guest memory access together. Neither setting bypasses emulation. The difference between x86-64 Linux, Vita3K and a physical Vita cannot be assigned to one cause using these measurements.

The planned interval was presents 361–480. The disabled run reached its first active camera at 228.53 seconds. At frame 240, before the next 120 frames were collected, a fallback of presents 241–360 was selected for both runs if the 480-second launch limit prevented completion. The original window status must remain in the report. Require active camera before the window, no loading or crash, complete consecutive frames, unchanged configuration except cpu-opt and at most 5% difference in draws, triangles and sampled model calls. Require AC and a 2.5 GHz floor in the sampled host clocks. The timer for the next replay is 900 seconds.
