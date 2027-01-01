#!/usr/bin/env python3
"""Read-only BEACH particle audit. No map, asset or installation is modified.

python3 tools/native/beach_particles.py > build/native/audit/beach.json

The CPU35 engine PE has an 18-channel particle property table at 0x201A83D0.
The two sample markers below identify original virtual addresses in engine.dll.
Their inferred names describe observed behavior, not exported symbols.
"""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[2]
CONTRACTS = {
    'loc_200CC960': {
        'purpose': 'recursive particle simulation, bounds, collision, child creation and retirement',
        'ecx': 'particle manager', 'return_pop': 16,
        'args': ['particle pointer', 'float dt', 'opaque callback argument', 'parent displacement pointer'],
        'particle_offsets': {'flags': 0x24, 'callback': 0x28, 'parent': 0x30, 'sibling': 0x34,
                             'first_child': 0x38, 'origin': 0x48, 'linear_offset': 0x54,
                             'radius_theta_phi': 0x60, 'position': 0x6c, 'displacement': 0x78},
        'manager_offsets': {'bounds_min': 8, 'bounds_max': 20},
        'preserve': 'The expired parent still propagates bounds and updates live children.'
    },
    'loc_200CE380': {
        'purpose': 'advance normalized life, integrate active property tracks, start due keyframes',
        'return_pop': 8, 'args': ['particle pointer', 'float dt'],
        'particle_offsets': {'definition': 4, 'next_key': 0x10, 'active_mask': 0x14,
                             'first_track_u16': 0x18, 'end_track_u16': 0x1a,
                             'life': 0x1c, 'inverse_lifetime': 0x20, 'tracks': 0x9c,
                             'emitter_states': 0x1a4},
        'definition_offsets': {'loop_start': 0xa0, 'keyframes': 0xa4,
                               'key_count': 0xb0, 'emitter_count': 0xc4},
        'preserve': 'Each 12-byte track stores value, slope and end. Keep key order, RNG, wrap and angle interpolation.'
    }
}


def packed_particles(folder):
    """Index the small flat footer tables. Ignore directory entries with no data."""
    index = {}
    for path in sorted(folder.glob('pack*.vpk')):
        with path.open('rb') as f:
            end = f.seek(-9, 2)
            count, offset, _ = struct.unpack('<IIB', f.read(9))
            if offset > end or count > (end - offset) // 12:
                raise ValueError(f'bad pack footer {path}')
            f.seek(offset)
            for _ in range(count):
                n, = struct.unpack('<I', f.read(4))
                if n > 1024 or f.tell() + n + 8 > end:
                    raise ValueError(f'bad pack name {path}')
                name = f.read(n).lower()
                pos, size = struct.unpack('<II', f.read(8))
                if size and name.startswith(b'particles/') and name.endswith(b'.txt'):
                    if pos + size > offset:
                        raise ValueError(f'bad pack range {path}')
                    leaf = name[10:].decode('latin1')
                    index.setdefault(leaf, []).append((path, pos, size))
    return index


def spawn_rates(data):
    """Summarize simple spawn blocks in the two rain emitters, not a script evaluator."""
    text = re.sub(r'//[^\n]*', '', data.decode('latin1'))
    out = {}
    for body in re.findall(r'\bspawn\s*\{([^{}]*)\}', text, re.I):
        fields = dict(re.findall(r'(\w+)\s+"([^"]+)"', body.lower()))
        if 'particle' in fields:
            out[fields['particle']] = fields.get('rate')
    return out


def map_definitions(path):
    with path.open('rb') as f:
        magic, version, offset, size = struct.unpack('<4sIII', f.read(16))
        if magic != b'VBSP' or version != 17 or offset + size > path.stat().st_size:
            raise ValueError('unsupported BSP')
        f.seek(offset)
        entities = f.read(size).decode('latin1')
    found = Counter()
    for block in re.findall(r'\{([^{}]*)\}', entities):
        props = dict(re.findall(r'"([^"]+)"\s+"([^"]*)"', block))
        if 'particle_definition' in props:
            found[(props['particle_definition'], props.get('active'))] += 1
    return [dict(name=name, initial_active=active, count=n) for (name, active), n in found.items()]


def case_misses(text, folder):
    requested = set(re.findall(r'Missing file .*?target path: ux0:/vtmb/unofficial_patch_ru/particles/([^/()]+\.txt)\)', text, re.I))
    stored = {p.name for p in folder.iterdir() if p.is_file()}
    return sorted(name for name in requested if name not in stored and name.lower() in stored)


def audit(game, run):
    mod = game / 'Unofficial_Patch_RU'
    folder = mod / 'particles'
    archive = packed_particles(game / 'Vampire')
    rain = 'rain_box_emitter.txt'
    rates = {'patch': spawn_rates((folder / rain).read_bytes())}
    for path, pos, size in archive[rain]:
        with path.open('rb') as f:
            f.seek(pos)
            rates[path.name] = spawn_rates(f.read(size))
    names = {p.name.lower() for p in folder.glob('*.txt')} | set(archive)
    names.update(p.name.lower() for p in (game / 'Vampire/particles').glob('*.txt'))
    profile = json.loads((run / 'hotspots.json').read_text())
    if profile['scenario'] != 'BEACH':
        raise ValueError('expected BEACH')
    return dict(contracts=CONTRACTS, samples=profile['samples'],
                particle_markers=[s for s in profile['top'] if s['symbol'] in CONTRACTS],
                definitions=map_definitions(mod / 'maps/sm_pier_1.bsp'),
                case_misses=case_misses((run / 'emulator.log').read_text(errors='replace'), folder),
                rain_spawn_parameters=rates,
                unresolved_rain_children=sorted({n for group in rates.values() for n in group
                                                 if n + '.txt' not in names}),
                limits='Markers include waits and unmarked callees. Probes and declared rates cannot establish live particle counts.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=ROOT / 'build/bench/sandbox/profile/ux0/vtmb')
    parser.add_argument('--run', type=Path, default=ROOT / 'build/bench/runs/beachprof')
    args = parser.parse_args()
    print(json.dumps(audit(args.game, args.run), indent=2))
