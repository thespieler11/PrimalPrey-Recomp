"""Synthetic ZON records against the optional NumPy sampler."""
from pathlib import Path
from struct import pack
import sys
from unittest import TestCase, main

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "staged/graphics"))
from hunt_mesh import Mesh, decode_faces
from mapped_mips import report, samples
from mip_review import Review


def fixture():
    vertices = ((0., 0., 0.), (1., 0., 0.), (0., 0., 1.))
    data = pack("<IBBI", 1, 0, 7, 3)
    for index in range(3):
        data += pack("<I3B", index, 255, 255, 255)
    data += pack("<B", 2)
    for layer in (0, 1):
        data += pack("<H", layer)
        for i in range(3):
            data += pack("<ffB", (-1., 2., 0.)[i], .5, i*100 if layer else 255)
    data += b"\x02"
    faces, codes, layers = decode_faces(data, 3)
    names = ("GroundTexture-wall_sides--24-0", "GroundTexture-cracked_mud--24-0")
    return Mesh((1, 1), 1., vertices, faces, ((0,),), codes, names, layers, data)


class MappedTests(TestCase):
    def test_similar_name_is_not_a_match(self):
        self.assertEqual(list(samples(fixture(), "cracked_mud2")), [])

    def test_interpolate_unwrapped_and_include_later_layer(self):
        face, index, u, v, alpha, weight = next(samples(fixture(), "wall_sides"))
        self.assertEqual((face, index), (0, 0))
        self.assertEqual(u[3], .5)
        self.assertAlmostEqual(u[6], 1/3)
        self.assertAlmostEqual(v[6], .5)
        self.assertAlmostEqual(alpha[6], 255.)
        self.assertAlmostEqual(weight[6], 1-100/255)

    def test_mapped_constant_difference(self):
        pilot = Review((np.zeros((1, 1, 3), dtype="u1"),), np.full((2, 2, 3), 255, dtype="u1"))
        result = report(fixture(), "wall_sides", pilot)
        self.assertEqual((result["triangles"], result["linked"], result["probes"]), (1, 1, 7))
        self.assertEqual(result["raw_mean"], 255.)
        self.assertAlmostEqual(result["weighted_mean"], 155.)


if __name__ == "__main__":
    main()
