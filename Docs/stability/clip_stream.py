"""Check the December submission scratch and replay fitted matrix examples."""
from math import hypot, isfinite, sqrt
from struct import pack, unpack

from .clip_attachment import initial_scale
from .clip_axis import coordinate, ordered
from .clip_projection import f32
from .clip_replay import POINTS
from .clip_selection import (Basis, cross, dot, minimum_error, normalized, projected,
                             sensitivity, transverse_rows, y_inputs)


# The first argument is the pushed matrix. The second is addressed by EDX.
PRODUCTS = ((0x7AEAC0, 0x7AEA80, 0x7AE980), (0x7AE980, 0x7AEA40, 0x7AE940),
            (0x7AEA00, 0x7AE9C0, 0x7AE900), (0x7AE940, 0x7AE900, 0x7AE8C0),
            (0x7AEA80, 0x7AEA00, 0x7AE880))
METHODS = {0x79E04C: 0x5BC130, 0x79E050: 0x5BC1B0, 0x79E054: 0x5BC200,
           0x79E060: 0x5BCAD0, 0x79E068: 0x5BCDD0, 0x79E0B0: 0x5BB400,
           0x79E0B4: 0x5BB470, 0x79E0BC: 0x5BB650, 0x79E0C4: 0x5BB840}


def compose(local, incoming):
    """005BCAD0. Add translation after the three rounded terms."""
    def cell(i, j):
        a, b, c = (f32(local[i][k]*incoming[k][j]) for k in range(3))
        value = f32(f32(a+b)+c)
        return f32(value+incoming[3][j]) if i == 3 else value

    return tuple(tuple(cell(i, j) for j in range(4)) for i in range(4))


def transform(point, matrix):
    """005BB840. Unlike matrix composition, pair Z with translation first."""
    def component(j):
        a, b, c = (f32(point[k]*matrix[k][j]) for k in range(3))
        return f32(f32(a+b)+f32(c+matrix[3][j]))

    return tuple(component(j) for j in range(3))


def scratch(captured):
    """Require complete cells and bitwise agreement including signed zeros."""
    def matrix(address):
        values = unpack('<16f', captured(address, 64))
        if not all(map(isfinite, values)) or values[3::4] != (0, 0, 0, 1):
            raise ValueError('Missing finite affine scratch')
        return tuple(values[i:i+4] for i in range(0, 16, 4))

    for cell, expected in METHODS.items():
        if captured(cell, 4) != pack('<I', expected):
            raise ValueError('Unconfirmed stream method')
    for a, b, dest in PRODUCTS:
        computed = compose(matrix(a), matrix(b))
        if pack('<16f', *(v for row in computed for v in row)) != captured(dest, 64):
            raise ValueError(f'Stream scratch mismatch at {dest:08X}')
    scale = matrix(0x7AEA40)
    if any(scale[i][j] != (16 if i == j and i < 3 else int(i == j))
           for i in range(4) for j in range(4)):
        raise ValueError('Different local scale')
    return matrix(0x7AE8C0)


def fit_incoming(local, rows, translation, *, scale=None):
    """Solve local * incoming = target, optionally enforcing a signed orientation."""
    a, b, c = (row[:3] for row in local[:3])
    det = dot(a, cross(b, c))
    if not det:
        raise ValueError('Singular local matrix')
    inverse = tuple(zip(cross(b, c), cross(c, a), cross(a, b)))

    columns = [tuple(dot(row, q)/det for q in inverse) for row in rows]
    if scale is not None:
        # Fit on the rotation/reflection manifold before binary32 storage.
        # Retain the X direction and the handedness of the unconstrained fit.
        x, y, z = columns
        volume = dot(cross(x, y), z)
        if not isfinite(scale) or scale <= 0 or not isfinite(volume) or volume == 0:
            raise ValueError('Invalid scale or singular target')
        sign = 1 if volume > 0 else -1
        x = normalized(x, 1)
        z = normalized(cross(x, y), sign)
        y = normalized(cross(z, x), sign)
        columns = [tuple(scale*t for t in col) for col in (x, y, z)]

    def column(values, shift):
        v = tuple(map(f32, values))
        return (*v, f32(shift-dot(local[3][:3], v)))

    cols = [column(r, t) for r, t in zip(columns, translation)]
    return tuple((*values, float(i == 3)) for i, values in enumerate(zip(*cols)))


