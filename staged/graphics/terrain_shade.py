"""Mode 2 terrain diffuse inputs. Offline diagnostic on synthetic placements."""
import argparse
from collections import Counter
from dataclasses import dataclass, replace
from math import isfinite, sqrt, trunc
from pathlib import Path
from struct import unpack_from

from ground_detail import audit as check_material
from hunt_mesh import BLOCK, DWORD, LAYOUT, TEXTURE_OFFSETS, read_mesh
from hunt_placements import OFFSETS, PLACEMENT, parse_sections
from hunt_sampling import Direction, single
from hunt_setup import constants
from hunt_view import verify_image
from projection import BASE
from shadow_fallback import height_at, scaled


def audit(data, dump):
    check_material(data)
    Direction(dump, check_terrain=True)
    for va, value in ((0x5c51a0, 50.), (0x5c50a0, 1/255), (0x5c4358, 80.), (0x5c4590, 255.)):
        if unpack_from("<d", data, va-BASE)[0] != value:
            raise ValueError("changed shading constant")
    if unpack_from("<I", data, 0x5c4ae4+0x1d4-BASE)[0] != 0x4e6c50:
        raise ValueError("changed terrain height dispatch")
    for va, raw in (
            (0x4f64b4, "8b 95 d8 72 04 00 c6 84 24 d8 01 00 00 01 8b 41 38 d9 44 24 2c 03 c6 d9 1c 82"),
            (0x4f660f, "8b 95 d8 72 04 00 0f bf 48 2a 89 4c 24 14 db 44 24 14 d9 1c 16"),
            (0x53283b, "8d 94 24 a9 01 00 00 6a 05"),
            (0x4f7398, "2b f9 f7 ff 02 54 24 78 88 94 24 28 01 00 00"),
            (0x4f73be, "66 89 84 24 2a 01 00 00 66 89 8c 24 2c 01 00 00"),
            (0x4f8750, "dc 25 a0 51 5c 00 d8 a6 50 72 04 00 d8 b6 9c 00 00 00"),
            (0x4f8849, "66 8b 46 06 8b 91 d8 72 04 00 d9 04 82 33 c0 8a 46 04"),
            (0x4f889d, "ff 15 94 e0 79 00 d8 5c 24 3c df e0 f6 c4 01 74 1e"),
            (0x4dc680, "68 00 00 f0 42 68 00 00 f0 42 8b ce"),
            (0x4dc204, "d9 44 24 4c d8 45 08 d9 5c 24 40 8b 50 1c 89 54 24 54 8b 17 d9 44 24 54 d8 45 08"),
            (0x4dc239, "ff 92 d4 01 00 00 d9 5c 24 34"),
            (0x4e6f88, "8b 0c ca 83 f9 07 75 78"),
            (0x4e6ff1, "d9 44 24 10 d8 5c 24 14 df e0 f6 c4 01 74 08 8b 44 24 14 89 44 24 10"),
            (0x4dc0cc, "d9 44 24 2c d8 74 24 28 d9 c0 d8 4c 24 08"),
            (0x4dc0f8, "56 8d 54 24 18 b9 80 e2 7a 00 ff 15 b4 e0 79 00 b9 80 e2 7a 00 ff 15 a4 e0 79 00"),
            (0x4dc26e, "d9 44 24 18 d8 74 24 1c dc 2d e0 0e 5c 00 dc 0d 58 43 5c 00 d8 44 24 0c"),
            (0x5baf12, "f3 0f 52 e7"), (0x5bb1e1, "f3 0f 52 e7 f3 0f 59 fc")):
        code = bytes.fromhex(raw)
        if data[va-BASE:va-BASE+len(code)] != code:
            raise ValueError(f"changed terrain instruction at {va:X}")
    return constants(data)[0]


def scale_choices(first, last):
    """004F7364. A nonnegative random result modulo the span excludes last."""
    if not 0 <= first <= last <= 255:
        raise ValueError("invalid placement scale limits")
    return range(first, max(first+1, last))


