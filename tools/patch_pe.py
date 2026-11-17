#!/usr/bin/env python3
"""Memory patches for the console, applied to a DLL before recompiling it.

vampire.dll and client.dll: a CUtlRBTree at 0x1089d7c8 (elements of 0x5f324 bytes, 382 KB) is created
at load with room for 256 of them and grows by 256: 95 MB the Vita does not have. It
now starts with 4 and grows by 4 (CUtlMemory reallocates; the tree uses indices).

  patch_pe.py <module> <in.dll> <out.dll>
"""
import struct
import sys

PATCHES = {
    "vampire": [
        # (VA, original bytes, new bytes)
        (0x10259C30, b"\x68" + struct.pack("<I", 0x5F32400), b"\x68" + struct.pack("<I", 4 * 0x5F324)),
        (0x10259C49, b"\xc7\x05" + struct.pack("<II", 0x1089D7D0, 0x100), b"\xc7\x05" + struct.pack("<II", 0x1089D7D0, 4)),
        (0x10259C53, b"\xc7\x05" + struct.pack("<II", 0x1089D7D4, 0x100), b"\xc7\x05" + struct.pack("<II", 0x1089D7D4, 4)),
    ],
    "client": [  # the same tree, client side (0x10619938)
        (0x101A4640, b"\x68" + struct.pack("<I", 0x5F32400), b"\x68" + struct.pack("<I", 4 * 0x5F324)),
        (0x101A4659, b"\xc7\x05" + struct.pack("<II", 0x10619940, 0x100), b"\xc7\x05" + struct.pack("<II", 0x10619940, 4)),
        (0x101A4663, b"\xc7\x05" + struct.pack("<II", 0x10619944, 0x100), b"\xc7\x05" + struct.pack("<II", 0x10619944, 4)),
    ],
}


def va_to_off(d, va):
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    opt = struct.unpack_from("<H", d, pe + 20)[0]
    base = struct.unpack_from("<I", d, pe + 24 + 28)[0]
    for k in range(nsec):
        o = pe + 24 + opt + 40 * k
        vs, sva, rs, ra = struct.unpack_from("<IIII", d, o + 8)
        if sva <= va - base < sva + max(vs, rs):
            return va - base - sva + ra
    raise SystemExit(f"VA {va:#x} not in a section")


def main():
    mod, src, dst = sys.argv[1:4]
    d = bytearray(open(src, "rb").read())
    for va, old, new in PATCHES.get(mod, []):
        off = va_to_off(d, va)
        if d[off:off + len(old)] == new:
            continue
        if d[off:off + len(old)] != old:
            raise SystemExit(f"{mod}: unexpected bytes at {va:#x}: {d[off:off + len(old)].hex()}")
        d[off:off + len(new)] = new
        print(f"{mod}: patched {va:#x}")
    open(dst, "wb").write(d)


if __name__ == "__main__":
    main()
