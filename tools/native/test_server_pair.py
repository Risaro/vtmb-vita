"""Small bridge-only test against local Vampire inputs. No guest build required."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

PAIR = {"1003BAD0", "1003BDD0"}


class ServerPair(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not hasattr(cls, "build"):
            raise unittest.SkipTest("run test_server_pair.py <build> <bridge> with local inputs")
        cls.tab = cls.build / "native/vita/vampire.tab"
        cls.pe = cls.build / "vampire/vampire.pe"
        cls.blocks = cls.build / "native/vampire"
        cls.callers = {"101CD9E0", "1011ABC0", "10040390", "100F7060"}
        for row in cls.tab.read_text().splitlines():
            if row.startswith("cal "):
                _, caller, *targets = row.upper().split()
                if {"1000AC8B", "101CD9E0"}.intersection(targets):
                    cls.callers.add(caller)

    def generate(self, pe=None, tab=None, blocks=None, addresses=None):
        with tempfile.TemporaryDirectory() as tmp:
            bc, hooks = Path(tmp) / "v.bc", Path(tmp) / "v.hooks"
            env = dict(os.environ, BRIDGE_SERVER_PE=str(pe or ""))
            env.pop("BRIDGE_NODIRECT", None)
            env.pop("BRIDGE_CHECK", None)
            subprocess.run([self.bridge, "vampire", blocks or self.blocks, tab or self.tab,
                            bc, hooks, ",".join(sorted(addresses or self.callers))],
                           check=True, env=env, stdout=subprocess.DEVNULL)
            ir = subprocess.check_output(["llvm-dis", bc, "-o", "-"], text=True)
            return (set(hooks.read_text().split()), ir,
                    Path(str(hooks) + ".rejected").read_text().splitlines())

    def test_exact_delta(self):
        base, _, rejected = self.generate()
        expected = set(self.tab.with_suffix(".hooks").read_text().split())
        self.assertEqual(base, expected.intersection(self.callers))
        hooks, ir, remaining = self.generate(self.pe)
        self.assertFalse(base & PAIR)
        self.assertEqual(hooks, base | PAIR)
        self.assertIn("101CD9E0 implicit stack argument", remaining)
        self.assertEqual(set(rejected) - set(remaining),
                         {va + " implicit stack argument" for va in PAIR})
        self.assertNotIn("@nat_vampire_101CD9E0(", ir)
        entity, think = (re.search(r"^define void @nat_vampire_" + va + r"\(.*?^}",
                                   ir, re.S | re.M)[0] for va in sorted(PAIR))
        for body in (entity, think):
            self.assertEqual(body.count("@out_0_ptr.i32(ptr %0, i32 ptrtoint "
                                        "(ptr @vampire_fn_101CD9E0 to i32)"), 1)
        self.assertIn("fadd double", entity)
        self.assertIn("fcmp uge double", entity)
        self.assertEqual(think.count("store float "), 3)  # curtime before both calls and on exit
        self.assertEqual(think.count("call void @nat_vampire_1003BAD0("), 2)
        self.assertEqual(think.count("call ptr @nat_vampire_100F7060("), 2)
        before, after = entity.split("call void @nat_vampire_10040390(")
        head = "@vampire_sec_data, i32 4222940"  # g_10939fdc
        self.assertRegex(before.split(head)[1], r"store i32 %\d+, ptr")
        self.assertIn("store i32 0, ptr", after.split(head)[1])

    def test_input_mismatch_falls_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            stale = tmp / "stale.tab"
            stale.write_bytes(self.tab.read_bytes() + b"\n")
            for va in PAIR:
                name = va.lower() + ".bc"
                (tmp / name).symlink_to(self.blocks / name)
            (tmp / "1003bad0.bc").unlink()
            (tmp / "1003bad0.bc").symlink_to(self.blocks / "1003bdd0.bc")
            for params in ({"pe": stale}, {"pe": self.pe, "tab": stale},
                           {"pe": self.pe, "blocks": tmp}):
                with self.subTest(**params):
                    self.assertFalse(self.generate(addresses=PAIR, **params)[0])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("bridge", type=Path)
    args = parser.parse_args()
    ServerPair.build = args.build.resolve()
    ServerPair.bridge = args.bridge.resolve()
    unittest.main(argv=[__file__])
