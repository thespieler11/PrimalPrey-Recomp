"""Compare the original starting-cell shadow test with a widened edge tolerance."""
import argparse
from collections import Counter
from dataclasses import dataclass
from functools import lru_cache
from itertools import product
from math import trunc
from pathlib import Path
from struct import unpack_from

from hunt_mesh import LAYOUT, read_mesh
from hunt_receivers import build, incident_controls
from hunt_sampling import Direction, single
from hunt_view import verify_image
from projection import BASE
from shadow_cells import cell, centroids, intersections
from shadow_fallback import EPS, audit, contains_xz, endpoint, plane, scaled
from shadow_projection import bounds, legacy_projection, planes, sizes
from shadow_rows import factor

DIRECT = 1e-9


def inputs(image, dump):
    data = verify_image(image)
    scale = audit(data, dump)
    for site, raw in (
            (0x5101fa, "d8 1d 10 0f 5c 00"), (0x51029d, "75 7e"), (0x5102c7, "74 54"),
            (0x510347, "ff 15 c0 e0 79 00"), (0x51043d, "d9 5c 24 3c"),
            (0x510454, "dc 15 38 51 5c 00"), (0x510461, "dc 1d 30 51 5c 00"),
            (0x510525, "0f 94 c1 8b e9"), (0x510f2d, "ff 15 a8 e0 79 00"),
            (0x510f56, "d8 47 0c"), (0x510f73, "ff 15 bc e0 79 00"),
            (0x510f86, "ff 15 b0 e0 79 00"), (0x510f99, "ff 15 b4 e0 79 00"),
            (0x510fb2, "f6 c4 01 74 71"), (0x51101c, "e8 1f f5 ff ff"),
            (0x51102f, "0f 84 cd fe ff ff")):
        code = bytes.fromhex(raw)
        if data[site-BASE:site-BASE+len(code)] != code:
            raise ValueError(f"unexpected direct test at {site:X}")
    if unpack_from("<2d", data, 0x5c5130-BASE) != (DIRECT, -DIRECT):
        raise ValueError("unexpected direct threshold")
    controls = incident_controls(dump)
    if controls.padding or controls.bypass:
        raise ValueError("expected unpadded grid and enabled plane checks")
    return scale, Direction(dump, check_projection=True)


def dot(a, b):
    """005BB250 and the equivalent three-lane sum for squared distance."""
    x, y, z = (single(p*q) for p, q in zip(a, b, strict=True))
    return single(single(x+y)+z)


def candidate(origin, ray, coefficients):
    """The initial test allows a negative line parameter and rejects distance equality."""
    if coefficients is None:
        return None
    normal, bias = coefficients[:3], coefficients[3]
    denominator = dot(normal, ray)
    if abs(denominator) <= DIRECT:
        return None
    t = single(-(dot(normal, origin)+bias)/denominator)
    point = tuple(single(p+single(t*q)) for p, q in zip(origin, ray))
    delta = tuple(single(p-q) for p, q in zip(point, origin))
    return point if dot(delta, delta) < 360000 else None


@dataclass(frozen=True)
class Contact:
    face: int
    point: tuple
    fallback: bool = False


class Scan:
    """Pinned direction has zero X. The starting cell is the only direct cell tested."""
    def __init__(self, mesh, ray):
        if ray[0] != 0 or not ray[1] > 0 or ray[1] != -ray[2]:
            raise ValueError("only the incident direction is modeled")
        self.mesh = mesh
        self.ray = ray

        @lru_cache(maxsize=8192)
        def prepare(face):
            triangle = mesh.points(face)
            limits = tuple((min(col), max(col)) for col in zip(*triangle))
            return triangle, limits, plane(triangle)
        self.prepare = prepare

    def first(self, origin):
        """Return first accepted contacts for direct and fallback-sized edge tolerances."""
        origin = tuple(map(single, origin))
        start = cell(self.mesh, origin[0], origin[2])
        wider = None
        for face in self.mesh.cells[start] if start is not None else ():
            triangle, limits, coefficients = self.prepare(face)
            # X cannot move along this ray.
            if not limits[0][0] <= origin[0] <= limits[0][1]:
                continue
            point = candidate(origin, self.ray, coefficients)
            if point is None or any(not lo <= p <= hi for p, (lo, hi) in zip(point, limits)):
                continue
            if contains_xz(triangle, point, DIRECT):
                hit = Contact(face, point)
                return hit, wider or hit
            if wider is None and contains_xz(triangle, point, EPS):
                wider = Contact(face, point)
        return None, wider

    def resolve(self, origin):
        direct, wider = self.first(origin)
        if direct is not None:
            return direct, wider
        _, x, z, hits, _ = endpoint(self.mesh, origin)
        fallback = Contact(hits[0][0], (x, hits[0][1], z), True) if hits else None
        return fallback, wider or fallback


