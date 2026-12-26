"""Generate the four Ladno tray states and the Explorer icon without font or image dependencies."""
from pathlib import Path
import math
import struct
import zlib


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def pixel(x, y, state):
    # A rounded tile with a Cyrillic Л, pause, or alert mark on a 32-unit grid.
    if math.hypot(max(abs(x - 16) - 8, 0), max(abs(y - 16) - 8, 0)) > 7.5:
        return 0, 0, 0, 0
    if state == "pause":
        mark = 8 < y < 24 and (9 < x < 14 or 18 < x < 23)
    elif state == "warning":
        mark = 14 < x < 18 and (6 < y < 18 or 21 < y < 25)
    else:
        mark = 7 < y < 25 and (19 < x < 24 or (x - 10.5) <= (25 - y) * .32 < x - 5.5 or
                               (7 < y < 11.5 and 10 < x < 22))
        if state == "manual" and math.hypot(x - 15, y - 23) < 2:
            mark = True
    if mark:
        return 255, 255, 255, 255
    color = {"auto": (0, 120, 110), "manual": (48, 85, 191), "pause": (88, 98, 117),
             "warning": (175, 70, 5)}[state]
    return tuple(int(c + (32 - y) * .85) for c in color) + (255,)


def png(size, state):
    raw = bytearray()
    for j in range(size):
        raw.append(0)
        for i in range(size):
            samples = [pixel((i + (dx + .5) / 4) * 32 / size, (j + (dy + .5) / 4) * 32 / size, state)
                       for dx in range(4) for dy in range(4)]
            count = max(1, sum(bool(color[3]) for color in samples))
            raw.extend(sum(channel) // (16 if k == 3 else count) for k, channel in enumerate(zip(*samples)))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def write(directory):
    for state in ("auto", "manual", "pause", "warning"):
        sizes = (16, 20, 24, 32, 40, 48, 64)
        header = bytearray(struct.pack("<HHH", 0, 1, len(sizes)))
        blobs = bytearray()
        for size in sizes:
            data = png(size, state)
            header.extend(struct.pack("<BBBBHHII", size, size, 0, 0, 1, 32, len(data),
                                      6 + len(sizes) * 16 + len(blobs)))
            blobs.extend(data)
        (directory / (state + ".ico")).write_bytes(header + blobs)


if __name__ == "__main__":
    write(Path(__file__).resolve().parents[2] / ".build/windows")
