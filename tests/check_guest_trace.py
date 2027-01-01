"""Opt-in replay test using the local CPU35 profiling ELF and Unicorn 2.1.4."""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/vita_benchmark"))
from guest_trace import CHAIN, passes_condition, profile, summary


def test_conditions():
    for a in (0, 1, 0x7fffffff, 0x80000000, 0xffffffff):
        for b in (0, 1, 0x7fffffff, 0x80000000, 0xffffffff):
            x = (a ^ (1 << 31)) - (1 << 31)
            y = (b ^ (1 << 31)) - (1 << 31)
            n = bool((a-b) & (1 << 31))
            v = not -(1 << 31) <= x-y < (1 << 31)
            flags = (n << 31) | ((a == b) << 30) | ((a >= b) << 29) | (v << 28)
            for i, truth in enumerate((a == b, a >= b, n, v, a > b, x >= y, x > y)):
                assert passes_condition(2*i, flags) == truth
                assert passes_condition(2*i+1, flags) != truth


if __name__ == "__main__":
    test_conditions()
    result = profile(Path(sys.argv[1]))
    assert summary(result) == json.loads((ROOT / "perf/guest-trace.json").read_text())
    for case in result["cases"].values():
        total = 0
        for symbol in reversed(CHAIN):
            s = case["exclusive"][symbol]
            assert s["predicate_passed"] + s["predicate_false"] == s["code_hooks"]
            assert s["guest_memory_instructions"] <= s["memory_instructions"] <= s["predicate_passed"]
            assert sum(s[k] for k in ("vfp_math", "vfp_conversion", "vfp_compare_or_status", "vfp_other")) == s["vfp"]
            total += s["predicate_passed"]
            assert case["inclusive"][symbol]["predicate_passed"] == total
    print("All 8 pinned ARM traces and condition checks passed")
