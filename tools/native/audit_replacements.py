#!/usr/bin/env python3
"""Check replacement metadata and export local ARM evidence.

python3 tools/native/audit_replacements.py --source-only  # checkout without game
python3 tools/native/audit_replacements.py                # local CPU35 artifacts
python3 tools/native/audit_replacements.py --objects build/x87cpu35/vita --skip-profile

The full audit is specific to the archived profiler run. It verifies both file
hashes and resolves function markers using the logged image slide. Never publish
build/native/audit, its disassembly contains translated game code.
"""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'build/native/audit'
SDK = Path(os.getenv('VITASDK', Path.home() / 'vitasdk'))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def tool(name, *args):
    return subprocess.check_output([SDK / 'bin' / ('arm-vita-eabi-' + name), *args],
                                   text=True, errors='replace')


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def validate(rows):
    seen = set()
    for row in rows:
        key = (row['module'], row['va'])
        name = row['symbol']
        require(key not in seen and re.fullmatch('[A-F0-9]{8}', key[1]), key)
        seen.add(key)
        require(row['abi'] and row['evidence'] and (row.get('validation') or
                (ROOT / row['test']).is_file()), name)
        crt = name.startswith('bl_crt_')
        function = name + '_c' if crt else name
        code = (ROOT / row['source']).read_text()
        require(re.search(r'^void ' + function + r'\((?:_cpu|void) \*\w+\)', code, re.M), function)
        if crt:
            require('0=' + name + '\n' in (ROOT / 'tools/crt_signatures.txt').read_text(), name)
            asm = (ROOT / 'runtime/llasm/crt.llasm').read_text()
            match = re.search(r'proc ' + name + r' public\s+call ' + function +
                              r' \$\s+Call_Asm_Return (\d+)', asm)
            require(match and int(match[1]) == row['pop_bytes'], name)
        else:
            sci = ROOT / 'modules' / key[0] / 'instruction_replacements.manual.sci'
            lines = [s for s in sci.read_text().splitlines() if s.startswith('loc_' + key[1] + ',')]
            require(len(lines) == 1 and '|call ' + name + ' $|' in lines[0], name)
            pop = re.search(r'\|POP tmp1\|(?:add esp, esp, (\d+)\|)?tcall tmp1\|', lines[0])
            require(pop and int(pop[1] or 0) == row['pop_bytes'], name + ' stack cleanup')


def profile(text, symbols):
    frame = 0
    base = next(a for a, s in symbols.items() if s == 'bl_prof_frame')
    rows = []
    for line in text.splitlines():
        if m := re.match(r'\[gxm\] frame (\d+):', line):
            frame = int(m[1])
        elif m := re.match(r'\[prof\] (\d+) samples, base (0x[\da-fA-F]+)', line):
            delta = int(m[2], 16) - base
            counts = Counter()
            rows.append((frame, int(m[1]), counts))
        elif line.startswith('[prof] '):
            require(rows, 'profile missing base')
            for raw, count in re.findall(r'([\da-fA-F]+):(\d+)', line):
                address = int(raw, 16)
                key = str(address) if address < 64 else symbols.get(address - delta, 'unknown')
                counts[key] += int(count)
    require(rows and all(sum(c.values()) <= n for _, n, c in rows), 'invalid sample counts')
    return rows


def check_profile(evidence):
    log, elf = (ROOT / evidence[k] for k in ('log', 'elf'))
    require(sha(log) == evidence['log_sha256'] and sha(elf) == evidence['elf_sha256'],
            'use the matching historical log and profiler ELF')
    syms = {int(a, 16): name for a, name in re.findall(
        r'^([0-9a-f]+) [Tt] (\S+)$', tool('nm', '-n', elf), re.M)}
    rows = profile(log.read_text(errors='replace'), syms)
    selected = [(n, c) for f, n, c in rows if f >= evidence['steady_min_frame']]
    total = sum(n for n, _ in selected)
    counts = sum((c for _, c in selected), Counter())
    require(total == evidence['steady_samples'], 'profile window mismatch')
    for key, expected in evidence['markers'].items():
        require(counts[key] == expected, key)
    for row in evidence['loading_stricmp']:
        require(any([f, c['loc_20172C30'], n] == row for f, n, c in rows), row)
    return dict(samples=total, reported_counts=counts)


