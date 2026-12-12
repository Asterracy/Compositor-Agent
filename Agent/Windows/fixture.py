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

    # Baseline TIFF IFD0 carries the reduced RGB preview and DNG camera profile.
    # A distinct SubIFD holds only the actual 16-bit RGGB sensor samples.
    def directory(start):
        table = bytearray(struct.pack("<H", len(tags)))
        tail = bytearray()
        offset = start + 6 + 12 * len(tags)
        for key, (kind, count, data) in sorted(tags.items()):
            if len(data) > 4:
                pos = offset + len(tail)
                tail.extend(data + b"\0" * (len(data) % 2))
                data = struct.pack("<I", pos)
            table.extend(struct.pack("<HHI4s", key, kind, count, data))
        return table + b"\0" * 4 + tail

    tw, th = 160, 120
    preview = b"".join(bytes([x, x, x]) for x in range(tw)) * th
    tag(254, 4, 1)
    tag(256, 4, tw)
    tag(257, 4, th)
    tag(258, 3, 8, 8, 8)
    tag(259, 3, 1)
    tag(262, 3, 2)
    tag(271, 2, "Synthetic")
    tag(272, 2, "Ramp")
    tag(273, 4, 0)
    tag(274, 3, orientation)
    tag(277, 3, 3)
    tag(278, 4, th)
    tag(279, 4, len(preview))
    tag(282, 5, (72, 1))
    tag(283, 5, (72, 1))
    tag(284, 3, 1)
    tag(296, 3, 2)
    tag(330, 4, 0)
    tag(50706, 1, 1, 4, 0, 0)
    tag(50707, 1, 1, 1, 0, 0)
    tag(50708, 2, "Synthetic Ramp")
    tag(50721, 10, *((n, 10000) for n in (9000, -1500, -500, -3000, 12000, 1000, -500, 1500, 6500)))
    tag(50727, 5, (1, 1), (1, 1), (1, 1))
    tag(50728, 5, (1, 2), (1, 1), (2, 3))
    tag(50730, 10, (0, 1))
    tag(50731, 5, (1, 1))
    tag(50732, 5, (1, 1))
    tag(50734, 5, (1, 1))
    tag(50778, 3, 21)
    sensor_offset = 8 + len(directory(8))
    tag(330, 4, sensor_offset)
    primary = tags
    tags = {}
    tag(254, 4, 0)
    tag(256, 4, width)
    tag(257, 4, height)
    tag(258, 3, 16)
    tag(259, 3, 1)
    tag(262, 3, 32803)
    tag(273, 4, 0)
    tag(277, 3, 1)
    tag(278, 4, height)
    tag(279, 4, width * height * 2)
    tag(284, 3, 1)
    tag(339, 3, 1)
    tag(33421, 3, 2, 2)
    tag(33422, 1, 0, 1, 1, 2)
    tag(50710, 1, 0, 1, 2)
    tag(50711, 3, 1)
    tag(50713, 3, 1, 1)
    tag(50714, 3, 0)
    tag(50717, 4, 65535)
    tag(50718, 5, (1, 1), (1, 1))
    tag(50719, 4, 0, 0)
    tag(50720, 4, width, height)
    tag(50829, 4, 0, 0, height, width)
    thumbnail_offset = sensor_offset + len(directory(sensor_offset))
    tag(273, 4, thumbnail_offset + len(preview))
    sensor = directory(sensor_offset)
    tags = primary
    tag(273, 4, thumbnail_offset)
    with Path(path).open("xb") as f:
        f.write(struct.pack("<2sHI", b"II", 42, 8))
        f.write(directory(8) + sensor + preview)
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