def scales(path):
    """Check the two size arrays beside the five primary IDs in each definition."""
    from hashlib import sha256
    raw = path.read_bytes()
    if sha256(raw).hexdigest() != LAYOUT[path.name][0]:
        raise ValueError("unexpected placement file")
    data = memoryview(raw)[OFFSETS[path.name]:TEXTURE_OFFSETS[path.name]]
    summary = parse_sections(data)
    pos = 2*BLOCK.size+BLOCK.unpack_from(data)[2]+DWORD.size
    direct, models = set(), set()
    for _ in range(summary.definitions):
        row = PLACEMENT.unpack_from(data, pos)
        for i, key in enumerate(row[1:6]):
            low, high = data[pos+7+i], data[pos+12+i]
            (direct if key < summary.tables[0] else models).update(scale_choices(low, high))
        pos += PLACEMENT.size+8*row[-1]
    if pos != len(data):
        raise ValueError("unexpected placement boundary")
    return tuple((min(s), max(s), len(s)) if s else None for s in (direct, models))


def native_distances():
    """Load only the explicitly built local CPU diagnostic, never a game library."""
    from ctypes import CDLL, c_float
    dll = CDLL(str(Path(__file__).resolve().parent / "out/terrain01/terrain_rsqrt.dll"))
    pair = dll.list_distance, dll.segment_distance
    for fn in pair:
        fn.argtypes = [c_float]
        fn.restype = c_float
        if fn(0.) != 0. or abs(fn(25.)-5.) > .003:
            raise ValueError("unexpected local SSE helper")
    return pair


def reference(square):
    return single(sqrt(square))


