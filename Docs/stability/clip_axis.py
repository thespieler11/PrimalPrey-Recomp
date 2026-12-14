"""Test December X words against binary32 source positions inside the prepass box."""
from math import isfinite
from struct import pack, unpack

if __package__:
    from .clip_grid import grid_fits
    from .clip_projection import CLAMP, f32, from_bits, x_spills
else:
    from clip_grid import grid_fits
    from clip_projection import CLAMP, f32, from_bits, x_spills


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
    tx = axis[3]
    # For a normalized result in (0,1), both final addends have magnitude
    # >= B when tx <= -B or tx >= B+1. The clamp is always admitted separately.
    for bits in range(15, 21):
        bound = 1 << (23-bits)
        if tx <= -bound or tx >= bound+1:
            break
    else:
        return None
    scales = {sign*s for sign in (1, -1) for s in grid_fits(0, sign < 0, bits)}
    return bits, len(scales), {s for s in scales if source_witness(axis, s) is not None}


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
    elif len(scales) <= 12:
        for scale in sorted(scales):
            lo, hi = dimension_interval(scale)
            yield f'Possible signed child +22C for rounded scale {scale} is {lo}..{hi} inclusive'
