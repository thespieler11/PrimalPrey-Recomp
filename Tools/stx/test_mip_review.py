"""Synthetic mip and fallback tests. No game assets or inference required."""
from hashlib import sha256
from io import BytesIO
from struct import pack
from unittest import TestCase, main
from unittest.mock import patch

import numpy as np
from PIL import Image

from mip_review import PILOTS, Review, bilinear, pan, reference, review
from stx import parse


def source():
    header = pack("<4sI8xIII4xII4s", b"STEX", 1, 2, 1, 2, 0, 1, b"STEX")
    header += pack("<3H8f", 0, 4, 0, 1, 0, 0, 0, 0, 1, 1, 1)
    header += pack("<H3sII1104xH", 3, b"888", 2, 1, 0)
    pos = len(header)+72
    header += pack("<III16xII", 2, 1, 6, pos, 0xffffffff)
    header += pack("<III16xII", 1, 1, 3, pos+6, 0xffffffff)
    return header+bytes((0, 0, 128, 128, 0, 0, 0, 128, 0))


def tile(mode="RGB", size=(4, 2)):
    data = BytesIO()
    Image.new(mode, size, "white").save(data, "PNG")
    return data.getvalue()


def pair(blob, png):
    pin = sha256(blob).hexdigest(), sha256(png).hexdigest()
    return patch.dict(PILOTS, {"fixture": pin}, clear=True)


class ReviewTests(TestCase):
    def test_missing_or_mismatched_files(self):
        blob, png = source(), tile()
        with pair(blob, png):
            self.assertIsNone(review(blob+b"x", png))
            for data in (None, b"bad", png[:-1]):
                original = review(blob, data)
                self.assertIsNone(original.extra)
                self.assertEqual(len(original.authored), 2)
                self.assertEqual(tuple(original.sample(.25, .5, -1.)), (128, 0, 0))

    def test_reject_alpha_or_wrong_size(self):
        blob = source()
        for png in (tile("RGBA"), tile(size=(2, 2))):
            with pair(blob, png):
                self.assertIsNone(review(blob, png).extra)

    def test_authored_chain_and_near_transition(self):
        blob, png = source(), tile()
        with pair(blob, png):
            chain = review(blob, png)
        self.assertEqual(tuple(chain.sample(.25, .5, -2)), (255, 255, 255))
        self.assertEqual(tuple(chain.sample(.25, .5, -.5)), (191.5, 127.5, 127.5))
        self.assertEqual(tuple(chain.sample(.25, .5, .5)), (64, 64, 0))
        self.assertEqual(tuple(chain.sample(.25, .5, 2)), (0, 128, 0))
        layout = parse(blob)
        for lod in (0, .25, .5, .75, 1., 9.):
            for uv in (-1.25, -.125, 0., .25, 1.25):
                np.testing.assert_array_equal(chain.sample(uv, uv, lod),
                                              reference(blob, layout, uv, uv, lod))

    def test_seam_and_repeated_uv(self):
        rgb = np.array([[[10, 20, 30], [90, 80, 70]]], dtype="u1")
        for u in (-1., 0., 1.):
            self.assertEqual(tuple(bilinear(rgb, u, 0.)), (50, 50, 50))
        self.assertEqual(tuple(bilinear(rgb, -.25, 11.)), (90, 80, 70))
        with self.assertRaises(ValueError):
            Review((rgb,), None).sample(0., 0., float("nan"))

    def test_quarter_step_includes_wrap(self):
        chain = Review((np.array([[[0]*3, [100]*3]], dtype="u1"),), None)
        self.assertEqual(list(pan(chain)), [("X", 25., 25., 25.), ("Y", 0., 0., 0.)])


if __name__ == "__main__":
    main()
