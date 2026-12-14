"""Conditional parent span checks for the two December child fits."""
from bisect import bisect_left
from math import hypot, isfinite, pi, sin, sqrt
from struct import unpack

from .clip_attachment import initial_scale
from .clip_axis import box_translations
from .clip_projection import f32
from .clip_replay import POINTS
from .clip_selection import (ROOT_MEMBER, cross, dot, projected, root_geometry, sub,
                             verified_member)
from .clip_stream import compose, transform
from .ssm_counts import prepare, source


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


def fit_spans(rows, faces, marks, box, fits, *, factor=16, error=1/128, envelope=None, ids=None):
    """Each bound is per endpoint. Stop on the first incompatible axis.

    Also finish any comparison that could improve the best maximum error.
    """
    widths = [box[i+3]-box[i] for i in range(3)]
    counts = [[0, 0, 0] for _ in fits]
    best = [float('inf') for _ in fits]
    for index, row in enumerate(rows):
        vertices = [(-y, z, x) for x, y, z in row]
        selected = [vertices[i] for i in marks]
        for ordinal, face in enumerate(faces):
            corners = [vertices[i] for i in face]
            inverse = inverse_rows(face_frame(*corners))
            if envelope is not None:
                envelope.visit(selected, corners, inverse, (ids[index], ordinal))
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


def transitions(tracks, frames):
    """Nonlooping neighbors first, plus possible last-to-first edges."""
    adjacent, wraps = [], []
    for order, times in tracks:
        if (len(times) != len(order) or not order or any(i < 0 or i >= frames for i in order)
                or not all(isfinite(t) and t > 0 for t in times)):
            raise ValueError('Review animation IDs and durations')
        adjacent.extend(zip(order, order[1:]))
        if order[-1] != order[0]:
            wraps.append((order[-1], order[0]))
    return adjacent, wraps


def blend(first, second, fraction):
    """One common fraction. Round subtraction, multiplication and addition."""
    fraction = f32(fraction)
    if not 0 < fraction < 1 or len(first) != len(second):
        raise ValueError('Expected aligned frames and an interior binary32 fraction')
    return [tuple(f32(a+f32(fraction*f32(b-a))) for a, b in zip(p, q))
            for p, q in zip(first, second)]


WITNESS_FRACTION = 1463/2048


def scaled_quarter_wave(captured, scale):
    table = unpack('<16385f', captured(0x79E110, 16385*4))
    if (not all(isfinite(v) and abs(v-sin(i*pi/32768)) < 5e-8 for i, v in enumerate(table))
            or any(a > b for a, b in zip(table, table[1:]))):
        raise ValueError('Review captured quarter-wave table')
    return [f32(scale*v) for v in table]


def rotation_gap(parent, magnitudes):
    """A single rotation about each distinct axis leaves one pure sine."""
    def gap(v):
        i = bisect_left(magnitudes, v)
        return min(abs(v-m) for m in magnitudes[max(i-1, 0):i+1])
    return min(gap(abs(parent[i][j])) for i in range(3) for j in range(3) if i != j)


def attachment_matrices(face, incoming, first, second):
    """Invert the linear composition, then choose a single shared parent origin."""
    a, b, c = face
    edge, = blend([c], [b], first)
    origin, = blend([edge], [a], second)
    basis = face_frame(a, b, c)
    inverse = inverse_rows(basis)
    child = tuple(tuple(x/16 for x in r)+(0.,) for r in basis)+((*origin, 1.),)
    columns = zip(*(row[:3] for row in incoming[:3]))
    linear = [tuple(f32(16*dot(r, col)) for r in inverse) for col in columns]
    rows = tuple((*r, 0.) for r in zip(*linear))
    offset = compose(child, rows+((0., 0., 0., 1.),))[3]
    translation = tuple(f32(a-b) for a, b in zip(incoming[3][:3], offset))
    return rows+((*translation, 1.),), child


def x_matches(positions, sx, tx):
    expected = tuple(x for x, _ in POINTS)+(0x7E5A6880,)
    trial = ((sx, 0, 0), (tx, 0, 0))
    return tuple(projected(p, trial, (1599101824, 0))[0] for p in positions) == expected


def x_control(endpoints, positions, terms):
    """Hold child positions and scale fixed while rebuilding the X projection."""
    sx, translations = box_translations(*endpoints)
    if not x_matches(positions, terms[0][0], terms[1][0]):
        raise ValueError('Saved terms failed the X control')
    return (sx, terms[1][0] in translations,
            sum(x_matches(positions, sx, t) for t in translations), len(translations))


def reconstruct(row, faces, marks, incoming, envelope):
    points = [(-y, z, x) for x, y, z in row]
    parent, child = attachment_matrices([points[i] for i in faces[20]], incoming,
                                        0.17116288840770721, 0.12362604588270187)
    composed = compose(child, parent)
    matrix = compose(envelope.local, composed)
    positions = [transform(p, matrix) for p in envelope.anchors]
    world = [transform(p, parent) for p in points]
    axes = list(zip(*(world[i] for i in marks)))
    extrema = tuple(map(min, axes))+tuple(map(max, axes))
    return composed, positions, world, extrema, parent


