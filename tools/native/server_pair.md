# Vampire server bridge experiment

The default build keeps both functions in the guest. The experiment is tied to
one Vampire PE, ABI table, and two decompiled bitcode blocks by SHA-256. A
mismatch disables the exception. The separate build script also checks the SR
input and rejects any hook delta other than the two additions.

| Caller | Lookup | Evidence in the pinned PE |
| --- | --- | --- |
| 1003BAD0 Physics_SimulateEntity | 1003BBB3 | increment EAX, push EAX, call 1000AC8B, add ESP 4, test EAX |
| 1003BDD0 Physics_RunThinkFunctions | 1003BEFC | push ESI, call 1000AC8B, add ESP 4, test EAX |

Both declarations take one cdecl integer and return a pointer. Stub 1000AC8B
goes to 101CD9E0, which reads [ESP+4], checks maxClients, looks up the edict,
and either returns null or restores ESI and tail jumps through [EDX+10] with
ECX set to the object. The decompiled virtual method takes no explicit args.
The indirect target is why regs.py records 1048576 stack bytes. This remains
conservative for all other calls. Both new native bodies use the guest call
helper, including its return trampoline and ESP restore, for the lookup.

The generated loop must retain both partial and full simulation, refresh the
next live entity after each call, and restore curtime before simulation and on
exit. Entity simulation temporarily writes the list rooted at 10939FDC and
clears it after 10040390. Keep the loop serial. The original guest on ARM
compares timestamps in double precision despite both stored values being
floats. The bridge restores that arithmetic before optimization.

For a small preflight with the matching LLVM toolchain on PATH, run from
the source checkout with BASE pointing at the existing build directory.

```sh
mkdir -p build/tools
sh tools/native/build.sh
python3 tools/native/test_server_pair.py "$BASE" build/tools/bridge
```

For an isolated build of Vampire alone, use a fresh destination.

```sh
sh tools/native/server_pair.sh "$BASE" "$PWD/build/pair-run"
```

Use build/pair-run/build/server_pair/vita/vampire.o only in a separate
candidate object set. Retain the original object for rollback. Compare CITY
and BEACH against the same build with that original object. Check full and
paused simulation, saves, and entity state before considering adoption.
The static checks do not prove all runtime virtual targets follow the
decompiled ABI.
