"""Invented inputs for the December tuple and upper-edge controls."""
from struct import pack
from unittest import TestCase

from Docs.stability.clip_pose import intervals, upper_faces, width_bands
from Docs.stability.clip_projection import signed_low
from Docs.stability.clip_tuples import Group, compare_points, occurrences, reconstruct, scratch_prefix


def record(*values):
    return pack('<8x6f4x', *values)


class TupleTests(TestCase):
    def test_scratch_restarts_at_zero_and_keeps_written_suffix(self):
        long = Group([], [], [(1, 0., 0.), (2, 0., 0.)])
        short = Group([], [], [(3, 0., 0.)])
        self.assertEqual(scratch_prefix([long, short]), pack('<I8xI8x', 3, 2))
        self.assertEqual(scratch_prefix([short, long]), long.buffers()[1])

    def test_reuse_within_group_and_restart_after_interleaving(self):
        a = record(0, 1, 1, 0, -0.0, 1)
        b = record(0, 1, 1, 0, 0, 2)
        faces = [(0, 1, 2, group) for group in (0, 1, 0)]
        groups = [[(1, 2, 1), (1, 2, 1)], [(2, 2, 2)]]
        g, h = reconstruct(a+a+b, faces, groups)
        self.assertEqual(g.faces, [0, 2])
        self.assertEqual(g.indices, [0, 1, 0, 0, 1, 2])
        self.assertEqual(h.indices, [0, 1, 0])
        self.assertEqual(tuple(map(len, g.buffers())), (12, 36))
        self.assertEqual(h.tuples[0], (2, 0, 1))

    def test_exact_capacity_and_empty_group(self):
        a = record(0, 0, 0, 0, 0, 0)
        g, h = reconstruct(a, [(0, 1, 2, 0)], [[(0, 1, 2)], []])
        self.assertEqual(tuple(map(len, g.buffers())), (6, 36))
        self.assertEqual(h.buffers(), (b'', b''))

    def test_flush_control_and_nonfinite_rejection(self):
        faces = [(0, 1, 2, 0)]
        groups = [[(0, 0, 0)]]
        a = record(0, 0, 2**-149, 0, 0, 0)
        self.assertEqual(next(reconstruct(a, faces, groups)).indices, [0, 1, 0])
        self.assertEqual(next(reconstruct(a, faces, groups, flush=True)).indices, [0, 0, 0])
        for bad in (float('inf'), float('nan')):
            with self.assertRaises(ValueError):
                list(reconstruct(record(0, bad, 0, 0, 0, 0), faces, groups))

    def test_reject_truncation_and_unmapped_groups(self):
        for raw, g, ids in ((bytes(35), 0, [[(0, 1, 2)]]), (bytes(36), -1, [[]]),
                            (bytes(36), 0, [[(0, 1, 2)], [(3, 4, 5)]])):
            with self.assertRaises(ValueError):
                list(reconstruct(raw, [(0, 1, 2, g)], ids))

    def test_no_cross_descriptor_match_and_duplicate_virtual_ranges(self):
        data = b'ABCABC'
        self.assertEqual(occurrences(data, [(0, 2, 0), (2, 4, 2)], b'ABC', 2), 0)
        self.assertEqual(occurrences(data, [(8, 3, 0), (8, 3, 3)], b'ABC', 4), 1)
        self.assertEqual(occurrences(data, [(9, 6, 0)], b'ABC', 4), 1)

    def test_ordered_matches_are_distinct_from_equal_points(self):
        pairs = [(1, 1), (2, 2), (1, 1), (3, 3)]
        observed = [pairs[i] for i in (0, 1, 3)]
        self.assertEqual(compare_points([2, 3, 1], pairs, observed), (1, [[0, 2], [1], [3]]))
        with self.assertRaises(ValueError):
            compare_points([-1, 0, 0], pairs, observed)

    def test_independent_upper_edges_and_equality(self):
        pairs = [(0, 1), (126, 2), (127, 3), (128, 4)]
        faces = [(0, 1, 1), (2, 1, 0), (1, 3, 0), (3, 3, 3)]
        self.assertEqual(upper_faces(faces, pairs, 10, 127),
                         [(11, 1, 0x528DCA), (12, 1, 0x528DDF)])

    def test_threshold_partition_against_every_width(self):
        faces = [(0, 1, 2), (3, 1, 2), (2, 0, 3)]

        def raw(i, width):
            return (width-1)*(1, 2, 2**23, 2**24)[i]

        seen = []
        for a, b, hits, negative in width_bands(faces, raw, maximum=256):
            for width in range(a, b+1):
                seen.append(width)
                pairs = [(signed_low(raw(i, width)), 0) for i in range(4)]
                self.assertEqual(hits, upper_faces(faces, pairs, 592, 127))
                self.assertEqual(negative, {i for i, p in enumerate(pairs) if p[0] < 0})
        self.assertEqual(seen, list(range(1, 257)))
        self.assertEqual(intervals([(1, 1), (2, 3), (5, 7)]), [(1, 3), (5, 7)])

    def test_negative_scale_wrap_and_exact_limits(self):
        faces = [(0, 1, 2)]
        values = [0, 1, 2**31, 2**31+1, 2**32-128, 2**32-127, 2**32-126]

        def raw(i, k):
            return values[min(k-1+i, len(values)-1)]

        seen = []
        for a, b, hits, negative in width_bands(faces, raw, maximum=len(values), negate=True):
            for k in range(a, b+1):
                seen.append(k)
                pairs = [(signed_low(-raw(i, k)), 0) for i in range(3)]
                self.assertEqual(hits, upper_faces(faces, pairs, 592, 127))
                self.assertEqual(negative, {i for i, p in enumerate(pairs) if p[0] < 0})
        self.assertEqual(seen, list(range(1, len(values)+1)))
