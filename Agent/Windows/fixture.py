"""Generate an uncompressed synthetic RGGB DNG with a linear ramp. No camera files."""
import array
import struct
import sys
from pathlib import Path


def dng(path, width=1024, height=768, orientation=6):
    tags = {}
    def tag(key, kind, *values):
        if kind == 2:
            data = values[0].encode("ascii") + b"\0"
            tags[key] = (kind, len(data), data)
        else:
            code = {1: "B", 3: "H", 4: "I", 5: "II", 10: "ii"}[kind]
            data = b"".join(struct.pack("<" + code, *(v if isinstance(v, tuple) else (v,))) for v in values)
            tags[key] = (kind, len(values), data)

    tag(256, 4, width)
    tag(257, 4, height)
    tag(258, 3, 16)
    tag(259, 3, 1)
    tag(262, 3, 32803)
    tag(271, 2, "Synthetic")
    tag(272, 2, "Ramp")
    tag(273, 4, 0)
    tag(274, 3, orientation)
    tag(277, 3, 1)
    tag(278, 4, height)
    tag(279, 4, width * height * 2)
    tag(284, 3, 1)
    tag(33421, 3, 2, 2)
    tag(33422, 1, 0, 1, 1, 2)
    tag(50706, 1, 1, 4, 0, 0)
    tag(50707, 1, 1, 1, 0, 0)
    tag(50708, 2, "Synthetic Ramp")
    tag(50714, 3, 0)
    tag(50717, 4, 65535)
    tag(50721, 10, *((n, 10000) for n in (9000, -1500, -500, -3000, 12000, 1000, -500, 1500, 6500)))
    tag(50728, 5, (1, 2), (1, 1), (2, 3))
    tag(50778, 3, 21)
    offset = 14 + len(tags) * 12
    tag(273, 4, offset + sum(len(b) + len(b) % 2 for _, _, b in tags.values() if len(b) > 4))
    tail = bytearray()
    with Path(path).open("xb") as f:
        f.write(struct.pack("<2sHIH", b"II", 42, 8, len(tags)))
        for key, (kind, count, data) in sorted(tags.items()):
            if len(data) > 4:
                tail.extend(data + b"\0" * (len(data) % 2))
                data = struct.pack("<I", offset)
                offset = 14 + len(tags) * 12 + len(tail)
            f.write(struct.pack("<HHI4s", key, kind, count, data))
        f.write(b"\0" * 4 + tail)
        rows = []
        for parity in (0, 1):
            row = array.array("H", ((2000 + x * 23000 // width) * (3, 6, 6, 4)[parity * 2 + x % 2] // 6
                                    for x in range(width)))
            if sys.byteorder != "little":
                row.byteswap()
            rows.append(row.tobytes())
        for y in range(height):
            f.write(rows[y % 2])


if __name__ == "__main__":
    dng(sys.argv[1])
