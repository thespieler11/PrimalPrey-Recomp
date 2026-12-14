"""Offline December point constraints. No asset export or live process access."""
from fractions import Fraction
from hashlib import sha256
from itertools import product
from math import hypot, sqrt
from struct import iter_unpack, unpack_from

from .clip_grid import grid_fits
from .clip_inverse import GRID, MAX_N, windows
from .clip_projection import CLAMP, f32, signed_low
from .clip_replay import POINTS
from .ssm_counts import prepare, source


MEMBER = '94ee5bc3874a1943937896156f885ed326ada95899103c5684b5c9a11693a2c5'
ROOT_MEMBER = '35bc13f62ba847328b9a359a5854b0b404985ec95aa242cb57879e65a7eba780'


def verified_member(archive, manifest, digest):
    names = [n for n, h in manifest.items()
             if n.lower().endswith('.ssm') and h.lower() == digest]
    if len(names) != 1 or archive.namelist().count(names[0]) != 1:
        raise ValueError('Missing or ambiguous December candidate')
    data = archive.read(names[0])
    if sha256(data).hexdigest() != digest:
        raise ValueError('Different December candidate')
    return data


def root_geometry(archive, manifest):
    """Unmerged file indices and their corresponding source frames."""
    data = verified_member(archive, manifest, ROOT_MEMBER)
    _, invalid, faces, cursor = source(data)
    sizes, extra, groups = prepare(data, faces, cursor)
    kind, _, nv, _, skins, frames, _, ng, _ = unpack_from('<9h', data, 4)
    if (invalid or extra or sizes != (341, 594) or (kind, frames, nv) != (1, 171, 341)
            or list(map(len, groups)) != [36, 476, 2, 80]):
        raise ValueError('Review root frame bounds')
    cursor = source(data)[3]
    for _ in range(skins):
        cursor.take(4)
        cursor.name()
    rows = []
    for _ in range(frames):
        cursor.take(8)
        cursor.name()
        cursor.take(ng)
        rows.append(list(iter_unpack('<3f', cursor.take(12*nv))))
    return [face[:3] for face in faces], rows


def root_diameter(archive, manifest):
    """A loose upper bound on any pair distance within one frame or convex blend."""
    _, rows = root_geometry(archive, manifest)
    return max(hypot(*(max(v)-min(v) for v in zip(*row))) for row in rows)


def selected_group(archive, manifest):
    """Recheck the single-frame candidate independently of its file name."""
    data = verified_member(archive, manifest, MEMBER)
    _, invalid, faces, cursor = source(data)
    sizes, extra, groups = prepare(data, faces, cursor)
    kind, _, nv, _, skins, frames, _, ng, _ = unpack_from('<9h', data, 4)
    if (invalid or extra or sizes != (31, 38) or (kind, frames, ng) != (1, 1, 2)
            or list(map(len, groups)) != [2, 36] or groups[1][16] != (16, 17, 18)):
        raise ValueError('Review conditional two-visit candidate')
    # One frame, no appended vertices. The loader's axis permutation and
    # sign change do not affect affine weights, lengths or orthogonality.
    cursor = source(data)[3]
    for _ in range(skins):
        cursor.take(4)
        cursor.name()
    cursor.take(8)
    cursor.name()
    visible = cursor.take(ng)
    points = list(dict.fromkeys(iter_unpack('<3f', cursor.take(12*nv))))
    if len(points) != 31 or not visible[1]:
        raise ValueError('Review vertex mapping and visibility')
    return points, groups[1]


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b))


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def cross(a, b):
    return tuple(a[i-2]*b[i-1]-a[i-1]*b[i-2] for i in range(3))


class Basis:
    """Four independent positions, using the last emitted point as origin."""

    def __init__(self, points, triangle):
        p = [tuple(map(Fraction, v)) for v in points]
        self.delta = [sub(v, p[-1]) for v in p]
        a, b, c = (self.delta[j] for j in triangle)
        det = dot(a, cross(b, c))
        if not det:
            raise ValueError('Coplanar anchors cannot determine an affine row')
        self.dual = [tuple(x/det for x in cross(u, v)) for u, v in ((b, c), (c, a), (a, b))]
        self.weights = []
        for v in self.delta:
            w = tuple(dot(v, row) for row in self.dual)
            self.weights.append((*w, 1-sum(w)))
        # Coordinates of the triangle in an orthonormal basis of its plane.
        u, v = sub(a, c), sub(b, c)
        self.width = sqrt(dot(u, u))
        self.offset = float(dot(u, v))/self.width
        self.height = sqrt(dot(cross(u, v), cross(u, v))/dot(u, u))

    def row(self, values):
        """Gradient of the scalar affine interpolant through four values."""
        diffs = [Fraction(v)-Fraction(values[-1]) for v in values[:3]]
        return tuple(float(dot(col, diffs)) for col in zip(*self.dual))

    def plane(self, values):
        """Two components of a linear row restricted to the face plane."""
        x = (values[0]-values[2])/self.width
        return x, (values[1]-values[2]-x*self.offset)/self.height

    def interval(self, index, values, error):
        weights = self.weights[index]
        center = dot(weights, map(Fraction, values))
        # The unknown affine row fits each of four rounded anchors to
        # +/- error. The marked vertex itself can incur another error.
        radius = (1+sum(map(abs, weights)))*Fraction(error)
        return center-radius, center+radius


