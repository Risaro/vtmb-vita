# Resume VTMB Vita performance work

Read `perf/optimization-state.json` for the latest experiment and executable command. Check `git status --short`, `perf/RESULTS.md` and `perf/summary.json` before rebuilding. Preserve the existing game data, saves, captures and matching binaries. Keep proprietary modules, VPKs, logs, disassembly and screenshots local.

## Scene checkpoint after CPU46

Continue on `experiment/scene46`. Keep `hardware/architecture46`, `baseline/cpu46` and the separate compiler worktree intact. Read [the scene evidence](perf/SCENE.md) and [the integration requirements](perf/SCENE_INTEGRATION.md). The independently verified ARM ELF and both VPKs are under `build/bench/scene46b`. Never distribute or select scene46a. Visibility reuse failed its differential check. Use the existing scene46b ELF unless its hashes change.

All timing runs require `/tmp/vtmb-vita-benchmark.lock` and a host free of compiler work. The runner below monitors both. Choose a new label on every launch. Keep the scene sandbox separate from the earlier architecture experiments. If the launcher stops on a conflict, do not rank the interrupted interval.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
(cd build/bench/scene46b && sha256sum -c artifacts.sha256)
sha256sum build/bench/VTMB-scene46b-*.zip
python3 tools/vita_benchmark/scene_idle.py scene46b BEACH verify scene46b_verify_next
python3 tools/vita_benchmark/scene_report.py build/bench/runs/scene46b_verify_next/log.txt BEACH --environment vita3k > build/bench/scene46b_verify_next.json
```

Check the guard result, model index matches, checked poses, one active view, map generation and zero mismatches. Reuse requires verified hits. Run `device46 BEACH control`, `scene46b BEACH observe` and `scene46b BEACH reuse` with different labels through scene_idle.py. Compare using `python3 tools/vita_benchmark/scene_compare.py BEACH CONTROL_LABEL REUSE_LABEL`. Repeat on CITY. Separate fresh CPU46 control captures from older reference data. Do not rank diagnostic packages as production. For the physical protocol see [the device instructions](perf/SCENE_DEVICE.md). No combined build is permitted before separate successful trials.

## Execution architecture and device builds

The current branch is `hardware/architecture46`. Review [execution evidence](perf/ARCHITECTURE.md), [the device instructions](perf/DEVICE.md), [the scheduler and server audit](tools/native/server-architecture.md) and [the backend audit](tools/native/backend-audit.md). All earlier branches remain available. Treat their rejected results as emulator decisions. The hardware result remains open. Do not rank the instrumented VPKs as releases.

The two local kits are `build/bench/VTMB-Architecture-RU.zip` and `build/bench/VTMB-Architecture-EN.zip`. Each holds both VPKs, camera scenario configs and the symbol hashes. The physical run is the next release check. Use the same language, test profile and config in each pair. The earlier CPU46 package remains unchanged. Keep proprietary code, assets, ELF, VPK and ZIP files local.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
for id in cpu46 device46 iterator46; do
    (cd build/bench/$id && sha256sum -c artifacts.sha256)
    sha256sum --quiet -c build/bench/$id/modules.sha256
done
python3 tools/native/server_audit.py build
build/a02/env/bin/python tools/native/test_server_iterator.py build/guest46/vita/vampire.o
build/a02/env/bin/python tools/native/iterator_metrics.py >build/bench/iterator-check.json
cmp perf/iterator-metrics.json build/bench/iterator-check.json
cc -std=c11 -Wall -Werror -Iruntime tests/arch_windows.c -o build/bench/arch_windows
build/bench/arch_windows
python3 -m unittest discover -s tests -p 'test_vita_*.py'
```

Only in a fresh workspace with the matching CPU46 inputs, use these commands to create a new kit. The second build creates an exclusive new guest object directory. Do not overwrite local results or point a compiler at shared symlinks.

```sh
sh tools/vita_benchmark/build_hardware.sh baseline
sh tools/vita_benchmark/build_hardware.sh iterator
python3 tools/vita_benchmark/hardware_kit.py
```

