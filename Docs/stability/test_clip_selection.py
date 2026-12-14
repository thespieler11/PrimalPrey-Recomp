"""Geometry controls on artificial points only."""
from fractions import Fraction
from itertools import product
from math import hypot, sqrt
from unittest import TestCase
from unittest.mock import patch

from Docs.stability import clip_selection as cs
from Docs.stability.clip_replay import POINTS
from Docs.stability.clip_projection import f32


class SelectionTests(TestCase):
    def setUp(self):
        self.points = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (2, 2, 2), (0, 0, 0)]
        self.basis = cs.Basis(self.points, (0, 1, 2))

    def test_exact_extrapolation_envelope(self):
        self.assertEqual(self.basis.weights[3], (2, 2, 2, -5))
        values = (11, 12, 13, 10)
        self.assertEqual(self.basis.row(values), (1, 2, 3))
        error = Fraction(1, 4)
        limits = self.basis.interval(3, values, error)
        self.assertEqual(limits, (19, 25))
        for signs in product((-1, 1), repeat=5):
            a, b, c, d, e = (i*error for i in signs)
            result = 22 + 2*(a+b+c)-5*d+e
            self.assertTrue(limits[0] <= result <= limits[1])
        self.assertEqual(cs.minimum_error(self.basis, {3}, values, (0, 19)), error)
        self.assertEqual(cs.minimum_error(self.basis, {0, 1, 2}, values, (0, 19)), 0)

    def test_singular_anchors_rejected(self):
        with self.assertRaises(ValueError):
            cs.Basis(self.points, (0, 1, 4))

    def test_projection_plane_stretch_recovers_uniform_factor(self):
        for factor in (1, 5, 128):
            x = [p[0]*factor for p in self.points]
            y = [(p[1]-p[2])*factor/sqrt(2) for p in self.points]
            projected = cs.largest_stretch(self.basis.plane(x), self.basis.plane(y))
            self.assertAlmostEqual(projected, factor)
            self.assertAlmostEqual(hypot(*self.basis.row((*x[:3], x[-1]))), factor)

    def test_all_y_inputs_forward_match(self):
        fits = cs.y_inputs()
        self.assertEqual(len(fits), 108)
        for scale, triple in fits.items():
            self.assertEqual([int(f32(2*scale*n)) for n in triple], [y for _, y in POINTS])

    def test_prefix_envelope_respects_signed_wrap_and_inclusive_limit(self):
        faces = [(0, 1, 2)]

        def forced(values, scale, error=0):
            return cs.prior_rejections(self.basis, faces, values, error, (1, 0), scale)

        self.assertEqual(forced([0.5]*4, 127), 0)
        self.assertEqual(forced([0.5]*4, 129), 1)
        self.assertEqual(forced([0.5]*4, -1024), 1)
        self.assertEqual(forced([0.5]*4, 2**31, 1/128), 0)
        self.assertEqual(forced([0.3, 0.6, 0.7, 0.4], 2**31), 0)

    def test_single_transform_example_and_incompatible_control(self):
        # Identity plus (10, 10, 8), then the simple two-axis projection.
        terms = ((1/64, 1/8, 0), (0, 0, 0))
        faces = [(4, 0, 1)]*16 + [(0, 1, 2)]
        anchors = (11, 10, 10, 10)
        ys = (2/8, 3/8, 1/8)
        pairs = tuple((x*32, int(y*2048)) for x, y in zip(anchors, ys))
        args = (self.basis, faces, (0, 0, 0, 20, 20, 20), terms, 8, anchors,
                (1024, 1024), ys, 1)
        with patch.object(cs, 'POINTS', pairs):
            self.assertTrue(cs.witness(*args))
        with patch.object(cs, 'POINTS', ((999, 999), *pairs[1:])):
            self.assertFalse(cs.witness(*args))
