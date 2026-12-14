"""Synthetic face frames and independent parent span controls."""
from unittest import TestCase

from Docs.stability.clip_parent import (attachment_matrices, blend, face_frame, fit_spans,
                                        inverse_rows, rotation_gap, spans, transitions, x_control)
from Docs.stability.clip_stream import compose
from Docs.stability.clip_envelope import shared_attachment


I = ((1, 0, 0), (0, 1, 0), (0, 0, 1))


class ParentChecks(TestCase):
    def test_parent_round_trip_uses_two_weights_and_preserves_translation(self):
        face = ((0, 0, 0), (1, 0, 0), (0, 1, 0))
        incoming = ((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (10, 20, 30, 1))
        parent, child = attachment_matrices(face, incoming, 0.25, 0.5)
        self.assertEqual(child[3], (0.125, 0.375, 0, 1))
        self.assertEqual(parent[3], (8, 14, 30, 1))
        self.assertEqual(compose(child, parent), incoming)

    def test_single_rotation_uses_an_off_diagonal_magnitude(self):
        m = ((1, -0.125, 2), (2, 1, 2), (2, 2, 1))
        self.assertEqual(rotation_gap(m, [0, 0.125, 1]), 0)
        self.assertEqual(rotation_gap(m, [0, 0.5, 1]), 0.125)
        self.assertEqual(rotation_gap(m, [0.375, 1]), 0.25)

    def test_rounded_endpoints_change_the_child_replay(self):
        xs = (4135.48876953125, 4135.2822265625, 4135.755859375, 4134.83935546875)
        corners = [(x, 0, 0) for x in xs]
        terms = ((0.01018857304006815, 0, 0), (-41.46528625488281, 0, 0))
        saved = (4069.783447265625, 4167.9326171875)
        fitted = (4069.779052734375, 4167.9365234375)
        self.assertEqual(x_control(saved, corners, terms)[1:], (True, 1, 5))
        self.assertEqual(x_control(fitted, corners, terms)[1:], (False, 0, 5))
        with self.assertRaises(ValueError):
            x_control(saved, corners[::-1], terms)

    def test_transition_edges_and_single_key(self):
        tracks = [((2, 1, 3), (1, 2, 3)), ((0,), (1,))]
        self.assertEqual(transitions(tracks, 4), ([(2, 1), (1, 3)], [(3, 2)]))
        for track in [((-1,), (1,)), ((1,), (0,)), ((0,), (float('nan'),)), ((4,), (1,))]:
            with self.assertRaises(ValueError):
                transitions([track], 4)

    def test_fraction_is_shared_and_subtraction_rounds_before_scaling(self):
        a, b = [(1, 2, 2**24)], [(3, -2, -1)]
        self.assertEqual(blend(a, b, 0.5), [(2, 0, 2**23)])
        for t in (0, 1, -0.5, float('nan')):
            with self.assertRaises(ValueError):
                blend(a, b, t)

    def test_one_convex_location_must_satisfy_every_axis(self):
        axes = [(1, 0, 0), (0, 1, 0), (0, 0, 1)]
        self.assertTrue(shared_attachment(axes, [(0.25, 0.5)]*3))
        self.assertFalse(shared_attachment(axes, [(0.4, 0.5)]*3))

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
