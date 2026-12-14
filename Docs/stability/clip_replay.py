"""Check the December arithmetic from committed notes only. No game or Lab input."""
from math import ceil, gcd
from struct import pack, unpack

# VERTEX_PRODUCER.md, signed stack pairs at 001AF818, 001AF820, 001AF828.
POINTS = ((2141009408, 1099106944), (2134287104, 1081390848),
          (-2145246976, 1109699328))


def slots(sp):
    """Use the two documented five-word saves, return PCs and argument sizes."""
    edge_return = sp + 5 * 4
    triangle_return = edge_return + 4 + 8 + 5 * 4
    fill_bp = triangle_return + 4 + 8 + 0x68
    left = triangle_return + 4
    return left, left + 4, fill_bp


def edge_path(a, b, bound):
    """Model only the signed X decisions decoded at 00528CF4..00528DAA."""
    low, high = sorted((a, b))
    if low > bound or high < 0:
        return 'reject'
    return '+'.join(name for name, active in
                    [('lower', low <= 0), ('upper', high >= bound)] if active) or 'inside'


def lower_steps(lo, hi, wrap=True):
    """Bisect through zero when the high X is positive. Yield the pre-shift sums and midpoints."""
    if not lo[0] <= 0 < hi[0]:
        raise ValueError('Expected low X <= 0 and high X > 0')
    # The low X is nonpositive and high X positive. Each iteration halves the
    # interval (rounding up at worst), so 32 suffice for signed dwords.
    for _ in range(32):
        sums = tuple(a + b for a, b in zip(lo, hi))
        if wrap:
            mid = tuple((v + 2**31) % 2**32 - 2**31 for v in sums)
        else:
            mid = sums
        mid = tuple(v >> 1 for v in mid)
        yield sums, mid
        if mid[0] == 0:
            return
        if mid[0] < 0:
            lo = mid
        else:
            hi = mid
    raise ValueError('No zero midpoint within 32 steps')


def lower_scratch(lo, hi):
    """Track the three rotating scratch pointers on the published lower path."""
    low, high, dest = 0x792DA0, 0x792D68, 0x792D58
    scratch = {low: lo, high: hi}
    if lo[0] <= 0 and hi[0] == 0:
        return high, scratch
    for _, pair in lower_steps(lo, hi):
        scratch[dest] = pair
        if pair[0] == 0:
            return dest, scratch
        if pair[0] < 0:
            low, dest = dest, low
        else:
            high, dest = dest, high
    raise ValueError('Incomplete scratch rotation')


def first_ordinal_read(xs, bound):
    """Return (one-based edge, read VA) under the documented slot layout.

    All three calls reset the two slots. The low slot is on the right for
    descending or tied X. On ascending X the high slot is on the right.
    """
    if len(xs) != 3 or bound < 0:
        raise ValueError('Expected three X values and a nonnegative limit')
    for i, a in enumerate(xs):
        b = xs[(i+1) % 3]
        if 'upper' in edge_path(a, b, bound):
            return i+1, 0x528DCA if a >= b else 0x528DDF
    return None


def original_edges(bound):
    return [edge_path(a[0], b[0], bound)
            for a, b in zip(POINTS, POINTS[1:] + POINTS[:1])]


def upper_midpoint(left, right, limit, wrap):
    """00528E03..2F for the December crossings, with a bounded iteration check."""
    for _ in range(64):
        sums = tuple(a+b for a, b in zip(left, right))
        if wrap:
            sums = tuple((n+2**31) % 2**32 - 2**31 for n in sums)
        mid = tuple(n >> 1 for n in sums)
        if mid[0] == limit:
            return mid
        if mid[0] < limit:
            left = mid
        else:
            right = mid
    raise ValueError('Upper midpoint did not converge')


def december_copies(limit, point_reads):
    """Model each upper Y lookup separately. No addresses are followed.

    Return the stopped edge and PC, if any, and completed upper midpoints.
    An unchanged read at the left slot obtains the right point's X. At
    the right slot it would instead consume the saved ordinal.
    """
    if not 1 <= limit <= 127 or len(point_reads) != 2:
        raise ValueError('Expected a December limit and two copy choices')
    done = []
    for edge, pair in enumerate(zip(POINTS, POINTS[1:]+POINTS[:1]), 1):
        if edge_path(pair[0][0], pair[1][0], limit) == 'reject':
            continue
        slots_now = list(pair)
        low = int(pair[0][0] >= pair[1][0])
        high = 1-low
        slots_now[low] = list(lower_steps(pair[low], pair[high]))[-1][1]
        copied = []
        for slot, use_point, pc in zip((low, high), point_reads, (0x528DCA, 0x528DDF)):
            if not use_point and slot == 1:
                return (edge, pc), tuple(done)
            x, y = slots_now[slot]
            copied.append((x, y if use_point else slots_now[1][0]))
        done.append(upper_midpoint(*copied, limit, True))
    return None, tuple(done)


