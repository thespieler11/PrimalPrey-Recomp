from unittest import TestCase, main

from hunt_mesh import Mesh
from shadow_contacts import compare, contacts


class ContactTests(TestCase):
    def test_first_line_hit_stops_before_fallback(self):
        mesh = Mesh((1, 1), 16., ((0., 0., 0.), (9., 0., 0.), (0., 0., 9.)),
                    ((0, 1, 2),), ((0,),))
        self.assertEqual(contacts(mesh, (1., 1., 2.)), ((1., 0., 3.),))
        self.assertEqual(contacts(mesh, (12., 1., 2.)), ())

    def test_different_height_can_survive_or_be_masked(self):
        choices = ((0., 1., 0.), (0., 3., 0.))
        axis = (0., .25, -.25, 0.)
        self.assertEqual(compare([choices], axis), (.25, .75))
        self.assertEqual(compare([choices, (), ((1., 4., 5.),)], axis), (1., 1.))

    def test_enclosure_combines_extrema_from_distinct_points(self):
        choices = ((0., 0., 1.), (0., 1., 1.))
        other = ((0., 2., 2.),)
        self.assertEqual(compare([choices, other], (0., .5, -.5, 0.)), (.5, .5))
        with self.assertRaises(ValueError):
            compare([(), ()], (0., .5, -.5, 0.))


if __name__ == "__main__":
    main()
