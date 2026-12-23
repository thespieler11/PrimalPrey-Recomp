from unittest import TestCase, main

from hunt_faces import camera_space, clip, in_map, planes, surface, unselected
from hunt_mesh import Mesh
from hunt_pitch import Scene, corners
from hunt_view import View


class FaceTests(TestCase):
    def test_height_interpolation(self):
        triangle = ((0., 0., 0.), (2., 4., 0.), (0., 2., 2.))
        self.assertAlmostEqual(surface(triangle, .5, .5), 1.5)
        self.assertAlmostEqual(surface(triangle[::-1], .5, .5), 1.5)
        self.assertIsNone(surface(triangle, 1.5, 1.5))
        wall = ((0., 1., 0.), (0., 0., 0.), (0., 1., 2.))
        self.assertIsNone(surface(wall, 0., 0.))

    def test_shared_face_survives_through_selected_neighbor(self):
        mesh = Mesh((2, 1), 1., (), ((0, 1, 2), (0, 2, 3)), ((0,), (0, 1)))
        self.assertEqual(unselected(mesh, mesh.links(), {0}, {0, 1}), {1})
        self.assertEqual(unselected(mesh, mesh.links(), {1}, {0, 1}), set())

    def test_clipping_when_all_vertices_outside(self):
        shape = ((-2., 1., -1.), (3., 1., -1.), (.5, 1., 4.))
        result = in_map(shape, (1, 1))
        self.assertEqual(len(result), 4)
        for x, y, z in result:
            self.assertTrue(0 <= x <= 1 and 0 <= z <= 1)
            self.assertEqual(y, 1.)

    def test_near_far_and_side_rejections(self):
        scene = Scene((64, 64), 1., 22, 55., 1., 10.)
        sides = planes(View(55., 16/9), scene)
        for point in ((0, 0, .9), (0, 0, 11), (5, 0, 2), (-5, 0, 2),
                      (0, 5, 2), (0, -5, 2)):
            self.assertFalse(clip([point], sides))
        for point in ((0, 0, 1), (0, 0, 10)):
            self.assertTrue(clip([point], sides))

    def test_camera_transform_with_offset(self):
        eye = 32., 2., 4.
        view = View(55., 16/9)
        verts = corners(view, 1., 1267., 256., -45, 180, 15)
        world = [tuple(a+b for a, b in zip(p, eye)) for p in verts]
        for i, (_, _, depth) in enumerate(camera_space(world, eye, -45, 180, 15)):
            self.assertAlmostEqual(depth, (1267 if i & 4 else 1)/256)


if __name__ == "__main__":
    main()
