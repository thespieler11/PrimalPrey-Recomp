"""Measure sensitivity to changing fallback order, holding primary geometric hits fixed."""
import argparse
from collections import Counter
from itertools import product
from pathlib import Path

from hunt_mesh import LAYOUT, read_mesh
from hunt_sampling import Direction
from hunt_view import verify_image
from shadow_cells import cell, intersections
from shadow_fallback import audit, endpoint, probes, scaled
from shadow_projection import bounds, legacy_projection, sizes
from shadow_rows import factor


def contacts(mesh, point):
    """Return possible points at one corner. Only the fallback selection varies."""
    x, y, z = point
    start = cell(mesh, x, z)
    if start is not None:
        first = next(intersections(mesh, start, point), None)
        if first is not None:
            _, offset = first
            return ((x, y+offset, z-offset),)
    _, ex, ez, hits, _ = endpoint(mesh, point)
    return tuple((ex, h, ez) for _, h in hits)


def compare(points, axis):
    """Compare first and highest Y at fixed XZ, including the enclosing receiver box."""
    groups = [p for p in points if p]
    if not groups:
        raise ValueError("no receiver points")
    result = []
    for select in (lambda p: p[0], lambda p: max(p, key=lambda q: q[1])):
        low, high = bounds(select(p) for p in groups)
        result.append(factor(low, high, axis[:3], axis[3]))
    return tuple(result)


def sensitivity(mesh, rows, dims, direction):
    """Place a box with its low-X, high-Y, low-Z corner at the synthetic start."""
    width, height, depth = dims
    stats = Counter({"boxes": 0, "target alone": 0, "all corners": 0, "64-row lengths": 0})
    for row in rows:
        if len(row.hits) < 2:
            continue
        x, y, z = row.origin
        box = ((x, y-height, z), (x+width, y, z+depth))
        center = (x+width/2, y-height, z+depth/2)
        matrix = legacy_projection(box, center, direction.shadow_direction, direction)
        axis = tuple(r[1] for r in matrix)
        target = tuple((row.x, h, row.z) for _, h in row.hits)
        other = [contacts(mesh, p) for p in product(*zip(*box)) if p != row.origin]
        if len(other) != 7:
            raise ValueError("inconsistent caster corners")
        stats["boxes"] += 1
        before, after = compare([target], axis)
        if before != after:
            stats["target alone"] += 1
        first, higher = compare([target, *other], axis)
        if higher < first:
            raise ValueError("higher Y reduced the saved-direction maximum")
        if first != higher:
            stats["all corners"] += 1
        if int(first*64) != int(higher*64):
            stats["64-row lengths"] += 1
    return dict(stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    scale = audit(verify_image(args.image), args.dump)
    direction = Direction(args.dump, check_projection=True)
    home = args.image.parent / "Home"
    w, d, h = (v*scale for v in sizes(home / "models/animals")["t_rex"][0])
    # SSMO Z is height. Use both horizontal orientations.
    for name in LAYOUT:
        mesh = scaled(read_mesh(home / "maps" / name), scale)
        rows = tuple(probes(mesh, h))
        for angle, dims in ((0, (w, h, d)), (90, (d, h, w))):
            print(name, angle, sensitivity(mesh, rows, dims, direction))


if __name__ == "__main__":
    main()
