"""Small geometry cases for the offline mode 2 diffuse model."""
from dataclasses import replace
from unittest import TestCase, main

from hunt_mesh import Mesh
from terrain_shade import (Source, height, level, neighborhood, placement, reference,
                           scale_choices, segment_square, shade, study)


REFERENCE = (reference, reference)


def fixture():
    # Overlapping floors, including a non-receiver above both.
    vertices = tuple((x, y, z) for y in (-5., -1., 12.)
                     for x, z in ((0., 0.), (300., 0.), (0., 300.)))
    return Mesh((1, 1), 320., vertices, ((0, 1, 2), (3, 4, 5), (6, 7, 8)),
                ((0, 1, 2),), (7, 7, 2))


class TerrainTests(TestCase):
    def test_fixed_and_random_scale_limits(self):
        self.assertEqual(list(scale_choices(150, 150)), [150])
        self.assertEqual(list(scale_choices(252, 255)), [252, 253, 254])
        with self.assertRaises(ValueError):
            scale_choices(80, 79)

    def test_highest_matching_height_even_below_zero(self):
        mesh = fixture()
        self.assertEqual(height(mesh, 120., 120.), -1.)
        self.assertEqual(height(replace(mesh, cells=((1, 0),)), 120., 120.), -1.)
        self.assertIsNone(height(mesh, 200., 200.))

    def test_endpoint_and_missing_height(self):
        src, missed = placement(fixture(), (5., 10., 7.), 255., 13)
        self.assertFalse(missed)
        self.assertEqual(src.end, (125., -1., 127.))
        self.assertEqual(src.radius, 13.)
        src, missed = placement(fixture(), (90., 0., 5.), 0., 255)
        self.assertTrue(missed)
        self.assertEqual(src.end, (210., 0., 125.))

    def test_cell_search_z_then_x_and_truncation(self):
        mesh = replace(fixture(), size=(3, 2), step=100.)
        self.assertEqual(list(neighborhood(mesh, (50., 30., 50.))), [0, 1, 3, 4])
        self.assertEqual(list(neighborhood(mesh, (275., 30., 180.))), [5])
        self.assertEqual(list(neighborhood(mesh, (-51., 30., 0.))), [0])
        self.assertEqual(list(neighborhood(mesh, (390., 30., 0.))), [])

    def test_projection_clips_both_ends(self):
        for x, expected in ((-3., 25.), (5., 16.), (13., 25.)):
            self.assertEqual(segment_square((x, 4., 0.), (0., 0., 0.), (10., 0., 0.)), expected)
        with self.assertRaises(ValueError):
            segment_square((1., 2., 3.), (0.,)*3, (0.,)*3)

    def test_segment_does_not_bypass_strict_gather(self):
        source = Source(0, (0.,)*3, (120., 0., 120.), 5.)
        self.assertEqual(shade(fixture(), (3., 0., 4.), {0: [source]}, REFERENCE), 255)
        self.assertEqual(shade(fixture(), (3., 0., 3.), {0: [source]}, REFERENCE), 175)
        self.assertEqual(shade(fixture(), (0., 2.5, 0.), {0: [source]}, REFERENCE), 215)

    def test_cell_gate_precedes_the_distance_gate(self):
        mesh = replace(fixture(), size=(3, 1), step=100.)
        source = Source(0, (99., 0., 0.), (219., 0., 120.), 120.)
        self.assertEqual(shade(mesh, (151., 0., 0.), {0: [source]}, REFERENCE), 255)
        with self.assertRaises(ValueError):
            shade(mesh, (151., 0., 0.), {1: [source]}, REFERENCE)

    def test_duplicate_sources_accumulate_and_saturate(self):
        source = Source(0, (0.,)*3, (120., 0., 120.), 5.)
        for copies, result in enumerate((255, 175, 95, 15, 0)):
            self.assertEqual(shade(fixture(), source.start, {0: [source]*copies}, REFERENCE), result)
        with self.assertRaises(ValueError):
            shade(fixture(), source.start, {0: [source]*256}, REFERENCE)

    def test_level_truncation_and_zero_radius(self):
        self.assertEqual(level(((0., 0.), (10., 10.))), 255)
        self.assertEqual(level(((100., 99.),)), 254)
        with self.assertRaises(ValueError):
            level(((10., float("nan")),))

    def test_invalid_sources(self):
        for extent, scale in ((-1., 0), (1., -1), (1., 256), (float("inf"), 1)):
            with self.assertRaises(ValueError):
                placement(fixture(), (0.,)*3, extent, scale)
        with self.assertRaises(ValueError):
            placement(fixture(), (320., 0., 0.), 1., 255)

    def test_sweep_has_two_probes_per_eligible_face(self):
        counts = study(fixture(), REFERENCE)
        self.assertEqual((counts["anchors"], counts["probes"]), (2, 4))
        self.assertEqual(counts[120, "combined_changes"], 0)


if __name__ == "__main__":
    main()
