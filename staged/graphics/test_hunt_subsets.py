from struct import pack
from unittest import TestCase, main

from hunt_mesh import Mesh, decode_faces, read_textures
from hunt_subsets import bounds, classify, flags, water_index


class SubsetTests(TestCase):
    def test_height_comparisons(self):
        base = (3., 6.)
        self.assertEqual(classify(base, None), 0)
        self.assertIsNone(classify(None, (4., 4.)))
        self.assertEqual(classify(base, (0., 3.)), 0)
        self.assertEqual(classify(base, (3., 7.)), 1)
        self.assertEqual(classify(base, (6., 6.)), 2)
        self.assertEqual(classify((2., 2.), (2., 2.)), 0)

    def test_mode_one_starts_at_second_corner(self):
        vs = tuple((0., y, 0.) for y in (-10, 2, 4, 1, 1, 1))
        mesh = Mesh((1, 1), 1., vs, ((0, 1, 2), (3, 4, 5)), ((0, 1),), (7, 67))
        self.assertEqual(list(flags(mesh)), [0])
        self.assertEqual(list(flags(mesh, first_corner=0)), [1])

    def test_unresolved_cell_and_optional_carry(self):
        vs = tuple((0., y, 0.) for y in (1, 1, 2, 4, 4, 4))
        mesh = Mesh((3, 1), 1., vs, ((0, 1, 2), (3, 4, 5)), ((1,), (0,), (1,)), (7, 67))
        self.assertEqual(list(flags(mesh)), [None, 0, None])
        self.assertEqual(list(flags(mesh, carry=True)), [None, 0, 2])
        self.assertEqual(bounds((0, 1, 2), (None, 0, 2)), (1, 2))

    def test_layer_names_and_codes(self):
        names = pack("<HH", 2, 1)+b"A"+pack("<H", 2)+b"BC"
        self.assertEqual(read_textures(names), ("A", "BC"))
        for data in (names[:-1], names+b"X", b""):
            with self.assertRaises(ValueError):
                read_textures(data)
        header = pack("<IBBI", 1, 1, 0x43, 3)
        corners = b"".join(pack("<I3x", i) for i in (0, 1, 2))
        payload = header + corners + pack("<BH27xB", 1, 5, 2)
        self.assertEqual(decode_faces(payload, 3), (((0, 1, 2),), (67,), ((5,),)))

    def test_water_association_checked_both_ways(self):
        names = ("other", "GroundTexture-water--24-0")
        def model(codes, layers):
            return Mesh((1, 1), 1., (), (), (), codes, names, layers)

        self.assertEqual(water_index(model((7, 67), ((0,), (1,)))), 1)
        for code, layer in ((7, (1,)), (67, (0,)), (67, (1, 0))):
            with self.assertRaises(ValueError):
                water_index(model((code,), (layer,)))


if __name__ == "__main__":
    main()
