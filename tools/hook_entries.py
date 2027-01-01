#!/usr/bin/env python3
"""Send standalone functions of the translated modules to C functions of the runtime, in the linked ELF.

    hook_entries.py <vtmb.elf> <nm>

For every pair of symbols  bl_old_<name>  (six words reserved in the runtime, bl_hook.h)  and  bl_new_<name>  the entry of <name>
becomes a jump to bl_new_<name>, and bl_old_<name> becomes the three instructions that stood there and a jump back, so the old
function can still be called. Both jumps are relative to the pc and need no relocation. Only functions that start with a push and
whose first three instructions neither branch nor use the pc are accepted; relocations inside them move along.
"""
import struct
import subprocess
import sys

NONE, MOVES = 0, (43, 44)  # R_ARM_NONE; R_ARM_MOVW_ABS_NC, R_ARM_MOVT_ABS
LDR_IP, ADD_PC = 0xE59FC000, 0xE08FF00C  # ldr ip, [pc]; add pc, pc, ip; then the distance


def movable(w):
    if w & 0xFFFF0000 == 0xE92D0000 or w & 0xFFFFF000 == 0xE24DD000:  # push, sub sp
        return True
    if w >> 28 != 14 or w & 0x0E000000 == 0x0A000000 or w & 0x0C000000 == 0x0C000000:
        return False
    return w >> 16 & 15 != 15 and w >> 12 & 15 != 15 and (w & 0x02000000 or w & 15 != 15)


def main(path, nm):
    syms = {}
    for line in subprocess.run([nm, path], capture_output=True, text=True, check=True).stdout.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "tT":
            syms.setdefault(p[2], []).append(int(p[0], 16))
    hooks = [n[7:] for n in syms if n.startswith("bl_old_")]
    if not hooks:
        return 0
    f = bytearray(open(path, "rb").read())
    shoff, = struct.unpack_from("<I", f, 32)
    size, count = struct.unpack_from("<HH", f, 46)
    secs = [struct.unpack_from("<10I", f, shoff + i * size) for i in range(count)]
    text = next(s for s in secs if s[1] == 1 and s[2] & 4 and s[3] <= syms["bl_new_" + hooks[0]][0] < s[3] + s[5])
    place = {}
    for s in secs:  # relocations of that section, by address (ld -q keeps them; offsets are addresses in an executable)
        if s[1] == 9 and secs[s[7]] is text:
            for o in range(s[4], s[4] + s[5], 8):
                place.setdefault(struct.unpack_from("<I", f, o)[0], []).append(o)
    at = lambda a: a - text[3] + text[4]
    for name in sorted(hooks):
        here, new, old = (syms.get(p + name, []) for p in ("", "bl_new_", "bl_old_"))
        if len(here) != 1 or len(new) != 1 or len(old) != 1:
            sys.exit(f"hook {name}: {len(here)} functions, {len(new)} replacements")
        here, new, old = here[0], new[0], old[0]
        was = struct.unpack_from("<3I", f, at(here))
        if was[0] & 0xFFFF4000 != 0xE92D4000 or not all(map(movable, was)):
            sys.exit(f"hook {name}: cannot move {[hex(w) for w in was]}")
        struct.pack_into("<3I", f, at(here), LDR_IP, ADD_PC, (new - (here + 12)) & 0xFFFFFFFF)
        struct.pack_into("<6I", f, at(old), *was, LDR_IP, ADD_PC, (here + 12 - (old + 24)) & 0xFFFFFFFF)
        for i in range(0, 12, 4):
            for o in place.get(here + i, []):
                if struct.unpack_from("<I", f, o + 4)[0] & 255 not in MOVES:
                    sys.exit(f"hook {name}: relocation {f[o + 4]} in its entry")
                struct.pack_into("<I", f, o, old + i)
        print(f"hook: {name} {here:x} -> {new:x}")
    open(path, "wb").write(f)


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
