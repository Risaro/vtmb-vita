"""Reproduce the CPU46 server/client ARM site counts and PE slot evidence."""
import argparse
import hashlib
import re
import struct
import subprocess
from pathlib import Path
from server_iterator import SDK, CPU46

SYMBOLS = {
    "vampire": [
        "nat_vampire_1011ABC0", "vampire_fn_1003BDD0", "loc_1000C3AB",
        "nat_vampire_10040390", "nat_vampire_1003FFA0", "nat_vampire_100F7060",
        "out_70_ptr.ptrr1", "loc_10006393", "nat_thunk_vampire_10027470",
        "loc_10006D07", "nat_thunk_vampire_10027650",
    ],
    "client": ["loc_100CC660", "loc_100CBC60", "nat_client_100CBE70"],
}


def audit(build):
    print("symbol,ARM_sites,bl,blx,bx,guest_helpers,direct_native")
    for module, names in SYMBOLS.items():
        obj = build / "guest46/vita" / (module + ".o")
        digest = hashlib.sha256(obj.read_bytes()).hexdigest()
        expected = CPU46 if module == "vampire" else "109a06f00df325a41c7ca40c2e10fdd2c8b507ea5e678f1021a50283a89aa434"
        if digest != expected:
            raise ValueError(f"{module} does not match CPU46")
        for name in names:
            data = subprocess.check_output([SDK / "arm-vita-eabi-objdump", "-d", "--no-show-raw-insn",
                                            "--disassemble=" + name, obj], text=True)
            rows = re.findall(r"^\s*[0-9a-f]+:\s+([a-z][a-z0-9.]*)\s*([^\n]*)", data, re.M)
            if not rows:
                raise ValueError("unresolved " + name)
            ops = [op for op, _ in rows]
            targets = [arg for op, arg in rows if op in ("b", "bl") and "+" not in arg]
            print(name, len(rows), *(ops.count(op) for op in ("bl", "blx", "bx")),
                  *(sum("<" + prefix in t for t in targets) for prefix in ("out_", "nat_vampire_")), sep=",")
    image = (build / "vampire/vampire.pe").read_bytes()
    if hashlib.sha256(image).hexdigest() != "f8c61cccdf36351b7f9ba8c528419e484b38a31ab3d6a8b7b03dd3a0360a5d12":
        raise ValueError("unexpected Vampire PE")
    pairs = [struct.unpack_from("<I8xI", image, pos) for pos in range(0x445000, 0x533000 - 15, 4)]
    print("Vampire .rdata slot 1, slot 4, paired", sum(a == 0x10006393 for a, _ in pairs),
          sum(b == 0x10006D07 for _, b in pairs), pairs.count((0x10006393, 0x10006D07)))
    client = (build / "client/client.pe").read_bytes()
    if hashlib.sha256(client).hexdigest() != "41c01d25f5bf80163d740c375e9f0715b909f2e070e26b586aa4712f88586787":
        raise ValueError("unexpected client PE")
    for slot in (0x58, 0x60, 0x80):
        print(f"VClient008 +{slot:02X} -> {struct.unpack_from('<I', client, 0x233f44+slot)[0]:08X}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    audit(parser.parse_args().build)