For host revalidation the solver needs clang, GCC multilib, original PE, translated IR and x87opt. The scene runner needs the 27 x87d Linux guest objects, local game files, fonts, libEGL and bwrap. The direct original x86 solver uses its own 32-bit process. Run one throughput test at a time. The combined emulator pair command requires a fresh label. It operates on a sandbox with its own Vita3K configuration, captures CPU optimization startup lines, and never updates user configuration.

```sh
python3 tools/vita_benchmark/model_host.py
python3 tools/vita_benchmark/arm_layout.py
OUT_DIR="$PWD/build/bench/linux-recheck" sh tools/vita_benchmark/linux_scenes.sh
python3 tools/vita_benchmark/linux_report.py build/bench/linux-recheck
OUT_DIR="$PWD/build/bench/linux-camera-recheck" MATCH_FIXTURE=1 WARMUP=1200 CAPTURE_EVERY=1150 sh tools/vita_benchmark/linux_scenes.sh
python3 tools/vita_benchmark/linux_report.py build/bench/linux-camera-recheck
sh tools/vita_benchmark/architecture_pair.sh arch_recheck
```

The second Linux command reuses the staged RU seed and mounts a temporary copy of each BSP read-only in a private namespace. Compare the logged BSP hashes and inspect both frame 1150 images before interpreting results. The 400-frame RU CITY warmup showed a loading overlay. Keep the 240-frame window clear of screenshots. Do not rank any Linux runs against the handheld builds.

The preserved Dynarmic pair has a rejected alternative interval. The disabled arm timed out before 480 frames and the alternate window failed the clock gate. Do not retry under the same conditions. For a backend-only follow-up on a stable host, allow at least 900 seconds, preserve the original frame window in both arms and require the startup CPU Optimisation line. No backend switch can turn the ARM binary into native Linux code.

## Checkpoint after edges46

The hot guest experiment failed BEACH pacing. Keep the shipping reference on CPU46. The next device command assumes the physical device gate below has produced `build/device/city.log`. No physical run is available here. Do not use Vita3K logs in that directory.

For further engine experiments, start a clean branch from `baseline/cpu46`. Keep the reporting scripts from this branch in a separate checkout. The largest unresolved questions are the full particle simulation including callbacks at 200CC960, model material pass execution at 2C01A690 and the native callees of GameFrame at 1011ABC0. Check the existing [Vampire transfer map](perf/vampire-markers.json) before selecting any new replacement. Require a measured phase cost large enough to remove at least 6.43 ms in CITY or 10.67 ms on BEACH. Preserve the serial order of entity callbacks, RNG and particle retirement. Avoid repeating the three rejected trials unless the implementation or test conditions change.

## Latest guest experiment

Use `experiment/guest-hot46` for the latest evidence. Keep `baseline/cpu46` and the existing VPKs intact. The generator switch defaults to off. Read [the experiments](perf/ENGINE.md) before choosing new work. Run the following in the repository root to verify the existing binary pair. The report returns 1 for a timing gate failure. An exception means the comparison is incomplete.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
sh tests/x87_hot_edges.sh
build/a02/env/bin/python tests/check_bsp_edges.py >build/bench/bsp-recheck.json
cmp perf/bsp-edges.json build/bench/bsp-recheck.json
python3 tools/native/vampire_markers.py >build/bench/server-recheck.json
cmp perf/vampire-markers.json build/bench/server-recheck.json
python3 tools/vita_benchmark/engine_report.py --build edges46
```

Only in a fresh checkout with the same archived CPU46 build and guest46 inputs, use `sh tools/vita_benchmark/build_edges_trial.sh`, then `sh tools/vita_benchmark/isolate.sh edges46 edges46 server`. The last argument selects both full scenes in CITY then BEACH order. The server bridge is absent from this binary. Never build through an existing shared object symlink.

## Native engine experiments

Earlier kernel and server results are on `experiment/native-engine46`. Keep CPU46 and its VPKs intact. Read [the engine measurements](perf/ENGINE.md), [the ARM audit](perf/arm-sites.json) and [the trial report](perf/native-engine.json). The combined track and constraint trial failed frame pacing. It remains isolated. The server trial changed the Vampire guest object and normalized a runtime assertion path. It failed both pacing gates. Keep both trials out of release builds.

Use these checks for the existing captures. The engine report returns 1 for the recorded regression. A missing measurement or mismatched workload must be investigated before accepting any candidate.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
sh tests/x87_native_gate.sh
PYTHON=build/a02/env/bin/python sh tests/particle_fast.sh
sh tests/model_fast.sh
python3 tools/vita_benchmark/engine_report.py
python3 tools/vita_benchmark/engine_report.py --build server46
```

