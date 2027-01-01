"""Generate an isolated CPU46 Vampire object with two guarded entity getters."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile

CPU46 = "a6a2206a743f5c5d1e168efd2dcb8d28ece8e142db9ed587ccfd0059ceb6dc2e"
HELPER = "out_70_ptr.ptrr1"
ITERATOR = "nat_vampire_100F7060"
GETTERS = {0x28: "iterator_handle", 0xD0: "iterator_entity"}
LOCAL = [HELPER, "loc_10006393", "loc_10006D07"]
SDK = Path(os.environ.get("VITASDK", Path.home() / "vitasdk")) / "bin"


def run(tool, *args):
    subprocess.run([SDK / ("arm-vita-eabi-" + tool), *args], check=True)


def redirect(obj):
    """Retarget only two ELF32 R_ARM_CALL entries. Leave instructions unchanged."""
    image = bytearray(obj.read_bytes())
    if image[:6] != b"\x7fELF\1\1" or struct.unpack_from("<HH", image, 16) != (1, 40):
        raise ValueError("expected ARM ELF32 relocatable object")
    start = struct.unpack_from("<I", image, 32)[0]
    size, count, names = struct.unpack_from("<HHH", image, 46)
    sections = [struct.unpack_from("<10I", image, start + size*i) for i in range(count)]

    def name(section, offset):
        pos = sections[section][4] + offset
        return image[pos:image.index(0, pos)].decode()

    by_name = {name(names, s[0]): s for s in sections}
    rel = by_name[".rel.text"]
    sym = sections[rel[6]]
    symbols = {}
    wanted = {HELPER, ITERATOR, *GETTERS.values()}
    for i, pos in enumerate(range(sym[4], sym[4]+sym[5], sym[9])):
        string, value = struct.unpack_from("<II", image, pos)
        key = name(sym[6], string)
        if key in wanted:
            if key in symbols:
                raise ValueError("ambiguous symbol " + key)
            symbols[key] = (i, value)
    pending = {symbols[ITERATOR][1]+k: v for k, v in GETTERS.items()}
    for pos in range(rel[4], rel[4]+rel[5], rel[9]):
        addr, info = struct.unpack_from("<II", image, pos)
        if addr in pending:
            if info != (symbols[HELPER][0] << 8) | 28:
                raise ValueError("unexpected iterator relocation")
            target = pending.pop(addr)
            struct.pack_into("<I", image, pos+4, (symbols[target][0] << 8) | 28)
    if pending:
        raise ValueError("missing iterator call")
    obj.write_bytes(image)


def build(src, out):
    if hashlib.sha256(src.read_bytes()).hexdigest() != CPU46:
        raise ValueError("expected original CPU46 vampire.o")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        base, gate, merged, candidate = [Path(tmp) / s for s in ("base.o", "gate.o", "merged.o", "candidate.o")]
        run("objcopy", *["--globalize-symbol="+s for s in LOCAL], src, base)
        run("gcc", "-c", "-mcpu=cortex-a9", "-marm", "-mfpu=neon", "-mfloat-abi=hard",
            Path(__file__).with_suffix(".S"), "-o", gate)
        subprocess.run(["ld.lld", "-r", base, gate, "-o", merged], check=True)
        redirect(merged)
        run("objcopy", *["--localize-symbol="+s for s in LOCAL + list(GETTERS.values())],
            merged, candidate)
        os.link(candidate, out)  # exclusive creation, including for a dangling output symlink


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.original, args.output)
