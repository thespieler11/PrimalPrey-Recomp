"""Find the coarsest affine input grid compatible with the six December words."""
from itertools import chain

if __package__:
    from .clip_inverse import GRID, MAX_N, windows
    from .clip_projection import f32, signed_low
    from .clip_replay import POINTS
else:
    from clip_inverse import GRID, MAX_N, windows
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
    print('Not verified')
    print('Actual matrix, controls, conversion, dimensions and vertex ownership.')
    print('Assumptions')
    print('One record, 2x renderer, 24-bit x87 nearest-even math through projection,')
    print('binary32 translation and clamp, wide truncation retaining the low dword.')


if __name__ == '__main__':
    main()