For a fresh build with local guest46 inputs and no existing output directories use `sh tools/vita_benchmark/build_native_trial.sh`. The two independent mask bits select track updates and model constraints. Verify the branch at `build/bench/laneA` contains a282a04 before a fresh `sh tools/vita_benchmark/build_server_trial.sh`. The latter checks all additional native hooks against the CPU46 list. Keep the original sentinel for all unrelated indirect calls. Never reuse build labels for a different binary.

## Current diagnostic branches

Keep the release reference at `baseline/cpu46` (830ae91). The runtime on `master` has the same tree. The sampling runtime is preserved on `profile/coordinator` at 8ab0c98. The latest analysis scripts are on the experimental branch. Read [the timing tables](perf/breakdown.md) and [the saved state](perf/optimization-state.json). All diagnostic captures are excluded from release rankings. No physical device was measured in this stage.

Use the current repository and existing artifacts first. These commands check completed runs and resume missing ones. The disposable Vita3K profile, game installation, VitaSDK and LLVM setup are described below. Keep the host plugged in. Avoid concurrent compilers or other benchmarks during measurements. Keep any interrupted capture and its corresponding TSV under a distinct archive name before retrying.

```sh
set -e
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
for id in cpu46 phases46 attrib46 lanes46; do
    (cd build/bench/$id && sha256sum -c artifacts.sha256)
    sha256sum --quiet -c build/bench/$id/modules.sha256
done
sh tools/vita_benchmark/breakdown.sh
sh tools/vita_benchmark/isolate.sh lanes46 lanes46 tree
python3 tools/vita_benchmark/stack_report.py lanes46 lanes46_BEACH_call_tree lanes46_CITY_call_tree
sh tools/vita_benchmark/isolate.sh attrib46 attrib46 beach
sh tools/vita_benchmark/phase_report.sh
sh tools/vita_benchmark/test.sh
```

The phase build overlays `8b5b773` from profile/laneA and `45cfa72` from profile/laneC on coordinator commit `465b45c`. The attribution build uses `7bb1b66` for C and the runtime at `9ae7f81`. The current lanes46 stack build uses the generator on profile/laneB with thread stack range checks and per-thread accounting. The superseded stack46 reader lost 29,378 of 45,712 game ticks on BEACH. Do not mix samples from different readers. The first tree46 build used the previous runtime at `9ae7f81`. Its sample window ran nearly ten times slower. The partial result is deliberately excluded. Use the saved source snapshots and manifests for exact comparisons. Keep any new builds in fresh directories. When recreating the setup with no profiling builds present, first prepare guest46 as described below, then run the following from the coordinator with the lane branches available.

```sh
git worktree add --detach build/bench/laneB deec7e7
(cd build/bench/laneB && mkdir -p build/tools && sh tools/x87/build.sh && sh tests/x87_tree.sh)
PROFILE_A=8b5b773 PROFILE_C=45cfa72 X87_OUT=guest46 sh tools/vita_benchmark/build.sh phases46
PROFILE_A=8b5b773 PROFILE_C=7bb1b66 PROFILE_ELF_ONLY=1 X87_OUT=guest46 sh tools/vita_benchmark/build.sh attrib46
sh tools/vita_benchmark/build_tree.sh lanes46
```

