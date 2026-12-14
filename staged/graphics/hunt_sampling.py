"""Discrete grid diagnostic with the recorded math table and synthetic camera positions."""
import argparse
from hashlib import sha256
from math import atan2, ceil, degrees, hypot, radians, trunc, isfinite
from pathlib import Path
from struct import Struct, unpack_from

from hunt_view import View, retain_and_extend, verify_image
from projection import DUMP, REF, saved_camera

FLOAT, UINT = Struct("<f"), Struct("<I")


def single(x):
    return FLOAT.unpack(FLOAT.pack(x))[0]


class Direction:
    """Read only the fixed graphics math records from the hash-pinned MemoryList."""

    def __init__(self, path, *, check_view=False, check_shadow=False, check_projection=False,
                 check_terrain=False):
        data = path.read_bytes()
        if sha256(data).hexdigest() != DUMP:
            raise ValueError("unexpected dump")
        count, directory = unpack_from("<II", data, 8)
        streams = {kind: start for kind, _, start in
                   (unpack_from("<III", data, directory + i*12) for i in range(count))}
        memory = streams[5]
        ranges = [unpack_from("<QII", data, memory+4+i*16)
                  for i in range(UINT.unpack_from(data, memory)[0])]

        def field(addr, fmt):
            layout = Struct("<" + fmt)
            for va, size, offset in ranges:
                if va <= addr and addr + layout.size <= va + size:
                    return layout.unpack_from(data, offset + addr-va)
            raise ValueError("missing graphics memory")

        checks = [(0x79e084, 0x5ba890), (0x79e0ec, 0x5bdc00),
                  (0x7ae160, 0x80000000), (0x7ae164, 0)]
        if check_view:
            checks.extend([(0x79e044, 0x5bbea0), (0x79e04c, 0x5bc130),
                           (0x79e050, 0x5bc1b0), (0x79e05c, 0x5bc6c0),
                           (0x79e060, 0x5bcad0), (0x79e074, 0x5bd370),
                           (0x79e0bc, 0x5bb650), (0x79e0f4, 0x5bdca0),
                           (0x79e0fc, 0x5bdd70), (0x7ae1a0, 0x3f800000)])
        if check_shadow:
            checks.extend([(0x79e0a8, 0x5bb250), (0x79e0e4, 0x5bdb10), (0x79e0e8, 0x5bdb80)])
        if check_terrain:
            checks.extend([(0x79e094, 0x5baf00), (0x79e0a4, 0x5bb1c0),
                           (0x79e0b4, 0x5bb470), (0x7ae178, 0x40400000), (0x7ae168, 0x3f000000)])
        if check_projection:
            checks.extend([(0x79e044, 0x5bbea0), (0x79e048, 0x5bc0a0),
                           (0x79e050, 0x5bc1b0), (0x79e060, 0x5bcad0),
                           (0x79e070, 0x5bd190), (0x79e080, 0x5ba6c0),
                           (0x79e094, 0x5baf00), (0x79e09c, 0x5bb040), (0x79e0b0, 0x5bb400),
                           (0x79e0b4, 0x5bb470), (0x79e0bc, 0x5bb650),
                           (0x79e0c0, 0x5bb740), (0x79e0c4, 0x5bb840), (0x5fd554, 0x40000000),
                           (0x7ae178, 0x40400000), (0x7ae168, 0x3f000000)])
            self.shadow_direction = field(0x5fce08, "3f")
        for slot, expected in checks:
            if field(slot, "I") != (expected,):
                raise ValueError(f"unexpected graphics dispatch at {slot:X}")
        self.quarter = field(0x79e110, "16385f")
        self.scale, = field(0x7ae144, "f")
        self.bias, = field(0x7ae180, "f")
        if (self.quarter[0], self.quarter[-1], self.bias) != (0., 1., 49152.):
            raise ValueError("unexpected angle table or bias")

    def __call__(self, angle):
        # Approximate x87 intermediates with doubles, then round the biased index to float.
        bits = UINT.unpack(FLOAT.pack(single(angle) * self.scale + self.bias))[0]
        phase = (bits - UINT.unpack(FLOAT.pack(self.bias))[0]) & 0xffff
        quadrant, idx = divmod(phase, 16384)
        x, z = self.quarter[idx], self.quarter[16384-idx]
        return ((x, z), (z, -x), (-x, -z), (-z, x))[quadrant]


