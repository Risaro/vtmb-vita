import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
from shaders import audit, scan_cache

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    data = b'GXP\0' + bytes(4) + (129).to_bytes(4, 'little') + bytes(120)
    for i, blob in enumerate((data, data[:-4], b'bad!' + data[4:], b'')):
        (root / f'bl1-{i:016x}.gxp').write_bytes(blob)
    valid, damaged = scan_cache(root)
    assert valid == {'0' * 16: 132}
    assert len(damaged) == 3

result = audit('''[gxm] shader 123456789abcdef0 503 ms, peak 123 KiB, live 1 KiB
[gxm] frame 60: ... 3 shaders (1 compiled now)
[transition] start -> sm_hub_1.bsp: released 0
[gxm] pixel shader 123456789abcdef1 did not compile (compiler memory 0 KiB)
[gxm] shader 123456789abcdef1 2252 ms, peak 456 KiB, live 0 KiB
[gxm] frame 120: ... 3 shaders (2 compiled now)'''.splitlines())
assert result['compile_attempts_at_last_frame'] == 2
assert result['logged_ms'] == 2755
assert result['failed_keys'] == ['123456789abcdef1']
event = result['events'][0]
assert event['stage'] == 'pixel' and event['map'] == 'sm_hub_1' and event['after_frame'] == 60
assert audit([])['max_logged_ms'] is None
