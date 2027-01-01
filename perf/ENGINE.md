# CPU46 engine investigation

## What the measurements support

The full-frame CPU46 references use the fixed idle camera at 854 × 480 and the same 3 MiB ring, 64 model cache slots, vertex constant reuse and direct uniform writes. [Full-scene and isolated timers](breakdown.md) place screen processing and server work first. Eliminating all draw encoding still leaves 97.58 ms on BEACH and 60.65 ms on CITY. Skipping physical draws has no demonstrated benefit on BEACH in the separate command-packing build. These tests run inside Vita3K.

The [instrumented rankings](stacks.md) count completed samples. The main lane resolved 25,491 of 25,491 ticks on BEACH. The window averaged 174.52 ms per frame on BEACH and 120.24 ms on CITY. The nominal CPU46 frame times are 106.68 and 64.28 ms. Instrumentation particularly distorts call-heavy paths, and an uninstrumented child contributes to its caller's self time. The rankings are leads. Their times cannot be subtracted from the baseline. Unmatched returns at the start include frames entered before sampling. The render lane often has no instrumented owner while sleeping. No claim about exclusive GPU time follows from this.

| Work | Evidence | Decision |
|---|---|---|
| Particle simulation | On BEACH, loc_200CC960 ranks first by guest self samples in both stack captures and the older marker capture. Its recursive scope includes integration, callbacks, children, collision, RNG and retirement. | Preserve side effects. Run the existing-track branch of loc_200CE380 natively with exact guest fallback for transitions. |
| Model preparation | The two full-scene BEACH timers agree within 0.22 ms on DrawModel, near 24 ms. Model processing produced 589 entries per frame. Studio pass traversal loc_2C01A690 and mesh loop loc_2C01D9F0 account for much of its instrumented scope. | The native prototype handles scalar point constraints at loc_2C002D90. Material callbacks still run before pass filtering. A zero-draw pass can have side effects. |
| Static transforms | loc_200E7C30 calls loc_200A6640. Static SetupBones at loc_200E78F0 already copies precomputed matrices and had about 0.3 ms inclusive in the instrumented BEACH window. | A second transform cache has little upside. The IDST prop flag is shared with some dynamic instances. Camera, visibility, model and lighting changes require invalidation before reuse across frames. |
| Screen dispatch | loc_2010E660 invokes VClient008 render callbacks. loc_2001C150 dispatches frame-stage notifications. MaterialSystem loc_10029C40 dispatches shader passes. | The callbacks include client work outside the sampled modules. Treat the parents as inclusive scopes. |
| Server | Engine 200F7E40 forwards through ServerGameDLL002 to Vampire 1011ABC0. The latter is already native. Its uninstrumented work contributes to the trampoline's apparent self time. | The server experiment on profile/laneA targets 1003BDD0 and 1003BAD0. It keeps the 101CD9E0 lookup in translated code and checks the exact two caller signatures. |

## Production ARM audit

[Static instruction sites](arm-sites.json) were extracted from the CPU46 ELF. Raw disassembly stays under build/bench/hot46. Candidate state references count accesses at offsets up to 112 through a register copied from R0 in the first 20 instructions. Register reuse can overcount and aliases can undercount. Stack-relative accesses include locals, so they cannot all be called spills. Counts cover every branch, including cold traps. Repeated references do not establish redundant loads across guest calls.

| Symbol | ARM instructions | Load/store sites | State candidates | SP-relative | Direct / indirect calls |
|---|---:|---:|---:|---:|---:|
| Particle simulation 200CC960 | 2381 | 1065 | 307 | 0 | 20 / 9 |
| Track advance 200CE380 | 991 | 403 | 145 | 2 | 10 / 0 |
| Brush clip 200305E0 | 577 | 222 | 61 | 19 | 0 / 0 |
| Static model 200E7C30 | 919 | 451 | 211 | 0 | 15 / 16 |
| Material dispatch 10029C40 | 625 | 350 | 179 | 0 | 12 / 20 |
| Physics think 1003BDD0 | 382 | 192 | 94 | 0 | 11 / 1 |

None of the 45 inspected production symbols directly called the TLS helpers checked by the audit. The 104 direct calls in the model solver are SIMD trap sites in a different branch. The scalar native path does not attempt to emulate that layout. The [pinned synthetic BSP trace](guest-trace.json) measures selected memory, flag and VFP operations under controlled inputs. It does not provide wall time for those operations in the game.

## Limits on concurrency and performance

Live entity iteration mutates shared time and may change the next handle. Constraint edges update shared endpoints in order. Particles can create children and consume RNG. Running these callbacks concurrently would change ordering or race the guest CPU. Only immutable inputs to independent model jobs could be prepared ahead of submission. Neither the observed cost of static transforms nor the available device evidence justifies a new worker pool. The renderer remains the sole GXM owner.

A 10% reduction requires about 10.67 ms on BEACH and 6.43 ms on CITY. Halving all 23.91 ms of serial DrawModel work in the diagnostic build would save at most 11.96 ms if everything else stayed fixed. Halving only its constraint solver cannot deliver that saving. The two native kernels test exact semantics and actual coverage. A release decision requires whole-frame results, repeated matched runs and the physical device gate.

## Native kernel trial

The uninstrumented trial used the production rendering settings. The only extra counter window covered frames 271–300 before the 361–600 comparison. On BEACH 348,375 of 371,706 track calls and 1,798 of 1,798 model solver calls used the native path. CITY recorded 2,286 of 2,831 and 1,346 of 1,346. The track path matched 2,795 guest ARM states and five fallback cases. The solver matched 2,051 host cases in both GCC and Clang. Synthetic active-track instructions dropped from 162,153 to 117,619 before entry guard cost. These isolated improvements did not carry over to whole frames.

