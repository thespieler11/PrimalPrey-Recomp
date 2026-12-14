"""Test December X words against binary32 source positions inside the prepass box."""
from math import isfinite
from struct import pack, unpack

if __package__:
    from .clip_grid import grid_fits
    from .clip_projection import CLAMP, f32, from_bits, x_spills
else:
    from clip_grid import grid_fits
    from clip_projection import CLAMP, f32, from_bits, x_spills


# Consecutive MOV EAX, target / MOV [cell], EAX pairs in the SSE setup.
SSE_METHODS = {
    0x79E044: 0x5BBEA0, 0x79E048: 0x5BC0A0, 0x79E050: 0x5BC1B0,
    0x79E060: 0x5BCAD0, 0x79E070: 0x5BD190, 0x79E080: 0x5BA6C0,
    0x79E084: 0x5BA890, 0x79E0B4: 0x5BB470, 0x79E0BC: 0x5BB650,
    0x79E0C4: 0x5BB840, 0x79E0E4: 0x5BDB10, 0x79E0E8: 0x5BDB80,
}


def dispatch_check(captured):
    """Return number of matching captured cells and any contradictions."""
    matches = 0
    conflicts = []
    for cell, expected in SSE_METHODS.items():
        try:
            target, = unpack('<I', captured(cell, 4))
        except ValueError:
            continue
        if target == expected:
            matches += 1
        else:
            conflicts.append(cell)
    return matches, conflicts


def ordered(value):
    """Consecutive integer keys from negative floats through both zeros to positive."""
    bits, = unpack('<I', pack('<f', value))
    return bits ^ (0xffffffff if bits >> 31 else 0x80000000)


def coordinate(key):
    return from_bits(key ^ (0x80000000 if key >> 31 else 0xffffffff))


def source_witness(axis, signed_scale):
    """Find any source X for each ordered spill, allowing different vertices.

    Search the complete finite binary32 interval. Comparing magnitudes makes
    the function nondecreasing for either sign. Never sample a continuous
    approximation to the box or assume a particular pre-clamp value.
    """
    a, b, span, tx = axis
    if (not all(isfinite(x) and f32(x) == x for x in axis) or a >= b or span <= 0
            or not 0 < abs(signed_scale) <= 2**31 or f32(signed_scale) != signed_scale):
        raise ValueError('Invalid X transform or rounded scale')

    def product(key):
        value = f32(f32(coordinate(key)*span) + tx)
        return f32(min(CLAMP, max(0, value)) * (2*abs(signed_scale)))

    found = []
    for target, _ in x_spills(signed_scale < 0):
        lo, hi = ordered(a), ordered(b)
        while lo < hi:
            mid = (lo+hi)//2
            if product(mid) < abs(target):
                lo = mid+1
            else:
                hi = mid
        if product(lo) != abs(target):
            return None
        found.append(coordinate(lo))
    return tuple(found)


def x_scales(axis):
    """Return grid width, initial count and all surviving signed rounded scales.

    No exhaustive grid search for a fine translation. A particular captured
    dimension is still testable directly by source_witness in that case.
    """
    bits = grid_width(axis[3])
    if bits is None:
        return None
    scales = grid_scales(bits)
    return bits, len(scales), {s for s in scales if source_witness(axis, s) is not None}


def grid_width(tx):
    # For a normalized result in (0,1), both final addends have magnitude
    # >= B when tx <= -B or tx >= B+1. The clamp is always admitted separately.
    for bits in range(15, 21):
        bound = 1 << (23-bits)
        if tx <= -bound or tx >= bound+1:
            return bits
    return None


def grid_scales(bits):
    return {sign*s for sign in (1, -1) for s in grid_fits(0, sign < 0, bits)}


def dimension_interval(scale):
    """Raw signed X dimensions that round to scale after subtracting one."""
    if not 2**30 < abs(scale) <= 2**31 or f32(scale) != scale:
        raise ValueError('Expected a rounded December X scale')
    # Half the binary32 spacing in this range is 64. At the signed
    # endpoints the input can exceed 2^31 in magnitude by at most one.
    center = scale+1
    raw = [v for v in range(max(-2**31, center-64), min(2**31, center+65))
           if f32(v-1) == scale]
    return raw[0], raw[-1]


def axis_report(axis):
    """No claim about unseen source vertices or actual object dimensions."""
    search = x_scales(axis)
    if search is None:
        yield 'X grid finer than search range, no all-dimensions conclusion'
        return
    bits, initial, scales = search
    yield (f'24-bit X grid 2^-{bits}, {initial} rounded scales before source test, '
           f'{len(scales)} after binary32 box test')
    if not scales:
        yield 'No common X dimension under the 24-bit source and box assumptions'
    else:
        yield from scale_ranges(scales)


