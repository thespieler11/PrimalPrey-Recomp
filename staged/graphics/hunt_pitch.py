"""Offline perspective coverage. No game process, hooks, writes or installation."""
import argparse
from dataclasses import dataclass
from math import cos, isfinite, radians, sin
from pathlib import Path
from struct import unpack_from

from hunt_sampling import Direction, list_slots, sample_grid, single
from hunt_setup import HEADER, constants, map_geometry, positions, setup_span
from hunt_view import View, retain_and_extend, tiles, verify_image
from projection import BASE, REF, candidate, legacy, saved_parameters


def check_view(data):
    """Require matching view and projection routes on the already pinned image."""
    for table, entries in (
        (0x5c4ae4, {0x64: 0x4ddb70, 0x68: 0x4ddbb0, 0x70: 0x4ddc30,
                    0x84: 0x4ddd80, 0x98: 0x4dde90}),
        (0x5c5704, {0x28: 0x52a5e0, 0x2c: 0x52a600, 0x34: 0x52a640, 0x38: 0x52a660}),
    ):
        for offset, target in entries.items():
            if unpack_from("<I", data, table+offset-BASE)[0] != target:
                raise ValueError(f"unexpected camera slot {table+offset:X}")
    for va, value in [(0x52a074, 0x3f800000), (0x52a69c, 0x79e050), (0x52a6bd, 0x79e074),
                      (0x52a6d2, 0x79e05c), (0x52a6d7, 0xbf800000), (0x52a70a, 0x79e05c),
                      (0x52a896, 0x3f800000)]:
        if unpack_from("<I", data, va-BASE)[0] != value:
            raise ValueError(f"unexpected view operand {va:X}")
    if unpack_from("<f", data, 0x5c0fb0-BASE)[0] != single(radians(1.)):
        raise ValueError("unexpected angle multiplier")
    for va in (0x4125a1, 0x4125b4, 0x4125c7, 0x48bc2d, 0x48bc40, 0x48bc53):
        if unpack_from("<HI", data, va-BASE) != (0x0dd8, 0x5c0fb0):
            raise ValueError(f"unexpected angle conversion at {va:X}")
    for va in (0x4125f2, 0x48bc84):
        opcode, rel = unpack_from("<Bi", data, va-BASE)
        if opcode != 0xe8 or va+5+rel != 0x405922:
            raise ValueError(f"unexpected camera caller at {va:X}")


def trig(angle):
    return sin(angle), cos(angle)


def inverse_pair(degrees, direction):
    s, c = direction(radians(degrees))
    # The lookup table need not have exactly unit length.
    n = s*s+c*c
    return s/n, c/n


def corners(view, near, far, spacing, pitch, yaw=0., roll=0., direction=trig):
    """Invert the row-vector view rotation at unit scale. Camera-relative cell units."""
    if not (0 < near < far and spacing > 0 and
            all(map(isfinite, (far, spacing, pitch, yaw, roll)))):
        raise ValueError("invalid camera geometry")
    sx, cx = inverse_pair(-pitch, direction)
    sy, cy = inverse_pair(yaw, direction)
    sz, cz = inverse_pair(-roll, direction)
    mx, my = candidate(legacy(view.fov, REF), view.aspect)
    result = []
    for depth in (near/spacing, far/spacing):
        for up in (-1, 1):
            for right in (-1, 1):
                u, v = right*depth/mx, up*depth/my
                x, y = u*cz-v*sz, u*sz+v*cz
                y, z = y*cx-depth*sx, y*sx+depth*cx
                result.append((x*cy+z*sy, y, z*cy-x*sy))
    return result


def hull(points):
    """Monotone chain in XZ, retaining point and line contacts."""
    points = sorted(set(points))
    if len(points) <= 2:
        return points

    def chain(seq):
        out = []
        for x, z in seq:
            while len(out) >= 2:
                a, b = out[-2]
                c, d = out[-1]
                if (c-a)*(z-b) > (d-b)*(x-a):
                    break
                out.pop()
            out.append((x, z))
        return out

    return chain(points)[:-1] + chain(reversed(points))[:-1]


