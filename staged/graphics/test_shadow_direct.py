from unittest import TestCase, main

from hunt_mesh import Mesh
from shadow_direct import Contact, DIRECT, Scan, candidate, dot, receiver
from shadow_fallback import EPS, contains_xz, height_at, plane


def slopes():
    # Coincident XZ footprints. A line just outside the lower diagonal is
    # strictly inside the upper triangle. Lower comes first in the cell.
    vertices = tuple((x, y, z) for y in (1., 2.) for x, z in ((0., 0.), (10., 10.), (10., 0.)))
    return Mesh((1, 1), 16., vertices, ((0, 1, 2), (3, 4, 5)), ((0, 1),), (1, 1))


class DirectTests(TestCase):
    def test_rounded_product_sum(self):
        self.assertEqual(dot((2**24, 1., -2**24), (1., 1., 1.)), 0.)
        self.assertEqual(dot((2**24, -2**24, 1.), (1., 1., 1.)), 1.)

    def test_signed_hit_and_exclusive_limit(self):
        normal = (0., 1., 0., -1.)
        self.assertEqual(candidate((5., 2., 3.), (0., 1., -1.), normal), (5., 1., 4.))
        self.assertIsNone(candidate((0., 601., 0.), (0., 1., 0.), normal))
        self.assertIsNone(candidate((0., 1., 0.), (0., 0., 1.), normal))

    def test_wider_edge_wins_before_later_interior(self):
        direct, wider = Scan(slopes(), (0., 1., -1.)).resolve((5., 1., 5.005))
        self.assertEqual((direct.face, wider.face), (1, 0))
        self.assertEqual((direct.point[1], wider.point[1]), (2., 1.))
        self.assertFalse(direct.fallback or wider.fallback)

    def test_vertical_face_and_outside_cell(self):
        self.assertIsNone(plane(((0., 0., 0.), (0., 1., 0.), (0., 0., 1.))))
        scan = Scan(slopes(), (0., 1., -1.))
        self.assertEqual(scan.first((17., 1., 1.)), (None, None))
        with self.assertRaises(ValueError):
            Scan(slopes(), (1., 1., -1.))

    def test_direct_height_rounding_can_miss_flat_surface(self):
        y = 148.0233612060547
        vertices = ((0., y, 0.), (400., y, 0.), (0., y, 400.))
        mesh = Mesh((1, 1), 512., vertices, ((0, 1, 2),), ((0,),), (1,))
        ray = (0., .7071068286895752, -.7071068286895752)
        start = (50., 262.2561950683594, 100.)
        point = candidate(start, ray, plane(vertices))
        self.assertEqual(point[1], 148.02337646484375)
        self.assertTrue(contains_xz(vertices, point, DIRECT))
        self.assertEqual(Scan(mesh, ray).first(start), (None, None))
        self.assertEqual(height_at(vertices, point[0], point[2]), y)

    def test_tolerance_applies_to_fraction_difference(self):
        tri = slopes().points(0)
        self.assertTrue(contains_xz(tri, (5., 1., 5.), DIRECT))
        self.assertFalse(contains_xz(tri, (5., 1., 5.005), DIRECT))
        self.assertTrue(contains_xz(tri, (5., 1., 5.005), EPS))
        self.assertFalse(contains_xz(tri, (5., 1., 5.02), EPS))

    def test_empty_and_nonempty_receiver(self):
        matrix = ((.1, 0., 0.), (0., .25, 0.), (0., 0., .1), (0., 0., 0.))
        mesh = slopes()
        self.assertEqual(receiver(mesh, [None], matrix).grid, ())
        rec = receiver(mesh, [Contact(1, (5., 2., 4.)), None], matrix)
        self.assertEqual((rec.grid, rec.faces, rec.weight), ((0, 0, 0, 0), (0, 1), .5))


if __name__ == "__main__":
    main()