def scale_ranges(scales):
    if len(scales) <= 12:
        for scale in sorted(scales):
            lo, hi = dimension_interval(scale)
            yield f'Possible signed child +22C for rounded scale {scale} is {lo}..{hi} inclusive'


def separates_previous(a, b):
    """A necessary spacing test for the published 25, 26 and corner three.

    Under pure X rotation the products x*S have one common sign here.
    To span more than 0.5 with a source ratio <= 32, the smaller
    magnitude must exceed 0.5/31 (up to the product rounding). Then
    distinct products are too far apart to truncate to both 25 and 26.
    Neither the origin nor Tx is needed. See PROJECTION_STACK.md.
    """
    return (a < b and a*b > 0 and max(abs(a), abs(b)) <= 32*min(abs(a), abs(b))
            and all(isfinite(v) and 2**-126 <= abs(v) <= from_bits(0x7f7fffff) and f32(v) == v
                    for v in (a, b)))


def box_translations(a, b):
    """Outer bound using only the two active X endpoints.

    Assume O has the endpoints' sign and is within a factor of two of
    each. Their differences from O are exact (Sterbenz). We need not
    assume O lies inside the box or trust a former builder local.
    """
    from fractions import Fraction

    if not (a < b and a*b > 0 and max(abs(a), abs(b)) <= 2*min(abs(a), abs(b))):
        return None
    # Restrict this fallback to normal arithmetic with ample exponent margin.
    if not (2**-100 <= b-a and max(abs(a), abs(b)) <= 2**100):
        return None
    span = f32(1 / f32(b-a))
    # The unrounded sum of -O*S and (O-a)*S is -a*S. The sum of
    # magnitudes is at most 3*abs(a*S). Two product roundings then
    # the addition give relative error <= 3u + (1+3u)*u.
    exact = -Fraction(a)*Fraction(span)
    u = Fraction(1, 2**24)
    radius = abs(exact)*(4*u+3*u*u)
    lo, hi = ordered(float(exact-radius)), ordered(float(exact+radius))
    # The nearest binary32 endpoints may lie just outside. Retain only
    # values passing the rational bound, with one guard key on each end.
    candidates = tuple(coordinate(k) for k in range(lo-1, hi+2)
                       if abs(Fraction(coordinate(k))-exact) <= radius)
    return span, candidates


def box_report(a, b, prior=None, *, receiver=None):
    """Conditional tests without any old view, origin, extrema or reciprocal."""
    bounds = box_translations(a, b)
    if bounds is None:
        yield 'No active-box X bound for these endpoints'
        return
    span, translations = bounds
    yield ('Active-box alternative assumes origin X has the same sign as both endpoints '
           'and is within a factor of two of each')
    yield (f'Active-box X allows at most {len(translations)} translations '
           f'from {min(translations):.9g} to {max(translations):.9g}')
    if receiver:
        try:
            product = f32(receiver[2]*span)
            possible = tuple(tx for tx in translations if f32(product+tx) == receiver[3])
        except OverflowError:
            possible = ()
        if not possible:
            yield 'Receiver X conflicts with active-box assumptions, withholding fallback'
            return
        yield f'If receiver residue is current, {len(possible)} active-box translations remain'
        if len(possible) == 1:
            yield f'Under both assumptions Tx={possible[0]:.9g}'
            yield from axis_report((a, b, span, possible[0]))
            if prior and not -1/128 < possible[0] < 1/128 + 2**-24:
                yield f'Under both assumptions {prior} and 608 cannot share a 24-bit X scale'
            return
        translations = possible
    premise = 'both assumptions' if receiver else 'that origin assumption'
    if prior and all(not -1/128 < tx < 1/128 + 2**-24 for tx in translations):
        yield f'Under {premise}, {prior} and 608 cannot share a 24-bit X scale'
    # With several possible translations, use only coarse grids to keep the
    # source search bounded. Test each translation at its own binade break.
    widths = {tx: grid_width(tx) for tx in translations}
    if any(bits is None or bits > 18 for bits in widths.values()):
        yield 'Active-box grid too fine for this fallback, no all-dimensions conclusion'
        return
    allowed = set()
    for bits in set(widths.values()):
        for scale in grid_scales(bits):
            if any(source_witness((a, b, span, tx), scale) is not None
                   for tx, width in widths.items() if width == bits):
                allowed.add(scale)
    yield f'Active-box X retains {len(allowed)} rounded scales under {premise}'
    if not allowed:
        yield f'No common X dimension under {premise} and the 24-bit active-box model'
    else:
        yield from scale_ranges(allowed)
