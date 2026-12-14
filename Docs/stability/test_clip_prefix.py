"""Check the connectivity test independently by assigning actual X values."""
from itertools import combinations_with_replacement, product
from struct import pack
from unittest import TestCase

from clip_prefix import earlier_connection, prefix, REQUIRED
from clip_replay import first_ordinal_read, POINTS


class PrefixTests(TestCase):
    def test_signed_prefix_and_extent(self):
        raw = bytes(REQUIRED-12) + pack('<3i', -1, 1, 372)
        self.assertEqual(prefix(raw)[608], (-1, 1, 372))
        for changed in (raw[:-1], raw+b'x'):
            with self.assertRaises(ValueError):
                prefix(changed)

    def test_chain_without_shared_final_edge(self):
        self.assertEqual(earlier_connection([(2, 3, 4), (0, 5, 4), (0, 1, 2)]),
                         [(2, 0, 4), (4, 1, 0)])
        self.assertIsNone(earlier_connection([(2, 3, 4), (0, 5, 1), (0, 1, 2)]))

    def test_wrapping_address_aliases(self):
        stride_alias = 1 << 29
        self.assertEqual(earlier_connection([(2-stride_alias, 1, 5), (0, 1, 2)]),
                         [(2, 0, 1)])
        for invalid in ([], [(1, 2)], [(0, stride_alias, 1)], [(4, 4, 1)]):
            with self.assertRaises(ValueError):
                earlier_connection(invalid)

    def test_against_actual_edge_decisions(self):
        # Every pair of unordered earlier faces on five IDs, degenerate
        # faces included. For the two free IDs try both strict sides of U.
        forms = list(combinations_with_replacement(range(5), 3))
        fixed = tuple(p[0] for p in POINTS)
        for f, g in product(forms, repeat=2):
            possible = False
            for other in product((126, 128), repeat=2):
                xs = fixed + other
                if all(first_ordinal_read(tuple(xs[i] for i in face), 127) is None
                       for face in (f, g)):
                    possible = True
                    break
            self.assertEqual(earlier_connection([f, g, (0, 1, 2)]) is None, possible)
