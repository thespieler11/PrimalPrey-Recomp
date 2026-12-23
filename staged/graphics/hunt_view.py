"""Offline hunt visibility geometry. No hooks, executable writes or launches."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
from math import atan, ceil, cos, degrees, floor, isfinite, radians, sin, tan
from pathlib import Path
from struct import unpack_from

from projection import BASE, BUILD, REF, candidate, legacy


def verify_image(path):
    """Verify graphics evidence in the pinned disk image. Only raw-offset=RVA sections."""
    data = path.read_bytes()
    if sha256(data).hexdigest() != BUILD:
        raise ValueError("unrecognized executable")

    def read(va, fmt):
        return unpack_from("<" + fmt, data, va - BASE)[0]

    def expect(observed, expected, name):
        if observed != expected:
            raise ValueError(f"mismatch at {name}")

    for slot, target in ((0x48, 0x4dd840), (0x50, 0x4dd8c0)):
        expect(read(0x5c4ae4 + slot, "I"), target, f"parser +{slot:X}")
    for va, target in ((0x4dd853, 0x509d30), (0x509d33, 0x4f9b90),
                       (0x4dd8d3, 0x50a280), (0x50a2ce, 0x4fbf70), (0x50a2dc, 0x4faf00),
                       (0x50a2e3, 0x509aa0), (0x50a2ea, 0x4fd2c0), (0x50a306, 0x4feb90)):
        expect(read(va, "B"), 0xe9 if va in (0x4dd853, 0x4dd8d3) else 0xe8, hex(va))
        expect(va + 5 + read(va + 1, "i"), target, hex(va))
    for va, value in ((0x5c51b8, 28.), (0x5c18f0, .5), (0x5c51a8, radians(.5)),
                      (0x5c51b0, radians(1.)), (0x5c46d0, .75)):
        expect(read(va, "d"), value, hex(va))
    for va, value in ((0x52ae2c, 0x252), (0x52ae6e, 0x2c4), (0x4fed49, 0x405),
                      (0x500cd5, 0x405), (0x4fed73, 0x80), (0x500cff, 0x80)):
        expect(read(va, "I"), value, hex(va))
    expect(read(0x4fed6d, "B"), 0x57, "mid-batch buffer argument")
    expect(read(0x500cf9, "B"), 0x56, "last-batch buffer argument")
    print("Verified parser dispatch, grid constants, buffer formats and submission sites.")
    return data


@dataclass(frozen=True)
class View:
    fov: float
    aspect: float

    def __post_init__(self):
        if not (isfinite(self.aspect) and self.aspect >= REF and 0 < self.fov < 152):
            raise ValueError("expected a finite 4:3 or wider view and F + 28 below 180 degrees")
        if self.half_angle + 14 >= 90:
            raise ValueError("extended fan would cross the forward hemisphere")

    @property
    def half_angle(self):
        return degrees(atan(1 / candidate(legacy(self.fov, REF), self.aspect)[0]))

    @property
    def outer(self):
        return (self.fov + 28) / 2

    @property
    def limit_aspect(self):
        return REF * tan(radians(self.outer)) / tan(radians(self.fov / 2))

    def bearings(self, extend=False):
        """Right side, center first. Keep every existing sample."""
        points = [0., self.outer / 2, self.outer]
        if extend and self.aspect > REF:
            goal = self.half_angle + 14
            count = ceil((goal - self.outer) / (self.outer / 2))
            points.extend(self.outer + (goal - self.outer)*i/count for i in range(1, count+1))
        return points

    def polygon(self, span, extend=False):
        """Illustrative footprint in grid units. The rear point is two cells back."""
        if not isfinite(span) or span <= 0:
            raise ValueError("span must be positive")
        radius = span/2
        side = [(radius*sin(radians(a)), radius*cos(radians(a))) for a in self.bearings(extend)]
        return [(0., -2.), *[(-x, z) for x, z in reversed(side[1:])], *side]


def tiles(poly, width, height, origin, yaw):
    """Conservative grid diagnostic via polygon/cell overlap. No engine rounding assumed."""
    if not (type(width) is type(height) is int and width > 0 and height > 0 and width*height <= 65536):
        raise ValueError("expected a grid addressable by 16-bit indices")
    c, s = cos(radians(yaw)), sin(radians(yaw))
    points = [(origin[0] + x*c + z*s, origin[1] - x*s + z*c) for x, z in poly]
    # Separating axis test. Polygon is convex. A unit cell's projected half-size
    # along any normal (nx,nz) is (abs(nx)+abs(nz))/2.
    axes = []
    for (x, z), (u, v) in zip(points, points[1:] + points[:1]):
        nx, nz = z-v, u-x
        projections = [px*nx + pz*nz for px, pz in points]
        pad = (abs(nx)+abs(nz))/2 + 1e-9
        axes.append((nx, nz, min(projections)-pad, max(projections)+pad))

    def extent(values, bound):
        return range(max(0, ceil(min(values)-1-1e-9)), min(bound, floor(max(values)+1e-9)+1))

    xs, zs = zip(*points)
    return {z*width + x for z in extent(zs, height) for x in extent(xs, width)
            if all(lo <= (x+.5)*nx + (z+.5)*nz <= hi for nx, nz, lo, hi in axes)}


def retain_and_extend(original, extra, capacity):
    """Model ordered appends only. Refuse the whole candidate if capacity is insufficient."""
    original = tuple(original)
    extra = tuple(extra)
    if type(capacity) is not int or any(type(i) is not int for i in original + extra):
        raise ValueError("integer indices and capacity required")
    existing = set(original)
    if len(existing) != len(original) or not all(0 <= i <= 65535 for i in existing):
        raise ValueError("invalid original cell list")
    appended = sorted(set(extra) - existing)
    if any(not 0 <= i <= 65535 for i in appended) or len(original)+len(appended) > capacity:
        raise ValueError("candidate rejected, keep reference view")
    return original + tuple(appended)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("image", type=Path)
    cli.add_argument("--fov", type=float, default=55)
    args = cli.parse_args()
    verify_image(args.image)
    print("Diagnostic model only. Grid 128x128, span 40, origin (64.5,64.5), 24 headings.")
    print("viewport   Hor+ half angle    angular reserve    extra cells min/max")
    for width, height in [(1152, 864), (1920, 1200), (1920, 1080), (2560, 1080),
                          (3440, 1440), (5120, 1440)]:
        view = View(args.fov, width/height)
        deltas = []
        for yaw in range(0, 360, 15):
            params = (128, 128, (64.5, 64.5), yaw)
            old = tiles(view.polygon(40), *params)
            new = tiles(view.polygon(40, True), *params)
            if not old <= new:
                raise ValueError("lost reference cells")
            deltas.append(len(new - old))
        print(f"{width:4}x{height:<4}   {view.half_angle:8.3f}          "
              f"{view.outer-view.half_angle:+8.3f}            {min(deltas):3} / {max(deltas):3}")
    print(f"Zero nominal reserve at aspect {view.limit_aspect:.5f}")


if __name__ == "__main__":
    main()