def thunks(module, names):
    prefix = 'nat_thunk_' + module + '_'
    src = ROOT / 'build/native/vita'
    hooks = (src / (module + '.hooks')).read_text().splitlines()
    require(len(set(hooks)) == len(hooks) and hooks, module + ' duplicate or absent hooks')
    records = {a: {} for a in hooks}
    require({n[len(prefix):] for n in names if n.startswith(prefix)} == set(hooks),
            module + ' thunk mismatch')
    with (src / (module + '.tab')).open() as f:
        for line in f:
            k, a, *v = line.split()
            entry = records.get(a.upper())
            if entry is None:
                continue
            require(k != 'deny', 'denied hook ' + a)
            if k in ('live', 'pop', 'stk'):
                entry[k] = int(v[0])
            elif k == 'proc':
                entry[k] = True
    require(all(v.get('proc') for v in records.values()), 'hook without guest proc')
    return records


def audit(registry, objects, skip_profile):
    OUT.mkdir(parents=True, exist_ok=True)
    data = {'objects': {}, 'thunks': {}, 'assembly': {}}
    if not skip_profile:
        data['profile'] = check_profile(registry['evidence'])
        sig = ROOT / 'build/cpu35root/build/engine/external_procedures.sci'
        records = set(sig.read_text().splitlines())
        for row in registry['replacements']:
            if row['symbol'].startswith('bl_crt_'):
                require(f"loc_{row['va']},{row['symbol']}" in records, row['symbol'])
    modules = set(registry['native_bridge']['modules']) | set(registry['profile_targets'])
    for mod in sorted(modules | {r['module'] for r in registry['replacements']}):
        obj = objects / (mod + '.o')
        desc = tool('readelf', '-A', obj)
        require(all(a in desc for a in ('cortex-a9', 'VFPv3', 'NEON', 'Tag_ABI_VFP_args: VFP registers')), obj)
        data['objects'][mod] = sha(obj)
        nm = tool('nm', obj)
        names = set(re.findall(r'^[0-9a-f]+ [tT] (\S+)$', nm, re.M))
        imports = set(re.findall(r'^ +U (\S+)$', nm, re.M))
        for r in registry['replacements']:
            if r['module'] == mod:
                require(r['symbol'] in imports, r['symbol'] + ' missing in ' + str(obj))
        if mod in registry['native_bridge']['modules']:
            data['thunks'][mod] = thunks(mod, names)
        for va in registry['profile_targets'].get(mod, []):
            sym = 'loc_' + va
            source = obj
            if sym not in names and not skip_profile and sym == 'loc_20172C30':
                # CPU35 replaced this profiled guest loop with a C helper.
                source = ROOT / 'build/p35/vita/engine.o'
                require(sha(source) == registry['evidence']['profile_engine_sha256'], source)
            elif sym not in names and skip_profile:
                continue
            asm = tool('objdump', '-dr', '--disassemble=' + sym, source)
            require('<' + sym + '>:' in asm, sym)
            filename = mod + '-' + sym + '.asm'
            (OUT / filename).write_text(asm)
            data['assembly'][filename] = dict(object=str(source),
                sha256=data['objects'][mod] if source == obj else sha(source),
                direct_calls=re.findall(r'R_ARM_(?:CALL|JUMP24)\s+(\S+)', asm),
                arm_words=len(re.findall(r'^\s*[0-9a-f]+:\s+[0-9a-f]{8}\s', asm, re.M)))
    (OUT / 'registry.json').write_text(json.dumps(dict(registry, audit=data), indent=2) + '\n')
    print({k:len(v) for k,v in data['thunks'].items()}, len(data['assembly']), 'disassemblies', OUT)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--source-only', action='store_true')
    cli.add_argument('--skip-profile', action='store_true')
    cli.add_argument('--objects', type=Path, default=ROOT / 'build/x87cpu35/vita')
    args = cli.parse_args()
    reg = json.loads((HERE / 'replacements.json').read_text())
    validate(reg['replacements'])
    print(len(reg['replacements']), 'replacement contracts checked')
    if not args.source_only:
        audit(reg, args.objects, args.skip_profile)
