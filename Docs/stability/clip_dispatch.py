"""December only. Validate the second x86 exception image on the saved thread stack."""
import math
from struct import error, iter_unpack, unpack, unpack_from

from .clip_axis import box_translations, coordinate, dispatch_check, ordered, SSE_METHODS, x_scales
from .clip_grid import grid_fits
from .clip_projection import CLAMP, f32, from_bits
from .clip_receiver import receiver_sample


def dispatch_copy(dump, threads, tid, stream, captured):
    """Require both pointer pairs, exception fields and all 16 segment/GPR/control words."""
    if threads is None or len(stream) != 716:
        return None
    record, context = 0x1AEC5C, 0x1AECAC
    try:
        count, = unpack_from('<I', dump, threads)
        if count > (len(dump)-threads-4)//48:
            return None
        entries = [threads+4+i*48 for i in range(count)
                   if unpack_from('<I', dump, threads+4+i*48)[0] == tid]
        if len(entries) != 1:
            return None
        start, length, rva = unpack_from('<QII', dump, entries[0]+24)
        esp, = unpack_from('<I', stream, 196)
        if rva+length > len(dump) or not start <= record-16 < context+716 <= esp < start+length:
            return None
        offset = rva + record-16-start
        evidence = captured(record-16, 16+80+716)
        if (dump[offset:offset+len(evidence)] != evidence
                or unpack_from('<4I', evidence) != (record, context)*2
                or unpack_from('<7I', evidence, 16) != (0xC0000005, 0, 0, 0x528DCA, 2, 0, 608)):
            return None
        copy = evidence[96:]
        if (unpack_from('<I', copy)[0] != 0x1007F or copy[:4] != stream[:4]
                or copy[140:204] != stream[140:204]
                or unpack_from('<I', copy, 168)[0] != 608
                or unpack_from('<I', copy, 184)[0] != 0x528DCA):
            return None
        return copy
    except (ValueError, error):
        return None


def coefficient(source, result, shift):
    """Unique positive binary32 coefficient for R(R(source*k)+shift) = result.

    Search both sides of a possible plateau. The pinned receiver has
    positive source coordinates and ordinary products with |k| < 1.
    """
    if not (0 < source < 1e6 and math.isfinite(result) and math.isfinite(shift)):
        return None

    def value(bits):
        return f32(f32(source*from_bits(bits))+shift)

    lo, hi = 0, 0x3F800000
    while lo < hi:
        mid = (lo+hi)//2
        if value(mid) < result:
            lo = mid+1
        else:
            hi = mid
    if not 0 < lo < 0x3F800000 or value(lo) != result or value(lo+1) == result:
        return None
    return from_bits(lo)


def receiver_terms(copy, captured, box):
    """Validate surviving XMM1..6 independently. XMM0 is inconsistent on EVE."""
    if len(copy) != 716 or box is None:
        return None
    if (unpack_from('<H', copy, 28)[0] != 0x7F or unpack_from('<H', copy, 204)[0] != 0x7F
            or unpack_from('<I', copy, 228)[0] != 0x9FBB):
        return None
    if dispatch_check(captured) != (len(SSE_METHODS), []) or not receiver_sample(0x1AF850, captured):
        return None
    try:
        src = unpack('<3f', captured(0x7AE5C0, 12))
        out = unpack('<3f', captured(0x7AE580, 12))
        regs = [unpack_from('<4f', copy, 364+i*16) for i in range(1, 7)]
        y, zt, t = regs[:3]
        if (not all(math.isfinite(v) for row in regs for v in row)
                or regs[3:] != [(v,)*4 for v in src] or (y[0], y[3], zt[3], t[3]) != (0, 0, 1, 1)
                or zt[0] != t[0]):
            return None
        # 005BB840 multiplies rows by broadcast inputs. With pure X
        # rotation, XMM1+XMM2 gives output Y and Z without XMM0.
        sy = coefficient(src[1], y[1], 0)
        sz = coefficient(src[1], y[2], 0)
        if (sy is None or sz is None or coefficient(src[2], -zt[1], -t[1]) != sy
                or coefficient(src[2], zt[2], t[2]) != sz):
            return None
        a, b = box[0], box[3]
        bounds = box_translations(a, b)
        if bounds is None or t[0] not in bounds[1]:
            return None
        sx = bounds[0]
        predicted = (f32(f32(src[0]*sx)+t[0]), f32(y[1]+zt[1]), f32(y[2]+zt[2]))
        if predicted != out:
            return None
        return (sx, sy, sz), t[:3]
    except (ValueError, OverflowError, error):
        return None


