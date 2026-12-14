"""Independent forward checks using exact fractions and float bit bisection."""
from fractions import Fraction
from random import Random
from unittest import TestCase

from clip_inverse import first, fit, interval, UNIT
from clip_projection import CLAMP, EXAMPLE_DIM, f32, from_bits, signed_low
from clip_replay import POINTS


def forward(value, dimension, rounded, single):
    scale = dimension-1
    if single:
        scale = int(f32(scale))
    product = Fraction(value)*2*scale
    if rounded:
        # Round once using an independently derived binary exponent.
        if product == 0:
            return 0
        power = abs(product.numerator).bit_length()-product.denominator.bit_length()
        spacing = Fraction(2)**(power-23)
        return int(round(product/spacing)*spacing)
    return int(product)


def bisect_inputs(axis, dimension, single):
    # Search ordered nonnegative binary32 patterns, without deriving grid
    # bounds. For each output, use the first input reaching its magnitude.
    def value(bits):
        return abs(forward(from_bits(bits), dimension, axis == 0 or single, single))

    for pair in POINTS:
        target = pair[axis] % 2**32
        if dimension < 1:
            target = 2**32-target
        lo, hi = 0, 0x3F7D70A4
        while lo < hi:
            mid = (lo+hi)//2
            if value(mid) < target:
                lo = mid+1
            else:
                hi = mid
        if value(lo) != target:
            return False
    return True


class InverseTests(TestCase):
    def test_first_dimensions(self):
        for single, pairs in (
                (False, ((1085717260, -1091252547), (561150376, -1625095766))),
                (True, ((1085717314, -1091252544), (560454178, None)))):
            for axis, pair in enumerate(pairs):
                for negative, dim in enumerate(pair):
                    self.assertEqual(first(axis, negative, single), dim)
                    if dim is None:
                        continue
                    self.assertFalse(bisect_inputs(axis, dim+(1 if negative else -1), single))
                    for point, v in zip(POINTS, fit(axis, dim, single)):
                        self.assertEqual(f32(v), v)
                        self.assertTrue(0.25 <= v <= CLAMP)
                        actual = forward(v, dim, axis == 0 or single, single)
                        self.assertEqual(signed_low(actual), point[axis])

    def test_float_bisection(self):
        rng = Random(608)
        dims = [rng.randrange(-2**31, 2**31) for _ in range(100)]
        dims.extend([-2**31, 0, 1, 64, 1152, EXAMPLE_DIM, 2**31-1])
        for dim in dims:
            for axis in (0, 1):
                for single in (False, True):
                    self.assertEqual(fit(axis, dim, single) is not None,
                                     bisect_inputs(axis, dim, single))

    def test_halfway_ties(self):
        even = 2**30+256
        self.assertEqual(interval(even, True), ((even-64)*UNIT, (even+64)*UNIT))
        odd = even+128
        self.assertEqual(interval(odd, True), ((odd-64)*UNIT+1, (odd+64)*UNIT-1))
        self.assertIsNone(interval(3195860352, True))
        with self.assertRaises(ValueError):
            fit(0, 2**31)


class SharedScaleTests(TestCase):
    def test_uniform_words_against_forward_bisection(self):
        from clip_grid import common_grids, minimal_pairs, uniform_words
        for single in (False, True):
            dims = {int.from_bytes(bytes([b])*4, 'little', signed=True) for b in range(256)}
            actual = {d for d in dims if all(bisect_inputs(axis, d, single) for axis in (0, 1))}
            self.assertEqual(set(uniform_words(single)), actual)
            self.assertEqual(len(actual), 32 if single else 0)
        grids = dict(common_grids(int(f32(d-1)) for d in actual))
        self.assertEqual(list(minimal_pairs(grids)), [(22, 24)])

    def test_joint_thresholds_and_inclusive_exclusions(self):
        from clip_grid import JOINT, grid_ceiling, joint_report
        for x in range(15, 26):
            for y in range(15, 26):
                tx, ty = -(2.0**(23-x)), 1+2.0**(23-y)
                self.assertEqual((grid_ceiling(tx), grid_ceiling(ty)), (x, y))
                text = ' '.join(joint_report(tx, ty))
                self.assertEqual('equal rounded' in text, not any(i <= x and j <= y for i, j in JOINT))
        self.assertFalse(list(joint_report(-3, 1.5)))
        self.assertIn('uniform byte', next(joint_report(-4)))
        self.assertIn('equal rounded', next(joint_report(9, -8)))
        self.assertFalse(list(joint_report(0, 0)))

    def test_grid_intersections_against_independent_scale_scan(self):
        from clip_grid import check_joint
        self.assertEqual(check_joint(), {(17, 24): 2, (18, 23): 1, (19, 22): 1,
                                         (21, 21): 6, (22, 17): 1, (24, 16): 1})
