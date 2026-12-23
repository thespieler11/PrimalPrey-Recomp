"""Synthetic grid and dispatch tests. No private files required."""
from math import cos, sin, pi, radians
import unittest

from hunt_view import REF, View, retain_and_extend
from hunt_sampling import Direction, compare, list_slots, sample_grid, single, within_angle


def standard(angle):
    return sin(angle), cos(angle)


class SweepTests(unittest.TestCase):
    def test_sizes(self):
        self.assertEqual([list_slots(s) for s in (20, 40, 50)], [477, 1601, 2411])
        for span in (0, 4.5, 257):
            with self.assertRaises(ValueError):
                list_slots(span)

    def test_lookup(self):
        lookup = Direction.__new__(Direction)
        lookup.quarter = [single(sin(i*pi/32768)) for i in range(16385)]
        lookup.scale, lookup.bias = single(256/(2*pi)), 49152.
        for i in range(-3600, 3601):
            a = radians(i/10)
            for x, y in zip(lookup(a), standard(a)):
                self.assertLess(abs(x-y), .00005)

    def test_center_and_lateral_losses(self):
        args = 40, (64, 64), (32.25, 32.75), 0
        self.assertEqual(compare(standard, View(55, REF), *args), (345, 0, 0, 0))
        self.assertEqual(compare(standard, View(55, 16/9), *args), (345, 4, 2, 50))
        self.assertEqual(compare(standard, View(55, 3440/1440), *args), (345, 8, 5, 115))
        src = sample_grid(standard, 55, *args)
        wide = sample_grid(standard, 2*View(55, 16/9).half_angle, *args)
        self.assertEqual({divmod(i, 64) for i in set(src)-set(wide)},
                         {(48, 19), (48, 44), (52, 28), (52, 36)})
        self.assertEqual(retain_and_extend(src, wide, 395)[:345], src)
        with self.assertRaises(ValueError):
            retain_and_extend(src, wide, 394)

    def test_clamp_and_deduplication(self):
        for yaw in (0, 45, 89, 180, 225, 270):
            cells = sample_grid(standard, 55, 40, (32, 16), (0, 16), yaw)
            self.assertEqual(cells, sample_grid(standard, 55, 40, (32, 16), (-1, 20), yaw))
            self.assertTrue(all(0 <= i < 512 for i in cells))
            self.assertEqual(len(cells), len(set(cells)))

    def test_bearings(self):
        self.assertTrue(within_angle(15, 8, (7.5, .5), 359, 2))
        self.assertFalse(within_angle(15, 8, (7.5, .5), 90, 45))
        self.assertTrue(within_angle(15, 8, (7.5, 2.5), -180, 2))


if __name__ == "__main__":
    unittest.main()