def minimum_error(basis, marked, anchors, bounds):
    """Necessary uniform per-coordinate error to bring each interval into the box."""
    low, high = bounds
    result = Fraction(0)
    for i in marked:
        weights = basis.weights[i]
        center = dot(weights, map(Fraction, anchors))
        gap = max(low-center, center-high, 0)
        result = max(result, gap/(1+sum(map(abs, weights))))
    return result


def prior_rejections(basis, prefix, anchors, error, axis, scale):
    """Count faces forced outside [0,127] even allowing anchor error."""
    sx, tx = axis

    def before_wrap(x):
        n = min(CLAMP, max(0, f32(f32(f32(float(x))*sx)+tx)))
        return int(f32(n*(2*scale)))

    sides = {}
    for i in {i for t in prefix for i in t}:
        low, high = basis.interval(i, anchors, error)
        # Expand before binary32 rounding, keeping the endpoint conversion
        # outward even in a tie after the intermediate binary64 conversion.
        low, high = sorted((before_wrap(low-Fraction(1, 2**20)),
                            before_wrap(high+Fraction(1, 2**20))))
        if (low+2**31)//2**32 != (high+2**31)//2**32:
            sides[i] = 0
        else:
            sides[i] = -1 if signed_low(high) < 0 else int(signed_low(low) > 127)
    return sum(abs(sum(sides[i] for i in face)) == 3 for face in prefix)


def largest_stretch(row_x, row_y):
    """Largest singular value of a real two-row, two-column matrix."""
    a, b, c = dot(row_x, row_x), dot(row_x, row_y), dot(row_y, row_y)
    return sqrt((a+c+hypot(a-c, 2*b))/2)


def sensitivity(transform, n):
    # A norm of a linear map is convex, so a maximum on this box occurs
    # at one of its corners.
    return max(hypot(*transform(v)) for v in product((-1, 1), repeat=n))


def stretch_allowance(basis, sy, error):
    # Products near 21 and 60, then a sum near -39. The last addition
    # cancels exactly. Divide by the projected row norm to get source units.
    q_error = sqrt(2)*error + 5*2**-20/(sqrt(2)*sy)
    return (sensitivity(basis.row, 4)*error
            + sensitivity(basis.plane, 3)*hypot(error, q_error))


