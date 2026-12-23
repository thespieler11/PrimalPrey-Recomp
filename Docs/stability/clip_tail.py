"""December-only evidence about the last vertex. Empty x87 tags make this conditional."""
from struct import pack, unpack, unpack_from

from .clip_axis import coordinate, dimension_interval, ordered, source_witness, x_scales
from .clip_grid import grid_fits
from .clip_projection import CLAMP, f32, signed_low
from .clip_replay import POINTS


def residues(context):
    """Accept only matching legacy/extended 80-bit payloads at TOP zero.

    These are stale bytes. The MMX clears leave the tags empty. Require
    normal binary32-exact products before assigning any interpretation.
    """
    if len(context) != 716:
        return None
    cw, sw, tags = unpack_from('<III', context, 28)
    if ((cw, sw & 0x3800, tags) != (0x7f, 0, 0xffff)
            or unpack_from('<HHB', context, 204) != (cw, sw, 0)):
        return None
    values = []
    for j in (3, 4, 5, 6, 7):
        legacy = context[56+10*j:66+10*j]
        if legacy != context[236+16*j:246+16*j]:
            return None
        mantissa, sign_exp = unpack('<QH', legacy)
        if j >= 6:
            if (mantissa, sign_exp) != (0, 0xffff):
                return None
            continue
        exponent = (sign_exp & 0x7fff)-16383
        if (not -126 <= exponent <= 127 or mantissa < 1 << 63
                or mantissa % (1 << 40)):
            return None
        value = (mantissa >> 40) * 2.0**(exponent-23)
        values.append(-value if sign_exp >> 15 else value)
    return tuple(values)


def unique_source(low, high, factor, product):
    """Invert a positive rounded product over the entire recorded axis."""
    if not (0 < low < high < 1e6 and 0 < factor < 1 and product > 0):
        return None
    left, right = ordered(low), ordered(high)
    end = right

    def forward(key):
        return f32(coordinate(key)*factor)

    while left < right:
        mid = (left+right)//2
        if forward(mid) < product:
            left = mid+1
        else:
            right = mid
    if forward(left) != product or (left < end and forward(left+1) == product):
        return None
    return coordinate(left)


def predict(context, captured, box, terms):
    """Call only with the independently checked EVE receiver terms."""
    values = residues(context)
    if values is None:
        return None
    try:
        if (unpack('<II', captured(0x79e0d0, 8)) != (0x5bd800, 0x5bd8f0)
                or unpack('<I', captured(0x1af80c, 4))[0] != 0xec59348
                or unpack('<5I', captured(0x1af860, 20)) != (628, 372, 632, 0xeb75020, 372)):
            return None
    except ValueError:
        return None
    (sx, sy, _), (tx, ty, _) = terms
    px, nx, pz = values
    if f32(px+tx) != nx or not 0 < nx < CLAMP:
        return None
    x = unique_source(box[0], box[3], sx, px)
    z = unique_source(box[2], box[5], sy, -pz)
    if x is None or z is None:
        return None
    ys = tuple(f32(f32(f32(y*sy)+pz)+ty) for y in (box[1], box[4]))
    search = x_scales((box[0], box[3], sx, tx))
    if search is None or not search[2]:
        return None
    # Keep collisions. Uniqueness is a result for this incident, not a rule.
    mapping = {}
    for scale in sorted(search[2]):
        stored = signed_low(int(f32(nx*(2*scale))))
        mapping.setdefault(stored, []).append(scale)
    return x, z, ys, mapping


def corner_sources(box, terms, prediction):
    """Require a unique binary32 X for each corner, before low-word wrapping."""
    axis = box[0], box[3], terms[0][0], terms[1][0]
    triples = {}
    for scales in prediction[3].values():
        for scale in scales:
            # source_witness returns the first match via lower bound. Equal
            # products form one interval regardless of the sign of scale.
            first = source_witness(axis, scale)
            if first is None:
                return None
            for value in first:
                if value == axis[1]:
                    continue
                following = coordinate(ordered(value)+1)

                def product(x):
                    n = min(CLAMP, max(0, f32(f32(x*axis[2])+axis[3])))
                    return f32(n*(2*scale))

                if product(value) == product(following):
                    return None
            triples[scale] = first
    return triples


def y_bounds(ys):
    """Bound the last Y before narrowing, without enumerating source samples."""
    if not 0 < ys[0] <= ys[1] < CLAMP:
        return None
    scales = grid_fits(1, False, 18)
    low = int(f32(ys[0]*(2*min(scales))))
    highs = [int(f32(ys[1]*(2*s))) for s in scales]
    return low, max(highs), sum(value >= 2**31 for value in highs)


def report(prediction, triples):
    x, z, ys, mapping = prediction
    yield f'Conditional final source X {x}, Z {z}, unclamped projected Y range {ys}'
    bounds = y_bounds(ys)
    if bounds:
        yield (f'Point 371 conditional Y before narrowing: {bounds[0]}..{bounds[1]}, '
               f'{bounds[2]} positive scales reach signed overflow at the box maximum')
    overlap = sum(a in mapping for a, _ in POINTS)
    yield (f'Point 371 predicted X: {sum(map(len, mapping.values()))} scales, '
           f'{len(mapping)} distinct stored words, {overlap} face 608 X matches')
    if triples:
        positions = {v for triple in triples.values() for v in triple}
        span = min(max(x, *t)-min(x, *t) for t in triples.values())
        yield (f'Conditional face 608 source X: {len(positions)} distinct positions, '
               f'minimum four-point X span {span}')


def compare_tail(memory, prediction, triples=None):
    """Optional four bytes after the independent binding and corner checks."""
    if memory(0x115a134c, 16) != pack('<4I', 0xec59348, 372, 0xeb75020, 628):
        return 'No matching binding for point 371'
    seen = set()
    for corner, pair in enumerate(POINTS):
        raw = memory(0xeb75020+608*12+corner*4, 4)
        if raw is None:
            return 'Incomplete face 608 for point 371 comparison'
        index, = unpack('<i', raw)
        if index in seen or not 0 <= index < 372:
            return 'Invalid or repeated face 608 index, skipping point 371'
        seen.add(index)
        if memory(0xec59348+index*8, 8) != pack('<ii', *pair):
            return 'Unconfirmed face 608 copy, skipping point 371'
    raw = memory(0xec59348 + 8*371, 4)
    if raw is None:
        return 'Point 371 X unavailable'
    scales = prediction[3].get(unpack('<i', raw)[0], [])
    if not scales:
        return 'Point 371 X contradicts the joint last-vertex and common-scale model'
    if len(scales) != 1:
        return 'Point 371 X ambiguous across rounded scales'
    scale = scales[0]
    result = f'Conditional X scale {scale}, signed dimension interval {dimension_interval(scale)}'
    if triples:
        result += f', predicted source X in gather order {triples[scale]}'
    return result
