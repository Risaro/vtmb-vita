"""Time StudioRender 2C002D90 directly on Linux. Requires a local StudioRender
build, x87opt and clang. The original PE path also requires gcc -m32 and Linux
IA32 support. Run from a checkout with python3 tools/vita_benchmark/model_host.py
or pass --base pointing at a populated checkout from a worktree.

Each sample times solver calls and point resets using process CPU time after
one untimed pass. This isolated scalar kernel has no renderer, assets or I/O
in the timed interval. The results are host nanoseconds per point constraint.
"""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import random
import statistics
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/model-host'
PE_SHA = '1c1b3eb3b49be97618ff423e1e190710b189d5ee21385b2fd2b07aafe849ad88'


def fixtures():
    rng = random.Random(8099)
    data = bytearray()
    for i in range(32):
        for j in range(64):
            data += struct.pack('<4f', *(rng.uniform(-100, 100) for _ in range(3)), j)
        data += struct.pack('<16I', *([0]*6 + [192, 0, 64] + [0]*7))
        for j in range(192):
            a, b = rng.randrange(64), rng.randrange(64)
            if i % 2:
                a, b = j % 64, (j+1) % 64
            data += struct.pack('<HHfff', a, b, 0.5, -0.5, rng.uniform(0.1, 200))
    return bytes(data)


def build(base, original):
    def run(*cmd):
        subprocess.run(cmd, check=True, stdout=sys.stderr, cwd=ROOT)

    support = base / 'reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support'
    common = ['gcc', '-O2', '-no-pie', '-I'+str(support), 'tests/model_host.c']
    run('tests/model_fast.sh', base)
    guest = ROOT / 'build/model-test'
    run(*common, guest/'guest.o', '-o', OUT/'x64_x87opt')
    run(*common, '-DNATIVE', 'runtime/bl_model_fast.c', '-o', OUT/'x64_native')

    # Use the same input slice but retain all SR x87 calls for a baseline.
    run('clang', '-Wno-override-module', '-O2', '-c', guest/'guest.ll', '-o', OUT/'sr.o')
    patch = base / 'reference/Bloodlines-MacOS-Metal/tools/sr-x87-flags.patch'
    run('patch', '-s', '-i', patch, '-o', OUT/'llasm_float.c', support/'llasm_float.c')
    run(*common, '-fno-strict-aliasing', OUT/'llasm_float.c', OUT/'sr.o', '-lm',
        '-o', OUT/'x64_sr')

    modes = {m: (OUT/m, '0') for m in ['x64_sr', 'x64_x87opt', 'x64_native']}
    if original:
        # Only the checked leaf solver + two constants from the user's own
        # image. Internal relative branches work unchanged. The two absolute
        # x87 loads need a read-only section at their original virtual address.
        pe = (base/'build/StudioRender/StudioRender.pe').read_bytes()
        code, constants = pe[0x2d90:0x309b], pe[0x6c118:0x6c150]
        if hashlib.sha256(code + constants).hexdigest() != PE_SHA:
            raise ValueError('unsupported StudioRender image')
        (OUT/'solver.bin').write_bytes(code)
        (OUT/'constants.bin').write_bytes(constants)
        (OUT/'entry.S').write_text('''.text
.globl pe_solver
pe_solver:
.incbin "build/model-host/solver.bin"
.section .solver_const,"a",@progbits
.incbin "build/model-host/constants.bin"
.section .note.GNU-stack,"",@progbits
''')
        run(*common, '-m32', '-Wl,--section-start=.solver_const=0x2c06c118',
            OUT/'entry.S', '-o', OUT/'i386')
        for bits in (24, 53, 64):
            modes[f'i386_x87_{bits}'] = (OUT/'i386', str(bits))
    return modes


def compare(out, ref):
    pairs = list(zip(struct.iter_unpack('<f', out), struct.iter_unpack('<f', ref)))
    return dict(bit_different_floats=sum(a != b for a, b in zip(
                    struct.iter_unpack('<I', out), struct.iter_unpack('<I', ref))),
                max_abs_difference=max(abs(a[0]-b[0]) for a, b in pairs))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', type=Path, default=ROOT)
    parser.add_argument('--trials', type=int, default=7)
    parser.add_argument('--loops', type=int, default=64)
    parser.add_argument('--skip-i386', action='store_true')
    args = parser.parse_args()
    if not (1 <= args.trials <= 101 and 1 <= args.loops <= 4096):
        parser.error('expected 1..101 trials, 1..4096 loops')
    OUT.mkdir(parents=True, exist_ok=True)
    modes = build(args.base.resolve(), not args.skip_i386)
    data = fixtures()
    samples = {m: [] for m in modes}
    results = {}
    order = list(modes)
    rng = random.Random(1024)
    for _ in range(args.trials):
        rng.shuffle(order)
        for mode in order:
            exe, cw = modes[mode]
            raw = subprocess.check_output([exe, str(args.loops), cw], input=data, timeout=30)
            if len(raw) != 32768 + 8:
                raise RuntimeError(f'{mode} returned incomplete data')
            if results.setdefault(mode, raw[:-8]) != raw[:-8]:
                raise RuntimeError(f'{mode} was nondeterministic')
            ns, = struct.unpack('<Q', raw[-8:])
            samples[mode].append(round(ns / (32 * 192 * args.loops), 4))
    versions = {cc: subprocess.check_output([cc, '--version'], text=True).splitlines()[0]
                for cc in ('clang', 'gcc')}
    cpu = next((line.split(':', 1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines()
                if line.startswith('model name')), None)
    report = dict(platform=platform.platform(), cpu=cpu, compilers=versions,
                  solver='StudioRender 0x2C002D90 scalar', pe_slice_sha256=None if args.skip_i386 else PE_SHA,
                  case_count=32, constraints_per_case=192,
                  loops_per_trial=args.loops, trials=args.trials, clock='process_cpu_ns',
                  fixture_sha256=hashlib.sha256(data).hexdigest(),
                  reference='x64_x87opt', output_floats=8192, modes={})
    ref = results['x64_x87opt']
    for mode, times in samples.items():
        report['modes'][mode] = dict(median_ns_per_edge=statistics.median(times),
                                    ns_per_edge=times, **compare(results[mode], ref))
    text = json.dumps(report, indent=2, allow_nan=False)
    (OUT/'results.json').write_text(text+'\n')
    print(text)
    if results['x64_native'] != ref or results['x64_sr'] != ref:
        raise SystemExit('x64 regression')
    if not args.skip_i386 and results['i386_x87_53'] != ref:
        raise SystemExit('53-bit x87 result differs from the translation')


if __name__ == '__main__':
    main()
