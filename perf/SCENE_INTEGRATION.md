# Scene branch integration

The control source is `baseline/cpu46` at `830ae91`. The control measurement build is `device46` from the hardware investigation. `experiment/scene46` starts at `hardware/architecture46` commit `c952c99`. Keep the Claude worktree and every existing build directory independent. No integration branch is authorized until both candidates have independently validated improvements.

## Isolated build

Use this checkout with VitaSDK, the project's pinned LLVM tooling, GameOS SDK, installer cache, CPU46 guest object set and the user's own game files. Reuse an existing verified build when available. Run from the repository root and use fresh build and capture names. The commands below assume a populated build directory and the project's existing Unicorn environment.

```sh
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
bench=tools/vita_benchmark
lock=/tmp/vtmb-vita-benchmark.lock
id=scene46recheck
flock -w 120 "$lock" sh "$bench/test_scene.sh"
SANITIZE=1 flock -w 120 "$lock" sh "$bench/test_scene.sh"
flock -w 120 "$lock" sh "$bench/build_scene.sh" "$id"
flock -w 120 "$lock" build/a02/env/bin/python "$bench/scene_replay.py" "build/bench/$id/vtmb.elf" >"build/bench/$id/replay.json"
python3 "$bench/hardware_kit.py" --scene "$id"
python3 "$bench/scene_idle.py" device46 BEACH control scene46recheck_control
python3 "$bench/scene_idle.py" "$id" BEACH verify scene46recheck_verify
python3 "$bench/scene_report.py" build/bench/runs/scene46recheck_verify/log.txt BEACH --environment vita3k > build/bench/scene46recheck_verify.json
```

Inspect the report, CPU clock samples, draw count and screenshots. Require positive checked poses and zero mismatches before reuse. Repeat for CITY. Launch reuse with the same arguments and a fresh label. Compare observe, verify and reuse separately. All are diagnostic. For isolated preset trials, append one of `--preset PERFORMANCE`, `--preset BALANCED`, `--preset QUALITY` or `--size 576x328`. A preset changes several variables together. Test one variable per causal comparison. See [device procedure](SCENE_DEVICE.md) for physical runs.

The runner waits for a quiet host, enforces the shared advisory lock, checks compiler processes before, during and after launch, and aborts its own capture on contention. A compiler that ignores the lock could start between samples. A conflict or failed check disqualifies the run. Archive an interrupted profile before retrying. The scene sandbox is `build/bench/sandbox-scene46`, independent of the earlier architecture sandbox. New labels preserve the log, CPU and power trace, settings and screenshot. Do not mix the emulator's title or 251 MiB RAM model with the physical GameOS tests.

## Integration gates

1. Obtain immutable revisions, symbol and module manifests, device logs and test configurations from both branches. Keep proprietary files local. Build in a third worktree only after both candidates pass the gate. Use the same CPU46 source point, scene inputs, resolution, quality, GameOS clocks, power and camera in every arm.
2. Review collisions in runtime source lists, native link settings, export visibility, callback addresses, game data path and SFO IDs. The scene layer uses local weak aliases only on private copies of three CPU46 modules. It checks every loadable section for byte equality before link. The input digest guard will reject any different compiler output. Never drop that check. Validate new callback identities, calling conventions and remaining relocations on the new independently approved object set before creating a new pinned manifest. Removed or inlined callbacks need fresh coverage tests.
3. Re-run host checks, exact ELF replay, map reload, camera movement, model replacement, cutscenes, transparent materials, lighting, transition and save/load checks. Scene does not move guest simulation, graphics calls or resource destruction onto another thread. Maintain the existing GXM thread and synchronization.
4. Collect matched CPU46, scene-only, compiler-only and combined runs, in alternating order with three warm pairs per map, separately on each target. Preserve p95, p99, 1% lows, draw and triangle counts, memory pool peaks, load stalls and screenshots. Reject unmatched workloads, throttling or regressions. Report the measured combined difference directly. Retain the 30 FPS physical gate and do not merge an experiment automatically.
