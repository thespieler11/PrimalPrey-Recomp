"""Read-only type 12 model lookup and conditional mode 2 placement radii."""
import argparse
from bisect import bisect_left, bisect_right
from dataclasses import dataclass
from hashlib import sha256
from math import dist, isfinite
from pathlib import Path
from struct import Struct, iter_unpack

from hunt_mesh import BLOCK, DWORD, LAYOUT, TEXTURE_OFFSETS, read_mesh
from hunt_placements import OFFSETS, PLACEMENT, parse_sections
from hunt_sampling import single
from hunt_view import verify_image
from projection import BASE
from shadow_fallback import scaled
from terrain_shade import (audit as shade_audit, native_distances, neighborhood, placement,
                           reference, scale_choices, shade, squared)

CORPUS = "53db5ec58179ca5067c17c94545ee1e08fd10f1f430efe5f4ed83bf0dc17e474"
PREFIX = b"models\\trees\\models\\"


def audit(data, dump):
    scale = shade_audit(data, dump)
    for va, raw in (
            (0x4f2c99, "c6 44 24 1c 01 c6 44 24 1d 02 c6 44 24 1e 00"),
            (0x4f2ca8, "c7 44 24 70 00 00 80 bf c7 44 24 74 00 00 80 3f c7 44 24 78 00 00 80 3f"),
            (0x4f2cc0, "e8 7b b1 02 00 8b cd e8 34 b2 02 00 8b cd e8 8d a4 02 00 8b cd e8 46 94 02 00"),
            (0x51de6c, "8a 5a 01"), (0x51deb8, "d9 5c 38 f8"),
            (0x51ad8e, "89 48 04"), (0x51b132, "0f bf 4c 8e 20 3b 4c 24 14 75 0b"),
            (0x51bacc, "8b 42 04 89 06"), (0x51d196, "68 7c fb 5f 00"),
            (0x51c5f8, "f6 40 04 08 0f 84 c6 07 00 00 66 83 78 0e 02 0f 85 bb 07 00 00"),
            (0x51c6f9, "0f bf 44 24 54 0f bf 4c 24 56 66 8b 74 44 48"),
            (0x51ccd4, "d9 fa d9 5c 10 24"), (0x51d0fa, "89 47 1c 8b d1 66 89 77 10"),
            (0x4f624e, "68 4c e7 5f 00"), (0x4f6267, "8b 85 a4 00 00 00 8b cb 50 e8 bb 16 02 00"),
            (0x517934, "89 81 b8 00 00 00"), (0x4f633d, "80 0c 38 02"),
            (0x4f63eb, "f6 04 38 02 74 56"),
            (0x4f6400, "d8 5c 02 04 8d 0c 02 df e0 f6 c4 01 74 07 8b 51 04 89 54 24 2c"),
            (0x4f646c, "0f bf 43 10 d9 83 b8 00 00 00 83 c4 04 8d 14 80 8b 46 1c 8b 08 8b 41 14 d8 74 d0 24"),
            (0x4f649c, "d9 c0 d8 4c 24 2c d9 5c 24 2c"), (0x4f64c5, "d9 44 24 2c 03 c6 d9 1c 82")):
        code = bytes.fromhex(raw)
        if data[va-BASE:va-BASE+len(code)] != code:
            raise ValueError(f"changed model operand at {va:X}")
    for va, name in ((0x5fe74c, b"Normal\0"), (0x5ffb7c, b"PreShell\0")):
        if data[va-BASE:va-BASE+len(name)] != name:
            raise ValueError("changed model convention")
    return scale


class Reader:
    def __init__(self, blob):
        self.data = memoryview(blob)
        self.pos = 0

    def take(self, count):
        if count < 0 or self.pos+count > len(self.data):
            raise ValueError("short placement or model record")
        self.pos += count
        return self.data[self.pos-count:self.pos]

    def read(self, fmt):
        spec = Struct("<"+fmt)
        return spec.unpack(self.take(spec.size))

    def word(self):
        return self.read("H")[0]

    def name(self):
        return bytes(self.take(self.word()))

    def tags(self, count):
        if count:
            self.take(1)
        for _ in range(count):
            key = self.name().lower()
            if key in (b"preshell", b"vertcompress"):
                raise ValueError("unsupported model preprocessing")
            self.name()

    def done(self):
        if self.pos != len(self.data):
            raise ValueError("trailing data")


