"""Necessary conditions on the missing incoming matrix. No fitted draws required."""
from fractions import Fraction
from itertools import product
from math import ceil, cos, floor, hypot, pi, sin, sqrt

from .clip_attachment import initial_scale
from .clip_selection import Basis, cross, dot, normalized, sub, y_inputs


STEP = Fraction(1, 2048)
MARGIN = STEP/2 + Fraction(1, 2**19)


def cut(poly, x, y, limit):
    """Intersect an ordered convex polygon with x*a + y*b <= limit."""
    result = []
    for p, q in zip(poly, poly[1:]+poly[:1]):
        a = x*p[0]+y*p[1]-limit
        b = x*q[0]+y*q[1]-limit
        if a <= 0:
            result.append(p)
        if a*b < 0:
            result.append(tuple(v+(w-v)*a/(a-b) for v, w in zip(p, q)))
    return result


def bands(zs, low, high, offsets=()):
    """Exact intervals for the third coefficient and the rounded Z terms."""
    if not zs:
        yield low, high, offsets
        return
    z = zs[0]
    mn, mx = sorted((low*z, high*z))
    for k in range(ceil((mn-MARGIN)/STEP), floor((mx+MARGIN)/STEP)+1):
        shift = k*STEP
        left, right = sorted(((shift-MARGIN)/z, (shift+MARGIN)/z)) if z else (low, high)
        if max(low, left) <= min(high, right):
            yield from bands(zs[1:], max(low, left), min(high, right), offsets+(shift,))


def x_regions(points, targets):
    """Outer cover of the SSE X row, conditional on the December magnitude bounds."""
    if (len(points) != 4 or len(targets) != 4 or max(hypot(*p) for p in points) > 0.281
            or any(not 4134 < x < 4136 or Fraction(x) % STEP for x in targets)):
        raise ValueError('Review X anchor bounds')
    basis = Basis(points, (0, 1, 2))
    anchors = [tuple(map(Fraction, v)) for v in points]
    xs = tuple(map(Fraction, targets))
    corners = []
    for errors in product((-2*MARGIN, 2*MARGIN), repeat=4):
        values = [x+e for x, e in zip(xs, errors)]
        coeff = tuple(dot(col, sub(values[:3], [values[3]]*3)) for col in zip(*basis.dual))
        corners.append((*coeff, values[3]-dot(coeff, anchors[-1])))
    (a, b), (c, d), z_range, (first, last) = [(min(v), max(v)) for v in zip(*corners)]
    for low, high, offsets in bands([p[2] for p in anchors], *z_range):
        for i in range(ceil(first/STEP), floor(last/STEP)+1):
            poly = [(a, c), (b, c), (b, d), (a, d)]
            for (x, y, _), value, offset in zip(anchors, xs, offsets):
                center = value-offset-i*STEP
                poly = cut(cut(poly, x, y, center+MARGIN), -x, -y, -center+MARGIN)
                if not poly:
                    break
            if poly:
                yield i, [(float(x), float(y), float(z)) for x, y in poly for z in (low, high)]


def stretch(rows):
    return sqrt(max(sum(abs(dot(r, s)) for s in rows) for r in rows))


def rolls(x, offsets, sy, ys):
    """Cover both Y and Z columns for a positive determinant, including grid gaps."""
    n = hypot(*x)
    if not 1.27 < n < 1.28 or not 0.0125 < sy < 0.0126:
        raise ValueError('Review angular cover')
    y = normalized(cross(x, (0, 0, 1)), n)
    z = normalized(cross(x, y), n)
    differences = [sub(p, offsets[2]) for p in offsets[:2]]
    tol = [2*0.0022*hypot(*d)+0.005 for d in differences]
    targets = [(key, (a-c)/sy, (b-c)/sy) for key, (a, b, c) in ys.items()]
    for i in range(16384):
        theta = i*2*pi/16384
        u, v = cos(theta), sin(theta)
        r = tuple(u*p+v*q for p, q in zip(y, z))
        s = tuple(u*q-v*p for p, q in zip(y, z))
        h, k = (dot(d, sub(r, s)) for d in differences)
        keys = [key for key, m, l in targets if abs(h-m) <= tol[0] and abs(k-l) <= tol[1]]
        if keys:
            yield r, s, keys


def axis_limits(points, face, inverse, column, low):
    x, y, z = direction = [16*dot(r, column) for r in inverse]
    values = [x*a+y*b+z*c for a, b, c in points]
    base = min(values)
    limits = [dot(p, direction)-base+low for p in face]
    return max(values)-base, min(limits), max(limits)


def shared_attachment(projections, intervals):
    """Constrain the same barycentric weights on all three axes."""
    poly = [(0., 0.), (1., 0.), (0., 1.)]
    for (a, b, c), (low, high) in zip(projections, intervals):
        poly = cut(cut(poly, a-c, b-c, high-c), c-a, c-b, c-low)
        if not poly:
            return False
    return True


