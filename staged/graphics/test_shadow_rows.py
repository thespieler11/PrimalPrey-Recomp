from unittest import TestCase, main

from shadow_rows import factor, study, weights


class RowTests(TestCase):
    def test_negative_axis_selects_low_corner(self):
        bounds = ((-2, 0, 1), (1, 3, 5))
        self.assertEqual(factor(*bounds, (-.25, .125, -.25), .125), .75)
        self.assertEqual(factor(*bounds, (1, 1, 1), 0.), 1.)
        self.assertEqual(factor(*bounds, (0, 0, -1), 0.), 0.)

    def test_dot_add_order_before_bias(self):
        point = (2**24, 1, -(2**24))
        self.assertEqual(factor(point, point, (1, 1, 1), .25), .25)

    def test_zero_and_single_entry(self):
        for side in (16, 32, 64):
            self.assertEqual(weights(side, 0), (0,)*side)
            self.assertEqual(weights(side, 1/side), (0,)*side)

    def test_row_weights_descend_and_pad(self):
        self.assertEqual(weights(16, .5), (111, 95, 79, 63, 47, 31, 15, 0)+(0,)*8)
        for side in (16, 32, 64):
            for n in range(1, 257):
                table = weights(side, n/256)
                used = side*n//256
                self.assertEqual(len(table), side)
                self.assertEqual(list(table), sorted(table, reverse=True))
                self.assertEqual(table[used:], (0,)*(side-used))
                for row in range(used):
                    self.assertEqual(table[row], (used-row-1)*255*n//(256*used))

    def test_interior_limits_and_quantization(self):
        self.assertEqual(study(16, 1, 191), (223, (5, 11), 8, 14))
        self.assertEqual(study(32, 1, 191), (239, (5, 12), 18, 30))
        self.assertEqual(study(64, 1, 191), (247, (5, 12), 36, 62))
        self.assertEqual(study(64, .25, 191), (55, (3, 3), 0, 62))
        self.assertEqual(study(64, 1, 0), (247, (1, 1), 0, 62))

    def test_reject_bad_geometry_and_scales(self):
        with self.assertRaises(ValueError):
            factor((2, 0, 0), (1, 1, 1), (0, 1, 0), 0)
        with self.assertRaises(ValueError):
            factor((0, 0, 0), (1, 1, 1), (0, 1), 0)
        for side, scale in ((8, 1), (128, 1), (64, -1), (16, 2), (32, float("nan"))):
            with self.assertRaises(ValueError):
                weights(side, scale)


if __name__ == "__main__":
    main()
