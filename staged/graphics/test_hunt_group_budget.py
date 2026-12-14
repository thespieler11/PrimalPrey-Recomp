from unittest import TestCase, main

from hunt_conversion import Conversion
from hunt_group_budget import compare, index_bound, load, selected, signed_bases_fit, vertex_capacity
from hunt_mesh import Mesh
from hunt_pitch import trig


class BudgetTests(TestCase):
    def test_shared_groups_visited_once_before_filter(self):
        result = Conversion((), (((0,), (1,)), ((0, 2), (1,))), ((3, 1), (5, 3), (4, 2)), 0, 0)
        seen = selected(result, (0, 1))
        self.assertEqual(load(result, seen, {0, 1}), (3, 2, 8, 4, 12))

    def test_exact_capacity_requires_growth(self):
        self.assertEqual(vertex_capacity(8191), 8192)
        self.assertEqual(vertex_capacity(8192), 16384)
        self.assertEqual(vertex_capacity(16384), 32768)
        with self.assertRaises(ValueError):
            vertex_capacity(-1)

    def test_order_independent_index_bound(self):
        self.assertEqual(index_bound(((3, 1), (4, 2), (7, 5))), 1450*15//7)
        for bad in ((), ((0, 1),), ((1451, 1),), ((15, 14),)):
            with self.assertRaises(ValueError):
                index_bound(bad)

    def test_signed_base_is_checked_before_the_copy(self):
        self.assertTrue(signed_bases_fit(2, 32764))
        self.assertFalse(signed_bases_fit(2, 32765))
        self.assertTrue(signed_bases_fit(10923))
        self.assertFalse(signed_bases_fit(10924))

    def test_clipped_face_can_survive_through_another_cell(self):
        result = Conversion(((0, 1),), (), (), 0, 0)
        def case(code, merged):
            mesh = Mesh((2, 1), 1., ((1., 0., .5), (1., 1., .5), (1.5, 0., .8)),
                        ((0, 1, 2),), ((), (0,)), (code,))
            return compare(mesh, result, mesh.links(), {1}, (0., 0., 0.), 0, 0, trig,
                           ((0, 0, 1, 0),), {0}, {0}, {0}, merged, {0, 1})
        self.assertEqual(case(7, {0, 1}), ([True, True, True, False], []))
        self.assertEqual(case(2, {0}), ([True, True, False, False], []))
        self.assertEqual(case(7, {0}), ([True]*4, [(0, [1])]))


if __name__ == "__main__":
    main()
