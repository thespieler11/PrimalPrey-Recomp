"""Synthetic tree, placement and admission cases. No private data needed."""
from struct import pack
from unittest import TestCase, main

from hunt_mesh import BLOCK, DWORD, Mesh
from terrain_models import (PREFIX, Extent, admissions, changed_pairs, choices, extent,
                            intervals, investigate, probe_distances, reference)


def string(s):
    return pack("<H", len(s))+s


def tree(edge=2., flag=2, top=6., bad_face=False, tag=None):
    # File Y is deliberately large. Frame 1 and a non-drawable group have higher Z.
    faces = [(0, 1, 2, 0), (0, 2, 3, 0), (4, 5, 6, 1), (0, 4, 8 if bad_face else 7, 2)]
    header = pack("<4sI7H", b"SSMO", 1, 8, len(faces), 1, 2, 1, 3, int(tag is not None))
    data = header+b"".join(pack("<3H26xH2x", *face) for face in faces)
    data += pack("<I", 0)+string(b"sprite")
    for z in (top, 90.):
        data += bytes(8)+string(b"frame")+bytes(3)
        points = ((0, 0, 0), (0, 4, 0), (edge, 0, 0), (0, -4, 0), (3, 11, z),
                  (0, 100, -2), (3, 0, -4), (0, 0, 80))
        data += b"".join(pack("<3f", *p) for p in points)
    data += pack("<8xH", 1)+string(b"Default")+pack("<Hf", 1, .3)
    for key, value in ((b"Normal", 8), (b"leaf", flag), (b"other", 16)):
        data += pack("<II", value, 0)+string(key)+pack("<HH", 0, 0)
    if tag is not None:
        data += bytes(1)+string(tag)+string(b"yes")
    return data


def tables():
    # A direct sprite precedes a model. The alternate choices name only the sprite.
    keys = DWORD.pack(1)+string(b"direct")+DWORD.pack(1)+string(b"Models\\Trees\\Models\\Oak.SSM")
    rows = DWORD.pack(1)+pack("<H5x5B5B5H5H58xH", 3, 1, 2, 50, 70, 80, 2, 3, 50, 73, 90,
                              0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 2)+bytes(16)
    return BLOCK.pack(12, 0, len(keys))+keys+BLOCK.pack(13, 0, len(rows))+rows


class TreeTests(TestCase):
    def test_frame_zero_drawable_file_z_over_shared_edge(self):
        model = extent(tree(flag=0x12))
        self.assertEqual(model, Extent(6., -4., 2., 2))
        self.assertEqual(model.table(16.), 48.)
        self.assertEqual(model.radius(16., 85), 16.)

    def test_zero_floor_and_nonfinite_rejection(self):
        self.assertEqual(extent(tree(top=-1.)).top, 0.)
        with self.assertRaises(ValueError):
            extent(tree(top=float("nan")))

    def test_unknown_geometry_and_preprocessing(self):
        for data in (tree(edge=0.), tree(flag=16), tree(bad_face=True), tree()[:-1],
                     tree()+b"x", tree(tag=b"PreShell"), tree(tag=b"VertCompress")):
            with self.assertRaises(ValueError):
                extent(data)

    def test_bad_scale(self):
        model = extent(tree())
        for scale, size in ((0., 128), (float("nan"), 5), (1., 256), (1., -1), (1., .5)):
            with self.assertRaises(ValueError):
                model.radius(scale, size)

    def test_primary_only_preserves_gaps_and_direct_offset(self):
        key = PREFIX+b"oak.ssm"
        rows = choices(tables(), {key: extent(tree())})
        self.assertEqual(rows[key], {50, 70, 71, 72})
        self.assertEqual(intervals(rows[key]), [(50, 50), (70, 72)])
        with self.assertRaises(ValueError):
            choices(tables(), {})

    def test_strict_distance_and_cell_order(self):
        points = ((99., 0., 0.), (99., 3., 4.), (151., 0., 0.))
        mesh = Mesh((2, 1), 100., points, ((0, 1, 2),), ((0,), (0,)), (7,))
        probes = probe_distances(mesh, reference)
        self.assertEqual(probes, ([5.], [52.]))
        rows = admissions(probes, Extent(255., 0., 1., 1), 1., [5, 6, 52, 53])
        self.assertEqual(rows, {5: (0, 0), 6: (1, 0), 52: (1, 0), 53: (1, 1)})

    def test_canceling_admissions_still_reported(self):
        points = ((0., 0., 0.), (3., 0., 4.), (4., 0., 0.))
        mesh = Mesh((1, 1), 256., points, ((0, 1, 2),), ((0,),), (7,))
        model = Extent(255., 0., 1., 1)
        def swapped(square):
            return 9.-reference(square)
        pairs = changed_pairs(mesh, {"tree": model}, {"tree": [4, 5, 6]}, 1., swapped)
        self.assertEqual(pairs, {("tree", 5)})
        rows = list(investigate(mesh, model, 1., 5, (swapped, reference)))
        self.assertEqual([row[1] for row in rows], [1, 2])
        self.assertEqual(rows[0][-1], 255)
        self.assertLess(rows[0][-2], 255)
        self.assertEqual(rows[1][-2], 255)


if __name__ == "__main__":
    main()
