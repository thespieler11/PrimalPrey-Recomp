"""Read-only diagnostic for the parser's setup path. Never loads an executable."""
import argparse
from math import isfinite, radians, tan, trunc
from pathlib import Path
from struct import Struct, unpack_from

from hunt_sampling import Direction, list_slots, sample_grid, single
from hunt_view import View, retain_and_extend, tiles, verify_image
from projection import BASE, REF, saved_parameters

HEADER = Struct("<6sII4f")


def map_geometry(header, scale):
    if len(header) != HEADER.size:
        raise ValueError("expected the 30-byte map prefix")
    tag, w, h, step, x, y, z = HEADER.unpack(header)
    if (tag != b"SMAP\x02\x02" or not 0 < w*h <= 65536 or
            not all(map(isfinite, (step, scale, x, y, z))) or min(step, scale) <= 0):
        raise ValueError("unsupported map geometry")
    spacing = single(step * scale)
    if not isfinite(spacing) or spacing <= 0:
        raise ValueError("invalid spacing")
    return (w, h), spacing, (x, y, z), (single(x + w*spacing), single(z + h*spacing))


def setup_span(raw):
    # The engine loads a dword. Restrict this investigation to the byte range.
    if type(raw) is not int or not 0 <= raw <= 255:
        raise ValueError("outside the modeled input range")
    return 20 + 30*raw//255


def far_values(span):
    """Bracket x87 precision modes before the second truncation."""
    distance = trunc((span << 7)*.5) * single(.9)
    return {trunc(distance), trunc(single(distance))}


def compatible(far):
    return [raw for raw in range(256) if far in far_values(setup_span(raw))]


def footprint(half_angle, near, far, spacing):
    """Horizontal slice for a level camera, with depth planes normal to heading."""
    if not (0 < half_angle < 90 and 0 < near < far and spacing > 0 and
            all(map(isfinite, (far, spacing)))):
        raise ValueError("invalid slice")
    slope = tan(radians(half_angle))
    a, b = near/spacing, far/spacing
    return [(-a*slope, a), (-b*slope, b), (b*slope, b), (a*slope, a)]


def positions(size, edges):
    w, h = size
    if edges:
        return [(x+.25, z+.75) for x in (0, w//2, w-1) for z in (0, h//2, h-1)
                if (x, z) != (w//2, h//2)]
    return [(w//2+dx, h//2+dz) for dx, dz in ((0., 0.), (.25, .75), (.5, .5), (.99, .01))]


def probe(direction, view, span, size, spacing, near, far, edges=False):
    reference = footprint(view.fov/2, near, far, spacing)
    target = footprint(view.half_angle, near, far, spacing)
    w, h = size
    for origin in positions(size, edges):
        for yaw in range(0, 360, 15):
            args = (span, size, origin, yaw)
            old = sample_grid(direction, view.fov, *args)
            new = sample_grid(direction, 2*view.half_angle, *args)
            union = retain_and_extend(old, new, list_slots(span))
            lost = set(old) - set(new)
            inside = tiles(reference, w, h, origin, yaw)
            goal = tiles(target, w, h, origin, yaw)
            yield (len(lost), len(lost & inside), len(inside - set(old)),
                   len(goal - set(old)), len(goal - set(union)))


def constants(data):
    def read(va, fmt="I"):
        return unpack_from("<"+fmt, data, va-BASE)[0]

    for address, fmt, value in (
        (0x5c4ae4+0xb0, "I", 0x513920), (0x5c4ae4+0x28, "I", 0x4dc300),
        (0x5c4ae4+0x6c, "I", 0x4ddbf0), (0x4812eb, "I", 0x5c2a18),
        (0x5c2a18, "f", 16.), (0x4803ac, "I", 25),
        (0x4f34e9, "I", 0x80808081), (0x5c5158, "f", single(.9)),
        (0x4dc486, "f", 60.), (0x4dc48b, "f", 60.),
    ):
        if read(address, fmt) != value:
            raise ValueError(f"setup constant mismatch at {address:X}")
    return read(0x5c2a18, "f"), read(0x4803ac)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dump", type=Path)
    parser.add_argument("--edges", action="store_true", help="sample four corners and four edge midpoints")
    args = parser.parse_args()
    scale, default = constants(verify_image(args.image))
    hunts = set()
    for name in ("cretaceous13.zon", "cretaceous24.zon", "trophy_gallery.ZON"):
        with (args.image.parent / "Home" / "maps" / name).open("rb") as stream:
            header = stream.read(HEADER.size)
        size, spacing, origin, end = map_geometry(header, scale)
        if name.startswith("cretaceous"):
            hunts.add((size, spacing))
        print(name, "grid", size, "map step", HEADER.unpack(header)[3],
              "scale", scale, "spacing", spacing, "origin", origin, "end XZ", end)
    span = setup_span(default)
    print("Constructor input", default, "span", span, "far options", sorted(far_values(span)),
          "modeled list slots", list_slots(span))
    fov, _, near, far = saved_parameters(args.dump)
    matches = compatible(far)
    print("If setup far persisted, compatible inputs", matches,
          "spans", sorted({setup_span(v) for v in matches}))
    print("No active camera, settings binding or live parser state inferred.")
    direction = Direction(args.dump)
    for size, spacing in sorted(hunts):
        print("Level camera diagnostic", size, "spacing", spacing, "default span", span)
        count = 24*len(positions(size, args.edges))
        print(f"Aspect  cases /{count} with losses | in original slice | old gaps | target gaps before | after union")
        for aspect in (REF, 16/10, 16/9, 2560/1080, 3440/1440, 32/9):
            cases = probe(direction, View(fov, aspect), span, size, spacing, near, far, args.edges)
            print(f"{aspect:.3f}", *(sum(n > 0 for n in column) for column in zip(*cases)))


if __name__ == "__main__":
    main()
