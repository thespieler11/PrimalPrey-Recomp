"""Conditional mode 2 shadow endpoint probes. All geometry stays in memory."""
import argparse
from collections import Counter
from dataclasses import dataclass, replace
from math import isfinite, sqrt
from pathlib import Path
from struct import unpack_from

from hunt_mesh import LAYOUT, read_mesh
from hunt_sampling import single
from hunt_setup import constants
from hunt_view import verify_image
from projection import BASE
from shadow_cells import cell, centroids, check_path, intersections
from shadow_projection import sizes

EPS = .001


def audit(data, dump):
    check_path(data, dump)
    for site, raw in (
            (0x4f500b, "d8 8d a4 00 00 00"), (0x4f502b, "d8 8d a4 00 00 00"),
            (0x4f504b, "d8 8d a4 00 00 00"), (0x4f520e, "e8 cd f2 ff ff"),
            (0x4f4571, "ff 15 94 e0 79 00"), (0x4f45ac, "d9 5e 0c"),
            (0x4decd8, "dc 05 a8 0f 5c 00"), (0x4ded83, "ff 15 c0 e0 79 00"),
            (0x4def02, "dc 15 d8 50 5c 00"), (0x4def0f, "dc 1d a8 0f 5c 00"),
            (0x4defd9, "33 c0 85 ed 0f 94 c0"), (0x5115ca, "0f 84 54 ff ff ff"),
            (0x512ed7, "6a ff 83 e0 01 6a 00"), (0x512f22, "e8 29 3c 00 00"),
            (0x516b7c, "89 73 04 89 73 0c 89 73 08")):
        code = bytes.fromhex(raw)
        if data[site-BASE:site-BASE+len(code)] != code:
            raise ValueError(f"unexpected fallback operand at {site:X}")
    for site, value in ((0x5c50d8, -EPS), (0x5c0fa8, EPS)):
        if unpack_from("<d", data, site-BASE)[0] != value:
            raise ValueError("unexpected edge tolerance")
    return constants(data)[0]


def plane(points):
    """004F44E0 with host sqrt in place of the saved reciprocal estimate and refinement."""
    a, b, c = points
    u, v, w = (q-p for p, q in zip(a, b))
    r, s, t = (q-p for p, q in zip(c, b))
    r, s = single(r), single(s)
    nx, ny, nz = single(v*t-w*s), single(w*r-u*t), u*s-v*r
    length = single(sqrt(single(nz*nz+ny*ny+nx*nx)))
    if length == 0 or ny == 0:
        return None
    nx, ny, nz = single(nx/length), single(ny/length), single(single(nz)/length)
    d = single(-(nx*a[0]+ny*a[1]+nz*a[2]))
    return nx, ny, nz, d


def boundary(a, b, x, z, epsilon=EPS):
    dx, dz = b[0]-a[0], b[2]-a[2]
    if dx == 0:
        return x == a[0] and dz != 0 and 0 < (z-a[2])/dz < 1
    if dz == 0:
        return z == a[2] and 0 < (x-a[0])/dx < 1
    tx = single((x-a[0])/dx)
    return 0 < tx < 1 and -epsilon < tx-(z-a[2])/dz < epsilon


def height_at(points, x, z):
    """004DEBE0 model. Keep file winding and test the three edges before parity."""
    if len(points) != 3 or any(len(p) != 3 or not all(map(isfinite, p)) for p in points):
        raise ValueError("expected a finite triangle")
    if not isfinite(x) or not isfinite(z):
        raise ValueError("nonfinite endpoint")
    xs, ys, zs = zip(*points)
    if not min(xs) <= x <= max(xs) or not min(zs) <= z <= max(zs):
        return None
    coefficients = plane(points)
    if coefficients is None:
        return None
    nx, ny, nz, d = coefficients
    y = single((-x*nx-z*nz-d)/ny)
    if not min(ys)-EPS <= y <= max(ys)+EPS:
        return None
    return y if contains_xz(points, (x, y, z), EPS) else None


def contains_xz(points, point, epsilon):
    """Shared vertex, edge and parity stages. Each caller supplies its own tolerance."""
    x, _, z = point
    if point in points:
        return True
    if any(boundary(a, b, x, z, epsilon) for a, b in zip(points, points[1:]+points[:1])):
        return True
    inside = False
    for i, a in enumerate(points):
        b = points[i-1]
        if (a[2] <= z < b[2] or b[2] <= z < a[2]):
            if a[0]+(b[0]-a[0])*(z-a[2])/(b[2]-a[2]) > x:
                inside = not inside
    return inside