def project(vertices, band=None):
    """Project the frustum, optionally clipped to a camera-relative Y interval."""
    if len(vertices) != 8:
        raise ValueError("expected eight vertices")
    if band is None:
        return hull((x, z) for x, _, z in vertices)
    lo, hi = band
    if not (isfinite(lo) and isfinite(hi) and lo <= hi):
        raise ValueError("invalid height interval")
    points = [(x, z) for x, y, z in vertices if lo <= y <= hi]
    # Each edge changes just one of the right, up and depth bits.
    for i, (x, y, z) in enumerate(vertices):
        for bit in (1, 2, 4):
            if i & bit:
                continue
            a, b, c = vertices[i | bit]
            for plane in (lo, hi):
                if min(y, b) < plane < max(y, b):
                    t = (plane-y)/(b-y)
                    points.append((x+t*(a-x), z+t*(c-z)))
    return hull(points)


@dataclass(frozen=True)
class Scene:
    size: tuple
    spacing: float
    span: int
    fov: float
    near: float
    far: float


def read_scene(image, dump):
    data = verify_image(image)
    check_view(data)
    scale, raw = constants(data)
    maps = image.parent / "Home" / "maps"
    grids = set()
    for name in ("cretaceous13.zon", "cretaceous24.zon"):
        with (maps/name).open("rb") as stream:
            grids.add(map_geometry(stream.read(HEADER.size), scale)[:2])
    if len(grids) != 1:
        raise ValueError("hunt grids differ")
    size, spacing = grids.pop()
    fov, _, near, far = saved_parameters(dump)
    return Scene(size, spacing, setup_span(raw), fov, near, far), Direction(dump, check_view=True)


def footprint(view, scene, direction, pitch, yaw, roll, band):
    return project(corners(view, scene.near, scene.far, scene.spacing,
                           pitch, yaw, roll, direction), band)


def sweep(scene, direction, aspect, angles, edges=False, band=None):
    """Count views with missing columns. Preserve baseline and wider-only distinctions."""
    ref, wide = View(scene.fov, REF), View(scene.fov, aspect)
    stats = {angle: [0]*6 for angle in angles}
    capacity = list_slots(scene.span)
    for yaw in range(0, 360, 15):
        shapes = {angle: [footprint(v, scene, direction, angle[0], yaw, angle[1], band)
                          for v in (ref, wide)] for angle in stats}
        for origin in positions(scene.size, edges):
            args = scene.span, scene.size, origin, yaw
            original = sample_grid(direction, scene.fov, *args)
            other = sample_grid(direction, wide.half_angle*2, *args)
            merged = retain_and_extend(original, other, capacity)
            for angle, (base, goal) in shapes.items():
                def cells(shape):
                    return tiles(shape, *scene.size, origin, 0) if shape else set()

                inside, target = cells(base), cells(goal)
                if not inside <= target:
                    raise ValueError("wider projection lost reference coverage")
                missed = target.difference(merged)
                extra = missed - inside
                row = stats[angle]
                row[0] += bool(inside.difference(original))
                row[1] += bool(target.difference(original))
                row[2] += bool(missed)
                row[3] += bool(extra)
                row[4] = max(row[4], len(extra))
                row[5] = max(row[5], len(merged)+len(extra))
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--edges", action="store_true")
    parser.add_argument("--band", type=float, nargs=2, metavar=("Y_MIN", "Y_MAX"))
    args = parser.parse_args()
    scene, direction = read_scene(args.image, args.dump)
    angles = [(p, 0) for p in (-90, -60, -45, -30, 0, 15, 30, 45, 60, 75, 90)]
    angles += [(30, 15), (45, -15)]
    print("Synthetic poses", scene, "Y band in cells", args.band or "unrestricted")
    print("Cases per row", len(positions(scene.size, args.edges))*24,
          "modeled slots", list_slots(scene.span))
    print("aspect pitch roll   ref gaps  target gaps  union gaps  new gaps  max new cells  peak with additions")
    for aspect in (16/9, 3440/1440, 32/9):
        results = sweep(scene, direction, aspect, angles, args.edges, args.band)
        for (pitch, roll), counts in results.items():
            print(f"{aspect:.3f} {pitch:4} {roll:4}", *(f"{k:7}" for k in counts))


if __name__ == "__main__":
    main()