The tree sampler covers translated engine, StudioRender, MaterialSystem and shaderapidx9 functions and selected runtime and D3D9 sources. It samples both lanes over presents 360–540. Waits, callbacks, uninstrumented children and probe overhead affect the estimates. Treat tail transfers as replacements of the current stack entry. Validate the symbol slide, lost samples and stack errors before using the rankings. To collect ARM disassembly against uninstrumented CPU46 use a fresh output directory with `python3 tools/vita_benchmark/hot_arm.py build/bench/cpu46/vtmb.elf build/bench/arm-next build/bench/runs/lanes46_{BEACH,CITY}_call_tree/tree.json` in Bash or Zsh. Keep raw disassembly local. For the isolated instruction-count fixture see [the BSP trace](tools/vita_benchmark/guest_trace.md).

## Earlier CPU35–46 series

The interrupted CPU40 run ended at frame 300. Keep its power log and use the completed AC replacement city40ac. CPU46 passed both CPU45 comparisons with the 64-slot cache. It saved 5,376 bytes of linked text. The CITY average rose by 4.39% in one trial and BEACH by 0.09%. NPCs and HUD state differ across CITY captures. The 512-slot table cut locked checks in both maps but failed BEACH tail latency. Leave 64 slots selected.

The current runtime is CPU46. CPU47 failed the first CITY 1% low check. Its geometry slot shortcut is isolated on `experiment/cpu47-paging`. It skipped 1,162,050 list visits during each CITY run. The first matched load took 42.012 s for CPU46 and 42.187 s for CPU47 from the first BSP read to camera activation. The host switched to battery during pack45_packed_half and returned to AC near the end of paging47_BEACH. The AC-only retry is recheck47_BEACH. Keep the interrupted retry log under recheck47_BEACH_interrupted. The reversed CITY pair is reverse47_CITY followed by reverse46_CITY.

Start with these checks on the existing local artifacts. The next release test requires a physical GameOS Vita. Follow the device gate below using the same build and a separate save profile. Verify the memory log before interpreting FPS. With no device attached, isolate the guest and renderer using the diagnostic modes below and confirm each mode took effect before using timings.

```sh
set -e
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
(cd build/bench/cpu46 && sha256sum -c artifacts.sha256)
sh tools/vita_benchmark/replay.sh cpu46 cpu46replay
sha256sum --quiet -c build/bench/cpu46/modules.sha256
sh tools/vita_benchmark/test.sh
```

If revisiting geometry after new evidence, `sh tools/vita_benchmark/paging_ab.sh repeat47 forward` uses the archived binaries. Check build/bench/repeat47.json, logs and screenshots. Use a fresh series label and reverse order for replication. The `[paging]` counter covers loading through frame 600. It counts list nodes skipped during slot searches. Check `[geometry]` for evictions and restores and `[mem]` for free kernel pools.

In the reverse CITY pair, CPU46 drew 125,935 triangles per frame and CPU47 drew 119,021. Server phase samples averaged 25.1 and 20.1 ms across their separate phase windows. Inspect `workload_flags` in perf/pairs.json when either draw count or triangle count changes by more than 5%. Differences suggest reviewing the workloads before attributing a speedup.

The comparison command exits 1 on timing or visual regressions and on observed battery samples with `--host`. Add completed labels, pairs and host logs to the checkpoint. Place labels before `--host` in the refresh command. Keep incomplete directories under unique names. Use `sh tools/vita_benchmark/cache_ab.sh cpu45 repeat45 reverse` for the cache replication.

## Latest experiments

Use `perf/pairs.json` for like-for-like checks. The table in `perf/RESULTS.md` compares with CPU35 across settings. Neither table establishes hardware performance. Every run in the current comparison uses 854×480, three MiB fenced segments and vertex constant reuse. The numbered packages are local under `build/bench`.

