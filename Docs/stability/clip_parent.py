"""Conditional parent span checks for the two December child fits."""
from math import hypot, sqrt

from .clip_projection import f32
from .clip_selection import (ROOT_MEMBER, cross, dot, root_geometry, sub,
                             verified_member)
from .ssm_counts import source


def rounded_cross(a, b):
    return tuple(f32(f32(a[i-2]*b[i-1])-f32(a[i-1]*b[i-2])) for i in range(3))


def unit(v):
    # 0050467C adds z^2 and y^2 first. The tangent has y = 0.
    x, y, z = (f32(a*a) for a in v)
    length = f32(sqrt(f32(f32(z+y)+x)))
    if not length:
        raise ValueError('Zero direction in parent basis')
    inv = f32(1/length)
    return tuple(f32(a*inv) for a in v)


def face_frame(a, b, c):
    """005045EF..005047F9 with the saved nearest, 24-bit precision."""
    e, f = (tuple(map(f32, sub(q, p))) for p, q in ((a, b), (b, c)))
    normal = unit(rounded_cross(e, f))
    x, _, z = normal
    tangent = unit((z, 0, -x)) if x or z else (0, 0, 1)
    return tangent, rounded_cross(normal, tangent), normal


def inverse_rows(frame):
    # Invert the rounded basis instead of treating its transpose as exact.
    a, b, c = frame
    det = dot(a, cross(b, c))
    if not 0.99999 < det < 1.00001:
        raise ValueError('Review parent basis orientation')
    rows = tuple(tuple(x/det for x in row)
                 for row in zip(cross(b, c), cross(c, a), cross(a, b)))
    if hypot(*(x for row in rows for x in row)) > 2:
        raise ValueError('Review parent inverse stretch')
    return rows


def spans(points, inverse, incoming, factor):
    """Recover columns P of the parent from incoming = (basis/factor) * P."""
    for column in zip(*(row[:3] for row in incoming[:3])):
        x, y, z = (factor*dot(r, column) for r in inverse)
        values = [x*a+y*b+z*c for a, b, c in points]
        yield max(values)-min(values)


def fit_spans(rows, faces, marks, box, fits, *, factor=16, error=1/128, envelope=None):
    """Each bound is per endpoint. Stop on the first incompatible axis.

    Also finish any comparison that could improve the best maximum error.
    """
    widths = [box[i+3]-box[i] for i in range(3)]
    counts = [[0, 0, 0] for _ in fits]
    best = [float('inf') for _ in fits]
    for row in rows:
        vertices = [(-y, z, x) for x, y, z in row]
        selected = [vertices[i] for i in marks]
        for face in faces:
            corners = [vertices[i] for i in face]
            inverse = inverse_rows(face_frame(*corners))
            if envelope is not None:
                envelope.visit(selected, corners, inverse)
            for k, incoming in enumerate(fits):
                worst = 0
                for axis, span in enumerate(spans(selected, inverse, incoming, factor)):
                    worst = max(worst, abs(span-widths[axis]))
                    if worst <= 2*error:
                        counts[k][axis] += 1
                    elif worst >= best[k]:
                        break
                else:
                    best[k] = min(best[k], worst)
    return list(zip(counts, best))


def parent_report(archive, manifest, box, fits, envelope):
    faces, rows = root_geometry(archive, manifest)
    _, _, original, _ = source(verified_member(archive, manifest, ROOT_MEMBER))
    # Exactly 592 faces in the parent visit. Only group 2 has size two.
    emitted = [f[:3] for f in original if f[3] != 2]
    marks = sorted({i for face in emitted for i in face})
    if len(emitted) != 592 or len(marks) != 337 or len(fits) != 2:
        raise ValueError('Review parent selection and fit count')
    diameter = max(hypot(*(max(v)-min(v) for v in zip(*row))) for row in rows)
    if diameter > 5.82865:
        raise ValueError('Review diameter for parent widths')
    results = fit_spans(rows, faces, marks, box, [m for _, m in fits], envelope=envelope)
    yield (f'Parent span check: {len(rows)*len(faces)} stored frame and face pairs, '
           f'{len(marks)} marks, factor 16, per-axis span tolerance 1/64')
    for (draw, _), (counts, best) in zip(fits, results):
        # Width changes by at most diameter * factor * inverse stretch
        # times the change in one incoming linear column.
        delta = max(0, best-1/64)/(diameter*16*2)
        yield (f'Conditional draw {draw}, surviving X, XY, XYZ counts {counts}, '
               f'smallest worst span error {best:.7f}, minimum column change {delta:.8f}')
    yield from envelope.report()
    yield 'Both tests require stored parent frames. Blends remain open.'