def witness(frames, faces, marks, emitted, incoming, box, terms, previous, envelope, captured):
    """One fixed synthetic fit. The older polygon is held out of the solve."""
    row = blend(*frames, WITNESS_FRACTION)
    composed, positions, world, extrema, parent = reconstruct(row, faces, marks, incoming, envelope)
    if composed != incoming:
        raise ValueError('Parent did not reproduce the fitted child matrix')
    error = max(map(abs, sub(extrema, box)))
    if error > 1/128:
        raise ValueError('Parent missed an endpoint')
    # Hold the recorded terms fixed for the older polygon only.
    projected_root = {i: projected(world[i], terms, (63, 63)) for i in marks}
    if any(not 0 <= q <= 124 for pair in projected_root.values() for q in pair):
        raise ValueError('Review ordinary parent projection')
    last = tuple(projected_root[i] for i in emitted[-1])
    hits = sum(tuple(projected_root[i] for i in f) == previous for f in emitted)
    yield (f'Synthetic 26 to 27 at {WITNESS_FRACTION}, face 20, incoming matrix reproduced, '
           f'maximum endpoint error {error:.9f}')
    yield (f'Parent ordinal 591 at 64x64 {last}, matches older polygon {last == previous}, '
           f'matching parent faces {hits}/{len(emitted)}')
    for label, values in [('Saved', box), ('Fitted', extrema)]:
        sx, compatible, count, total = x_control((values[0], values[3]), positions, terms)
        yield (f'{label} box X multiplier {sx:.11g}, includes captured translation {compatible}, '
               f'ordinal 608 plus last X matched {count}/{total}')

    scaled = scaled_quarter_wave(captured, 16*initial_scale(30583))
    yield f'Single Euler rotation minimum sine gap {rotation_gap(parent, scaled):.10g}'
    close = exact = matching = joint = grid = 0
    for j in range(2670, 3183):
        row = blend(*frames, j/4096)
        composed, positions, _, extrema, parent = reconstruct(row, faces, marks, incoming, envelope)
        gap = rotation_gap(parent, scaled)
        grid += gap == 0
        close += max(map(abs, sub(extrema, box))) <= 1/128
        exact += composed == incoming
        sx, translations = box_translations(extrema[0], extrema[3])
        matches = [t for t in translations if x_matches(positions, sx, t)]
        if matches:
            matching += 1
            joint += extrema == box
            yield (f'Four X control at {j}/4096: maximum box error '
                   f'{max(map(abs, sub(extrema, box))):.9f}, saved multiplier '
                   f'{sx == terms[0][0]}, saved translation {terms[1][0] in matches}, '
                   f'minimum sine gap {gap:.10g}')
    yield (f'Fixed weights, j/4096 for j=2670..3182: near boxes {close}, exact incoming '
           f'matrices {exact}, four X matches {matching}, also exact box {joint}, '
           f'independent single Euler sine matches {grid}')


def parent_report(archive, manifest, box, fits, envelope, terms, previous, fraction, captured):
    faces, rows = root_geometry(archive, manifest)
    data = verified_member(archive, manifest, ROOT_MEMBER)
    _, _, original, cursor = source(data)
    # Exactly 592 faces in the parent visit. Only group 2 has size two.
    tracks, masks = [], set()
    _, _, groups = prepare(data, original, cursor, tracks=tracks, hidden_masks=masks)
    emitted = groups[0]+groups[1]+groups[3]
    marks = sorted({i for face in emitted for i in face})
    if len(emitted) != 592 or len(marks) != 337 or len(fits) != 2:
        raise ValueError('Review parent selection and fit count')
    label = 'stored frame'
    ids = list(range(len(rows)))
    if fraction is not None:
        adjacent, wraps = transitions(tracks, len(rows))
        if ((len(tracks), len(adjacent), len(wraps), len(set(adjacent+wraps))) != (8, 164, 7, 171)
                or masks != {frozenset()}):
            raise ValueError('Review conditional parent transitions')
        ids = adjacent+wraps
        witness_frames = (rows[26], rows[27])
        rows = [blend(rows[i], rows[j], fraction) for i, j in ids]
        label = 'sampled blend'
        yield (f'Conditional animation sample at {f32(fraction)}: {len(tracks)} tracks, '
               f'{len(adjacent)} adjacent and {len(wraps)} possible loop transitions')
    diameter = max(hypot(*(max(v)-min(v) for v in zip(*row))) for row in rows)
    if diameter > 5.82865:
        raise ValueError('Review diameter for parent widths')
    results = fit_spans(rows, faces, marks, box, [m for _, m in fits], envelope=envelope, ids=ids)
    yield (f'Parent span check: {len(rows)*len(faces)} {label} and face pairs, '
           f'{len(marks)} marks, factor 16, per-axis span tolerance 1/64')
    for (draw, _), (counts, best) in zip(fits, results):
        # Width changes by at most diameter * factor * inverse stretch
        # times the change in one incoming linear column.
        delta = max(0, best-1/64)/(diameter*16*2)
        yield (f'Conditional draw {draw}, surviving X, XY, XYZ counts {counts}, '
               f'smallest worst span error {best:.7f}, minimum column change {delta:.8f}')
    yield from envelope.report(label)
    if fraction is not None and f32(fraction) == WITNESS_FRACTION:
        if (26, 27) not in adjacent or fits[0][0] != 30583:
            raise ValueError('Review synthetic transition or draw')
        yield from witness(witness_frames, faces, marks, emitted, fits[0][1],
                           box, terms, previous, envelope, captured)
    yield 'Other blend fractions remain open. No runtime frame or attachment confirmed.'
