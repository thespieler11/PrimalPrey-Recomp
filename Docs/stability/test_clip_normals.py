"""Synthetic checks for parent face degeneracy and interval coverage."""
from unittest import TestCase

from Docs.stability.clip_normals import audit, edge_pair, pair_check, rounded_check, separated


class NormalChecks(TestCase):
    def test_quadratic_changes_separating_axis(self):
        self.assertTrue(separated((4, 0), (2, 2), (0, 4), 1))
        self.assertFalse(separated((4, 0), (2, 2), (0, 4), 2))
        self.assertFalse(separated((4, 0), (2, 2), (0, 4), 1, depth=0))

    def test_zero_interior_and_endpoint(self):
        self.assertFalse(separated((1,), (-1,), (1,), 0))
        self.assertFalse(separated((1,), (1,), (0,), 0))
        self.assertTrue(separated((3,), (-1,), (3,), 0))

    def test_rounding_rechecks_both_directions_and_multiplicity(self):
        a = ((0, 0, 0), (1, 0, 0), (0, 1, 0))
        b = (a[0], a[2], a[1])
        self.assertFalse(rounded_check(a, b))
        self.assertTrue(rounded_check(a, tuple(tuple(x+1 for x in p) for p in a)))
        scale = 1 << 16
        rows = [a, a, b]
        edges = [edge_pair([tuple(x*scale for x in p) for p in row], (0, 1, 2))
                 for row in rows]
        self.assertEqual(pair_check(edges, scale, rows), (scale*scale, 2, 4, 2))

    def test_safe_small_normal_and_guardrails(self):
        a = ((0, 0, 0), (1, 0, 0), (0, 2**-20, 0))
        self.assertTrue(rounded_check(a, a))
        for row, message in ((a, 'margin'), ((a[0], (2, 0, 0), a[2]), 'edge'),
                             ((a[0], (4, 0, 0), a[2]), 'source')):
            with self.assertRaisesRegex(ValueError, message):
                audit([(0, 1, 2)], [row])
