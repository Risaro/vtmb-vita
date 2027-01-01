# CPU46 server and client execution

The production object set is the reference. The following commands use the original build directory as BASE. The generator needs the VitaSDK ARM tools and ld.lld. The replay needs Python with Unicorn. The destination object must be new.

```sh
python3 tools/native/server_audit.py "$BASE"
"$BASE/a02/env/bin/python" tools/native/test_server_iterator.py "$BASE/guest46/vita/vampire.o"
python3 tools/native/server_iterator.py "$BASE/guest46/vita/vampire.o" "$PWD/build/iterator/vita/vampire.o"
```

## Serial dependencies

These are preferred x86 PE addresses, qualified by module because client and Vampire share an image base. The engine Host_RunFrame path contains the following ordered sites. A branch can skip work.

| Engine call site | Dependency |
|---|---|
| 2008E59F | Server phase enters 200F62B0. The parallel sequence in the other host path is at 2008DAB2. |
| 200F63C1 | Calls 200F7E40. At 200F7E7B the server object at 21300C88 dispatches slot +14 hex. ServerGameDLL002 vtable 10462504 selects Vampire 10009E62 → 1011ABC0, GameFrame. |
| 2008E5F5, 2008E601 | Client phase calls 2001C150 with stage 1 and stage 4 around 20025FE0. Its call at 2001C195 uses object 201CC820, vtable +80 hex. The other host sequence is at 2008DDA0 and 2008DDAC. |
| 2008E681 | Render phase enters 2008DFD0. Within V_RenderView, 2010E745 and 2010E7B7 use the same client object at slots +60 and +58 hex. Sound follows at 2008E6A8. |

Client registration at 100CB540 names VClient008. Factory 100CB560 returns 104A573C, initialized via 100CB4B0 and 100CB570 with vtable 10233F44. Slot +80 resolves to 100CC660. It stores the stage at 102B8498 and dispatches a jump table. Stage 1 calls partition slot 16 and updates state. Stage 4 exits after the stage write. Slot +58 resolves to 100CBC60, which calls the current view, reads its results and can call engine slot 23. Slot +60 resolves to 100CBE70. Its native body forwards to guest code. The bridge rejects 100CC660 for an implicit stack argument and 100CBC60 for a used return value.

Within Vampire the live chain is GameFrame → 1003BDD0 → 1003BAD0 → 10040390. Full simulation calls 100F7060 before the first entity and after each simulation, so caching the next handle early could bypass a deletion or insertion. The loop restores global time at [1070B228]+0C before each callback and on exit. Simulation updates the linked list at 10939FDC around 10040390. Movement dispatch depends on virtual slot 94. The child walker 1003FFA0 reenters 10040390 before reading the next peer. These operations need ordered execution. Engine packing at 200F77A0 also observes live send proxies through runtime/bl_sendtable.c. Its existing cache uses value comparisons and guest callbacks. Moving simulation concurrently with packing or client processing would require a validated snapshot boundary.

## Guest and native boundaries

The translated IR starts with a 120-byte CPU prefix, comprising twelve 32-bit fields, eight doubles and a reserved 64-bit field. The 32-bit runtime adds a 64-bit x87 result and two stack pointers. EAX, ECX, EDX and ESP live at offsets 0, 4, 8 and 16. The guest stack is separate. runtime/bl_vm.c supplies thread-local CPU state but the guest heap, module globals and callbacks remain shared. A second CPU object alone cannot isolate server and client work.

CPU46 ARM instruction sites from server_audit.py include all branches in each symbol. BL and BLX count exact mnemonics. The helper column counts direct B or BL to out_* including tail transfers. These are static counts. They cannot establish calls per frame or time spent.

| Symbol | Instructions | BL | BLX | Guest helpers | Direct nat_vampire_* |
|---|---:|---:|---:|---:|---:|
| GameFrame 1011ABC0 | 257 | 19 | 0 | 19 | 0 |
| Think 1003BDD0 | 382 | 11 | 1 | 0 | 0 |
| Simulate 1000C3AB including 1003BAD0 | 448 | 14 | 1 | 0 | 0 |
| Physics 10040390 | 457 | 23 | 0 | 14 | 9 |
| Children 1003FFA0 | 177 | 6 | 0 | 3 | 1 |
| Next entity 100F7060 | 90 | 2 | 0 | 3 | 0 |

The full bridge reports 11,980 of 16,586 Vampire blocks accepted. GameFrame passes an integer to a bool callee through out_0_void.i32. The guest entry reads a byte and compares it against zero. Directly truncating to one bit would change noncanonical true values. The previous server46 two-hook experiment left indirect walks and helper calls in place and failed both 1% low gates. That build changed other generated function sizes as well. This iterator experiment starts from the original CPU46 object and leaves the original hook set intact.

## Isolated iterator experiment

The pinned PE contains 497 aligned pairs of 10006393 and 10006D07 twelve bytes apart in .rdata. Every matching first address was paired with the second. prof35 markers reported 135 and 127 samples on CITY, 50 and 24 on BEACH. Markers can persist into other callees and cannot determine the hit rate for this iterator. The guard checks each actual target independently.

The two BL relocations at 100F7060 offsets +28 and +D0 hex cover the current handle and next entity. The initial head path still tail calls the original helper. The isolated generator redirects only those two ELF relocations and restores local symbol visibility. It rejects a different CPU46 digest and refuses to overwrite an existing object. The included ARM code stores guest ECX, the return trampoline at ESP minus four and EAX. Only the exact stubs for this+0x448 and this are specialized. Any other target tail branches to the original helper with all three arguments. No pointers persist across callbacks.

The original helper uses 14 ARM instructions, one BLX, a one-instruction stub, an eight- or six-instruction thunk and an empty return trampoline. Unicorn on Cortex-A9 compared 256 randomized cases per wrapper and target, including swapped targets. All 1,024 matched guest CPU and stack bytes, ARM nonvolatile registers, SP and result. Isolated hits took 24 → 14 and 22 → 12 instructions. Misses added four instructions each.

| Full iterator fixture | CPU46 instructions | Candidate instructions |
|---|---:|---:|
| Successor | 98 | 78 |
| Head | 59 | 59 |
| Invalid current handle | 41 | 31 |
| End | 54 | 44 |
| Alternate entity getter | 100 | 94 |

These synthetic fixtures use actual object code with a stand-in for the empty nat_guest_return. They measure instruction counts. The remaining release checks include unchanged entity order and timing, matching frame workloads, 1% lows, memory, screenshots and real hardware runs. No measured game speedup follows from this audit.
