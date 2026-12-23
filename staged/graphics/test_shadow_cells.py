from unittest import TestCase, main

from hunt_mesh import Mesh
from shadow_cells import alternatives, cell, centroids, intersections, study


def fixture():
    return Mesh((1, 2), 4., ((0., 0., 4.), (3., 0., 4.), (0., 0., 7.)),
                ((0, 1, 2),), ((), (0,)))


class ShadowCellTests(TestCase):
    def test_line_keeps_both_parameter_signs(self):
        mesh = fixture()
        for h in (2., -2., 0.):
            self.assertEqual(list(intersections(mesh, 1, (1., h, 5.-h))), [(0, -h)])
        for point in ((1., 425., -420.), (3., 0., 6.)):
            self.assertFalse(list(intersections(mesh, 1, point)))

    def test_absent_target_can_have_a_different_hit(self):
        mesh = fixture()
        extra = ((0., 3., 1.), (3., 3., 1.), (0., 3., 4.))
        other = Mesh(mesh.size, mesh.step, mesh.vertices+extra, ((0, 1, 2), (3, 4, 5)), ((1,), (0,)))
        self.assertEqual(alternatives(other, centroids(mesh), 2.), ({1: 1}, (0, ((1, 1.),))))

    def test_distance_moves_start_off_target_list(self):
        mesh = fixture()
        targets = tuple(centroids(mesh))
        self.assertEqual(targets, ((0, 1., 5.),))
        self.assertEqual(study(mesh, targets, 0), ({"listed": 1}, None))
        self.assertEqual(study(mesh, targets, 2), ({"absent": 1}, (0, 0, 1)))
        self.assertEqual(study(mesh, targets, 10), ({"out": 1}, None))

    def test_negative_truncation_and_upper_boundary(self):
        mesh = fixture()
        self.assertEqual(cell(mesh, 2, -3.75), 0)
        self.assertIsNone(cell(mesh, 2, -4))
        self.assertIsNone(cell(mesh, 2, 8))

    def test_conditional_endpoint_is_a_separate_list(self):
        mesh = fixture()
        counts, _ = study(mesh, centroids(mesh), 2., endpoint=True)
        self.assertEqual(counts, {"off-grid": 1})
        wide = Mesh((1, 4), 300., (), (), ((4,), (), (), (0,)))
        counts, _ = study(wide, [(0, 5., 901.)], 2., endpoint=True)
        self.assertEqual(counts, {"other faces": 1})

    def test_duplicate_links_count_once(self):
        m = fixture()
        mesh = Mesh(m.size, m.step, m.vertices, m.faces, ((0,), (0,)))
        self.assertEqual(study(mesh, centroids(mesh), 2), ({"listed": 1}, None))

    def test_clipped_vertical_parallel_and_outside_centroids(self):
        for end in ((0, 2, 0), (0, -1, 1), (0, 0, -6)):
            mesh = Mesh((1, 1), 4., ((0, 0, 0), (1, 0, 0), end), ((0, 1, 2),), ((0,),))
            self.assertFalse(list(centroids(mesh)))

    def test_bad_distance(self):
        for h in (-1., float("nan"), 425.):
            with self.assertRaises(ValueError):
                study(fixture(), (), h)


if __name__ == "__main__":
    main()