def exact_height(points, x, z):
    """Independent inclusive XZ barycentric control, without the edge tolerance."""
    a, b, c = points
    u, v, w = (q-p for p, q in zip(a, b))
    r, s, t = (q-p for p, q in zip(a, c))
    det = u*t-w*r
    if not det:
        return None
    i = ((x-a[0])*t-(z-a[2])*r)/det
    j = (u*(z-a[2])-w*(x-a[0]))/det
    if i >= 0 and j >= 0 and i+j <= 1:
        return a[1]+i*v+j*s
    return None


@dataclass(frozen=True)
class Probe:
    face: int
    start: int
    origin: tuple
    end: int | None
    x: float
    z: float
    hits: tuple
    control: tuple


def scaled(mesh, scale):
    if scale not in (1., 16.):
        raise ValueError("expected raw or reviewed constructor scale")
    return replace(mesh, step=single(mesh.step*scale),
                   vertices=tuple(tuple(single(q*scale) for q in v[:3]) for v in mesh.vertices))


def endpoint(mesh, origin):
    """Ideal 600 horizontal parser units in -Z, with float input and output."""
    x, _, z = origin
    ex, ez = single(x), single(single(z)-600.)
    end = cell(mesh, ex, ez)
    candidates = mesh.cells[end] if end is not None else ()
    hits, control = [], []
    for fid in candidates:
        triangle = mesh.points(fid)
        h = height_at(triangle, ex, ez)
        if h is not None:
            hits.append((fid, h))
        ref = exact_height(triangle, ex, ez)
        if ref is not None:
            control.append((fid, ref))
    return end, ex, ez, tuple(hits), tuple(control)


def probes(mesh, height):
    """Restrict the study to absent targets without another geometric line hit."""
    if not isfinite(height) or height < 0 or height**2*2 >= 360000:
        raise ValueError("invalid probe height")
    for face, x, z in centroids(mesh):
        start = cell(mesh, x, z-height)
        if start is None or face in mesh.cells[start]:
            continue
        y = sum(p[1] for p in mesh.points(face))/3
        origin = (x, y+height, z-height)
        if next(intersections(mesh, start, origin), None) is not None:
            continue
        yield Probe(face, start, origin, *endpoint(mesh, origin))


def summarize(mesh, rows):
    counts = Counter()
    error = 0.
    for row in rows:
        if row.end is None:
            counts["outside grid"] += 1
        elif not mesh.cells[row.end]:
            counts["empty list"] += 1
        elif not row.hits:
            counts["no hit"] += 1
        elif len(row.hits) == 1:
            counts["one"] += 1
        else:
            counts["multiple"] += 1
        found, ref = dict(row.hits), dict(row.control)
        counts["model only"] += len(found.keys()-ref.keys())
        counts["control only"] += len(ref.keys()-found.keys())
        for f in found.keys() & ref.keys():
            error = max(error, abs(found[f]-ref[f]))
    return dict(counts), error


def compare_order(mesh, rows):
    """The traced fallback walks a list. Keep order, including equal-height overlaps."""
    stats = Counter()
    first_codes = Counter()
    error = 0.
    for row in rows:
        if (row.hits[0][0] if row.hits else None) != (row.control[0][0] if row.control else None):
            stats["first differs from control"] += 1
        if not row.hits:
            continue
        face, y = row.hits[0]
        first_codes[mesh.face_codes[face]] += 1
        ref = dict(row.control).get(face)
        if ref is not None:
            error = max(error, abs(ref-y))
        heights = [h for _, h in row.hits]
        if y < max(heights):
            stats["higher later"] += 1
        if y > min(heights):
            stats["lower later"] += 1
        if any(abs(h-row.origin[1]) < abs(y-row.origin[1]) for h in heights[1:]):
            stats["closer Y later"] += 1
    return dict(stats), dict(first_codes), error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    constructor = audit(verify_image(args.image), args.dump)
    home = args.image.parent / "Home"
    height = sizes(home / "models/animals")["t_rex"][0][2]
    for name in LAYOUT:
        raw = read_mesh(home / "maps" / name)
        for scale in (1., constructor):
            mesh = scaled(raw, scale)
            rows = tuple(probes(mesh, height*scale))
            print(name, scale, len(rows), *summarize(mesh, rows))
            print("Order, first face codes, max first Y error", *compare_order(mesh, rows))
            if name.startswith("cretaceous"):
                target = next(row for row in rows if row.face == 7342)
                print("7342 start, endpoint, list, XZ, hits", target.start, target.end,
                      len(mesh.cells[target.end]), (target.x, target.z), target.hits)


if __name__ == "__main__":
    main()
