"""Write local VBSP 17 brush prefixes to the differential test on stdout."""
import struct
import sys
from pathlib import Path


def prefixes(data):
    if data[:8] != b'VBSP\x11\0\0\0':
        raise ValueError('expected VBSP 17')

    def lump(index, fmt):
        off, size, version, compressed = struct.unpack_from('<4I', data, 8+16*index)
        if version or compressed or off+size > len(data):
            raise ValueError('invalid or unsupported lump')
        return list(struct.iter_unpack(fmt, data[off:off+size]))

    planes = lump(1, '<4f4x')
    sides = lump(19, '<H4xH')
    brushes = lump(18, '<II4x')
    result = bytearray(struct.pack('<I', len(brushes)))
    for first, count in brushes:
        if count < 6 or first+count > len(sides):
            raise ValueError('incomplete brush')
        for index, bevel in sides[first:first+6]:
            result += struct.pack('<4fI', *planes[index], bevel)
    return result


if __name__ == '__main__':
    sys.stdout.buffer.write(prefixes(Path(sys.argv[1]).read_bytes()))
