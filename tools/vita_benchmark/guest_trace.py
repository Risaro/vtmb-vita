"""Count ARM and guest-memory work in three prof35 BSP functions using Unicorn.

Synthetic one-node, one-leaf fixtures. No game timing or device cycle model.
Only the pinned local ELF is supported. Never serialize code or game assets.
"""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
from struct import pack, unpack
import subprocess

import unicorn as uc
from unicorn.arm_const import (UC_ARM_REG_C1_C0_2, UC_ARM_REG_CPSR, UC_ARM_REG_FPEXC,
                               UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_A9)

ELF_SHA256 = "47f390f171cf3f37452b53e2fc217550eabb5bd9a32cccbb1648d8f008c9eba8"
WALK, LEAF, CLIP = "loc_20030D70", "loc_20030AA0", "loc_200305E0"
CHAIN = (WALK, LEAF, CLIP)
GLOBALS = ("2019BF5C 203489E8 203489F8 20348A08 20348AA4 209B0C90 209B0CA8 "
           "209B0D04 209B0D10 209B2D20 209B2D44 209B2D50 209B2DB0").split()
CPU, GUEST_SP, ARM_SP, STOP = 0x10000, 0x28000, 0x40000, 0x50000
WORLD = 0x1000000
NODE, PLANE, SURFACE = WORLD+0x1000, WORLD+0x2000, WORLD+0x3000
BRUSH = WORLD+0x42d168


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def tool(name, *args):
    sdk = Path(os.environ.get("VITASDK", Path.home()/"vitasdk"))
    return subprocess.check_output([sdk/"bin"/("arm-vita-eabi-"+name), *args], text=True)


def symbols(elf, chain=CHAIN):
    names = set(chain) | {"loc_20174090"} | {"loc_"+key for key in GLOBALS} | {"nat_guest_return"}
    found = {}
    for line in tool("nm", "-S", elf).splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[-1] in names:
            address, size, _, name = fields
            check(name not in found, "ambiguous symbol "+name)
            found[name] = (int(address, 16), int(size, 16))
    check(set(found) == names, "incomplete symbol table")
    return found


def passes_condition(cond, cpsr):
    n, z, c, v = ((cpsr >> i) & 1 for i in (31, 30, 29, 28))
    ok = [z, c, n, v, c and not z, n == v, n == v and not z, True][cond >> 1]
    return cond >= 14 or bool(ok) != bool(cond & 1)


def region(address):
    if CPU <= address < CPU+120:
        for end, label in [(32, "register"), (36, "eflags"), (112, "x87_state"), (120, "marker")]:
            if address-CPU < end:
                return label
    if 0x20000 <= address < 0x30000:
        return "guest_stack"
    if 0x30000 <= address < ARM_SP:
        return "arm_stack"
    if WORLD <= address < WORLD+0x430000:
        return "brush_world"
    if 0x81000000 <= address < 0x83e40000:
        return "literal_pool"
    if 0x83e40000 <= address < 0x86400000:
        return "guest_global"
    raise ValueError("unclassified access at "+hex(address))


