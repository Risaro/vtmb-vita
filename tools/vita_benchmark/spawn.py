"""Generate an isolated map fixture from a local retail BSP, without changing its size."""
import re
import struct


def fixture(original, scene):
    # The vanilla Santa Monica spawn is in an alley and triggers dialogue.
    # Change just the first spawn in the disposable profile's entity lump.
    coords = {'CITY': '-1800 140 -95', 'HIGH_OBJECT_DENSITY': '-1350 250 -95',
              'HIGH_OVERDRAW': '3400 -1700 -560'}
    if scene not in coords:
        return original
    if original[:4] != b'VBSP':
        raise ValueError('expected uncompressed VBSP')
    start, size = struct.unpack_from('<II', original, 8)
    block = original[start:start+size]
    match = re.search(rb'"classname"\s+"info_player_start"[^{}]*?"origin"\s+"([^"]+)"', block)
    if not match:
        raise ValueError('missing player start')
    a, b = match.span(1)
    value = coords[scene].encode()
    if len(value) > b-a:
        raise ValueError('unexpected spawn field width')
    return original[:start+a] + value.ljust(b-a) + original[start+b:]
