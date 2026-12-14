import unittest

from hunt_setup import HEADER, compatible, far_values, footprint, map_geometry, positions, setup_span
from hunt_sampling import list_slots
from hunt_view import tiles


class SetupTests(unittest.TestCase):
    def test_edge_positions_include_all_corners(self):
        points = positions((64, 32), True)
        self.assertEqual(len(set(points)), 8)
        self.assertNotIn((32.25, 16.75), points)
        for x in (.25, 63.25):
            for z in (.75, 31.75):
                self.assertIn((x, z), points)

    def test_span_against_signed_multiply_and_shift(self):
        for raw in range(256):
            numerator = raw*30
            high = (numerator*(0x80808081 - (1 << 32))) >> 32
            quotient = (high + numerator) >> 7
            self.assertEqual(setup_span(raw), 20 + quotient + int(quotient < 0))
        for raw in (-1, 256, True, 1.5):
            with self.assertRaises(ValueError):
                setup_span(raw)

    def test_saved_far_has_multiple_inputs(self):
        self.assertEqual(compatible(1267), list(range(17, 26)))
        self.assertEqual({setup_span(v) for v in compatible(1267)}, {22})
        self.assertEqual(far_values(22), {1267})
        self.assertEqual(list_slots(22), 559)
        self.assertEqual(compatible(1268), [])

    def test_rounding_boundary(self):
        self.assertEqual(far_values(20), {1151, 1152})

    def test_depth_planes_are_perpendicular_to_forward(self):
        corners = footprint(45., 1., 4., 2.)
        for (x, z), depth in zip(corners, (.5, 2., 2., .5)):
            self.assertEqual(z, depth)
            self.assertAlmostEqual(abs(x), depth)
        with self.assertRaises(ValueError):
            footprint(45., 4., 1., 2.)

    def test_ultrawide_cell_is_outside_reference(self):
        args = (64, 64, (32.25, 32.75), 345.)
        cell = 37*64+35
        self.assertNotIn(cell, tiles(footprint(27.5, 1., 1267., 256.), *args))
        self.assertIn(cell, tiles(footprint(43., 1., 1267., 256.), *args))

    def test_map_step_is_scaled_but_origin_is_not(self):
        header = HEADER.pack(b"SMAP\x02\x02", 64, 32, 16., -1., 2., 5.)
        self.assertEqual(map_geometry(header, 16.),
                         ((64, 32), 256., (-1., 2., 5.), (16383., 8197.)))

    def test_reject_invalid_prefix(self):
        def prefix(width=64, step=16.):
            return HEADER.pack(b"SMAP\x02\x02", width, 64, step, 0., 0., 0.)
        for bad in (prefix()[:-1], b"?" + prefix()[1:], prefix(0), prefix(1025),
                    prefix(step=-1.), prefix(step=float("nan"))):
            with self.assertRaises(ValueError):
                map_geometry(bad, 16.)


if __name__ == "__main__":
    unittest.main()
