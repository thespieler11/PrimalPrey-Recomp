"""Offline checks against simple independent geometry and full-grid cell enumeration."""
import math
import unittest

from hunt_view import REF, View, retain_and_extend, tiles


class HuntViewTests(unittest.TestCase):
    def test_saved_view(self):
        original = View(55, REF)
        self.assertAlmostEqual(original.half_angle, 27.5)
        self.assertEqual(original.bearings(True), [0, 20.75, 41.5])
        self.assertEqual(original.polygon(40), original.polygon(40, True))
        self.assertAlmostEqual(View(55, 16/9).half_angle, 34.764105, places=5)
        self.assertAlmostEqual(View(55, 3440/1440).half_angle, 43.005134, places=5)
        self.assertAlmostEqual(original.limit_aspect, 2.26606, places=5)
        self.assertAlmostEqual(View(55, original.limit_aspect).half_angle, original.outer)

    def test_camera_changes(self):
        for angle in (20, 30, 45, 55, 75, 95):
            for aspect in (REF, 1.6, 16/9, 3440/1440, 32/9):
                view = View(angle, aspect)
                # Same center displacement at equal height, independent of aspect.
                width = aspect * 1080
                focal_px = width/2 / math.tan(math.radians(view.half_angle))
                self.assertAlmostEqual(focal_px, 720/math.tan(math.radians(angle/2)))
                extra = view.bearings(True)
                self.assertEqual(extra[:3], view.bearings())
                self.assertAlmostEqual(extra[-1] - view.half_angle, 14)
                for a, b in zip(extra, extra[1:]):
                    self.assertGreater(b, a)
                    self.assertLessEqual(b - a, view.outer/2 + 1e-12)

    def test_closed_cell_boundaries(self):
        square = [(0, 0), (1, 0), (1, 1), (0, 1)]
        self.assertEqual(tiles(square, 5, 4, (1, 1), 0), {0,1,2,5,6,7,10,11,12})
        self.assertEqual(tiles(square, 5, 4, (-1, -1), 0), {0})
        self.assertEqual(tiles(square, 5, 4, (-2, -2), 0), set())
        self.assertEqual(tiles(square, 5, 4, (0, 0), 90), {0, 1})
        triangle = [(0, 0), (2.5, 0), (0, 2.5)]
        self.assertEqual(tiles(triangle, 4, 4, (0, 0), 0), {0, 1, 2, 4, 5, 8})

    def test_headings_and_map_edges(self):
        for fov in (30, 55, 75):
            for aspect in (REF, 16/9, 3440/1440, 32/9):
                view = View(fov, aspect)
                for pos in [(24.5, 16.5), (0, 0), (48, 32), (0.25, 31.75)]:
                    for yaw in range(0, 360, 15):
                        args = 48, 32, pos, yaw
                        base = tiles(view.polygon(20), *args)
                        wide = tiles(view.polygon(20, True), *args)
                        self.assertTrue(base <= wide)
                        self.assertTrue(all(0 <= k < 48*32 for k in wide))
                        if aspect == REF:
                            self.assertEqual(base, wide)

    def test_order_capacity_and_duplicates(self):
        src = [19, 6, 23]
        self.assertEqual(retain_and_extend(src, [23, 1, 0, 9, 9], 6), (19, 6, 23, 0, 1, 9))
        for args in [(src, [18], 3), (src, [65536], 4), (src, [1.5], 4),
                     ([1, 1], [], 99), ([-1], [], 99), (src, [], 2)]:
            with self.assertRaises(ValueError):
                retain_and_extend(*args)
        self.assertEqual(src, [19, 6, 23])

    def test_reject_unsupported(self):
        for angle, aspect in [(0, REF), (55, 1), (math.nan, 2), (55, math.inf), (150, 4)]:
            with self.assertRaises(ValueError):
                View(angle, aspect)
        with self.assertRaises(ValueError):
            tiles(View(55, REF).polygon(20), 257, 256, (0, 0), 0)
        with self.assertRaises(ValueError):
            View(55, REF).polygon(0)


if __name__ == "__main__":
    unittest.main()