class Envelope:
    """Test a continuous neighborhood of incoming columns across stored parent poses."""

    def __init__(self, local, points, faces, box, terms, prediction, triples):
        source = [(-y, z, x) for x, y, z in points]
        indices = (*faces[16], len(points)-1)
        anchors = [source[i] for i in indices]
        target = (*triples[1599101824], prediction[0])
        self.anchors = anchors
        self.local = local
        center = Basis(anchors, (0, 1, 2)).row(target)
        regions = list(x_regions(anchors, target))
        shifts = {i for i, _ in regions}
        vertices = [v for _, corners in regions for v in corners]
        if not vertices or max(hypot(*sub(v, center)) for v in vertices) > 0.028:
            raise ValueError('Review SSE X coefficient radius')
        self.x_range = (float(min(shifts)*STEP), float(max(shifts)*STEP))
        self.counts = [0]*5
        self.z_cases = set()
        self.joint = []
        self.closest_z = float('inf')
        self.box = box
        self.widths = sub(box[3:], box[:3])
        rows = [r[:3] for r in local[:3]]
        a, b, c = rows
        det = dot(a, cross(b, c))
        inv = [tuple(x/det for x in r) for r in zip(cross(b, c), cross(c, a), cross(a, b))]
        if stretch(rows) > 16.01 or stretch(inv) > 0.063 or hypot(*local[3][:3]) > 0.00001:
            raise ValueError('Review local transform bounds')
        self.x = tuple(dot(r, center) for r in inv)
        unit_x = normalized(center, 1)
        # A supporting plane bounds the minimum norm. Convexity puts the
        # maximum at a corner. Expand both ends for float conversion.
        low = min(dot(v, unit_x) for v in vertices)-1e-8
        high = max(hypot(*v) for v in vertices)+1e-8
        draws = [i for i in range(32768) if low-1/128 <= 16*initial_scale(i) <= high+1/128]
        if not draws:
            raise ValueError('No script draws in the X cover')
        self.summary = (f'SSE X cover: {len(regions)} regions, {len(shifts)} translations '
                        f'{min(shifts)}..{max(shifts)} in 1/2048 units, '
                        f'{len(draws)} script draws {min(draws)}..{max(draws)} at 1/128 norm tolerance')
        self.offsets = [tuple(dot(p, col)+t for col, t in zip(zip(*rows), local[3]))
                        for p in source]
        offsets = [self.offsets[i] for i in indices]
        self.first_offset = offsets[0]
        self.last_z = prediction[1]
        self.sy, self.ty = terms[0][1], terms[1][1]
        self.ys = y_inputs()
        self.angles = list(rolls(self.x, offsets, self.sy, self.ys))
        self.keys = sorted({k for _, _, keys in self.angles for k in keys})
        marks = {i for f in faces for i in f}
        if (not self.angles or indices[-1] not in marks or hypot(*offsets[-1]) > 3.7
                or max(hypot(*self.offsets[i]) for i in marks) > 4.5):
            raise ValueError('Review marked child bounds')
        # Require all child marks strictly inside all three box intervals.
        # Include uncertainty from the origin, the rotation and point rounding.
        for y, z, keys in self.angles:
            tz = self.last_z-dot(offsets[-1], z)
            for key in keys:
                ty = tz+(self.ys[key][0]-self.ty)/self.sy-dot(offsets[0], sub(y, z))
                for j, (column, shift) in enumerate(zip((self.x, y, z),
                                                        (sum(self.x_range)/2, ty, tz))):
                    values = [dot(self.offsets[i], column)+shift for i in marks]
                    if (self.x_range[1]-self.x_range[0] > 0.01 or min(values) <= box[j]+0.1
                            or max(values) >= box[j+3]-0.1):
                        raise ValueError('A child mark might supply an extremum')

    def visit(self, points, face, inverse, case=None):
        if stretch(inverse) > 1.00001:
            raise ValueError('Review face inverse bound')
        x, lo, hi = axis_limits(points, face, inverse, self.x, self.box[0])
        if abs(x-self.widths[0]) > 0.19:
            return
        self.counts[0] += 1
        if lo > self.x_range[1]+0.19 or hi < self.x_range[0]-0.19:
            return
        self.counts[1] += 1
        for y, z, keys in self.angles:
            span, _, _ = axis_limits(points, face, inverse, y, self.box[1])
            if abs(span-self.widths[1]) > 0.23:
                continue
            self.counts[2] += 1
            span, lo, hi = axis_limits(points, face, inverse, z, self.box[2])
            if abs(span-self.widths[2]) > 0.23:
                continue
            self.counts[3] += 1
            tz = self.last_z-dot(self.offsets[-1], z)
            gap = max(lo-tz, tz-hi, 0)
            self.closest_z = min(self.closest_z, gap)
            if gap <= 0.25:
                self.counts[4] += 1
                if case is None:
                    continue
                self.z_cases.add(case)
                projections = []
                for j, col in enumerate((self.x, y, z)):
                    direction = [16*dot(r, col) for r in inverse]
                    shift = self.box[j]-min(dot(p, direction) for p in points)
                    projections.append([dot(p, direction)+shift for p in face])
                for key in keys:
                    ty = tz+(self.ys[key][0]-self.ty)/self.sy-dot(self.first_offset, sub(y, z))
                    intervals = ((self.x_range[0]-0.19, self.x_range[1]+0.19),
                                 (ty-0.27, ty+0.27), (tz-0.25, tz+0.25))
                    if shared_attachment(projections, intervals):
                        self.joint.append((case, key))

    def report(self, label):
        yield self.summary
        yield f'Positive roll cover: {len(self.angles)} sectors, Y scales {self.keys}'
        yield (f'{label.capitalize()} cases after X width and X attachment {self.counts[:2]}, '
               f'case-sector pairs after Y width, Z width, Z attachment {self.counts[2:]}')
        if self.counts[3]:
            yield f'Closest Z attachment gap {self.closest_z:.7f}, allowance 0.25'
        yield (f'Z placement cases {len(self.z_cases)}, common-weight case-sector-scale '
               f'combinations {len(self.joint)}, unique cases {len({c for c, _ in self.joint})}')
        if 0 < len(self.z_cases) <= 12:
            yield f'Conditional Z placement (frame IDs, file face) {sorted(self.z_cases)}'
        if self.joint:
            yield f'Common-weight Y scales {sorted({k for _, k in self.joint})}'
        yield 'Requires convex attachment weights, a positive near-similarity and the stated error bounds.'
