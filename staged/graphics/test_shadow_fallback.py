from unittest import TestCase, main

from hunt_mesh import Mesh
from shadow_fallback import (boundary, compare_order, exact_height, height_at, probes,
                             scaled, summarize)


def fixture():
    # Target center (2, 0, 701). The first cell at h=5 is empty. Two endpoint
    # regions both have overlapping eligible surfaces, lower one first.
    vertices, faces = [], []
    cells = [()]*71
    for z, y in ((701, 0), (96, 1), (96, 4), (658.5, 3), (658.5, 5)):
        i = len(vertices)
        vertices.extend(((1., y, z-1), (4., y, z-1), (1., y, z+2)))
        faces.append((i, i+1, i+2))
        cells[int(z/10)] += (len(faces)-1,)
    return Mesh((1, 71), 10., tuple(vertices), tuple(faces), tuple(cells), (7, 67, 7, 67, 7))


class FallbackTests(TestCase):
    def test_inclined_plane_and_reversed_winding(self):
        points = ((2., 3., 1.), (6., 7., 1.), (2., 11., 5.))
        for order in (points, points[::-1]):
            for x, y, z in (*points, (3, 6, 2), (4, 9, 3), (2, 7, 3), (4, 5, 1)):
                self.assertAlmostEqual(height_at(order, x, z), y, places=5)
                self.assertEqual(exact_height(order, x, z), y)
            self.assertIsNone(height_at(order, 5., 4.))
            self.assertIsNone(height_at(order, 1., 2.))

    def test_non_horizontal_edge_uses_dimensionless_parameter(self):
        points = ((0., 2., 0.), (100., 2., 100.), (100., 2., 0.))
        self.assertTrue(boundary(*points[:2], 50., 50.05))
        self.assertEqual(height_at(points, 50., 50.05), 2.)
        self.assertIsNone(exact_height(points, 50., 50.05))
        self.assertIsNone(height_at(points, 50., 50.2))

    def test_zero_area_and_vertical_planes(self):
        for points in (((0, 0, 0), (0, 1, 0), (0, 0, 1)), ((1, 1, 1),)*3):
            self.assertIsNone(height_at(points, *points[0][::2]))
            self.assertIsNone(exact_height(points, *points[0][::2]))

    def test_scale_changes_reach_in_file_space(self):
        raw = fixture()
        for scale, end, expected in ((1, 9, ((1, 1.), (2, 4.))),
                                     (16, 65, ((3, 48.), (4, 80.)))):
            mesh = scaled(raw, scale)
            row = next(probes(mesh, 5*scale))
            self.assertEqual((row.face, row.start, row.end), (0, 69, end))
            self.assertEqual(row.hits, expected)
            self.assertEqual(row.control, expected)
            self.assertEqual(row.origin[2]-row.z, 600.)
        self.assertEqual(raw.step, 10.)

    def test_first_hit_can_be_lower_and_farther(self):
        mesh = fixture()
        row = next(probes(mesh, 5.))
        stats, codes, error = compare_order(mesh, (row,))
        self.assertEqual(stats, {"higher later": 1, "closer Y later": 1})
        self.assertEqual(codes, {67: 1})
        self.assertEqual(error, 0.)
        self.assertEqual(summarize(mesh, (row,))[0]["multiple"], 1)

    def test_reject_unsupported_inputs(self):
        with self.assertRaises(ValueError):
            scaled(fixture(), 0)
        with self.assertRaises(ValueError):
            list(probes(fixture(), 425))
        with self.assertRaises(ValueError):
            height_at(fixture().points(0), float("nan"), 2.)


if __name__ == "__main__":
    main()
