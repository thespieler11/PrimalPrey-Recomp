"""Signed-index and byte-alignment checks for the documented triangle."""
from pathlib import Path
from unittest import TestCase

from clip_gather import (CAPACITY, COUNT, FACE_BASE, POINT_BASE, POINTS,
                         conflicts, max_overlap, source_span)


class GatherTests(TestCase):
    def test_inputs_and_ranges(self):
        notes = Path(__file__).with_name('VERTEX_PRODUCER.md').read_text(encoding='utf-8')
        for base, length in [(POINT_BASE, COUNT*8), (FACE_BASE, CAPACITY*12)]:
            self.assertIn(f'{base:08X}–{base+length-1:08X}', notes)
        low, high = source_span()
        self.assertEqual((low, high), (0x0EC19348, 0x0EC99EE7))
        self.assertLess(FACE_BASE+12*CAPACITY-1, low)
        self.assertEqual(divmod(FACE_BASE + 608*12 - POINT_BASE, 8), (-115925, 0))

    def test_aligned_and_shifted_controls(self):
        self.assertEqual(max_overlap((0, 125)), 8)
        self.assertEqual(max_overlap((126, 0)), 7)
        # With a second nonzero byte the second word must stay aligned.
        self.assertEqual(max_overlap((126, 125)), 4)
        for phase in range(4):
            # A low byte of 53 shifted into the location implied by this phase.
            value = 53 << (8*((-phase) % 4))
            self.assertEqual(conflicts((value, value), phase), 0)
            self.assertEqual(conflicts((value, value), (phase+1) % 4), 2)
        self.assertEqual(conflicts((0, 126), 0), 1)

    def test_incident_all_phases_and_both_boundaries(self):
        self.assertEqual([[conflicts(pair, k) for k in range(4)] for pair in POINTS],
                         [[7, 6, 7, 5], [6, 5, 4, 6], [6, 5, 4, 5]])
        self.assertEqual([max_overlap(p) for p in POINTS], [1, 1, 1])
        for pair in POINTS:
            self.assertEqual(conflicts(pair, -7), 0)
            self.assertEqual(conflicts(pair, COUNT*8-1), 0)
