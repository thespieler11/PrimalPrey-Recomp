"""Projection arithmetic controls. No installation or heap required."""
from fractions import Fraction
from unittest import TestCase

from clip_projection import (CLAMP, EXAMPLE_BITS, EXAMPLE_DIM, SIZES, convert,
                             example, from_bits, signed_low)
from clip_replay import POINTS


class ProjectionTests(TestCase):
    def test_parent_and_child_sizes(self):
        self.assertEqual([convert(CLAMP, s, True) for s in SIZES], [124, 61, 29])
        for parent in SIZES:
            for child in SIZES:
                self.assertEqual(convert(CLAMP, child, True) >= 2*parent - 1,
                                 child > parent)

    def test_zero_and_negative_scale(self):
        self.assertEqual(convert(CLAMP, 0, True), -1)
        self.assertEqual(convert(CLAMP, 1, True), 0)
        self.assertEqual(convert(0.5, -2, False), -3)
        for bad in (1, -1, float('nan'), float('inf')):
            with self.assertRaises(ValueError):
                convert(bad, 64, True)

    def test_low_word_fit_and_wide_control(self):
        full = example()
        self.assertEqual(full[2][0], 2149720320)
        self.assertEqual(sum(n > 2**31-1 for pair in full for n in pair), 1)
        self.assertEqual(tuple(tuple(signed_low(n) for n in pair) for pair in full), POINTS)
        self.assertNotEqual(full, POINTS)
        # Independently bound the exact products by the appropriate rounding
        # intervals. The first two X values have ULP 128, the third 256.
        for i, ((x, y), (ix, iy)) in enumerate(zip(EXAMPLE_BITS, full)):
            scale = 2*(EXAMPLE_DIM-1)
            self.assertLess(abs(Fraction(from_bits(x))*scale-ix), 64 if i < 2 else 128)
            self.assertLessEqual(iy, Fraction(from_bits(y))*scale)
            self.assertLess(Fraction(from_bits(y))*scale, iy+1)

    def test_same_components_at_surface_size(self):
        for x, y in EXAMPLE_BITS:
            self.assertTrue(0 <= convert(from_bits(x), 64, True) <= 124)
            self.assertTrue(0 <= convert(from_bits(y), 64, False) <= 124)