def y_witness(box, sy, ty, target):
    """Find a box witness, without claiming a model contained this point.

    Try three concrete Z values. For each the clamped Y projection is
    monotone. Failure is inconclusive because Z is not exhaustive.
    """
    for z in (box[2], box[5], f32((box[2]+box[5])/2)):
        product = f32(z*sy)

        def value(key):
            q = f32(f32(f32(coordinate(key)*sy)-product)+ty)
            return min(CLAMP, max(0, q))

        # Prefer the analytic inverse over the lower edge of a rounding
        # plateau. Accept it only if the rounded forward transform agrees.
        inverse = (target-ty+product)/sy
        if box[1] <= inverse <= box[4]:
            key = ordered(inverse)
            if value(key) == target:
                return coordinate(key), z
        lo, hi = ordered(box[1]), ordered(box[4])
        while lo < hi:
            mid = (lo+hi)//2
            if value(mid) < target:
                lo = mid+1
            else:
                hi = mid
        if value(lo) == target:
            return coordinate(lo), z
    return None


def dimension_hits(dump, ranges, xs, ys):
    """Count complete aligned signed words inside each memory descriptor.

    Alignment is by virtual address. Report only aggregate matches, without
    exposing unrelated contents or treating arbitrary matches as object fields.
    """
    total = x = y = 0
    data = memoryview(dump)
    for address, length, offset in ranges:
        skip = -address % 4
        if offset < 0 or length < 0 or offset+length > len(data):
            raise ValueError('Truncated memory descriptor')
        n = max(0, (length-skip)//4)
        start = offset+skip
        total += n
        for raw, in iter_unpack('<i', data[start:start+4*n]):
            scale = f32(raw-1)
            x += scale in xs
            y += scale in ys
    return total, x, y


def scale_report(box, terms, dump=None, ranges=()):
    """Necessary conditions only. The two axes need not share a source witness."""
    (sx, sy, _), (tx, ty, _) = terms
    if not (33 <= ty < 64 and -64 < tx < -32):
        return
    search = x_scales((box[0], box[3], sx, tx))
    if search is None:
        return
    _, _, xs = search
    # With this Ty a clamped interior output requires the preceding
    # rounded term to lie in (-64,-32). Spacing there is 2^-18.
    ys = grid_fits(1, False, 18)
    if grid_fits(1, True, 18):
        raise ValueError('Review the negative Y spacing constraint')
    yield (f'Conditional signed rounded scales: X {len(xs)} after box, '
           f'positive Y {len(ys)} before source check, common {len(xs & ys.keys())}')
    supported = sum(all(y_witness(box, sy, ty, v) is not None for v in triple)
                    for triple in ys.values())
    yield f'Positive Y with separate box witnesses for all three corners: {supported}/{len(ys)}'
    if xs and ys:
        yield f'Minimum rounded X/Y scale separation: {min(abs(x-y) for x in xs for y in ys)}'
        if dump is not None:
            total, x, y = dimension_hits(dump, ranges, xs, ys)
            yield f'Aligned signed words in {len(ranges)} memory ranges: {total}, X hits {x}, Y hits {y}'
    yield f'Candidate Y projection coefficients +{sy:.12g}, -{sy:.12g}'
