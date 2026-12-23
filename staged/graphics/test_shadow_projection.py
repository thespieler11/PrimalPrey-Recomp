from itertools import product
from math import cos, sin, sqrt
from struct import pack
from unittest import TestCase, main

from shadow_projection import bounds, flat_hits, frame_sizes, planes, probe, projection, transform
from shadow_projection import legacy_projection, legacy_transform, translation_study


def trig(angle):
    return sin(angle), cos(angle)


BOX = ((-2., 0., -4.), (2., 2., 4.))
ORIGIN = (0., 0., 0.)
SAVED = (0., sqrt(.5), -sqrt(.5))


class ProjectionTests(TestCase):
    def test_legacy_point_sum_groups_z_with_translation(self):
        matrix = ((1., 0., 0.), (1., 1., 0.), (1., 0., 1.), (1., 0., 0.))
        point = (2**24, 1, -2**24)
        self.assertEqual(legacy_transform(point, matrix)[0], 1)
        self.assertEqual(transform(point, matrix)[0], 2)

    def test_legacy_translation_rounds_after_each_product(self):
        origin = (50., 30., 10.)
        moved = ((48., 30., 6.), (52., 32., 14.))
        ray = (0., 0., 1.)
        matrix = legacy_projection(moved, origin, ray, trig)
        self.assertEqual(legacy_transform(origin, matrix)[2], 0.014925330877304077)
        original = legacy_projection(BOX, ORIGIN, ray, trig)
        self.assertEqual(legacy_transform(ORIGIN, original)[2], 0.014925360679626465)

    def test_local_reference_survives_world_shift(self):
        models = {"probe": [(2.501035, 11.379606, 5.121027), (.2, 1.154, .2657)]}
        changes = translation_study(models, SAVED, trig, (768., 128., 768.))
        self.assertGreater(changes[0][0], 0)
        self.assertEqual(changes[2], (0., 0))

    def test_unrotated_depth_doubles_max_only(self):
        matrix = projection(BOX, ORIGIN, (0., 0., 1.), trig)
        self.assertEqual(transform(BOX[0], matrix)[:2], (0., 0.))
        self.assertEqual(transform(BOX[1], matrix)[:2], (1., 1.))
        self.assertAlmostEqual(transform(BOX[1], matrix)[2], 8/(2*260-252), places=6)

    def test_world_translation_preserves_position_relative_to_eye(self):
        origin = (50., 30., 10.)
        moved = tuple(tuple(v+t for v, t in zip(p, origin)) for p in BOX)
        ray = (0., 0., 1.)
        a = projection(BOX, ORIGIN, ray, trig)
        b = projection(moved, origin, ray, trig)
        self.assertEqual(transform(origin, b), transform(ORIGIN, a))

    def test_mixed_rotation_order(self):
        matrix = projection(BOX, ORIGIN, (1/sqrt(3),)*3, trig)
        # In exact arithmetic row coordinate is proportional to -X + 2Y - Z.
        self.assertAlmostEqual(matrix[0][1], -1/16, places=6)
        self.assertAlmostEqual(matrix[1][1], 2/16, places=6)
        self.assertAlmostEqual(matrix[2][1], -1/16, places=6)
        low, high = bounds(transform(p, matrix) for p in product(*zip(*BOX)))
        for i in (0, 1):
            self.assertAlmostEqual(low[i], 0, places=5)
            self.assertAlmostEqual(high[i], 1, places=5)

    def test_plane_order_and_offsets(self):
        matrix = ((1, 0, 0), (0, 2, 0), (0, 0, 3), (.5, .25, -.5))
        self.assertEqual(planes(matrix), ((-1, 0, 0, .5), (1, 0, 0, 1.5),
                                          (0, 2, 0, 1.25), (0, -2, 0, .75),
                                          (0, 0, 3, .5), (0, 0, -3, 1.5)))

    def test_receiver_differs_from_caster(self):
        self.assertEqual(flat_hits(BOX, (0, 1, -1)), ((-2, 0, -4), (2, 0, 6)))
        for size in ((4, 8, 2), (1, 5, 4), (2, 2, 1)):
            for turned in (False, True):
                z = size[0] if turned else size[1]
                self.assertAlmostEqual(probe(size, turned, SAVED, trig), z/(z+size[2]), places=4)

    def test_z_sign_changes_hits_without_changing_angles(self):
        opposite = (0., SAVED[1], -SAVED[2])
        self.assertAlmostEqual(probe((4, 8, 2), False, opposite, trig), 1, places=4)
        self.assertAlmostEqual(probe((4, 8, 2), False, SAVED, trig), .8, places=4)

    def test_invalid_geometry(self):
        with self.assertRaises(ValueError):
            flat_hits(BOX, (1., 0., 0.))
        with self.assertRaises(ValueError):
            projection(BOX, ORIGIN, (0., 1., 0.), trig)
        with self.assertRaises(ValueError):
            projection(BOX[::-1], ORIGIN, SAVED, trig)
        with self.assertRaises(ValueError):
            bounds([(1, 2, float("nan"))])

    def test_sizes_skip_names_and_group_flags(self):
        header = pack("<4sI7H", b"SSMO", 1, 2, 1, 1, 2, 0, 3, 0)
        data = header + bytes(36+4) + b"\x03\x00abc"
        for n in (2, 3):
            data += bytes(8) + pack("<H", n) + bytes(n+3) + pack("<6f", -2, 3, n, 1, -1, 0)
        self.assertEqual(list(frame_sizes(data)), [(3, 4, 2), (3, 4, 3)])
        for bad in (data[:-1], data[1:], b""):
            with self.assertRaises(ValueError):
                list(frame_sizes(bad))


if __name__ == "__main__":
    main()
