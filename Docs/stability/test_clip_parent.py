"""Synthetic face frames and independent parent span controls."""
from unittest import TestCase

from Docs.stability.clip_parent import face_frame, fit_spans, inverse_rows, spans


I = ((1, 0, 0), (0, 1, 0), (0, 0, 1))


class ParentChecks(TestCase):
    def test_normal_and_vertical_fallback_are_right_handed(self):
        zero = (0, 0, 0)
        self.assertEqual(face_frame(zero, I[0], I[1]), I)
        vertical = face_frame(zero, I[2], I[0])
        self.assertEqual(vertical, (I[2], I[0], I[1]))
        self.assertEqual(inverse_rows(vertical), (I[1], I[2], I[0]))
        with self.assertRaises(ValueError):
            face_frame(zero, I[1], I[1])
        with self.assertRaises(ValueError):
            inverse_rows((I[0], I[2], I[1]))

    def test_parent_columns_undo_the_face_basis(self):
        # A cyclic row permutation distinguishes inverse from forward.
        incoming = ((0, 0, 3, 0), (1, 0, 0, 0), (0, 2, 0, 0), (100, 200, 300, 1))
        inverse = inverse_rows((I[2], I[0], I[1]))
        points = [(1, 2, 3), (3, 5, 7)]
        self.assertEqual(list(spans(points, inverse, incoming, 2)), [4, 12, 24])

    def test_spans_use_only_marks_and_allow_error_on_both_ends(self):
        # Loader (-Y,Z,X) yields the identity face and one unmarked outlier.
        row = [(0, 0, 0), (0, -1, 0), (0, 0, 1), (100, 100, 100)]
        box = (7, 20, 30, 8, 21+1/64, 30)
        args = [row, row], [(0, 1, 2)], range(3), box, [I]
        self.assertEqual(fit_spans(*args, factor=1), [([2, 2, 2], 1/64)])
        self.assertEqual(fit_spans(*args, factor=1, error=0), [([2, 0, 0], 1/64)])
