"""December-only consistency check for the last receiver point, without heap reads."""
import math
import struct


def receiver_layout(words):
    """Infer +47268 branch and receiver count from the five loop leftovers.

    Check derived addresses as numbers only. Both allocations have to be
    live at once. Count limit is inclusive because 00510832 uses JG.
    """
    first, second, third, fourth, index = words
    n, rem = divmod(index, 3)
    n += 1
    if rem or not 1 <= n <= 483:
        return None
    for branch, end, offset, corner, ids in (
            (1, fourth, third, second, first),
            (2, first, second, third, fourth)):
        if offset != 32*n or end-ids != 30:
            continue
        output = end-36*n
        source = corner-32*n+12
        if min(output, source) <= 0 or output % 4 or source % 4:
            continue
        if source+32*n > 2**32 or not (end <= source or source+32*n <= output):
            continue
        return branch, n
    return None


def receiver_sample(caller, captured):
    """Require the outer return, saved registers, loop and SSE point method.

    Count zero skips the loop, leaving possibly stale locals. The prior
    corner pass leaves the X coefficient of projected Y at 007AE580,
    zero for a pure X rotation. Do not rely on a zero sample.
    """
    if caller != 0x1AF850:
        return None

    def word(address):
        return struct.unpack('<I', captured(address, 4))[0]

    try:
        outer = caller+0x2C8
        sp = outer-0x38
        root = word(caller+0x2B8)
        parser = word(caller-0x40)
        if (not root or not parser or word(caller+0x2B4) != 0x5131A0
                or word(outer+8) != root or word(caller-12) != root
                or word(sp) or word(sp+4) != root or word(sp+12) != parser
                or word(0x79E0C4) != 0x5BB840):
            return None
        layout = receiver_layout([word(sp+i) for i in range(0x10, 0x24, 4)])
        if layout is None:
            return None
        x, = struct.unpack('<f', captured(0x7AE5C0, 4))
        q, = struct.unpack('<f', captured(0x7AE580, 4))
        if not all(math.isfinite(v) and abs(v) >= 2**-126 for v in (x, q)):
            return None
        return (*layout, x, q)
    except (ValueError, struct.error):
        return None


def invert_receiver(scale, source, result):
    """Return a unique Tx only under strong binary32 cancellation."""
    def single(value):
        out, = struct.unpack('<f', struct.pack('<f', value))
        if not math.isfinite(out) or abs(out) < 2**-126:
            raise ValueError('Non-normal receiver operand')
        return out

    try:
        if scale <= 0 or any(single(v) != v for v in (scale, source, result)):
            return None
        product = single(source*scale)
        if 4*abs(result) > abs(product):
            return None
        # Opposite-signed binary32 addends within a factor of two
        # subtract exactly. A rounded inverse alone could invent a Tx.
        tx = single(result-product)
        return tx if product+tx == result else None
    except (ValueError, OverflowError):
        return None
