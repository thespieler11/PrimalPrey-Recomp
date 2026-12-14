"""Synthetic inputs for the attachment selector and top-level control."""
from unittest import TestCase

from clip_registration import face_route
from Docs.stability.clip_stream import top_level_control


class RegistrationChecks(TestCase):
    def test_zero_pair_only_changes_first_weight(self):
        (first, second), selected = face_route(0, -0.0, 0.0)
        self.assertAlmostEqual(first, 0.001)
        self.assertEqual(second, 0)
        self.assertFalse(selected)
        self.assertEqual(face_route(1, 0, 1), ((0, 1), False))
        self.assertFalse(face_route(1, 1, 0)[1])

    def test_both_weights_and_signed_indices(self):
        self.assertTrue(face_route(0, 0.25, 0.5)[1])
        self.assertFalse(face_route(-1, 0.25, 0.5)[1])
        self.assertFalse(face_route(0, 0.25, 0.5, selector=0)[1])
        self.assertFalse(face_route(0, 1e-55, 0.5)[1])
        with self.assertRaises(ValueError):
            face_route(0, float('nan'), 1)

    def test_control_uses_file_axes_translation_and_marked_subset(self):
        local = ((2, 0, 0, 0), (0, 2, 0, 0), (0, 0, 2, 0), (10, 20, 30, 1))
        points = [(1, 2, 3), (2, 2, 3), (1, 2, 3)]
        box = (6, 26, 32, 6, 26, 32)
        self.assertEqual(list(top_level_control(local, points, [0, 1], box)), [True, False])
