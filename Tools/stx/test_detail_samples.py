"""Synthetic STEX material and stage checks. No game files required."""
from dataclasses import replace
from math import log2
from pathlib import Path
from struct import pack
import sys
from unittest import TestCase, main

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "staged/graphics"))
import stx
from detail_samples import coordinates, detail_lod, mapped, measure, modulate, vertex_rgb
from mip_review import Review
from test_mapped_mips import fixture


class DetailTests(TestCase):
    def test_material_and_descriptor_do_not_collide(self):
        def tag(value):
            return pack("<H11sH", 11, b"TXT-RepeatU", len(value))+value
        header = pack("<4sI8xIII4xII4s", b"STEX", 1, 1, 1, 1, 1, 0, b"STEX")+tag(b"36.0")
        header += pack("<H3sII1104xH", 3, b"888", 1, 1, 1)+tag(b"1")
        blob = header+pack("<III16xII", 1, 1, 3, len(header)+36, 0xffffffff)+b"abc"
        layout = stx.parse(blob)
        self.assertEqual(layout.material_tags, {b"TXT-RepeatU": b"36.0"})
        self.assertEqual(layout.tags, {b"TXT-RepeatU": b"1"})
        self.assertEqual(stx.pack(stx.unpack(blob).__getitem__), blob)

    def test_vertex_rounding_before_interpolation_and_wrap(self):
        corners = [(-1.2, .1), (2., .2), (1., .5)]
        base, detail = coordinates(corners, (36., 36.))
        self.assertLess(detail[0, 0], 0)
        self.assertEqual(detail[3, 0], (float(np.float32(-1.2)*np.float32(36))+72)/2)
        self.assertNotEqual(base[3, 0]*36, detail[3, 0])
        for bad in ((0., 1.), (1., -2.), (1., float("nan"))):
            with self.assertRaises(ValueError):
                coordinates(corners, bad)

    def test_footprint_relative_to_authored_width(self):
        self.assertEqual(detail_lod(-1., 256, 64, (36., 36.)), log2(9)-1)
        with self.assertRaises(ValueError):
            detail_lod(0., 256, 64, (36., 18.))

    def test_double_multiply_saturates(self):
        actual = modulate(np.array([170., 155., 93.]), np.array([255., 127.5, 0.]))
        np.testing.assert_allclose(actual, [255., 155., 0.])

    def test_vertex_color_matches_packed_products(self):
        rgb = np.array([[x, 255-x, x ^ 127] for x in range(256)], dtype="u1")
        for weight, level in ((0, 0), (128, 0), (128, 127), (128, 255), (255, 0)):
            factor = 255-weight*(255-level)//256
            expected = []
            for r, g, b in rgb.tolist():
                value = ((((r << 16)*factor & 0xff0000ff) |
                          ((g << 8)*factor & 0xff0000) | b*factor) >> 8)
                expected.append([value >> 16, value >> 8 & 255, value & 255])
            np.testing.assert_array_equal(vertex_rgb(rgb, weight, level), expected)
        for invalid in ((-1, 0), (1, 256), (1., 1)):
            with self.assertRaises(ValueError):
                vertex_rgb(rgb, *invalid)

    def test_alpha_stays_separate_and_distance_stays_authored(self):
        mesh = fixture()
        self.assertIsNone(mapped(mesh, "cracked_mud2", (1., 1.)))
        mesh = replace(mesh, textures=(mesh.textures[0], "GroundTexture-cracked_mud2--24-0"))
        repeat = (1., 1.)
        layer = mapped(mesh, "cracked_mud2", repeat)
        pilot = Review((np.full((1, 1, 3), 30, dtype="u1"),), np.full((2, 2, 3), 70, dtype="u1"))
        detail = Review((np.full((1, 1, 3), 255, dtype="u1"),), None)
        close = measure(layer, pilot, detail, repeat, -1)
        self.assertAlmostEqual(close["detail_only"], 30*100/255)
        self.assertAlmostEqual(close["pilot_alone"], 40*100/255)
        self.assertAlmostEqual(close["pilot_detail"], 80*100/255)
        for lod in (0., .75, 5.):
            far = measure(layer, pilot, detail, repeat, lod)
            self.assertEqual(far["pilot_detail"], 0.)
            self.assertAlmostEqual(far["detail_only"], 30*100/255)


if __name__ == "__main__":
    main()