| Build | Change | Launch options |
|---|---|---|
| trig01_control | Regenerated engine with TOP metadata | `--ring 3 --reuse` |
| trig01_paired | Paired FSINCOS lowering | `--ring 3 --reuse` |
| cpu40 | Control guest with compact stream offsets | `--ring 3 --reuse` |
| cpu41 | CPU40 guest with direct GXM float constant uploads | `--ring 3 --reuse --direct-uniforms` |
| cpu42 | CPU41 with shaderapidx9 zero-byte REP tail removal | `--ring 3 --reuse --direct-uniforms` |
| cpu43 | Reuse the parent directory probe across particle misses | `--ring 3 --reuse --direct-uniforms` |
| cpu44 | Shorter REPE CMPSB loop | `--ring 3 --reuse --direct-uniforms` |
| cpu45 | Cache traffic and longest draw per window | Add `--cache-slots 64` or `--cache-slots 512` to CPU44 options |
| cpu46 | Cold, nonreturning SIMD trap declaration in engine | CPU45 options with 64 slots |
| cpu47 | Constant-time append for contiguous geometry slots | Same as CPU46 |

The trig01 launches used the same archived LLVM inputs as the offline measurement. Both runtime source manifests match. Paired FSINCOS exceeded the CITY average and p95 regression thresholds and the BEACH p99 threshold. Keep it disabled. Direct GXM constant uploads require `BL_DIRECT_UNIFORMS=1`. The logged staging bytes count the intermediate copy avoided. They do not measure GPU memory usage. CPU42 uses a separate guest build with `X87_REP_TAIL=1` for shaderapidx9. It leaves the full DWORD copy and skips a proven zero byte count. The other 26 modules match CPU41.

CPU45 and CPU46 use the native runtime at 823c5b4, restored at b71449b. To rebuild with existing guest objects use `X87_OUT=guest46 JOBS=2 sh tools/vita_benchmark/build.sh cpu46_local`. Compare runtime and third_party entries in its source manifest with build/bench/cpu46/source.sha256. The build script changed at c9ee80c to normalize compiler macros. CPU46 originally embedded the build directory in an assertion path in bl_gdi.o. The earlier cpu46final rebuild used another path and produced a different eboot. The replay script recovers the original prefix, checks ELF, VELF, eboot and every VPK member, and accepts fresh labels for independent builds. The original cpu46 package has the matching capture hashes. CPU47 needs the isolated branch with the same guest objects.

For an independent rebuild of the CPU42 guest module, use a fresh output directory and LLVM 23. The trace command needs Unicorn 2.1.4 in the indicated local environment. It models REP and COM calls and checks the actual ARM function, resulting guest registers, shadow data and device upload arguments.

```sh
set -e
export PATH="$HOME/vitasdk/bin:$(dirname "$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config | tail -1)"):$PATH"
sh tools/x87/build.sh
sh tools/x87/test_rep_tail.sh
out=guest42_repeat
test ! -e "build/$out"
X87_OUT="$out" X87_VERIFY=1 X87_REP_TAIL=1 LLC_JOBS=2 sh tools/x87/build_x87.sh vita shaderapidx9
for obj in build/trig01_control/vita/*.o; do
    case "$obj" in */shaderapidx9.o) continue;; esac
    ln -s "$PWD/$obj" "build/$out/vita/"
done
build/a02/env/bin/python tools/x87/trace_constant.py build/guest38/vita/shaderapidx9.o "build/$out/vita/shaderapidx9.o"
X87_OUT="$out" JOBS=2 sh tools/vita_benchmark/build.sh cpu45_repeat
```

For CPU46, use the CPU45 runtime and change only engine.o. The flag is off by default. Keep the executable, manifest, and symbols matching each captured label.

```sh
set -e
sh tools/x87/build.sh
sh tools/x87/test_traps.sh
out=guest46_repeat
test ! -e "build/$out"
X87_OUT="$out" X87_COLD_TRAPS=1 X87_VERIFY=1 LLC_JOBS=2 sh tools/x87/build_x87.sh vita engine
for obj in build/guest42/vita/*.o; do
    case "$obj" in */engine.o) continue;; esac
    ln -s "$PWD/$obj" "build/$out/vita/"
done
X87_OUT="$out" JOBS=2 sh tools/vita_benchmark/build.sh cpu46_repeat
sh tools/vita_benchmark/traps_ab.sh cpu45 cpu46_repeat visit45 repeat46
```

