"""Bound direct split quads from the type 12 and 13 blocks of the pinned maps."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
from struct import Struct, unpack_from

from hunt_mesh import BLOCK, DWORD, LAYOUT, TEXTURE_OFFSETS, WORD
from hunt_shared import check_writers
from hunt_view import verify_image
from projection import BASE

OFFSETS = {"cretaceous13.zon": 16640, "cretaceous24.zon": 16644, "trophy_gallery.ZON": 3839}
# Requests, five primary and five alternate IDs, number of coordinate pairs.
PLACEMENT = Struct("<H15x5H5H58xH")


@dataclass(frozen=True)
class Summary:
    tables: tuple
    definitions: int
    pairs: int
    requests: int
    direct: int
    alternate: int
    possible_objects: int

    @property
    def quad_records(self):
        return 2*self.direct


def analyze(tables, placements):
    """Charge each definition at most once per route, even for overlapping choices."""
    first, second = tables
    definitions = pairs = requests = direct = alternate = objects = 0
    for count, primary, fallback, points in placements:
        if len(primary) != 5 or len(fallback) != 5 or points < 2:
            raise ValueError("unreviewed placement layout")
        if any(not 0 <= n < first+second for n in (*primary, *fallback)):
            raise ValueError("unknown placement choice")
        definitions += 1
        pairs += points
        requests += count
        direct += count * any(min(a, b) < first for a, b in zip(primary, fallback))
        alternate += count * any(b < first <= a for a, b in zip(primary, fallback))
        objects += count * any(a >= first for a in primary)
    return Summary(tables, definitions, pairs, requests, direct, alternate, objects)


def parse_sections(data):
    """Only consume counts and choice IDs. Skip names and coordinate data."""
    def section(offset, expected):
        if offset+BLOCK.size > len(data):
            raise ValueError("missing section")
        kind, version, size = BLOCK.unpack_from(data, offset)
        start = offset+BLOCK.size
        end = start+size
        if (kind, version) != (expected, 0) or end > len(data):
            raise ValueError("unexpected placement section")
        return data[start:end], end

    names, next_pos = section(0, 12)
    entries, end = section(next_pos, 13)
    if end != len(data):
        raise ValueError("unexpected section after placements")
    counts = []
    pos = 0
    for _ in range(2):
        if pos+4 > len(names):
            raise ValueError("missing table count")
        count, = DWORD.unpack_from(names, pos)
        pos += 4
        counts.append(count)
        for _ in range(count):
            if pos+2 > len(names):
                raise ValueError("missing name length")
            length, = WORD.unpack_from(names, pos)
            pos += 2+length
            if pos > len(names):
                raise ValueError("short name")
    if pos != len(names) or len(entries) < 4:
        raise ValueError("inconsistent table boundary")
    total, = DWORD.unpack_from(entries)
    pos = 4
    rows = []
    for _ in range(total):
        if pos+PLACEMENT.size > len(entries):
            raise ValueError("short placement definition")
        row = PLACEMENT.unpack_from(entries, pos)
        pos += PLACEMENT.size + 8*row[-1]
        rows.append((row[0], row[1:6], row[6:11], row[-1]))
    if pos != len(entries):
        raise ValueError("inconsistent coordinate count")
    return analyze(tuple(counts), rows)


def summarize(path):
    data = path.read_bytes()
    if path.name not in OFFSETS or sha256(data).hexdigest() != LAYOUT[path.name][0]:
        raise ValueError("unrecognized map")
    return parse_sections(memoryview(data)[OFFSETS[path.name]:TEXTURE_OFFSETS[path.name]])


def check_placement_path(data):
    check_writers(data)
    for site, value in ((0x534904+11*4, 0x532678), (0x534904+12*4, 0x5327a8),
                        (0x5c4ae4+0x240, 0x4f6b80), (0x4f6722, 0x240), (0x4f6730, 0x240),
                        (0x4f6544, 0x472ec), (0x4f70bf, 5), (0x4f74ee, 15),
                        (0x4fd605, 0x472ec), (0x4fd638, 0x472ec), (0x4fd542, 0x47380)):
        if unpack_from("<I", data, site-BASE)[0] != value:
            raise ValueError(f"unexpected placement operand at {site:X}")
    for site, expected in ((0x4f73a7, 0xc8), (0x4f73af, 0xd2)):
        if unpack_from("<I", data, site+4-BASE)[0] != expected:
            raise ValueError("unexpected placement choice array")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    check_placement_path(verify_image(args.image))
    for name in OFFSETS:
        row = summarize(args.image.parent/"Home"/"maps"/name)
        print(name, row)
        print("Direct split ceiling: records / vertices / indices", row.quad_records,
              row.quad_records*4, row.quad_records*6)


if __name__ == "__main__":
    main()