def height(mesh, x, z):
    """004E6C50. Return None on a miss so a valid zero height remains distinct."""
    w, h = mesh.size
    col, row = (min(n-1, max(0, int(v//mesh.step))) for n, v in ((w, x), (h, z)))
    values = (height_at(mesh.points(face), x, z) for face in mesh.cells[row*w+col]
              if mesh.face_codes[face] == 7)
    return max((v for v in values if v is not None), default=None)


def neighborhood(mesh, point):
    """004F874C. Inclusive Z then X. Map origins are validated as zero."""
    x, _, z = point
    w, h = mesh.size
    def axis(v, n):
        return range(max(0, trunc((v-50)/mesh.step)), min(n, trunc((v+50)/mesh.step)+1))
    for row in axis(z, h):
        for col in axis(x, w):
            yield row*w+col


def squared(point, start):
    return single(sum((p-a)**2 for p, a in zip(point, start, strict=True)))


def segment_square(point, start, end):
    """004DBFE0 for finite coordinates and nondegenerate terrain segments."""
    delta = tuple(single(b-a) for a, b in zip(start, end, strict=True))
    def dot(v):
        return sum(d*q for d, q in zip(delta, v, strict=True))
    origin = dot(start)
    denominator, numerator = single(dot(end)-origin), single(dot(point)-origin)
    if denominator <= 0:
        raise ValueError("expected nondegenerate terrain segment")
    if numerator <= 0:
        nearest = start
    elif numerator >= denominator:
        nearest = end
    else:
        nearest = tuple(single(a+numerator/denominator*d) for a, d in zip(start, delta))
    x, y, z = (single(single(p-q)**2) for p, q in zip(point, nearest))
    return single(single(x+y)+z)


@dataclass(frozen=True)
class Source:
    cell: int
    start: tuple
    end: tuple
    radius: float

    def __post_init__(self):
        if (len(self.start) != 3 or len(self.end) != 3 or self.cell < 0
                or not all(map(isfinite, (*self.start, *self.end, self.radius))) or self.radius < 0):
            raise ValueError("invalid placement")


def placement(mesh, start, extent, size_byte):
    """Materialized record at a known XYZ. No RNG or object placement inference."""
    if (type(size_byte) is not int or not 0 <= size_byte <= 255
            or not isfinite(extent) or extent < 0):
        raise ValueError("expected a byte scale and nonnegative extent")
    x, _, z = start
    w, h = mesh.size
    if not (0 <= x < w*mesh.step and 0 <= z < h*mesh.step):
        raise ValueError("out of grid")
    cell = trunc(z/mesh.step)*w+trunc(x/mesh.step)
    u, v = single(x+120), single(z+120)
    y = height(mesh, u, v)
    end = (u, 0. if y is None else y, v)
    return Source(cell, start, end, single(extent*(size_byte/255))), y is None


def level(contacts):
    """004DC150. Preserve list order and round the running sum at each store."""
    total = 0.
    for radius, distance in contacts:
        if not (isfinite(radius) and isfinite(distance) and min(radius, distance) >= 0):
            raise ValueError("invalid contact")
        if distance < radius:
            total = single(total+80*(1-distance/radius))
    return max(0, trunc(255-total))


def shade(mesh, point, cells, distances):
    """Per-vertex record byte. Retain repeat placements and reject count overflow."""
    gather, project = distances
    contacts = []
    for index in neighborhood(mesh, point):
        for source in cells.get(index, ()):
            if source.cell != index:
                raise ValueError("misfiled source")
            if gather(squared(point, source.start)) < source.radius:
                if len(contacts) >= 255:
                    raise ValueError("unrepresentable vertex list")
                contacts.append((source.radius, project(segment_square(point, source.start, source.end))))
    return level(contacts)


def study(mesh, distances):
    """One independent source per linked code-7 triangle. Probe both other corners."""
    counts = Counter()
    gather, project = distances
    for face in sorted(set().union(*mesh.cells)):
        if mesh.face_codes[face] != 7:
            continue
        anchor, *points = mesh.points(face)
        x, _, z = anchor
        if not (0 <= x < mesh.size[0]*mesh.step and 0 <= z < mesh.size[1]*mesh.step):
            counts["outside"] += 1
            continue
        src, miss = placement(mesh, anchor, 120., 255)
        counts["anchors"] += 1
        counts["height_misses"] += miss
        for p in points:
            counts["probes"] += 1
            near = src.cell in neighborhood(mesh, p)
            direct, seg = squared(p, anchor), segment_square(p, anchor, src.end)
            distance, falloff = gather(direct), project(seg)
            ref_distance, ref_falloff = reference(direct), reference(seg)
            for radius in (50, 120):
                cells = {src.cell: (replace(src, radius=radius),)}
                value = shade(mesh, p, cells, distances)
                admitted = near and distance < radius
                ref_admitted = near and ref_distance < radius
                projected = level(((radius, falloff),))
                if value != (projected if admitted else 255):
                    raise ValueError("single placement and cell walk disagree")
                radial = level(((radius, distance),)) if admitted else 255
                exact = level(((radius, ref_falloff),))
                control = exact if ref_admitted else 255
                counts[radius, "admitted"] += admitted
                counts[radius, "spatial_exclusions"] += not near and distance < radius
                counts[radius, "segment_only_extras"] += value == 255 and projected < 255
                counts[radius, "radial_changes"] += value != radial
                counts[radius, "gather_decisions"] += admitted != ref_admitted
                counts[radius, "falloff_changes"] += admitted and value != exact
                counts[radius, "combined_changes"] += value != control
                counts[radius, "shade_changes"] += (255-value)//2 != (255-control)//2
    return counts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--native", action="store_true", help="use the locally built SSE helper")
    args = parser.parse_args()
    scale = audit(verify_image(args.image), args.dump)
    distances = native_distances() if args.native else (reference, reference)
    print("SSE" if args.native else "sqrt control", "constructor scale", scale)
    for filename in LAYOUT:
        path = args.image.parent/"Home/maps"/filename
        print(filename, "primary scale bytes (min, max, count) direct / model", scales(path))
        mesh = scaled(read_mesh(path), scale)
        print(filename, dict(study(mesh, distances)))
