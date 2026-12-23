from unittest import TestCase, main

from hunt_groups import counts, reduce_groups
from hunt_mesh import Mesh


class GroupTests(TestCase):
    def test_base_pass_precedes_later_layers(self):
        # Group 8 is seen in a later layer of face zero before face one in file order.
        # The converter visits every first layer before it visits that later layer.
        self.assertEqual(reduce_groups([(2, 8, 4), (8, 6), (2, 4, 3)]),
                         ((2, 8), (4, 6, 3)))

    def test_per_cell_marker_and_negative_group(self):
        self.assertEqual(reduce_groups([(-1, 0, -2), (3, 0), (3,)]), ((3,), (0,)))
        self.assertEqual(reduce_groups([(3, 0)]), ((3,), (0,)))
        self.assertEqual(reduce_groups([]), ((), ()))

    def test_missing_group_is_not_a_negative_id(self):
        for bad in ([()], [(None,)], [(True,)], [(1 << 31,)]):
            with self.assertRaises(ValueError):
                reduce_groups(bad)

    def test_input_count_uses_layers_not_distinct_textures(self):
        mesh = Mesh((3, 1), 1., (), ((0, 1, 2), (3, 4, 5)),
                    ((0, 1), (1,), ()), layers=((4, 4, 5), (4,)))
        self.assertEqual(counts(mesh), [(2, 2), (1, 0), (0, 0)])
        for layers in ((), ((),), ((1,)*128,)):
            with self.assertRaises(ValueError):
                counts(Mesh((1, 1), 1., (), ((0, 1, 2),), ((0,),), layers=layers))


if __name__ == "__main__":
    main()