@dataclass(frozen=True)
class Extent:
    top: float
    bottom: float
    divisor: float
    frames: int

    def table(self, scale):
        if not isfinite(scale) or scale <= 0:
            raise ValueError("invalid parser scale")
        return single(self.top*(scale/self.divisor))

    def radius(self, scale, size):
        if type(size) is not int or not 0 <= size <= 255:
            raise ValueError("expected byte scale")
        return single(self.table(scale)*(size/255))


def extent(blob):
    """Model the raw SSMO v1 path only. Axis order is (-file Y, file Z, file X)."""
    r = Reader(blob)
    magic, version, nv, nf, nm, frames, clips, ng, nt = r.read("4sI7H")
    if magic != b"SSMO" or version != 1 or not min(nv, nf, frames, ng):
        raise ValueError("unsupported tree header")
    groups = [[] for _ in range(ng)]
    for i, j, k, group in iter_unpack("<3H26xH2x", r.take(36*nf)):
        if group >= ng or max(i, j, k) >= nv:
            raise ValueError("unknown tree face reference")
        groups[group].append((i, j, k))
    for _ in range(nm):
        r.take(4)
        r.name()
    first = None
    for _ in range(frames):
        r.take(8)
        r.name()
        r.take(ng)
        points = [(-y, z, x) for x, y, z in iter_unpack("<3f", r.take(12*nv))]
        if any(not isfinite(v) for p in points for v in p):
            raise ValueError("nonfinite tree coordinate")
        if first is None:
            first = points
    for _ in range(clips):
        r.take(8)
        keys = r.word()
        r.name()
        if any(r.word() >= frames for _ in range(keys)):
            raise ValueError("invalid frame index")
        r.take(4*keys)
    visible = set()
    normal = None
    for faces in groups:
        flags, _ = r.read("II")
        name = r.name()
        if flags & 2:
            visible.update(i for face in faces for i in face)
        if name == b"Normal":
            if normal is not None or not flags & 8 or len(faces) != 2:
                raise ValueError("expected a single two-face Normal group")
            a, b = map(set, faces)
            if len(a) != 3 or len(b) != 3 or len(a & b) != 2:
                raise ValueError("expected a shared Normal edge")
            i, j = a & b
            normal = single(dist(first[i], first[j]))
        for _ in range(r.word()):
            if r.word() >= nm:
                raise ValueError("unknown material")
            r.name()
        r.tags(r.word())
    r.tags(nt)
    r.done()
    if not normal or not visible:
        raise ValueError("missing normalization or drawable vertices")
    ys = [first[i][1] for i in visible]
    return Extent(max(0., max(ys)), min(ys), normal, frames)


def corpus(home):
    digest = sha256()
    result = {}
    paths = (home/"models/trees/Models").iterdir()
    for path in sorted(paths, key=lambda p: p.name.lower()):
        if path.suffix.lower() != ".ssm":
            continue
        data = path.read_bytes()
        name = path.name.lower()
        digest.update(name.encode("ascii")+sha256(data).digest())
        result[PREFIX+name.encode("ascii")] = extent(data)
    if digest.hexdigest() != CORPUS or len(result) != 14:
        raise ValueError("unexpected tree corpus")
    return result


def choices(data, catalog):
    """Join by full type 12 key in memory. Never open a file named by the map."""
    summary = parse_sections(data)
    size = BLOCK.unpack_from(data)[2]
    r = Reader(data[BLOCK.size:BLOCK.size+size])
    direct, models = summary.tables
    tables = []
    for count in (direct, models):
        if r.read("I")[0] != count:
            raise ValueError("unexpected name count")
        tables.append(tuple(r.name().lower() for _ in range(count)))
    r.done()
    names = tables[1]
    if any(k not in catalog for k in names) or len(set(names)) != models:
        raise ValueError("unknown or repeated tree model")
    values = {k: set() for k in names}
    pos = 2*BLOCK.size+size+DWORD.size
    for _ in range(summary.definitions):
        row = PLACEMENT.unpack_from(data, pos)
        for i, key in enumerate(row[1:6]):
            if key >= direct and row[0]:
                values[names[key-direct]].update(scale_choices(data[pos+7+i], data[pos+12+i]))
        pos += PLACEMENT.size+8*row[-1]
    if pos != len(data):
        raise ValueError("invalid type 13 boundary")
    return values


def ranges(home, catalog):
    maps = {}
    for name, offset in OFFSETS.items():
        raw = (home/"maps"/name).read_bytes()
        if sha256(raw).hexdigest() != LAYOUT[name][0]:
            raise ValueError("unrecognized map")
        maps[name] = choices(memoryview(raw)[offset:TEXTURE_OFFSETS[name]], catalog)
    return maps