For new captures use unique labels, then run `python3 tools/vita_benchmark/pairs.py CONTROL/CANDIDATE --output build/bench/check.json`. The comparison checks the captured configurations, frame window, map, broad screenshot changes and the 5% timing gate. Review the PNGs for particles, HUD and fine texture errors as well. A timing regression returns 1. Use the full commands in the checkpoint to preserve historical comparisons.

The marker at loc_200CC960 tracks recursive particle updates including bounds and children. The loc_200CE380 marker tracks interpolation. Run `python3 tools/native/beach_particles.py` for the asset audit. The emulator's case-sensitive staging differs from a typical case-insensitive installation. The loose patch emitter refers to an unresolved rainfog child. Keep all original game files unchanged. The optional modes `rain_full`, `rain_half` and `rain_quarter` stage a temporary mixed-case copy of the packed emitter inside the sandbox, with all three children. Compare those modes only against each other. Check the rates in rain.json and confirm lookup of the intended emitter. If interrupted with a .rain-fixture marker, compare its digest with the temporary Rain_Box_emitter.txt in the disposable profile before moving either file aside. Preserve the lowercase patch file.

The mixed-case loose emitter showed much less rain even at the original rate. Use `sh tools/vita_benchmark/packed_rain.sh cpu45 pack45` to check the original archive lookup. Each mode gets an independent profile under build/bench/sandbox-packed_full or sandbox-packed_half. Only the newly cloned packed_half profile gets a fixed-length edit. Check rain.json, the three child lookups and screenshots. Both modes are diagnostics excluded from the FPS ranking. The half-rate screenshot has very little visible rain. The separate `--mode particle_half` test passes `+particle_scale 0.5` without changing archives or other settings. A boot command confirms the request only.

## Environment and builds

Use the repository root, an existing local game checkout and the SDK setup in [Vita installation](docs/VITA_INSTALL.md). The reference SDK commit is b64566ac2ccc62e7fa6e801b0fbd1fea09a23b0e. The local PS Vita knowledge base is at `../.vita-kb`, revision 84a1ed8. Confirm API definitions in VitaSDK headers. Code generation used LLVM 23 and VitaSDK GCC 15.2.0 with the ARM hard-float ABI. The native backend is Direct GXM. The D3D9 compatibility layer runs the guest API on the producer thread and submits GXM commands on the render thread.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$PATH"
sh tools/vita_benchmark/test.sh
python3 tools/native/audit_replacements.py --source-only
(cd build/bench/cpu37 && sha256sum -c artifacts.sha256)
sha256sum -c build/bench/cpu37/modules.sha256
```

The following build examples require all 27 translated objects under `build/x87cpu35/vita`, base modules, exports, aliases and generated tools. Each command needs a fresh label. The build directory contains the copied runtime, hashes, compiler output, ELF, VELF, eboot and two validated GameOS packages. Use separate shells for builds and captures. Do heavy builds outside timing windows.

```sh
BASELINE=1 JOBS=2 sh tools/vita_benchmark/build.sh ref35_new
JOBS=2 sh tools/vita_benchmark/build.sh candidate_new
```

The reference takes runtime 897d55f and only the two frame measurement files from b9c5ebb. The existing reference is `build/bench/base/build/vita-gameos/eboot.bin`. CPU36 and CPU37 both used x87cpu35. CPU38 and CPU39 used guest38 with a new shaderapidx9 object. CPU39 also corrected the saved TOP order in the runtime FRSTOR helper. The new TOP metadata takes effect when the guest is regenerated. Keep the same native thunks, register layouts and strict helper fallbacks. For a single-module experiment, leave all other objects untouched.

```sh
sh tools/x87/build.sh
sh tools/x87/test_top.sh
LLC_JOBS=2 sh tools/x87/compare_module.sh shaderapidx9
mkdir -p build/guest_test/vita
for obj in build/x87cpu35/vita/*.o; do
    case "$obj" in */shaderapidx9.o) continue;; esac
    ln -s "$PWD/$obj" build/guest_test/vita/
