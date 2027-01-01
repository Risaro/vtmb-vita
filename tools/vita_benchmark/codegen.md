# Native Cortex-A9 code generation

Run `sh tools/vita_benchmark/codegen.sh` from the checkout with VitaSDK,
the GameOS SDK and the SR reference tree installed as for a runtime build.
Each invocation saves a fresh directory under `build/bench/` with compiler
version, source hashes, disassembly, ABI attributes, section sizes and link
probe logs. The script compiles one source file at a time. Run it outside
timed game sessions.

VitaSDK GCC 15.2.0, runtime at ab3a2f3, bytes in object .text sections
including inline literal pools, before final linking

| File | ARM -O2 | ARM -O3 | Thumb-2 -O2 | Thumb-2 -O3 |
|---|---:|---:|---:|---:|
| bl_cache | 2368 | 2540 | 1684 | 1760 |
| bl_crt | 736 | 736 | 492 | 492 |
| d3d9_pack | 3288 | 7412 | 2160 | 5388 |
| Total | 6392 | 10688 | 4336 | 7640 |

All twelve objects used hard-float VFP parameter passing. ARM -O3 grew
the packer's rows function from 960 to 4108 bytes. Thumb-2 -O2 reduced
these three objects' combined text by 32.2% relative to ARM -O2. The
release keeps ARM -O2. Evaluating a switch requires testing interworking,
guest function pointers, and measured frame times on hardware. The guest
modules are built separately by LLVM.

The standalone two-source probes linked GCC LTO successfully. GCC LTO
would only see compatible GCC objects. A packaged game test still needs
to verify exports and mixed linking with the precompiled LLVM modules.
The default profile generation link failed with missing gcov helpers,
including __gcov_exit and __gcov_indirect_call_profiler_v4. The installed
libgcov archive lacks those symbols. A freestanding arc-only probe using
`-fprofile-arcs -fprofile-info-section` linked with an eight-byte
.gcov_info section. Using this for PGO would require retaining that
section, exporting counters on target, and replaying representative
scenes with the same compiler and source paths.
