from math import cos, radians, sin, tan
from unittest import TestCase, main

from hunt_pitch import Scene, corners, footprint, project, sweep, trig
from hunt_sampling import sample_grid
from hunt_setup import footprint as level
from hunt_view import View, tiles
from projection import REF, candidate, legacy


SCENE = Scene((64, 64), 256., 22, 55., 1., 1267.)
WIDE = View(55., 16/9)
BASE = View(55., REF)


class PitchTests(TestCase):
    def test_inverse_matches_forward_transform_and_clip(self):
        # Independent forward transformation by the ordered row matrices.
        mx, my = candidate(legacy(55., REF), WIDE.aspect)
        for pitch, yaw, roll in ((0, 0, 0), (45, 15, -20), (-60, 60, 30), (90, -15, 0)):
            sx, cx = trig(radians(-pitch))
            sy, cy = trig(radians(yaw))
            sz, cz = trig(radians(-roll))
            for i, (x, y, z) in enumerate(corners(WIDE, 1., 1267., 256., pitch, yaw, roll)):
                x, z = x*cy-z*sy, x*sy+z*cy
                y, z = y*cx+z*sx, z*cx-y*sx
                x, y = x*cz+y*sz, y*cz-x*sz
                self.assertAlmostEqual(x*mx/z, 1 if i & 1 else -1)
                self.assertAlmostEqual(y*my/z, 1 if i & 2 else -1)
                depth = (1267/1266)*(1-1/(z*256))
                self.assertAlmostEqual(depth, 1 if i & 4 else 0)

    def test_level_agrees_with_previous_footprint(self):
        for view in (BASE, WIDE, View(55., 3440/1440), View(55., 32/9)):
            for yaw in range(0, 360, 15):
                args = 64, 64, (32.25, 32.75)
                old = tiles(level(view.half_angle, 1., 1267., 256.), *args, yaw)
                for band in (None, (0., 0.), (-1., 1.)):
                    polygon = footprint(view, SCENE, trig, 0, yaw, 0, band)
                    self.assertEqual(tiles(polygon, *args, 0), old)

    def test_pitch_reflection_with_mirrored_band(self):
        for pitch in (15, 30, 45, 60, 75, 90):
            for yaw in (0, 28, 90):
                def cells(p, band):
                    shape = footprint(WIDE, SCENE, trig, p, yaw, 0, band)
                    return tiles(shape, 64, 64, (32., 32.), 0) if shape else set()

                self.assertEqual(cells(pitch, (1., 4.)), cells(-pitch, (-4., -1.)))
                self.assertLessEqual(cells(pitch, (1., 4.)), cells(pitch, None))

    def test_no_intersection_and_tangent_plane(self):
        shape = corners(BASE, 1., 1267., 256., 45)
        top = max(p[1] for p in shape)
        self.assertEqual(project(shape, (top+1, top+2)), [])
        self.assertEqual(len(project(shape, (top, top))), 2)

    def test_specific_point_in_column_omitted_by_both_sweeps(self):
        pos = (32., 32.)
        cell = 33*64 + 35
        for view in (BASE, WIDE):
            self.assertNotIn(cell, sample_grid(trig, view.half_angle*2, 22, (64, 64), pos, 0))
        # Interior point relative to the camera. Pitch +45, zero yaw and roll.
        x, y, z = 3.01, 4.30, 1.99
        self.assertEqual((int(x+pos[0]), int(z+pos[1])), (35, 33))
        depth = y*sin(radians(45))+z*cos(radians(45))
        up = y*cos(radians(45))-z*sin(radians(45))
        self.assertTrue(1 < depth*256 < 1267)
        self.assertLess(abs(up/depth), tan(radians(55/REF/2)))
        self.assertLess(tan(radians(27.5)), x/depth)
        self.assertLess(x/depth, tan(radians(WIDE.half_angle)))

        def cells(view, band):
            return tiles(footprint(view, SCENE, trig, 45, 0, 0, band), 64, 64, pos, 0)

        self.assertIn(cell, cells(WIDE, (y, y)))
        self.assertNotIn(cell, cells(BASE, None))
        self.assertNotIn(cell, cells(WIDE, (-1., 1.)))

    def test_unchanged_aspect_has_no_new_gaps(self):
        for counts in sweep(SCENE, trig, REF, [(0, 0), (45, 0), (90, 0)]).values():
            self.assertEqual(counts[0], counts[1])
            self.assertEqual(counts[1], counts[2])
            self.assertEqual(counts[3:5], [0, 0])

    def test_reject_invalid_geometry(self):
        for item in ((1, 1, 256, 0), (1, 2, 0, 0), (1, 2, 1, float("inf"))):
            with self.assertRaises(ValueError):
                corners(BASE, *item)
        for band in ((2, 1), (float("nan"), 0)):
            with self.assertRaises(ValueError):
                project(corners(BASE, 1, 2, 1, 0), band)


if __name__ == "__main__":
    main()