@dataclass(frozen=True)
class Receiver:
    grid: tuple
    faces: tuple
    weight: float


def receiver(mesh, hits, matrix):
    points = [hit.point for hit in hits if hit is not None]
    if not points:
        return Receiver((), (), 0.)
    low, high = bounds(points)
    # 00511A9E-00511B68. Upper indices compare as unsigned, lower as signed.
    inv = single(1/mesh.step)
    first = tuple(max(0, trunc(single(v*inv))) for v in low[::2])
    last = tuple(i if 0 <= i < n else n-1
                 for i, n in zip((trunc(single(v*inv)) for v in high[::2]), mesh.size))
    grid = (*first, *last)
    faces = ()
    if all(i <= j for i, j in zip(first, last)):
        faces = build(mesh, grid, planes(matrix), prior=frozenset(), bypass=False).accepted
    axis = tuple(r[1] for r in matrix)
    return Receiver(grid, faces, factor(low, high, axis[:3], axis[3]))


def compare_box(scan, origin, dims, direction):
    """Anchor the low X, high Y, low Z corner at the selected line origin."""
    x, y, z = map(single, origin)
    w, h, d = dims
    box = ((x, single(y-h), z), (single(x+w), y, single(z+d)))
    center = (single(x+w/2), single(y-h), single(z+d/2))
    matrix = legacy_projection(box, center, scan.ray, direction)
    results = [scan.resolve(p) for p in product(*zip(*box))]
    return tuple(receiver(scan.mesh, hits, matrix) for hits in zip(*results))


def study(mesh, dims, direction):
    scan = Scan(mesh, direction.shadow_direction)
    width, height, depth = dims
    stats = Counter()
    examples = {}
    for target, x, z in centroids(mesh):
        y = sum(p[1] for p in mesh.points(target))/3
        origin = (x, y+height, z-height)
        start = cell(mesh, x, z-height)
        ref = next(intersections(mesh, start, origin), None) if start is not None else None
        direct, wider = scan.first(origin)
        stats["starts"] += 1
        if direct:
            stats["direct"] += 1
        if (ref[0] if ref else None) != (direct.face if direct else None):
            reason = "geometry only" if not direct else "direct only" if not ref else "different ID"
            stats[reason] += 1
            examples.setdefault(reason, (target, ref, direct))
            if ref:
                _, limits, coefficients = scan.prepare(ref[0])
                hit = candidate(tuple(map(single, origin)), scan.ray, coefficients)
                if hit is not None and limits[1][0] == limits[1][1] != hit[1]:
                    stats["flat Y misses"] += 1
        if direct != wider:
            strict, relaxed = scan.resolve(origin)
            reason = "earlier face" if direct else "replaces fallback" if strict else "adds contact"
            stats[reason] += 1
            examples.setdefault(reason, (target, strict, relaxed))
            for size in (dims, (depth, height, width)):
                a, b = compare_box(scan, origin, size, direction)
                stats["boxes"] += 1
                stats["different grid"] += a.grid != b.grid
                stats["different face order or IDs"] += a.faces != b.faces
                stats["different face set"] += set(a.faces) != set(b.faces)
                stats["different factor"] += a.weight != b.weight
                stats["different row count"] += int(64*a.weight) != int(64*b.weight)
                if a.faces != b.faces:
                    examples.setdefault("receiver", (target, size, a.grid, b.grid, len(a.faces),
                                                     len(b.faces), sorted(set(a.faces)^set(b.faces))))
                if a.weight != b.weight:
                    examples.setdefault("weight", (target, size, a.grid, b.grid, len(a.faces),
                                                   len(b.faces), a.weight, b.weight))
    return dict(stats), examples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    scale, direction = inputs(args.image, args.dump)
    home = args.image.parent / "Home"
    w, d, h = (v*scale for v in sizes(home / "models/animals")["t_rex"][0])
    for name in LAYOUT:
        mesh = scaled(read_mesh(home / "maps" / name), scale)
        counts, examples = study(mesh, (w, h, d), direction)
        print(name, counts)
        for reason, example in examples.items():
            print(reason, *example)


if __name__ == "__main__":
    main()
