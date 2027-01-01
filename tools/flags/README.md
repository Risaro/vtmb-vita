# EFLAGS experiment

The normal build leaves this pass disabled. LLVM already removes many of the
same stores at -O2. The early store sinking variant executed more instructions
in the sampled trace and the default variant grew code.

Run from the repository root with LLVM 23 and VitaSDK. The last two commands
also need a built x87opt, local shaderapidx9 IR and Python with Unicorn 2.1.4.
All generated guest code stays under build/flags and must remain local.

```sh
sh tools/flags/build.sh
sh tools/flags/test.sh
sh tools/flags/measure.sh
python3 tools/flags/trace.py
```

The pass takes LLVM bitcode after x87opt. It removes ordinary i32 writes to
CPU byte 32 only if all paths overwrite the full word before any possible
observer. It uses LLVM alias analysis and stops at calls and uncertain paths.
Optional `--sink` moves the write to the single-predecessor live successor if
the opposite edge provably kills it. Existing SSA uses remain intact.
No x87 status or control word edits are involved.

The differential host fixture compares all CPU words for 65,536 inputs per
mode. The ARM experiment extracts six changed shaderapidx9 functions tagged
hot in CPU35. Trace inputs for loc_2A025180 cover 256 synthetic guest states.
The test compares guest memory, including EFLAGS, and the next target at
the first external call or return. External functions are never executed.
The instruction counts are Unicorn code hooks across these traces. They
are neither Vita cycles nor whole-game measurements.

| Variant | Six functions, bytes | Instructions | State differences |
|---|---:|---:|---:|
| Original | 4756 | 17690 | — |
| Before -O2 | 4788 | 17690 | 0 |
| Before -O2 with sinking | 4728 | 17841 | 0 |
| After -O2 with sinking | 4752 | 17690 | 0 |

The early pass removes 28 of 539 EFLAGS stores in shaderapidx9 and 151 of
1186 in StudioRender. The counts measure IR cleanup only. Revisit this
experiment if a device profile implicates redundant flag traffic.