def intervals(values):
    """Inclusive runs. A single allowed scale byte can be isolated."""
    runs = []
    for n in sorted(values):
        if runs and n == runs[-1][1]+1:
            runs[-1] = (runs[-1][0], n)
        else:
            runs.append((n, n))
    return runs


def corners(mesh):
    """Repeat the terrain study's independent corner probes."""
    w, h = mesh.size
    for face in sorted(set().union(*mesh.cells)):
        if mesh.face_codes[face] != 7:
            continue
        anchor, *others = mesh.points(face)
        x, _, z = anchor
        if not (0 <= x < w*mesh.step and 0 <= z < h*mesh.step):
            continue
        cell = int(z/mesh.step)*w+int(x/mesh.step)
        for index, point in enumerate(others, 1):
            yield face, index, anchor, point, cell in neighborhood(mesh, point)


def probe_distances(mesh, distance):
    inside, outside = [], []
    for _, _, anchor, point, near in corners(mesh):
        (inside if near else outside).append(distance(squared(point, anchor)))
    return sorted(inside), sorted(outside)


def admissions(probes, model, scale, sizes):
    """Each primary size considered separately. Never sum as simultaneous draws."""
    inside, outside = probes
    result = {}
    for size in sorted(sizes):
        radius = model.radius(scale, size)
        result[size] = (bisect_left(inside, radius), bisect_left(outside, radius))
    return result


def changed_pairs(mesh, catalog, keys, scale, distance):
    """Flag even opposing list changes that would cancel in aggregate counts."""
    records = sorted((catalog[key].radius(scale, size), key, size)
                     for key, sizes in keys.items() for size in sizes)
    radii = [r for r, _, _ in records]
    changes = set()
    for _, _, anchor, point, near in corners(mesh):
        if near:
            square = squared(point, anchor)
            low, high = sorted((distance(square), reference(square)))
            # Strict admission differs precisely when low < radius <= high.
            for _, key, size in records[bisect_right(radii, low):bisect_right(radii, high)]:
                changes.add((key, size))
    return changes


def investigate(mesh, model, scale, size, distances):
    """Inspect individual list differences, holding the segment math fixed."""
    gather, project = distances
    radius = model.radius(scale, size)
    for face, index, anchor, point, near in corners(mesh):
        if not near:
            continue
        square = squared(point, anchor)
        d, control = gather(square), reference(square)
        if (d < radius) == (control < radius):
            continue
        source, _ = placement(mesh, anchor, model.table(scale), size)
        cells = {source.cell: (source,)}
        yield (face, index, square, d, control, radius,
               shade(mesh, point, cells, distances), shade(mesh, point, cells, (reference, project)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--native", action="store_true", help="use the local terrain SSE diagnostic")
    args = parser.parse_args()
    scale = audit(verify_image(args.image), args.dump)
    home = args.image.parent/"Home"
    catalog = corpus(home)
    distances = native_distances() if args.native else (reference, reference)
    print("Scale", scale, "models", len(catalog), "frames", sum(m.frames for m in catalog.values()))
    for name, keys in ranges(home, catalog).items():
        mesh = scaled(read_mesh(home/"maps"/name), scale)
        probes = probe_distances(mesh, distances[0])
        controls = probe_distances(mesh, reference) if args.native else probes
        changes = changed_pairs(mesh, catalog, keys, scale, distances[0]) if args.native else set()
        print(name, "inside / outside cell search", *map(len, probes))
        print("model-size combinations", sum(map(len, keys.values())))
        print("top / bottom / divisor / table / radius extrema / size runs / accepted and excluded at extrema")
        for key, sizes in keys.items():
            model = catalog[key]
            if not sizes:
                print(key[len(PREFIX):].decode(), "unused")
                continue
            rows = admissions(probes, model, scale, sizes)
            fields = (model.top, model.bottom, model.divisor, model.table(scale),
                      model.radius(scale, min(sizes)), model.radius(scale, max(sizes)))
            print(key[len(PREFIX):].decode(), *(round(v, 5) for v in fields),
                  intervals(sizes), rows[min(sizes)], rows[max(sizes)])
            if args.native:
                baseline = admissions(controls, model, scale, sizes)
                for size, counts in rows.items():
                    if (key, size) in changes:
                        print("Different membership", key[len(PREFIX):].decode(), size, counts, baseline[size])
                        for row in investigate(mesh, model, scale, size, distances):
                            print("Changed admission", *row)
