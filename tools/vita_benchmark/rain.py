"""Generate a private rain density fixture from the installed base game."""
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from native.beach_particles import packed_particles, spawn_rates

MODES = {'rain_full': 1, 'rain_half': 2, 'rain_quarter': 4}
NAME = 'Rain_Box_emitter.txt'


def scaled(data, divisor):
    if divisor not in MODES.values():
        raise ValueError('unsupported density')
    rates = spawn_rates(data)
    if set(rates) != {'raindrops', 'raindrops2', 'rainmist'}:
        raise ValueError('unexpected emitter dependencies')
    def rewrite(m):
        values = m[2]
        if not re.fullmatch(rb'[1-9]\d*(?:[,~][1-9]\d*)*', values):
            raise ValueError('unknown rate grammar')
        def divide(n):
            return str(max(1, (int(n[0]) + divisor//2) // divisor)).encode()
        return m[1]+re.sub(rb'\d+', divide, values)+b'"'
    result, count = re.subn(rb'(?mi)^([ \t]*rate[ \t]+")([^"\r\n]*)"', rewrite, data)
    if count != len(rates) or set(spawn_rates(result)) != set(rates):
        raise ValueError('unexpected rate count')
    return result


def emitter(game):
    entries = packed_particles(game/'Vampire').get(NAME.lower(), [])
    if len(entries) != 1 or not 1 <= entries[0][2] <= 8192:
        raise ValueError('need one matching base rain definition')
    pack, offset, length = entries[0]
    with pack.open('rb') as f:
        f.seek(offset)
        return f.read(length)


@contextmanager
def temporary(path, data):
    with path.open('xb') as f:
        identity = os.fstat(f.fileno())
        try:
            f.write(data)
            f.flush()
            yield
        finally:
            if os.path.samestat(identity, path.lstat()):
                path.unlink()


@contextmanager
def fixture(box, mod, out, mode):
    guard = box/'.rain-fixture'
    if guard.is_symlink() or guard.exists():
        raise ValueError('check the sandbox for an interrupted rain fixture')
    if mode not in MODES:
        yield
        return
    folder = box/mod/'particles'
    target = folder/NAME
    if not folder.resolve().is_relative_to(box.resolve()):
        raise ValueError('particle directory outside sandbox')
    if target.is_symlink() or target.exists():
        raise ValueError('unexpected mixed-case rain file in sandbox, check for a stale fixture')
    original = emitter(folder.parent.parent)
    data = scaled(original, MODES[mode])
    meta = dict(original=hashlib.sha256(original).hexdigest(),
                fixture=hashlib.sha256(data).hexdigest(), rates=spawn_rates(data))
    (out/'rain.json').write_text(json.dumps(meta, indent=2)+'\n')
    with temporary(guard, meta['fixture'].encode()):
        with temporary(target, data):
            yield


PACKED = {'packed_full': 1, 'packed_half': 2}


def packed_fixture(seed, box, mod, out, mode, fresh):
    source = (seed/mod).parent/'Vampire'
    entries = packed_particles(source).get(NAME.lower(), [])
    if len(entries)!=1 or not 1<=entries[0][2]<=8192:
        raise ValueError('need one matching packed emitter')
    pack, offset, length = entries[0]
    target = (box/mod).parent/'Vampire'/pack.name
    if (box.is_symlink() or not target.resolve().is_relative_to(box.resolve())
            or target.is_symlink() or target.samefile(pack) or target.stat().st_nlink!=1
            or target.stat().st_size != pack.stat().st_size):
        raise ValueError('expected an independent sandbox pack')
    with pack.open('rb') as f:
        f.seek(offset)
        original = f.read(length)
    data = scaled(original, PACKED[mode])
    if len(original)!=length or len(data)>length or not original.endswith(b'\n'):
        raise ValueError('invalid fixed-length particle entry')
    data = data.ljust(length,b' ')
    with target.open('r+b' if fresh else 'rb') as f:
        f.seek(offset)
        if f.read(length)!=(original if fresh else data):
            raise ValueError('unexpected packed emitter content')
        if fresh and data!=original:
            f.seek(offset)
            f.write(data)
            f.seek(offset)
            if f.read(length)!=data:
                raise ValueError('sandbox emitter validation failed')
    meta = dict(pack=pack.name,offset=offset,length=length,original=hashlib.sha256(original).hexdigest(),
                fixture=hashlib.sha256(data).hexdigest(),rates=spawn_rates(data))
    (out/'rain.json').write_text(json.dumps(meta,indent=2)+'\n')