class Trace:
    def __init__(self, elf, fused=False):
        self.chain = CHAIN[:2] if fused else CHAIN
        self.sym = symbols(elf, self.chain)
        self.g = {k: self.sym["loc_"+k][0] for k in GLOBALS}
        vm = self.vm = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM)
        vm.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
        vm.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
        vm.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        vm.mem_map(CPU, ARM_SP-CPU)
        vm.mem_map(WORLD, 0x430000)
        self.global_pages = {addr & ~4095 for addr in self.g.values()}
        for page in self.global_pages:
            vm.mem_map(page, 4096)
        epsilon_addr = self.sym["loc_20174090"][0]
        with elf.open("rb") as stream:
            stream.seek(0x1000 + epsilon_addr - 0x81000000)
            self.epsilon, = unpack("<d", stream.read(8))
        check(self.epsilon == 0.03125, "unexpected clip epsilon")
        vm.mem_map(epsilon_addr & ~4095, 4096, uc.UC_PROT_READ)
        vm.mem_write(epsilon_addr, pack("<d", self.epsilon))
        self.ops = {}
        # Read only these three ARM-mode functions including literal pools.
        for name in self.chain:
            base, size = self.sym[name]
            start = base & ~4095
            vm.mem_map(start, ((base+size+4095) & ~4095)-start, uc.UC_PROT_READ | uc.UC_PROT_EXEC)
            listing = tool("objdump", "-d", "-z", "--start-address="+hex(base),
                           "--stop-address="+hex(base+size), elf)
            words = re.findall(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)", listing, re.M)
            check(len(words)*4 == size, "incomplete ARM listing for "+name)
            for i, (pc, word, mnemonic) in enumerate(words):
                addr, opcode = int(pc, 16), int(word, 16)
                check(addr == base+4*i, "non-contiguous listing")
                vm.mem_write(addr, pack("<I", opcode))
                self.ops[addr] = (name, mnemonic, opcode >> 28)
        vm.hook_add(uc.UC_HOOK_CODE, self.instruction)
        vm.hook_add(uc.UC_HOOK_MEM_READ | uc.UC_HOOK_MEM_WRITE, self.memory)

    def instruction(self, vm, pc, size, _):
        name, op, cond = self.ops[pc]
        check(size == 4 and not op.startswith("."), "unexpected instruction")
        if pc == self.sym[name][0]:
            self.visits[name] += 1
        if not self.path or name != self.path[-1]:
            self.path.append(name)
        self.current = stats = self.stats[name]
        self.seen = set()
        stats["code_hooks"] += 1
        self.passed = cond >= 14 or passes_condition(cond, vm.reg_read(UC_ARM_REG_CPSR))
        if not self.passed:
            stats["predicate_false"] += 1
            return
        stats["predicate_passed"] += 1
        if op.startswith("v"):
            stats["vfp"] += 1
            if op.startswith("vcvt"):
                stats["vfp_conversion"] += 1
            elif op.startswith(("vadd", "vsub", "vmul", "vdiv", "vmla", "vneg", "vabs")):
                stats["vfp_math"] += 1
            elif op.startswith(("vcmp", "vmrs")):
                stats["vfp_compare_or_status"] += 1
            else:
                stats["vfp_other"] += 1

    def memory(self, vm, access, address, size, value, _):
        check(self.passed, "memory access on predicated-off instruction")
        rw = "read" if access == uc.UC_MEM_READ else "write"
        # One ldm/stm may touch multiple words and multiple regions. Count
        # each issuing instruction once per region and once for all memory.
        if not self.seen:
            self.current["memory_instructions"] += 1
        for offset in range(size):
            area = "guest_global" if ((address+offset) & ~4095) in self.global_pages else region(address+offset)
            if area in ("guest_stack", "guest_global", "brush_world") and "guest" not in self.seen:
                self.current["guest_memory_instructions"] += 1
                self.seen.add("guest")
            key = area+"_"+rw
            self.current[key+"_bytes"] += 1
            if key not in self.seen:
                self.current[key+"_instructions"] += 1
                self.seen.add(key)

    def sweep(self, point, mode):
        vm, g = self.vm, self.g
        self.path = []
        self.visits = Counter()
        self.stats = {name: Counter() for name in CHAIN}
        def put(addr, fmt, *values):
            vm.mem_write(addr, pack("<"+fmt, *values))

        # BSP split x=-256, both endpoints on the front side. One solid
        # brush with six sides bounding [-16,16]^3. All guest globals below
        # belong to this isolated process image and are reset for each run.
        vm.mem_write(CPU, bytes(ARM_SP-CPU))
        for page in {addr & ~4095 for addr in g.values()}:
            vm.mem_write(page, bytes(4096))
        put(WORLD, "I", NODE)
        put(NODE, "Iii", PLANE, -1, -2)
        put(PLANE, "4fI", 1, 0, 0, -256, 0)
        put(WORLD+0x2c0154+12, "HHI", 0, 1, 0)
        put(WORLD+0x400160, "H", 0)
        put(BRUSH, "6I", 1, 6, 0, 0, 0, 0)
        for i in range(6):
            normal = [0, 0, 0]
            normal[i//2] = 1 if i & 1 else -1
            plane = PLANE+32*(i+1)
            put(plane, "4fBBH", *normal, 16, i//2, (1 << (i//2)) if i%2 == 0 else 0, 0)
            put(WORLD+0x88+12*i, "III", plane, SURFACE, 0)

        a, b = {"masked": (-48, 0), "miss": (-48, -32), "hit": (-48, 0),
                "inside": (0, 1)}[mode]
        extent = 0 if point else 4
        put(g["209B0D10"], "I", 1)
        put(g["209B2D20"], "I", 2 if mode == "masked" else 1)
        put(g["209B2D50"], "I", int(point))
        put(g["203489E8"], "3f", a, 0, 0)
        put(g["209B2D44"], "3f", b, 0, 0)
        for key in ("203489F8", "209B0D04"):
            put(g[key], "3f", *([extent]*3))
        put(g["209B0C90"], "3f", *([-extent]*3))
        result = g["20348A08"]
        put(result+44, "f", 1)
        put(CPU, "9I", 0, WORLD, 0, 5, GUEST_SP, 6, 7, 8, 0x202)
        put(GUEST_SP, "IffII", self.sym["nat_guest_return"][0], 0, 1, g["203489E8"], g["209B2D44"])
        vm.reg_write(UC_ARM_REG_R0, CPU)
        vm.reg_write(UC_ARM_REG_SP, ARM_SP)
        vm.reg_write(UC_ARM_REG_LR, STOP)
        vm.emu_start(self.sym[WALK][0], STOP, count=20000)
        check(vm.reg_read(UC_ARM_REG_PC) == STOP and vm.reg_read(UC_ARM_REG_SP) == ARM_SP,
              "ARM return or stack mismatch")
        check(unpack("<5I", vm.mem_read(CPU+12, 20)) == (5, GUEST_SP+20, 6, 7, 8),
              "guest stack or preserved register mismatch")
        check(self.path == ([WALK, LEAF, WALK] if mode == "masked" or CLIP not in self.chain else [WALK, LEAF, CLIP, LEAF, WALK]),
              "unexpected path "+str(self.path))
        check(all(self.visits[name] == 1 for name in set(self.path)), "unexpected recursion")
        check(unpack("<I", vm.mem_read(g["209B0CA8"], 4))[0] == (mode != "masked"),
              "brush visit counter mismatch")
        check(vm.mem_read(BRUSH+12, 4) == pack("<I", 1), "missing leaf visit mark")
        fraction, = unpack("<f", vm.mem_read(result+44, 4))
        allsolid, startsolid = vm.mem_read(result+54, 2)
        if mode == "hit":
            check(abs(fraction-(32-extent-self.epsilon)/48) < 1e-6, "hit fraction "+str(fraction))
        else:
            check(fraction == (0 if mode == "inside" else 1), "wrong fraction")
        check(allsolid == startsolid == (mode == "inside"), "solid flags mismatch")
        # No recursion or siblings in the verified path, so descendant sums
        # are inclusive instruction counts. They are never elapsed times.
        calls = {}
        inclusive = Counter()
        for name in reversed(CHAIN):
            inclusive += self.stats[name]
            calls[name] = dict(calls=self.visits[name], code_hooks=inclusive["code_hooks"],
                               predicate_passed=inclusive["predicate_passed"])
        return dict(fraction=fraction, allsolid=bool(allsolid), exclusive=self.stats, inclusive=calls)


def profile(elf):
    with elf.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    check(digest == ELF_SHA256, "requires matching local prof35 ELF")
    trace = Trace(elf)
    cases = {kind+"_"+mode: trace.sweep(point, mode)
             for kind, point in (("point", True), ("box", False))
             for mode in ("masked", "miss", "hit", "inside")}
    return dict(elf_sha256=digest, emulator="Unicorn "+uc.__version__,
                fixture="single synthetic BSP leaf and six-sided brush", time_us=None,
                cycles=None, cases=cases)


def summary(report):
    """Small aggregate for version control. The CLI emits every field by default."""
    keys = ("predicate_passed", "memory_instructions", "guest_memory_instructions",
            "vfp", "vfp_conversion", "eflags_read_instructions", "eflags_write_instructions")
    result = {k: v for k, v in report.items() if k != "cases"}
    result["columns"] = ["inclusive_passed", *keys]
    result["cases"] = {
        label: {name: [row["inclusive"][name]["predicate_passed"],
                       *(row["exclusive"][name].get(k, 0) for k in keys)] for name in CHAIN}
        for label, row in report["cases"].items()
    }
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--summary", action="store_true")
    args = parser.parse_args()
    report = profile(args.elf)
    print(json.dumps(summary(report) if args.summary else report, indent=2))