done
X87_OUT=guest_test LLC_JOBS=2 X87_VERIFY=1 sh tools/x87/build_x87.sh vita shaderapidx9
X87_OUT=guest_test sh tools/vita_benchmark/build.sh candidate_guest
```

Use a new guest directory each time. Never regenerate into a path with a symlink to a known good object. `X87_NOTOPRANGE=1` disables the new LLVM range metadata. [EFLAGS experiments](tools/flags/README.md) stay offline. [Build probes](tools/vita_benchmark/codegen.md) cover ARM and Thumb code sizes. The command `PYTHON=build/a02/env/bin/python sh tools/vita_benchmark/pack.sh` uses Unicorn 2.1.4 to compare unaligned DXT data against CPU35. Static code size and emulated instruction counts cannot predict hardware FPS.

## Vita3K

Start from an existing, configured `build/emulator/isolated/{home,profile}` with firmware, VTMB00001, fonts and staged `ux0/vtmb/Unofficial_Patch_RU`. The runner clones that seed on first use, replaces only the sandbox eboot, and saves each configuration, log and result under `build/bench/runs/<label>`. It uses a private X display, muted SDL output and the existing Vulkan configuration. Set `--xvfb` to an installed Xvfb or the path below. ImageMagick provides screenshots. With no Xvfb, use an existing display. The harness stops its emulator at frame 600. Normal exit, saving and long-term stability require additional tests.

```sh
bench=tools/vita_benchmark
xvfb="$PWD/build/emulator/isolated/usr/bin/Xvfb"
for scene in CITY BEACH; do
    python3 "$bench/run.py" --xvfb "$xvfb" build/bench/cpu37/eboot.bin "$scene" "${scene}_repeat" --ring 3 --reuse