def december_polygon(limit, wrap):
    """Counterfactual arithmetic only. Both upper Y values come from the points.

    For this triangle only, edge one rejects and both other edges cross both
    boundaries. The original run stopped before the first upper bisection.
    """
    if not 1 <= limit <= 127:
        raise ValueError('Expected a positive 2x X limit through 127')
    polygon = []
    for high in (POINTS[1], POINTS[0]):
        low = list(lower_steps(POINTS[2], high, wrap))[-1][1]
        mid = upper_midpoint(low, high, limit, wrap)
        # Both crossings set +402C. The builder emits both points in
        # original edge order, decreasing on edge two, increasing on three.
        polygon.extend((mid, low) if not polygon else (low, mid))
    return tuple(polygon)


def survey(size):
    bound = 2 * size - 1
    coords = range(ceil((size - 1) * 2 * 0.99) + 1)
    hits = sum('upper' in edge_path(a, b, bound) for a in coords for b in coords)
    return len(coords)**2, hits, original_edges(bound)


def main():
    print('Verified')
    left, right, fill_bp = slots(0x1AF754)
    ordinal, remainder = divmod(0x1C80, 12)
    if remainder or right + 4 != fill_bp - 0x68 or ordinal != 0x260:
        raise ValueError('Review frame or triangle offset')
    print(f'From notes: slots {left:08X}, {right:08X}, saved EDI at {right+4:08X}')
    print(f'Ordinal {ordinal} of 628 (zero-based), record {0x0EB75020 + ordinal*12:08X}')
    actual = list(lower_steps(POINTS[2], POINTS[1]))
    wide = list(lower_steps(POINTS[2], POINTS[1], wrap=False))
    for step, (sums, _) in enumerate(actual, 1):
        for axis, total in zip('XY', sums):
            if not -2**31 <= total < 2**31:
                print(f'Step {step} signed overflow in {axis}: {total}')
    if [m[0] for _, m in actual] != [m[0] for _, m in wide]:
        raise ValueError('X decisions changed')
    for label, steps in [('ADD/SAR', actual), ('Wide sum control', wide)]:
        print(f'{label}: {len(steps)} midpoints, last {steps[-1][1]}, '
              f'Y bits {steps[-1][1][1] & 0xffffffff:08X}')
    for size in (64, 32, 16):
        count, hits, paths = survey(size)
        print(f'Size {size}: {hits}/{count} ordinary pairs reach upper. '
              f'Original edge predictions: {", ".join(paths)}')
        bound = size*2-1
        for policy in ((False, False), (True, False), (False, True), (True, True)):
            stop, completed = december_copies(bound, policy)
            where = f'edge {stop[0]} at {stop[1]:08X}' if stop else 'none'
            print('  Point reads', policy, 'predicted ordinal read', where,
                  'completed upper midpoints', completed)
        print(f'  Pre-clip minimum signed Y = {min(y for x, y in POINTS)} > {bound}')
        for wrap in (True, False):
            polygon = december_polygon(bound, wrap)
            ys = [y for x, y in polygon]
            if not (max(ys) < 0 if wrap else min(ys) > bound):
                raise ValueError('Vertical rejection prediction changed')
            print('  Hypothetical correct Y reads,', 'wrapped' if wrap else 'wide',
                  polygon, 'all vertical edges rejected')
    dest, scratch = lower_scratch(POINTS[2], POINTS[1])
    print(f'Lower slot becomes {dest:08X}. Rotating scratch pairs:')
    for addr, pair in sorted(scratch.items()):
        print(f'{addr:08X}  {pair}')
    xs = tuple(p[0] for p in POINTS)
    high = xs[1]
    for bound in (0, 31, 63, 127, high-1, high, high+1, xs[0], xs[0]+1):
        first = first_ordinal_read(xs, bound)
        where = f'edge {first[0]} at {first[1]:08X}' if first else 'none'
        print(f'U={bound}: first predicted ordinal read {where}')
    print(f'Edge two reaches upper for nonnegative limits through {high}. '
          f'Largest limit consistent with edge one returning and a stable failed read: {high - 1}.')
    print(f'Published ZF: {(0x00210246 >> 6) & 1}. Equality of even X with an odd limit: impossible.')
    values = [v for pair in POINTS for v in pair]
    exact = sum(unpack('<f', pack('<f', v))[0] == v for v in values)
    print(f'Integer GCD {gcd(*values)}, exact numeric binary32 conversions {exact}/6')
    print('Not verified')
    print('No original bytes, live limits, heap data or third edge execution checked.')
    print('Assumptions')
    print('Assumes the published frame, unchanged slots between calls apart from endpoint resets, stable limit and read accessibility.')


if __name__ == '__main__':
    main()