def y_inputs():
    """Do not depend on grid_fits returning only one witness per scale."""
    fits = grid_fits(1, False, 18)
    limits = windows(1, False, True)
    step = GRID >> 18
    for scale, triple in fits.items():
        for n, (lo, hi) in zip(triple, limits):
            first = (lo+scale*step-1)//(scale*step)
            last = min((MAX_N-1)//step, hi//(scale*step))
            count = max(0, last-first+1)+int(lo <= MAX_N*scale <= hi)
            if count != 1 or n == CLAMP or not lo <= int(n*GRID)*scale <= hi:
                raise ValueError('Review Y input multiplicity')
    return fits


def normalized(v, length):
    factor = length/hypot(*v)
    return tuple(x*factor for x in v)


def projected(position, terms, scales):
    """Forward 24-bit dot products, clamp, dimension products and low dwords."""
    x, y, z = position
    (sx, sy, _), (tx, ty, _) = terms
    nx = f32(f32(x*sx)+tx)
    ny = f32(f32(f32(y*sy)-f32(z*sy))+ty)
    return tuple(signed_low(int(f32(min(CLAMP, max(0, n))*(2*k))))
                 for n, k in zip((nx, ny), scales))


def transverse_rows(basis, triangle, terms, x, target_y, sign):
    """Solve for Q = (Y-Z)/sqrt(2) perpendicular to X, then complete the frame."""
    sy, ty = terms[0][1], terms[1][1]
    length = hypot(*x)
    a, b, c = (tuple(map(float, basis.delta[i])) for i in triangle)
    u, v = sub(a, c), sub(b, c)
    det = dot(u, cross(v, x))
    if not det:
        return None
    q_targets = [(value-ty)/(sqrt(2)*sy) for value in target_y]
    du, dv = (value-q_targets[2] for value in q_targets[:2])
    q = normalized([(du*m+dv*n)/det for m, n in zip(cross(v, x), cross(x, u))], length)
    w = normalized(cross(x, q), sign*length)
    if (max(abs(dot(i, j)) for i, j in ((x, q), (q, w), (w, x))) > length**2*1e-12
            or max(abs(hypot(*row)-length) for row in (q, w)) > length*1e-12):
        raise ValueError('Review similarity construction')
    offsets = [value-dot(q, d) for value, d in zip(q_targets, (a, b, c))]
    return q, w, (min(offsets)+max(offsets))/2


def witness(basis, faces, box, terms, last_z, anchors, scales, target_y, sign):
    """Try a common transform, varying only the two shared translations."""
    x = basis.row(anchors)
    frame = transverse_rows(basis, faces[16], terms, x, target_y, sign)
    if frame is None:
        return None
    q, w, origin = frame
    marked = {i for face in faces for i in face}
    base = {}
    for i in marked:
        d = tuple(map(float, basis.delta[i]))
        qi = origin+dot(q, d)
        wi = origin+sqrt(2)*last_z+dot(w, d)
        base[i] = (anchors[3]+dot(x, d), (wi+qi)/sqrt(2), (wi-qi)/sqrt(2))
    last = len(basis.delta)-1
    for dy, dz in product(range(-32, 33), range(-31, 32)):
        def position(i):
            px, py, pz = base[i]
            return f32(px), f32(py+dy*2**-16), f32(pz+dz*2**-17)

        if any(projected(position(i), terms, scales) != pair
               for i, pair in zip(faces[16], POINTS)):
            continue
        if position(last)[::2] != (anchors[3], last_z):
            continue
        if any(not all(box[j] <= value <= box[j+3] for j, value in enumerate(position(i)))
               for i in marked):
            continue
        # The first sixteen must each have all three signed X values
        # strictly on one side of the inclusive interval.
        xs = {i: projected(position(i), terms, scales)[0] for i in marked}
        if all(max(xs[i] for i in f) < 0 or min(xs[i] for i in f) > 127 for f in faces[:16]):
            # Keep all positions unchanged. Replace only the two signed
            # dimension-minus-one values with those of a normal 64 target.
            control = [value for i in marked for value in projected(position(i), terms, (63, 63))]
            if min(control) < 0 or max(control) > 124:
                raise ValueError('Review normal-size control')
            return min(control), max(control)
    return None


def selection_report(points, faces, box, terms, prediction, triples):
    if not triples:
        raise ValueError('Need unique X inputs')
    marked = {i for face in faces for i in face}
    if len(points)-1 not in marked:
        raise ValueError('Unmarked last vertex')
    basis = Basis(points, faces[16])
    (sx, sy, _), (tx, ty, _) = terms
    if not (16 < box[1]*sy < box[4]*sy < 32 and 32 < box[2]*sy < box[5]*sy < 64
            and -64 < (box[1]-box[5])*sy < (box[4]-box[2])*sy < -32 and 33 < ty < 64):
        raise ValueError('Review Y rounding bounds')
    anchors = {k: (*v, prediction[0]) for k, v in triples.items()}
    errors = {k: minimum_error(basis, marked, t, tuple(map(Fraction, (box[0], box[3]))))
              for k, t in anchors.items()}
    yield f'Conditional group marks {len(marked)} vertices. Last point in {sum(len(points)-1 in f for f in faces)} faces'
    affine = [k for k in sorted(errors) if errors[k] <= Fraction(1, 128)]
    yield f'Affine X scales at 1/128 per-axis error: {affine}'
    excluded = [v for k, v in errors.items() if k not in affine]
    if excluded:
        yield f'Smallest required error among excluded scales: {float(min(excluded)):.9f}'
    ys = y_inputs()
    residuals = {}
    for k in affine:
        t = anchors[k]
        rejected = prior_rejections(basis, faces[:16], t, 1/128, (sx, tx), k)
        final = signed_low(int(f32(f32(f32(t[3]*sx)+tx)*(2*k))))
        yield (f'X scale {k}, earlier child faces forced outside X: {rejected}/16, '
               f'last X {final % 2**32:08X}')
        norm = hypot(*basis.row(t))
        row_x = basis.plane(t)
        for j, y in ys.items():
            row_q = basis.plane(tuple(v/(sqrt(2)*sy) for v in y))
            residuals[k, j] = abs(norm-largest_stretch(row_x, row_q))
    for denominator in (4096, 2048, 512, 256, 128):
        tolerance = stretch_allowance(basis, sy, 1/denominator)
        allowed = sorted(pair for pair, gap in residuals.items()
                         if errors[pair[0]] <= Fraction(1, denominator) and gap <= tolerance+1e-8)
        yield (f'Uniform scale necessary test, error 1/{denominator}, bound {tolerance:.8f}, '
               f'{len(allowed)} pairs' + (f' {allowed}' if len(allowed) <= 3 else ''))
        if denominator == 4096:
            for k, j in allowed:
                trials = [witness(basis, faces, box, terms, prediction[1], anchors[k],
                                  (k, j), ys[j], sign) for sign in (-1, 1)]
                controls = [result for result in trials if result is not None]
                yield f'Finite search for ({k}, {j}) found examples in {len(controls)}/2 orientations'
                if controls:
                    yield f'Same vertices at 64 x 64, stored component ranges {controls}'