def sample_grid(direction, fov, span, size, origin, yaw):
    """Return ordered main-list IDs. Units are cells, spacing normalized to 1."""
    width, height = size
    if (type(width) is not int or type(height) is not int or min(size) < 1 or
            width*height > 65536 or not 0 < span <= 256 or not 0 < fov < 152 or
            not all(isfinite(v) for v in (*origin, yaw))):
        raise ValueError("unsupported diagnostic inputs")
    ox, oz = (min(limit, max(0., x)) for x, limit in zip(origin, size, strict=True))
    yaw = single(radians(yaw))
    outer = radians((single(fov) + 28.) / 2)
    seen = {}

    def point(offset, radius):
        x, z = direction(yaw + offset)
        return ox + x*radius, oz + z*radius

    center = point(0., span/2)
    rear = point(0., -2.)
    ends = [*center, *center]
    for target in [(*point(-a, span/2), *point(a, span/2)) for a in (outer/2, outer)] + [(*rear, *rear)]:
        delta = [a-b for a, b in zip(target, ends)]
        rows = trunc(2*max(hypot(*delta[:2]), hypot(*delta[2:])) + 2)
        advance = [d/rows for d in delta]
        for _ in range(rows):
            x, z, u, v = ends
            dx, dz = u-x, v-z
            # The floating denominator survives the conversion used for loop count.
            divisor = single(max(abs(dx), abs(dz))/.75 + .5)
            sx, sz = single(dx/divisor), single(dz/divisor)
            x, z = single(x), single(z)
            for _ in range(trunc(divisor)+1):
                col, row = trunc(x), trunc(z)
                if 0 <= col < width and 0 <= row < height:
                    seen[row*width + col] = None
                x, z = single(x+sx), single(z+sz)
            ends = [v+d for v, d in zip(ends, advance)]
    return tuple(seen)


def within_angle(cell, width, origin, yaw, half_angle):
    """Bearing of the cell center only, without any distance or occlusion test."""
    row, col = divmod(cell, width)
    bearing = degrees(atan2(col + .5 - origin[0], row + .5 - origin[1]))
    return abs((bearing - yaw + 180) % 360 - 180) <= half_angle


def list_slots(span):
    """Model the count computed at 004F3530 for one word-index list."""
    if type(span) is not int or not 0 < span <= 256:
        raise ValueError("span must be an integer between 1 and 256")
    return allocation_slots(span)


def allocation_slots(extent):
    """The argument before adding four differs between setup and reallocation."""
    if type(extent) is not int or not 0 <= extent <= 256:
        raise ValueError("unsupported allocation extent")
    return ceil((extent+4)**2 * 3.141592 * .26315789803903855)


def compare(direction, view, span, size, origin, yaw):
    reference = sample_grid(direction, view.fov, span, size, origin, yaw)
    widened = sample_grid(direction, view.half_angle*2, span, size, origin, yaw)
    union = retain_and_extend(reference, widened, min(list_slots(span), size[0]*size[1]))
    if union[:len(reference)] != reference:
        raise ValueError("reference order changed")
    lost = set(reference) - set(widened)
    inside = sum(within_angle(k, size[0], origin, yaw, view.fov/2) for k in lost)
    return len(reference), len(lost), inside, len(union)-len(reference)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--span", type=int, default=40)
    args = parser.parse_args()
    verify_image(args.image)
    direction = Direction(args.dump)
    fov = saved_camera(args.dump)
    print(f"Discrete diagnostic. Synthetic 64x64 grid, span {args.span}, four positions, 24 headings.")
    print("Modeled list slots", list_slots(args.span))
    print("aspect   reference   cases losing cells /96    inside /96    max lost   added range   peak union")
    for aspect in (REF, 16/10, 16/9, 2560/1080, 3440/1440, 32/9):
        results = [compare(direction, View(fov, aspect), args.span, (64, 64), pos, yaw)
                   for pos in ((32., 32.), (32.25, 32.75), (32.5, 32.5), (32.99, 32.01))
                   for yaw in range(0, 360, 15)]
        counts, lost, inside, extra = zip(*results)
        print(f"{aspect:6.3f}    {min(counts)}-{max(counts)}        {sum(v>0 for v in lost):2d}/96"
              f"              {sum(v>0 for v in inside):2d}/96       {max(lost):2d}      {min(extra)}-{max(extra)}"
              f"          {max(n+added for n, _, _, added in results)}")
        if aspect == REF and (any(lost) or any(extra)):
            raise ValueError("4:3 identity failed")


if __name__ == "__main__":
    main()
