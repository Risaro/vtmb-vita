# CPU35 BSP trace

The BEACH marker capture sampled the game thread's current function ID.
Unmarked callees can inherit a caller's ID. The capture has no call stack
or per-instruction times and cannot separate inclusive and exclusive times.

With the pinned local profiling ELF, Python 3.11+, VitaSDK and Unicorn 2.1.4
run these commands from the repository root.

```sh
python3 tools/vita_benchmark/guest_trace.py build/vita-gameos-prof35/vtmb.elf >build/guest-trace.json
python3 tests/check_guest_trace.py build/vita-gameos-prof35/vtmb.elf
```

The test compares the compact summary against perf/guest-trace.json. It runs
the generated ARM instructions for BSP traversal, leaf iteration and brush
clipping. The fixture has one node with a single reachable leaf, a cube
bounded by ±16 and either a point or a box with half-width 4. Each trace
checks the function path, return stack, preserved registers, brush visits,
solid flags and hit fraction. No actual game frame is emulated.

Inclusive counts sum each function and its verified descendants. Other
columns give exclusive counts of ARM instructions passing their predicates.
VFP includes math, conversion, compare, status, transfers and stack operations.
EFLAGS counts measure accesses to the stored guest word at CPU offset 32.
Neither category identifies every instruction implementing guest arithmetic.
The memory hook counts a multiword instruction once per region and direction.
Guest memory covers guest stack, world and globals. Total memory also covers
CPU state, profile markers, ARM stack and literal pools. Categories overlap.
These counts give no estimate of frame time, cycles or hardware FPS.
