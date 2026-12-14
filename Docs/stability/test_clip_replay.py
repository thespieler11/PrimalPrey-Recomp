"""Regression checks on published numbers and arithmetic controls."""
from pathlib import Path
from unittest import TestCase, main

from clip_replay import POINTS, edge_path, lower_steps, original_edges, slots, survey


class ReplayTests(TestCase):
    def test_transcription(self):
        notes = Path(__file__).with_name('VERTEX_PRODUCER.md').read_text(encoding='utf-8')
        for i, (x, y) in enumerate(POINTS):
            row = f'| {0x1AF818 + 8*i:08X} | {x}, {y} |'
            self.assertIn(row, notes.replace('−', '-'))

    def test_slots(self):
        left, right, bp = slots(0x1AF754)
        self.assertEqual((left, right, bp), (0x1AF78C, 0x1AF790, 0x1AF7FC))
        self.assertEqual(right + 4, bp - 0x68)
        self.assertEqual(right + 4, 0x1AF794)
        self.assertNotEqual(right + 4, 0x792D68 + 4)
        self.assertEqual(divmod(0x1C80, 12), (0x260, 0))

    def test_overflow_is_confined_to_y(self):
        wrapped = list(lower_steps(POINTS[2], POINTS[1]))
        control = list(lower_steps(POINTS[2], POINTS[1], False))
        self.assertEqual(len(wrapped), 32)
        self.assertEqual([(i, axis) for i, (sums, _) in enumerate(wrapped, 1)
                          for axis, v in enumerate(sums) if not -2**31 <= v < 2**31],
                         [(1, 1)])
        self.assertEqual([p[0] for _, p in wrapped], [p[0] for _, p in control])
        self.assertEqual(wrapped[-1][1], (0, 0xC1A00E99 - 2**32))
        self.assertEqual(control[-1][1], (0, 1095508836))

    def test_shift_and_extremes(self):
        self.assertEqual(list(lower_steps((-2, -3), (2, 0)))[0][1], (0, -2))
        for y, expected in [(-2**31, 0), (-2**31 + 1, 1), (2**31 - 1, -1)]:
            self.assertEqual(list(lower_steps((-1, y), (1, y)))[0][1], (0, expected))
        for lo, hi in [(-2**31, 1), (-1, 2**31-1), (-2**31, 2**31-1)]:
            self.assertEqual(list(lower_steps((lo, 0), (hi, 0)))[-1][1], (0, 0))
        with self.assertRaises(ValueError):
            list(lower_steps(POINTS[1], POINTS[2]))

    def test_zero_low_still_bisects(self):
        self.assertEqual([p for _, p in lower_steps((0, 10), (4, 26))],
                         [(2, 18), (1, 14), (0, 12)])

    def test_upper_predicate(self):
        for a, b, result in [
            (-2, -1, 'reject'), (128, 129, 'reject'), (0, 126, 'lower'), (1, 126, 'inside'),
            (0, 0, 'lower'), (0, 127, 'lower+upper'),
            (-1, 126, 'lower'), (1, 127, 'upper'), (-1, 128, 'lower+upper'),
        ]:
            self.assertEqual(edge_path(a, b, 127), result)
            self.assertEqual(edge_path(b, a, 127), result)

    def test_missing_limit_thresholds(self):
        x1, x2, x3 = (p[0] for p in POINTS)
        self.assertTrue(x3 < 0 < x2 < x1)
        self.assertEqual(x2 % 2, 0)
        for limit in (0, 1, x2 - 1):
            self.assertEqual(original_edges(limit), ['reject', 'lower+upper', 'lower+upper'])
        self.assertEqual(original_edges(x2), ['upper', 'lower+upper', 'lower+upper'])
        for limit in (x2 + 1, x1):
            self.assertEqual(original_edges(limit), ['upper', 'lower', 'lower+upper'])
        for limit in (x1 + 1, 2**31 - 1):
            self.assertEqual(original_edges(limit), ['inside', 'lower', 'lower'])
        triage = Path(__file__).resolve().parents[2] / 'TRIAGE.md'
        self.assertIn('EFLAGS 00210246', triage.read_text(encoding='utf-8'))

    def test_sizes_and_original_edges(self):
        for size, count in [(64, 15876), (32, 3969), (16, 961)]:
            self.assertEqual(survey(size), (count, 0, ['reject', 'lower+upper', 'lower+upper']))


if __name__ == '__main__':
    main()