| Scene | CPU46 ms | Trial ms | Saved ms | Time reduction | CPU46 → trial FPS | 1% low FPS | p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| BEACH | 106.68 | 109.25 | −2.57 | −2.40% | 9.37 → 9.15 | 8.28 → 7.23 | 120.36 → 125.68 |
| CITY | 64.28 | 64.67 | −0.39 | −0.61% | 15.56 → 15.46 | 9.98 → 9.03 | 96.69 → 106.73 |

[The comparison data](native-engine.json) include clocks, memory and screenshot checks. Both 1% lows failed the regression gate. CITY also failed p99. All 98 sampled image regions passed on each map. Small visual changes and gameplay effects still require manual inspection. ELF text decreased by 2,432 bytes and BSS grew by 200 bytes. BEACH scratch peak rose by 15 KiB. No new pool reservation was requested. Observations come from one pair per scene and the controls were captured earlier. Treat this as a rejection of the candidate, without inferring which of the two kernels caused the result. The branch remains isolated.

## Server module trial

In the [server comparison](server-engine.json), only the Vampire guest object was replaced. The hook list expanded from 11,980 to 11,982. The ELF contains both new native bodies and their thunks. The virtual lookup 101CD9E0 remains translated. There were no call counters in these timed runs. The two guarded signatures passed the bridge checks. We did not independently verify every resulting entity state.

| Scene | CPU46 ms | Trial ms | Saved ms | Time reduction | CPU46 → trial FPS | 1% low FPS | p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| BEACH | 106.684 | 106.689 | −0.005 | −0.005% | 9.37 → 9.37 | 8.28 → 7.31 | 120.36 → 124.27 |
| CITY | 64.28 | 64.81 | −0.53 | −0.82% | 15.56 → 15.43 | 9.98 → 9.23 | 96.69 → 103.01 |

Both runs passed AC, clock, scene workload and screenshot checks. Both failed the 1% low gate. CITY failed p99 too. BEACH scratch peak increased 3 KiB. Other reported pool peaks were unchanged. ELF text decreased 22,920 bytes, with identical data and BSS sizes.

The newer generator changed the sizes of 1,395 common translated functions in Vampire. The runtime sources match, though an assertion path in bl_gdi.o became 60 bytes shorter through macro prefix normalization. The numbers describe the entire binary. No causal estimate for the two handlers is available. The candidate stays isolated and CPU46 remains the device reference.

## Server marker attribution

The [archived Vampire counts](vampire-markers.json) use the earlier prof35 marker captures. The resolver matched 22,138 guest symbols against separate linked offsets for the module's normal and hot text. An exported function anchor resolves the module even when a different DLL uses the same guest address.

Of the 20 most frequently reported Vampire markers, 14 on CITY and 16 on BEACH write the marker and branch directly to a native thunk in four instructions. These markers account for 779 of 1,035 top-20 samples on CITY and 553 of 737 on BEACH. The largest two CITY entries transfer to 10027470 and 10027650. The first BEACH entry transfers to 10246300. The other entry tied for first, 1024A900, is a tree link accessor. A subsequent unmarked callee can inherit the marker. Individual windows report only the most frequent symbols. This evidence does not establish self times, CPU46 rankings or server-only execution. Replacing the apparent leaders as if they were expensive translated bodies would duplicate existing native work.

## Guest call specialization

The opt-in X87_HOT_EDGES pass at 3557226 uses the existing gameplay hot list. It clears size optimization on 1,056 hot guest functions, then lets LLVM inline selected direct calls before partitioning. The two measured caller and callee pairs are particle simulation with track integration, and BSP leaf traversal with brush clipping. Small hot callees share a bounded expansion budget. The pass skips indirect, recursive self and tail call sites. It cannot run alongside entry profiling or the native kernel gates.

The engine build inlined 543 calls. All other guest objects are shared with CPU46. The ordered runtime archive members and their payloads match CPU46. Archive timestamps differ. Text grew 85,568 bytes with identical ELF data and BSS sizes. Static size increased for 200CC960 from 9,540 to 13,640 bytes and for 20030AA0 from 1,420 to 4,444 bytes. Comparing the parent alone includes work formerly emitted in children.

All eight [Cortex-A9 instruction replays](bsp-edges.json) matched the CPU46 collision result bytes, brush state, preserved registers, EFLAGS and x87 status fields. The point hit used 1,169 versus 1,187 executed instructions. A masked point used 255 versus 249. Stores and reads of guest registers increased in every case. The inline pass did not eliminate the cost of materializing guest state at the surrounding boundaries. These fixtures cannot estimate cycle costs on the Vita.

| Scene | CPU46 ms | Trial ms | Saved ms | Time reduction | CPU46 → trial FPS | 1% low FPS | p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| BEACH | 106.68 | 105.02 | 1.67 | 1.56% | 9.37 → 9.52 | 8.28 → 7.55 | 120.36 → 123.15 |
| CITY | 64.28 | 64.10 | 0.18 | 0.28% | 15.56 → 15.60 | 9.98 → 10.44 | 96.69 → 94.27 |

[The complete captures](edges-engine.json) passed the AC and clock screen, had comparable geometry counts and showed no flagged image regions. BEACH averaged 911.87 draws on both binaries. Its measured median host clock differed by 116 MHz. The small mean differences in these single pairs do not establish an improvement. BEACH failed the 1% low gate. BEACH newlib, CDRAM pool and scratch peaks increased by 4, 48 and 5 KiB respectively, while mapped pool usage was unchanged. CITY peaks were unchanged. Do not combine pools into a total. No physical memory or gameplay gate has passed. Keep the switch off.
