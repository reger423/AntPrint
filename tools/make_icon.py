"""Regenerate the embedded Windows icon with Python 3 and no dependencies."""

import struct
import zlib
from pathlib import Path


def circle(x, y, cx, cy, radius):
    return (x - cx) ** 2 + (y - cy) ** 2 <= radius * radius


def stroke(x, y, x1, y1, x2, y2, radius):
    dx, dy = x2 - x1, y2 - y1
    t = max(0, min(1, ((x - x1) * dx + (y - y1) * dy) / (dx * dx + dy * dy)))
    return circle(x, y, x1 + t * dx, y1 + t * dy, radius)


def ink(x, y):
    if not circle(x, y, max(18, min(46, x)), max(18, min(46, y)), 15.5):
        return None
    if any(circle(x, y, 32, cy, radius) for cy, radius in ((22, 4.4), (31, 4.9), (40, 7.1))):
        return (32, 50, 29)
    for side in (1, -1):
        if stroke(x, y, 32 + side * 2, 21, 32 + side * 6.5, 15, 1.08):
            return (41, 57, 37)
        for i in (-1, 0, 1):
            y1 = 31 + i * 5.25
            if stroke(x, y, 32 + side * 2, y1, 32 + side * 14, y1 + i * 4.5, 1.18):
                return (41, 57, 37)
    return (201, 246, 151)


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def render(size):
    ss = 4 if size <= 64 else 2
    scale = 64 / (size * ss)
    bitmap = bytearray()
    for y in range(size):
        bitmap.append(0)
        for x in range(size):
            colors = [color for j in range(ss) for i in range(ss)
                      if (color := ink((x * ss + i + 0.5) * scale, (y * ss + j + 0.5) * scale)) is not None]
            if colors:
                bitmap.extend(round(sum(channel) / len(colors)) for channel in zip(*colors))
                bitmap.append(round(255 * len(colors) / (ss * ss)))
            else:
                bitmap.extend(b'\0\0\0\0')
    ihdr = struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
            chunk(b'IDAT', zlib.compress(bitmap, level=9)) + chunk(b'IEND', b''))


def main():
    sizes = [16, 24, 32, 48, 64, 256]
    rendered = [render(size) for size in sizes]
    offset = 6 + 16 * len(sizes)
    entries = bytearray(struct.pack('<HHH', 0, 1, len(sizes)))
    for size, img in zip(sizes, rendered):
        entries.extend(struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(img), offset))
        offset += len(img)
    icon = Path(__file__).resolve().parents[1] / 'src' / 'AntPrint.ico'
    icon.write_bytes(entries + b''.join(rendered))


if __name__ == '__main__':
    main()
