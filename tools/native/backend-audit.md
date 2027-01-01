# CPU46 execution audit

The installed x86-64 binary is Vita3K v0.2.1 4836-51b2c0be5, SHA-256
`7ce14494f349091bac24789f5f0fd5fb0dc708a31e64c680c400e1595386338f`.
`init_cpu` constructs `DynarmicCPU` at 0x157cf84. Execution calls
`Dynarmic::A32::Jit::Impl::Run` at 0x15b03e8. The port translates x86 PE
code offline via SRW, llasm and LLVM to ARMv7. Dynarmic translates that
ARM and the port's native ARM runtime to host instructions at run time.

Run these checks from the project root with the archived local builds.

```sh
v="$HOME/.local/bin/vita3k"
readlink -f "$v"
sha256sum "$v"
strings "$v" | grep -m1 '^Vita3K v0'
objdump -Cd --start-address=0x157cf50 --stop-address=0x157cff0 "$v"
objdump -Cd --start-address=0x15af90d --stop-address=0x15af9ca "$v"
objdump -Cd --start-address=0x15b03b0 --stop-address=0x15b03f0 "$v"
grep -E 'CPU|Vita3K v|mapping method|Vulkan device' build/emulator/launch1.log
r=build/bench/runs
grep -hE '^cpu-(opt|pool-size):' "$r"/*/config.yml | sort | uniq -c
grep -E '^(backend-renderer|resolution-multiplier|v-sync|memory-mapping|shader-cache):' "$r"/traps46_BEACH/config.yml
cat "$r"/traps46_BEACH/config.txt
```

All 74 archived configs inspected enabled CPU optimization and specified pool
size 10. This setting does not establish available hardware cores. CPU46 used
Vulkan at 1×, double-buffer mapping, shader cache and v-sync enabled, and
`+fps_max 240`. Verify the engine cap and presentation limit before any
300 FPS test. The earlier launch log identifies an i5-6300HQ and GTX 950M.
Individual run logs do not pin the emulator binary hash.

In [this exact version](https://github.com/Vita3K/Vita3K/blob/51b2c0be5/vita3k/cpu/src/dynarmic_cpu.cpp#L298-L315),
`cpu-opt: false` selects `no_optimizations` (mask 0) in place of
`all_safe_optimizations` (0xffff). It also disables the direct page table
or fastmem pointer, depending on the mapping mode. Memory logging already
disables both paths. Both settings run Dynarmic. An isolated config trial
with the startup log confirming `CPU Optimisation state` can therefore
measure sensitivity to this combination only.

## Elapsed costs in Vita3K

Same frame counter window, 361–540, one run per cell, milliseconds per frame.

| Scene | traps46 | lanes46 call tree | Increase |
|---|---:|---:|---:|
| CITY | 64.89 | 116.60 | 51.72 |
| BEACH | 104.68 | 174.50 | 69.82 |

```sh
for scene in CITY BEACH; do
  for run in "traps46_$scene" "lanes46_${scene}_call_tree"; do
    awk '$1=="[bench]" && $2>360 && $2<=540 {
      for(i=3;i<=NF;i++){split($i,a,","); total+=a[1]; n++}
    } END {if(n!=180) exit 1; print FILENAME,n,total/n/1000}' "$r/$run/log.txt"
  done
done
```

These intervals come from GXM presents. The tree clock uses the game thread's
queue reporting boundaries (CITY 120.24 ms). Probes and differences between
runs affect the deltas. In [draw suppression trials](../../perf/breakdown.md)
over 240 frames, removing draw commands still left 60.65 ms CITY and 97.58 ms
BEACH. Neither experiment separates ARM execution, JIT compilation, dispatch,
memory translation or waiting. At the time of this initial audit no paired CPU backend or physical device
capture existed. See [the later comparison](../../perf/ARCHITECTURE.md) for mode sensitivity. Absolute Dynarmic overhead remains unknown.

## Code generation and layout

At 924c498, `tools/recompile_module.sh` splits IR **before** its Vita sed
step marks definitions `optsize`. A fresh unmarked input therefore yields
unmarked first partitions and marked persisted IR for reuse. The check for
any marked line also skips partially marked files. All 84,626 definitions
in the persisted engine IR carry the attribute, including 200CC960 and
200CE380. `tools/x87/build_x87.sh` reads this IR before splitting, except
where a native bridge supplies `.h.bc` (client and vampire here). Its
`opt -O2` retains size attributes. The optional `X87_HOT_EDGES=1` experiment
also inlined calls, so [its timings](../../perf/ENGINE.md) cannot isolate
size policy. Move annotation before splitting for any fresh/reuse A/B test.

LLVM 23.1.7 selects greedy ARM register allocation and block placement.
Dynarmic has a separate x64 allocator. SP-relative accesses can include
locals. [Static site counts](../../perf/arm-sites.json) cannot establish
dynamic spill cost. The CPU46 engine log records 1,061 hot functions from
the gameplay list. Its relocatable object contains 748,664 bytes in
`.text.hot` and 2,905,712 in `.text`. Section sizes give no cache hit rates.

```sh
grep -c '^define ' build/engine/engine.ll
grep -c '^define .* optsize {$' build/engine/engine.ll
printf 'define i32 @f(i32 %%x) optsize { ret i32 %%x }' | opt -O2 -S -o - | grep optsize
llc --version | head -2
printf 'define i32 @f(i32 %%x) { ret i32 %%x }' |
  llc -O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard -debug-pass=Arguments -o /dev/null 2>&1 |
  tr ' ' '\n' | grep -E 'greedy|block-placement'
nm -C "$v" | grep -m1 'Dynarmic::Backend::X64::RegAlloc'
grep '/engine.o$' build/bench/cpu46/modules.sha256 | sha256sum -c -
cat build/guest46/vita/engine.log
"$HOME"/vitasdk/bin/arm-vita-eabi-size -A build/guest46/vita/engine.o | grep '^\.text'
grep -E '^\[(mem|heap)\]' "$r"/traps46_BEACH/log.txt
```

`runtime/bl_vm.c` serializes guest dlmalloc mspaces with `heap_lock`.
`bl_heap_dl.c` selects 16-byte alignment. BEACH ran with GameOS off and
251 MiB user RAM configured. The five guest arenas total 273 MiB from
211 MiB main, 22 MiB phycont and 40 MiB CDRAM. The 34 MiB small and 11 MiB
large arenas come from the main block. Count CDRAM once. This capture
cannot validate GameOS capacity or measure allocator contention.
