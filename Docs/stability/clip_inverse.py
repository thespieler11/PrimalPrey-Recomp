"""Invert only the six December words under two explicit rounding models."""
if __package__:
    from .clip_projection import CLAMP, f32
    from .clip_replay import POINTS
else:
    from clip_projection import CLAMP, f32
    from clip_replay import POINTS

GRID = 1 << 25
MAX_N = int(CLAMP * GRID)
UNIT = GRID // 2  # factor 2 in the scale cancels one power of two


def interval(target, rounded):
    """Inclusive bounds on n * abs(dimension - 1), in units of 2^-24.

    Every possible nonzero input here is above 1/4. Its binary32 numerator
    n on a 2^-25 grid is even from 1/2 up. Targets are positive magnitudes.
    """
    if not (1 << 30) < target < (1 << 32) or target == (1 << 31):
        raise ValueError('Only December target binades supported')
    if not rounded:
        return target*UNIT, (target+1)*UNIT-1  # truncate magnitude
    spacing = 1 << (target.bit_length()-24)
    if target % spacing:
        return None
    # Tie midpoints belong to the even significand.
    adjust = (target // spacing) % 2
    return ((target-spacing//2)*UNIT + adjust, (target+spacing//2)*UNIT - adjust)


def windows(axis, negative, single):
    raw = [p[axis] % 2**32 for p in POINTS]
    magnitudes = [2**32-v if negative else v for v in raw]
    return [interval(v, axis == 0 or single) for v in magnitudes]


def components(bounds, scale):
    """Find the smallest admissible numerator in each product interval."""
    if not 1 <= scale <= 2**31+1:
        raise ValueError('Expected a nonzero scale magnitude in the December range')
    result = []
    for window in bounds:
        if window is None:
            return None
        lo, hi = window
        n = (lo + scale-1) // scale
        if n >= UNIT:
            n += n % 2
        if n < GRID//4 or n > MAX_N or n*scale > hi:
            return None
        result.append(n/GRID)
    return tuple(result)


def fit(axis, dimension, single=False):
    """Test one proposed signed dimension. Return possible normalized inputs."""
    if not -2**31 <= dimension < 2**31 or axis not in (0, 1):
        raise ValueError('Expected a signed dword and X or Y')
    scale = abs(dimension-1)
    if not scale:
        return None
    if single:
        scale = int(f32(scale))
    return components(windows(axis, dimension < 1, single), scale)


def first(axis, negative, single=False):
    """First signed dimension in order of increasing |dimension - 1|."""
    bounds = windows(axis, negative, single)
    if None in bounds:
        return None
    minimum = max((lo + MAX_N-1)//MAX_N for lo, _ in bounds)
    # In single precision subtraction rounds before multiplication. The
    # largest gap up to 2^31 is 128, so back up 64 to include a half-ULP.
    start = minimum-64 if single else minimum
    last = 2**31+1 if negative else 2**31-2
    for magnitude in range(start, last+1):
        scale = int(f32(magnitude)) if single else magnitude
        if components(bounds, scale) is not None:
            return 1-magnitude if negative else 1+magnitude
    return None


def main():
    print('Verified')
    for single in (False, True):
        print('24-bit arithmetic' if single else 'Exact product, binary32 X spill')
        for axis, name in enumerate('XY'):
            for negative, sign in ((False, 'positive'), (True, 'negative')):
                dim = first(axis, negative, single)
                if dim is None:
                    print(name, sign, 'no fit')
                else:
                    print(name, sign, 'first dimension', dim,
                          'possible normalized inputs', fit(axis, dim, single))
    print('Not verified')
    print('Actual dimensions, precision state, input values, conversion or face ownership.')
    print('Assumptions')
    print('One signed dimension per axis, scale 2, bounded binary32 inputs, nearest-even')
    print('rounding at the indicated steps, truncate to wide integer then take low dword.')


if __name__ == '__main__':
    main()