def incoming_bounds(local, basis, marked, bounds, triples, last_x, error):
    """Lower bound on the incoming X column if the recorded local matrix applies.

    The error budget here includes composition, point evaluation and storage.
    The largest absolute row sum of L*L^T bounds its largest eigenvalue.
    """
    g = [r[:3] for r in local[:3]]
    upper = sqrt(max(sum(abs(dot(a, b)) for b in g) for a in g))
    if not upper:
        raise ValueError('Zero local linear map')
    margin = sensitivity(basis.row, 4)*error
    for scale, triple in sorted(triples.items()):
        anchors = (*triple, last_x)
        if minimum_error(basis, marked, anchors, bounds) <= error:
            yield scale, max(0, hypot(*basis.row(anchors))-margin)/upper


def example(points, faces, box, terms, prediction, triple, local, sign, *, draw=None):
    """Fit one shared transform. A draw restricts the incoming scale before rounding."""
    # 004F2C99 and 0051DE40 permute and negate before vertex merging.
    source = [(-y, z, x) for x, y, z in points]
    triangle = faces[16]
    basis = Basis(source, triangle)
    target = (*triple, prediction[0])
    scales = (1599101824, 1280791424)
    y_values = y_inputs()[scales[1]]
    # Fitted offsets, not dump observations. Vary coefficients and translation
    # of a single matrix, never the individual input points.
    dx, tilt, y_steps = {1: (-0.002, 0, 0), -1: (0, 0.00005, -2)}[sign]
    a, b, c = basis.row(target)
    x = (a+dx, b, c)
    scale = None if draw is None else initial_scale(draw)
    if scale is not None:
        x = normalized(x, 16*scale)
    q, w, _ = transverse_rows(basis, triangle, terms, x, y_values, sign)
    y0 = tuple((wi+qi)/sqrt(2) for wi, qi in zip(w, q))
    z0 = tuple((wi-qi)/sqrt(2) for wi, qi in zip(w, q))
    y = normalized([yi+tilt*zi for yi, zi in zip(y0, z0)], hypot(*x))
    z = normalized([zi-tilt*yi for yi, zi in zip(y0, z0)], hypot(*x))
    tx = f32(target[-1]-dot(source[-1], x))
    tz = f32(prediction[1]-dot(source[-1], z))
    first = source[triangle[0]]
    sy, ty = terms[0][1], terms[1][1]
    provisional = tuple(tuple(map(f32, r)) for r in zip(x, y, z)) + ((tx, 0, tz),)
    pz = transform(first, provisional)[2]
    required = (y_values[0]-ty+f32(pz*sy))/sy
    shift_y = coordinate(ordered(required-dot(first, y))+y_steps)
    incoming = fit_incoming(local, (x, y, z), (tx, shift_y, tz), scale=scale)
    if sign*dot(incoming[0][:3], cross(incoming[1][:3], incoming[2][:3])) <= 0:
        raise ValueError('Unexpected incoming orientation')
    matrix = compose(local, incoming)
    positions = [transform(p, matrix) for p in source]
    marked = {i for face in faces for i in face}
    if (positions[-1][::2] != prediction[:2]
            or tuple(positions[i][0] for i in triangle) != tuple(triple)
            or any(not box[j] <= positions[i][j] <= box[j+3] for i in marked for j in range(3))):
        raise ValueError('Fitted transform failed the source checks')
    pairs = [projected(p, terms, scales) for p in positions]
    if (tuple(pairs[i] for i in triangle) != POINTS
            or pairs[-1][0] != 0x7E5A6880
            or any(max(pairs[i][0] for i in f) >= 0 and min(pairs[i][0] for i in f) <= 127
                   for f in faces[:16])):
        raise ValueError('Fitted transform failed the gather checks')
    normal = [n for i in marked for n in projected(positions[i], terms, (63, 63))]
    if not 0 <= min(normal) <= max(normal) <= 124:
        raise ValueError('Normal-size replay failed')
    gaps = [min(min(positions[i][j]-box[j], box[j+3]-positions[i][j])
                for i in marked) for j in range(3)]
    return min(normal), max(normal), incoming, min(gaps)


