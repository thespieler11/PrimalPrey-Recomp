from struct import pack
from unittest import TestCase, main

from hunt_conversion import adjacency, convert, intermediates, partition
from hunt_mesh import Mesh, decode_faces

KEY = (7, True, 0)


def fixture(rgb=b"abc", alpha=255, u=0., normal=1.):
    # Different source indices on opposite sides of a common edge.
    vertices = tuple((x, y, 0., 0., 0., normal if i == 3 else 1.)
                     for i, (x, y) in enumerate(((0, 0), (1, 0), (0, 1),
                                                (1, 0), (0, 0), (1, 1))))
    data = pack("<I", 2)
    for start in (0, 3):
        data += pack("<BBI", 0, 7, 3)
        for i in range(start, start+3):
            data += pack("<I", i)+(rgb if i == 3 else b"abc")
        data += pack("<BH", 1, 0)
        for i in range(start, start+3):
            data += pack("<ffB", u if i == 3 else 0., 0., alpha if i == 3 else 255)
    data += b"\x02"
    faces, codes, layers = decode_faces(data, len(vertices))
    return Mesh((2, 1), 1., vertices, faces, ((0, 1), (1,)), codes, ("a",), layers, data)


class ConversionTests(TestCase):
    def test_reversed_edge_and_per_cell_order(self):
        result = convert(fixture(u=-0.))
        self.assertEqual(result.sizes, ((4, 2),))
        self.assertEqual(result.faces, ((0,), (0,)))
        self.assertEqual(result.cells, (((0,), ()), ((0,), ())))

    def test_seams_split_identical_positions(self):
        for change in (dict(rgb=b"abd"), dict(alpha=254), dict(u=1.e-8), dict(normal=-1.)):
            self.assertEqual(convert(fixture(**change)).faces, ((0,), (1,)))
        with self.assertRaises(ValueError):
            list(intermediates(fixture(u=float("nan"))))

    def test_code_pass_and_texture_are_separate(self):
        for key in ((3, True, 0), (7, False, 0), (7, True, 2)):
            records = [(KEY, (1, 2, 3)), (key, (2, 1, 4))]
            links, _ = adjacency(records)
            self.assertEqual(links[0][0] == -1, key[2] != 0)
            self.assertEqual(partition(records, links)[0], [0, 1])

    def test_three_arms_stop_at_four_hops(self):
        records = [(KEY, (0, 1, 2))]
        for j in range(3):
            a, b = j, (j+1) % 3
            for i in range(5):
                c = len(records)+2
                records.append((KEY, (a, b, c)))
                a, b = b, c
        links, _ = adjacency(records)
        self.assertEqual(partition(records, links)[1],
                         [(0, 1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 13, 14), (5,), (10,), (15,)])

    def test_extra_hits_keep_the_first_owner(self):
        records = [(KEY, (0, 1, v)) for v in (2, 3, 4)]
        links, extra = adjacency(records)
        self.assertEqual(extra, 1)
        self.assertEqual([row[0] for row in links], [6, 0, 0])
        self.assertEqual(partition(records, links)[1], [(0, 2), (1,)])

    def test_collapsed_triangle_must_be_isolated(self):
        records = [(KEY, (0, 0, 1))]
        self.assertEqual(partition(records, adjacency(records)[0])[1], [(0,)])
        with self.assertRaises(ValueError):
            adjacency(records+[(KEY, (0, 1, 2))])


if __name__ == "__main__":
    main()
