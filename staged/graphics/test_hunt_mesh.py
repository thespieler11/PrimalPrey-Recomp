from struct import pack
from unittest import TestCase, main

from hunt_mesh import Mesh, read_cells, read_faces


class MeshTests(TestCase):
    def test_file_order_x_outer_and_z_inner(self):
        data = pack("<I", 6)+b"".join(pack("<HI", 1, i) for i in range(6))
        self.assertEqual(read_cells(data, (3, 2)), ((0,), (2,), (4,), (1,), (3,), (5,)))

    def test_cell_list_validation(self):
        good = pack("<IHI", 1, 1, 0)
        for bad in (good[:4], good[:-1], good+b"\0", pack("<IHII", 1, 2, 5, 5)):
            with self.assertRaises(ValueError):
                read_cells(bad, (1, 1))

    def test_multiple_layers_and_trailer(self):
        def face(n):
            return (pack("<BBI", 1, 67, 3) +
                    b"".join(pack("<I3B", i, 0, 1, 2) for i in (1, 0, 2)) +
                    bytes([n]) + n*(pack("<H", 1)+pack("<ffB", .1, .2, 255)*3))

        data = pack("<I", 2)+face(3)+face(1)+b"\x02"
        self.assertEqual(read_faces(data, 3), ((1, 0, 2), (1, 0, 2)))
        for bad in (data[:-1], data[:-3], data+b"\0"):
            with self.assertRaises(ValueError):
                read_faces(bad, 3)
        with self.assertRaises(ValueError):
            read_faces(data, 2)

    def test_shared_triangle_and_unlinked_outlier(self):
        vertices = ((.5, 8., .5), (1.5, 3., .1), (.5, 2., .9),
                    (3., 0., 2.), (3., 0., 3.), (2., 0., 3.))
        faces = ((0, 1, 2), (3, 4, 5))
        mesh = Mesh((2, 1), 1., vertices, faces, ((0,), (0,)))
        self.assertEqual(mesh.verify(), [{0, 1}, set()])
        with self.assertRaises(ValueError):
            Mesh(mesh.size, mesh.step, vertices, faces, ((0,), ())).verify()


if __name__ == "__main__":
    main()