def direct_copy_bounds(local, basis, marked, bounds, triples, last_x, error, diameter):
    """Test if the parent matrix could have been forwarded unchanged.

    Requires both recorded extrema outside all child intervals. The lower
    eigenvalue bound on L L^T bounds the inverse stretch of the local map.
    """
    rows = [row[:3] for row in local[:3]]
    gram = [[dot(a, b) for b in rows] for a in rows]
    eigen_min = min(2*r[j]-sum(map(abs, r)) for j, r in enumerate(gram))
    if eigen_min <= 0 or diameter <= 0:
        return
    margin = sensitivity(basis.row, 4)*error
    for k, t in sorted(triples.items()):
        anchors = (*t, last_x)
        spans = [basis.interval(i, anchors, error) for i in marked]
        if not all(bounds[0] < lo <= hi < bounds[1] for lo, hi in spans):
            continue
        root_min = (bounds[1]-bounds[0]-2*error)/diameter
        incoming_max = (hypot(*basis.row(anchors))+margin)/sqrt(eigen_min)
        yield k, root_min, incoming_max


def top_level_control(local, points, marks, box):
    """Test an earlier top-level submission with the same uncached local transform."""
    identity = tuple(tuple(float(i == j) for j in range(4)) for i in range(4))
    matrix = compose(local, identity)
    for i in marks:
        x, y, z = points[i]
        position = transform((-y, z, x), matrix)
        if not all(map(isfinite, position)):
            raise ValueError('Nonfinite top-level control')
        yield all(box[j] <= position[j] <= box[j+3] for j in range(3))


def stream_report(captured, points, faces, box, terms, prediction, triples, diameter, *, fits=None):
    local = scratch(captured)
    yield 'Stream scratch: 9 method cells and 5 complete matrix products match, local scale 16'
    basis = Basis(points, faces[16])
    marks = {i for f in faces for i in f}
    inside = sum(top_level_control(local, points, marks, box))
    yield (f'Top-level identity control with same local scratch: {inside}/{len(marks)} '
           'marked child positions inside saved box')
    for k, lower in incoming_bounds(local, basis, marks, (box[0], box[3]), triples, prediction[0], 1/128):
        yield f'Conditional incoming X column lower bound at 1/128 for scale {k}: {lower:.8f}'
    yield f'Largest root frame box diagonal across 171 frames: {diameter:.9f}'
    for k, low, high in direct_copy_bounds(local, basis, marks, (box[0], box[3]), triples,
                                            prediction[0], 1/128, diameter):
        yield f'Conditional scale {k}, root X norm >= {low:.6f}, child incoming X norm <= {high:.6f} (rounded)'
        if low > 0 and high > 0:
            yield (f'Length-preserving attachment at {k} with unit numerator, '
                   f'absolute ratio <= {high/low:.8f}, abs(parent +B8) >= {low/high:.6f} (rounded)')
    for sign, draw in ((1, 30583), (-1, 30576)):
        for candidate in (None, draw):
            low, high, incoming, gap = example(points, faces, box, terms, prediction,
                                               triples[1599101824], local, sign, draw=candidate)
            if fits is not None and candidate is not None:
                if gap <= 1/128:
                    raise ValueError('A child position could set a box extremum')
                fits.append((candidate, incoming))
            label = ('Fitted' if candidate is None else
                     f'Synthetic draw {candidate}, scale {initial_scale(candidate):.8f},')
            yield (f'{label} SSE orientation {sign:+}, incoming first-row norm '
                   f'{hypot(*incoming[0][:3]):.8f}, 6/6 components, 16/16 earlier X rejects, '
                   f'last X 7E5A6880, control {low}..{high}, minimum box gap {gap:.6f}')