done
python3 "$bench/report.py" compare build/bench/runs/city35/result.json build/bench/runs/CITY_repeat/result.json --json build/bench/city-diff.json --markdown build/bench/city-diff.md
python3 "$bench/dashboard.py" build/bench/runs/*_repeat/result.json
```

Use `series.py` with the full ordered label list in the checkpoint to update the running table. Comparisons exit 1 if average FPS, 1% lows, p95 or p99 worsen by over 5%. Alternate baseline and candidate at least three times with matching caches, frame windows, mod, cap and quality before attributing a speedup. Run cold loads separately. CPU35 used stock memory emulation, 251 MiB reported free user RAM, v-sync enabled and a 240 FPS guest cap. A 300 FPS experiment would require disabling the emulator limiter and verifying the guest cap separately in an isolated profile.

| Run | Switches |
|---|---|
| CPU35 | No additional switches |
| CPU36 | `--size 480x272 --ring 3 --reuse --stats` |
| CPU37 reduced and CPU39 | `--preset PERFORMANCE --stats --specialize` |
| CPU37 full and CPU38 | `--ring 3 --reuse` |

No preset retains the original resolution. `BL_INTERNAL_RES` accepts 960x544, 720x408, 576x328 and 480x272. `BL_PRESET` accepts QUALITY, BALANCED and PERFORMANCE. Individual settings take precedence. PERFORMANCE lowers geometry detail, face distance, shadow and light settings and particle density. Inspect rain, translucent surfaces, shadows and HUD before accepting reduced quality. `BL_RING_MB=3` changes the existing six MiB allocation to two fenced segments. `BL_VS_REUSE=1` permits consecutive matching constant buffers. `BL_GXM_SPECIALIZE=1` builds variants without inactive alpha and fog operations. Remove the overrides to restore the baseline settings.

CITY uses an isolated entity-lump spawn at -1800 140 -95 in sm_hub_1. BEACH uses the original sm_pier_1 spawn. Input stays idle. NPC activity and frame timing can vary. The other scenario commands are MENU, EMPTY_SCENE, HIGH_OBJECT_DENSITY, HIGH_OVERDRAW and STREAMING_TRANSITION. They use menu startup, cvars, alternate spawn points or a timed changelevel. Verify camera and scene contents before interpreting any diagnostic. Confirm that both maps loaded for a transition. The `--mode` options are production, no_render, paused, world, static, dynamic, unlit, no_shadows, no_water and reduced. They request Source settings. A guest build may ignore cvars, and suppressed presents can time out. Check counters, images and simulation advance. Only complete CITY and BEACH production runs enter the ranking.

For native profiling, use a matching `X87_PROF=1` module set and `--profile`. Run `python3 tools/native/hotspots.py build/bench/runs/LABEL build/bench/PROFILE_BUILD --asm`. ELF and eboot must be from the same link. Marker counts include native callees and waits. The old `build/vita-gameos-prof35` supports markers without individual frame batches. Its timing result will be incomplete. Never count that score. The last logged GXM frame identifies the sample interval approximately. Check marker coverage before selecting a replacement. Preserve guest ABI, exception behavior and side effects. Keep PMU off on retail firmware.

## Latest guest profile

The separate BEACH marker run is at `build/bench/runs/beachprof`. The top marker loc_200CC960 received 3695 of 28212 samples. This includes nested work. Its ARM dump contains two calls to bl_x87_fsincos. The experimental generator keeps both outputs in LLVM values when the next two calls consume them as floats. It retains double-precision libm calls. Unset X87_SINCOS for the original helper. Only trig01_paired includes this experiment.

```sh
sh tools/x87/build.sh
sh tools/x87/test_sincos.sh
sh tools/x87/measure_sincos.sh
```

Use these commands only to reproduce or revalidate the offline measurements. For a fresh gameplay A/B, use fresh directories with identical objects except engine. Build both arms from the same generator to isolate the FSINCOS change. Keep aliases and source inputs identical. Confirm the new module is actually in the link by checking each modules.sha256.

```sh
sh tools/vita_benchmark/engine_ab.sh trig02
```

This command builds and tests both arms at CPU37 full settings. Use a new label for each fresh build. Repeat timing with the existing binaries in alternating order. Explicitly check particles, audio, HUD, NPCs and transitions. Separate emulator log warnings from guest crashes. CPU35 and subsequent runs report host SIGSEGV lines during execution and a dropped 32×32 texture relock warning. Investigate with the matching symbols and texture tracing. Runs that reached frame 600 establish only short-run behavior.

## Physical device gate

1. Use a dedicated test profile on the intended GameOS Vita. Back up saves and configuration. Verify the package, its eboot hash and matching ELF. Use the existing GameOS installation procedure. Verify GameOS is active in the boot log. Omit the emulator's BL_GAMEOS=0 and BL_VITA_USER_MB overrides.
2. Merge [the test keys](perf/cpu46-gameos.txt) into the device configuration for CPU46 or CPU47. In `ux0:data/vtmb/config.txt` set BL_GXM=1, BL_FRAME_STATS=1, BL_BENCH=1 and BL_BENCH_MODE=production on separate lines. Choose a separate writable BL_DATA_DIR. Match the mod and map. Use the same test save and camera across physical runs. Leave the retail BSP untouched. Archive the save identifier, configuration, resolution, battery, clock and thermal conditions.
3. Check actual allowed and assigned CPU masks and kernel free memory before and after the guest heap. Keep thread, stack and driver headroom. The historical mask 0xf and 367 MiB free before a 324 MiB guest allocation apply to that launch only. Check GXM reservations, peak live allocations, scratch flushes, queue waits and pressure independently. Mappings overlap. Do not sum pools and their contents.
4. Capture at least three warm runs of each scene and separate cold starts. Copy log.txt and stderr.txt before restarting. Inspect frame intervals, loading stalls, shader misses, audio, input, camera pans, fog, rain, water, shadows, missing geometry, combat, transitions, suspend, resume and save/load on a test slot.
5. Process each log with a distinct build ID. Repeat with BEACH. Keep per-device comparisons separate from Vita3K.

```sh
python3 tools/vita_benchmark/report.py summarize build/device/city.log --environment hardware --scenario CITY --build device_city_a --json build/device/city.json --markdown build/device/city.md
python3 tools/vita_benchmark/dashboard.py build/device/city.json
```

Require sustained 30 FPS or better in both scenes, consistent frame times near or below 33.33 ms, safe memory headroom and no functional regressions. Inspect the 1% tail, worst frames and long sessions. GPU execution, CPU-exclusive durations and exact object counts remain unavailable where the runtime has no source for them.
