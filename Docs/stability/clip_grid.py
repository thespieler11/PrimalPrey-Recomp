"""Find the coarsest affine input grid compatible with the six December words."""
from itertools import chain

if __package__:
    from .clip_inverse import GRID, MAX_N, fit, windows
    from .clip_projection import f32, signed_low
    from .clip_replay import POINTS
else:
    from clip_inverse import GRID, MAX_N, fit, windows
    from clip_projection import f32, signed_low
    from clip_replay import POINTS


def multiple_at_least(value, step):
    return (value+step-1)//step*step


def grid_fits(axis, negative, bits):
    """All fitting rounded |dimension-1| values and one input triple per scale.

    Use the December 24-bit product windows in units of 2^-24. Allow the
    clamp constant itself even if an input grid cannot represent it.
    """
    if axis not in (0, 1) or not 1 <= bits <= 24:
        raise ValueError('Expected X or Y and 1..24 fractional bits')
    bounds = windows(axis, negative, True)
    if None in bounds:
        return {}
    step = GRID >> bits
    fits = {}
    # First component has to reach its lower bound even at maximum scale.
    lo, hi = bounds[0]
    maximum = 1 << 31
    start = multiple_at_least((lo+maximum-1)//maximum, step)
    for n in chain(range(start, MAX_N, step), (MAX_N,)):
        smallest = (lo+n-1)//n
        largest = min(maximum, hi//n)
        if smallest > largest:
            continue
        # Enumerate representable scales only, splitting at powers of two.
        while smallest <= largest:
            exponent = smallest.bit_length()-1
            gap = 1 << (exponent-23)
            end = min(largest, (1 << (exponent+1))-1)
            for scale in range(multiple_at_least(smallest, gap), end+1, gap):
                nums = [n]
                for low, high in bounds[1:]:
                    least = (low+scale-1)//scale
                    candidate = min(MAX_N, multiple_at_least(least, step))
                    if not low <= candidate*scale <= high:
                        break
                    nums.append(candidate)
                if len(nums) == 3:
                    fits[scale] = tuple(v/GRID for v in nums)
            smallest = end+1
    return fits


# Minimal (X,Y) fractional-bit pairs. Recalculated by check_joint()
# outside the incident reader. Equal raw dimensions must round equally.
JOINT = ((17, 24), (18, 23), (19, 22), (21, 21), (22, 17), (24, 16))


def possible_on_grid(bounds, scale, bits):
    """Test one magnitude, including the 2^-25 inputs below one half."""
    for lo, hi in bounds:
        n = (lo+scale-1)//scale
        gap = max(GRID >> bits, 2 if n >= GRID//2 else 1)
        n = min(MAX_N, multiple_at_least(n, gap))
        if not lo <= n*scale <= hi:
            return False
    return True


def common_grids(scales):
    """For each rounded positive K find the coarsest usable grids on both axes."""
    bounds = [windows(axis, False, True) for axis in (0, 1)]
    for scale in scales:
        pair = []
        for row in bounds:
            if not possible_on_grid(row, scale, 25):
                break
            bits = 25
            while bits and possible_on_grid(row, scale, bits-1):
                bits -= 1
            pair.append(bits)
        if len(pair) == 2:
            yield tuple(pair), scale


def minimal_pairs(pairs):
    best = 26
    for x, y in sorted(set(pairs)):
        if y < best:
            yield x, y
            best = y


def check_joint():
    """Verify the short table without allocating fine-grid scale dictionaries."""
    # Any pair with X >= 22 and Y >= 18 is dominated by (22,17),
    # whose existence is checked below. The remaining strips are small.
    scales = grid_fits(0, False, 21).keys() | grid_fits(1, False, 17).keys()
    counts = {}
    for pair, scale in common_grids(scales):
        counts[pair] = counts.get(pair, 0)+1
    if tuple(minimal_pairs(counts)) != JOINT:
        raise ValueError('Review shared X/Y grid thresholds')
    return {pair: counts[pair] for pair in JOINT}


def uniform_words(single):
    """All eight bytes identical before the signed dimension loads."""
    for byte in range(256):
        d = int.from_bytes(bytes([byte])*4, 'little', signed=True)
        if all(fit(axis, d, single) is not None for axis in (0, 1)):
            yield d


def grid_ceiling(translation):
    # For a result between zero and one, both summands have magnitude
    # at least B when T <= -B or T >= B+1. Missing T adds no restriction.
    if translation is not None:
        for bits in range(15, 25):
            bound = 2.0**(23-bits)
            if translation <= -bound or translation >= bound+1:
                return bits
    return 25


def joint_report(tx, ty=None):
    x, y = grid_ceiling(tx), grid_ceiling(ty)
    if not any(a <= x and b <= y for a, b in JOINT):
        yield ('24-bit grid excludes equal rounded X and Y scales, including a uniform fill. '
               'Different dimensions still need separate tests.')
    elif x < 22 or y < 24:
        yield '24-bit grid excludes a uniform byte across both child dimensions'


def main():
    print('Verified')
    for axis, negative, bits in ((0, False, 17), (0, True, 16), (1, False, 15)):
        if grid_fits(axis, negative, bits-1):
            raise ValueError('Coarser grid also fits')
        fits = grid_fits(axis, negative, bits)
        if not fits:
            raise ValueError('No fits at expected grid')
        sign = -1 if negative else 1
        print('XY'[axis], 'negative' if negative else 'positive', 'coarsest grid 2^-' + str(bits))
        for scale, values in sorted(fits.items()):
            # Two binary32 operands have an exact product in Python binary64.
            actual = [signed_low(int(f32(sign*scale*2*v))) for v in values]
            if actual != [p[axis] for p in POINTS]:
                raise ValueError('Forward product mismatch')
            print('  rounded scale', sign*scale, 'possible inputs', values)
        threshold = 1 << (24-bits)
        print('  required translation interval', (-threshold, threshold+1), 'open')
    if None not in windows(1, True, True):
        raise ValueError('Recheck negative Y spacing')
    print('Negative Y dimension fails the product spacing test.')
    print('Minimal shared-scale grid pairs and counts', check_joint())
    fills = list(uniform_words(True))
    if list(uniform_words(False)) or len(fills) != 32 or min(fills) <= 0:
        raise ValueError('Review uniform dimension fills')
    grids = dict(common_grids(int(f32(d-1)) for d in fills))
    if list(minimal_pairs(grids)) != [(22, 24)]:
        raise ValueError('Review uniform fill grid thresholds')
    print('Uniform byte across both dimensions, 0 wide fits, 32 single fits, minimum grid 22/24')
    print('Not verified')
    print('Actual matrix, controls, conversion, dimensions and vertex ownership.')
    print('Assumptions')
    print('One record, 2x renderer, 24-bit x87 nearest-even math through projection,')
    print('binary32 translation and clamp, wide truncation retaining the low dword.')


if __name__ == '__main__':
    main()
