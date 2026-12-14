"""First-cell membership for synthetic lines through linked terrain face centroids."""
import argparse
from collections import Counter
from math import hypot, isfinite, trunc
from pathlib import Path
from struct import unpack_from

from hunt_mesh import LAYOUT, read_mesh
from hunt_sampling import single
from hunt_view import verify_image
from projection import BASE
from shadow_projection import audit, sizes


def check_path(data, dump):
    direction, _ = audit(data, dump)
    x, y, z = direction.shadow_direction
    if x != 0 or not y > 0 or y != -z:
        raise ValueError("expected the incident X-zero direction")
    for site, raw in (
            (0x512f2e, "68 00 c8 af 48"), (0x510f06, "0f bf 48 20"),
            (0x510f39, "dc 1d 30 51 5c 00"), (0x510fa3, "ff 15 9c e0 79 00"),
            (0x510fa9, "d8 9c 24 80 00 00 00"), (0x510feb, "e8 00 f2 ff ff"),
            (0x51103d, "dc 15 30 51 5c 00 df e0 f6 c4 01 74 0f"),
            (0x51104c, "c7 44 24 30 00 c8 af 48 e9 10 01 00 00"),
            (0x51116d, "d8 9c 24 80 00 00 00 df e0 f6 c4 01 0f 85 c3 f8 ff ff"),
            (0x511185, "0f 85 45 04 00 00"), (0x5111a6, "ff 15 94 e0 79 00"),
            (0x511201, "ff 15 b0 e0 79 00"), (0x51157e, "e8 5d d6 fc ff"),
            (0x4decce, "d8 71 04"), (0x4deff2, "8b 54 24 50 8b 4c 24 44 89 0a"),
            (0x5115af, "e8 8c ef ff ff")):
        code = bytes.fromhex(raw)
        if data[site-BASE:site-BASE+len(code)] != code:
            raise ValueError(f"unexpected cell probe at {site:X}")
    if unpack_from("<d", data, 0x5c5130-BASE)[0] != 1e-9:
        raise ValueError("changed direction threshold")


def cell(mesh, x, z):
    """Pinned map origin zero. The dispatch truncates toward zero before bounds checks."""
    inverse = single(1/mesh.step)
    i, j = (trunc(single(single(v)*inverse)) for v in (x, z))
    width, height = mesh.size
    return j*width+i if 0 <= i < width and 0 <= j < height else None


def centroids(mesh):
    """Use file face IDs once each. Exclude vertical and line-parallel faces."""
    for face in sorted(set().union(*mesh.cells)):
        a, b, c = mesh.points(face)
        u, v, w = (q-p for p, q in zip(a, b))
        r, s, t = (q-p for p, q in zip(a, c))
        nx, ny, nz = v*t-w*s, w*r-u*t, u*s-v*r
        if ny == 0 or abs(ny-nz) <= 1e-9*hypot(nx, ny, nz)*2**.5:
            continue
        x, _, z = (sum(values)/3 for values in zip(a, b, c))
        # A triangle can touch the boundary while its center is outside the map.
        if not (0 <= x < mesh.size[0]*mesh.step and 0 <= z < mesh.size[1]*mesh.step):
            continue
        index = cell(mesh, x, z)
        if index is None or face not in mesh.cells[index]:
            raise ValueError("centroid missing from its own cell")
        yield face, x, z


def intersections(mesh, start, origin):
    """Independent geometric control. X and Y+Z are constant along (0,1,-1)."""
    x, y, z = origin
    for face in mesh.cells[start]:
        a, b, c = mesh.points(face)
        u, v, w = (q-p for p, q in zip(a, b))
        r, s, t = (q-p for p, q in zip(a, c))
        det = u*(s+t)-r*(v+w)
        if w*r == u*t or abs(det) <= 1e-9*hypot(v*t-w*s, w*r-u*t, u*s-v*r)*2**.5:
            continue
        dx, dyz = x-a[0], y+z-a[1]-a[2]
        i = (dx*(s+t)-dyz*r)/det
        j = (dyz*u-dx*(v+w))/det
        offset = a[1]+i*v+j*s-y
        if i >= 0 and j >= 0 and i+j <= 1 and 2*offset**2 < 360000:
            yield face, offset


def alternatives(mesh, targets, height):
    histogram = Counter()
    first = None
    for face, x, z in targets:
        start = cell(mesh, x, z-height)
        if start is None or face in mesh.cells[start]:
            continue
        y = sum(p[1] for p in mesh.points(face))/3
        hits = tuple(intersections(mesh, start, (x, y+height, z-height)))
        histogram[len(hits)] += 1
        if first is None:
            first = (face, hits)
    return dict(sorted(histogram.items())), first


def study(mesh, targets, height, *, endpoint=False):
    """A point above a centroid along (0,1,-1). The signed intersection is behind it."""
    if not isfinite(height) or height < 0 or height*height*2 >= 360000:
        raise ValueError("probe outside the squared distance limit")
    counts = Counter()
    witness = None
    for face, x, z in targets:
        start = cell(mesh, x, z-height)
        if start is None:
            counts["out"] += 1
        elif face in mesh.cells[start]:
            counts["listed"] += 1
        else:
            category = "absent"
            if endpoint:
                # Ideal horizontal reach sqrt(360000). Do not simulate rsqrtss or
                # assume that the original scan failed for every other triangle.
                last = cell(mesh, x, z-height-600.)
                if last is None:
                    category = "off-grid"
                elif not mesh.cells[last]:
                    category = "empty"
                elif face in mesh.cells[last]:
                    category = "same face"
                else:
                    category = "other faces"
            counts[category] += 1
            if witness is None:
                witness = (face, start, cell(mesh, x, z))
    return counts, witness


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    check_path(verify_image(args.image), args.dump)
    home = args.image.parent / "Home"
    height = sizes(home / "models/animals")["t_rex"][0][2]
    print("Raw geometry only. Witness = face, start cell, centroid cell")
    for name in LAYOUT:
        mesh = read_mesh(home / "maps" / name)
        targets = tuple(centroids(mesh))
        for h in (0., height):
            counts, witness = study(mesh, targets, h, endpoint=True)
            print(name, h, len(targets), dict(counts), witness)
        print("Other intersections per absent target / first case", alternatives(mesh, targets, height))


if __name__ == "__main__":
    main()
