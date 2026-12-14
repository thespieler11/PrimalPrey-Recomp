"""Synthetic acceptance and exclusion controls for the December parent check."""
from fractions import Fraction
from unittest import TestCase

from Docs.stability.clip_envelope import (Envelope, MARGIN, STEP, bands, cut,
                                          rolls, x_regions)


class EnvelopeTests(TestCase):
    def test_integer_bands_include_both_sides_of_halfway(self):
        z = Fraction(1, 4)
        midway = STEP*2
        self.assertEqual([terms for _, _, terms in bands([z, 0], midway, midway)],
                         [(0, 0), (STEP, 0)])
        self.assertEqual(len(list(bands([z], 5*MARGIN, 5*MARGIN))), 1)

    def test_half_plane_keeps_a_point_and_closed_edge(self):
        box = [(0, 0), (1, 0), (1, 1), (0, 1)]
        self.assertEqual(cut(box, 1, 1, 0), [(0, 0)])
        self.assertEqual(cut(box, 1, 0, 0), [(0, 0), (0, 1)])
        self.assertEqual(cut(box, 1, 0, -1), [])

    def test_grid_contains_known_shared_transform(self):
        points = [(0.25, 0, 0), (0, 0.25, 0), (0, 0, 0.25), (0, 0, 0)]
        values = [4135.25, 4134.75, 4135.5, 4135]
        candidates = [corners for shift, corners in x_regions(points, values)
                      if shift*STEP == 4135]
        self.assertTrue(any(all(min(v) <= target <= max(v)
                                for target, v in zip((1, -1, 2), zip(*corners)))
                            for corners in candidates))
        with self.assertRaises(ValueError):
            list(x_regions(points, [4135.1]*4))

    def test_roll_cover_keeps_a_positive_frame_between_samples(self):
        # For X along +X the initial Y is -Y and Z is -Z. A small
        # positive rotation moves both differences inside the allowance.
        offsets = [(0, 1, 0), (0, 0, 1), (0, 0, 0)]
        sy = 0.01255
        targets = {1: (0.4-sy*1.0001, 0.4+sy*0.9999, 0.4), 2: (0.1, 0.9, 0.5)}
        _, _, keys = next(rolls((1.275, 0, 0), offsets, sy,
                                {k: tuple(v*1.275 for v in t) for k, t in targets.items()}))
        self.assertEqual(keys, [1])

    def test_reachable_attachment_survives_then_fails_z(self):
        identity = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
        probe = Envelope.__new__(Envelope)
        probe.box = (0, 0, 0, 16, 16, 16)
        probe.widths = probe.box[3:]
        probe.x, probe.x_range = identity[0], (4, 4)
        probe.angles = [(identity[1], identity[2], [1])]
        probe.offsets = [(0, 0, 1)]
        probe.counts = [0]*5
        probe.closest_z = float('inf')
        face = ((0, 0, 0), identity[0], identity[1])
        for z in (1.25, 1.251):
            probe.last_z = z
            probe.visit((*face, identity[2]), face, identity)
        self.assertEqual(probe.counts, [2, 2, 2, 2, 1])
        self.assertEqual(probe.closest_z, 0.25)
