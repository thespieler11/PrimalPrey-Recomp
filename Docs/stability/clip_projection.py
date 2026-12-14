"""Offline arithmetic controls for the six published projection words."""
from fractions import Fraction
from struct import pack, unpack

if __package__:
    from .clip_replay import POINTS
else:
    from clip_replay import POINTS


def f32(value):
    return unpack('<f', pack('<f', value))[0]


def from_bits(word):
    return unpack('<f', pack('<I', word))[0]


CLAMP = from_bits(0x3F7D70A4)
SIZES = (64, 32, 16)

# Reverse-fitted mathematical example only. Neither the dimension nor these
# normalized components were recovered from any game object.
EXAMPLE_DIM = 1100566783
EXAMPLE_BITS = ((0x3F7901E1, 0x3EFFA912), (0x3F7839BB, 0x3EFB8A1F),
                (0x3F7A053C, 0x3F010FE9))


def convert(normalized, dimension, spill):
    """Use exact products, an optional binary32 spill, then truncation."""
    if not 0 <= normalized <= CLAMP or f32(normalized) != normalized:
        raise ValueError('Expected a clamped binary32 component')
    if not -2**31 <= dimension < 2**31:
        raise ValueError('Expected a signed dword dimension')
    product = Fraction(normalized) * (2 * (dimension - 1))
    if spill:
        # Check that using Python binary64 on the way to binary32 cannot
        # change the exact product for these particular inputs.
        if Fraction(float(product)) != product:
            raise ValueError('Product needs a wider intermediate')
        product = f32(product)
    return int(product)


def signed_low(value):
    return (value + 2**31) % 2**32 - 2**31


def example():
    return tuple((convert(from_bits(x), EXAMPLE_DIM, True),
                  convert(from_bits(y), EXAMPLE_DIM, False)) for x, y in EXAMPLE_BITS)


def main():
    print('Verified')
    for size in SIZES:
        bound = 2*size - 1
        hits = [child for child in SIZES if convert(CLAMP, child, True) >= bound]
        print(f'Parent {size}, limit {bound}, child sizes able to reach upper with low X=1: {hits}')
    full = example()
    print('Synthetic fit only, full integers:', full)
    reduced = tuple(tuple(signed_low(n) for n in pair) for pair in full)
    if reduced != POINTS:
        raise ValueError('Control differs from published triangle')
    print('All six low words match the published integers after signed 32-bit interpretation.')
    print('Not verified')
    print('Actual child, dimensions, conversion precision, face indices and source points.')
    print('Assumptions')
    print('Scale 2, nearest binary32 X spill, exact Y product and truncation to a wide integer.')
    print('The synthetic size and components were chosen to fit the output.')


if __name__ == '__main__':
    main()
