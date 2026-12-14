"""Synthetic angle and transform controls, no game files."""
from math import pi, sin
from struct import pack
from unittest import TestCase

from Docs.stability.clip_pose import (IDENTITY, attachment, extent, group_angles, model,
                                      occurrences, rotate, sine, texture_control, tick, translation)
from Docs.stability.clip_projection import f32
from Docs.stability.clip_stream import transform


TABLE = [f32(sin(i*pi/32768)) for i in range(16385)]


class PoseTests(TestCase):
    def test_mask_reassembly_recovers_a_pair_split_across_planes(self):
        x, y = 1599101824, 1280791424
        raw = pack('<II', y, x)
        header = pack('<4sI8x6I4sH4s2I1104xH', b'STEX', 1, 2, 1, 1, 0, 0, 0,
                      b'STEX', 4, b'8888', 2, 1, 0)
        offset = len(header)+36
        header += pack('<3I16x2I', 2, 1, 6, offset, offset+6)
        pixels = raw[:3]+raw[4:7]
        self.assertEqual(texture_control(header+pixels+raw[3::4], x, y), (1, 1, 2, 1))
        self.assertEqual(texture_control(header+pixels+b'\xff\xff', x, y), (1, 1, 2, 0))
        with self.assertRaises(ValueError):
            texture_control(header+pixels, x, y)

    def test_unaligned_dimension_bounds_include_only_exact_round_trips(self):
        for scale in (1599101824, 1280791424):
            for n in range(scale-128, scale+129):
                data = pack('<I', n)
                expected = [0] if f32(n-1) == scale else []
                self.assertEqual(list(occurrences(data, scale)), expected)
            self.assertEqual(list(occurrences(b'!' + pack('<II', scale, scale), scale)), [1, 5])

    def test_quadrants_and_wrap(self):
        self.assertEqual([sine(TABLE, i*16384) for i in range(-1, 5)], [-1, 0, 1, 0, -1, 0])
        self.assertEqual(sine(TABLE, 16000), sine(TABLE, 32768-16000))
        self.assertEqual(sine(TABLE, -3), -sine(TABLE, 3))

    def test_group_sign_and_transpose(self):
        angles = group_angles((1, 0, 0), (0, 1, 0))
        ticks = tuple(tick(a, 40.7436637878418, 49152) for a in angles)
        self.assertEqual(ticks, (0, 49152, 0))
        correction = tuple(zip(*rotate(TABLE, ticks)))
        self.assertEqual(transform((1, 0, 0), correction), (0, 0, 1))
        with self.assertRaises(ValueError):
            group_angles((1, 0, 0), (0, 0, 0))

    def test_z_then_x_then_y_and_translation_order(self):
        # Row vectors. The sign flips at 005BBF91, 005BBF13 and 005BBF51
        # give (y,-x,z), then (y,z,x), then (-x,z,y).
        rotation = rotate(TABLE, (16384,)*3)
        self.assertEqual(transform((1, 2, 3), rotation), (-1, 3, 2))
        ref = translation((-1, 0, 0)), IDENTITY
        matrix = model(TABLE, ref, 2, (0, 0, 16384), (3, 4, 5))
        self.assertEqual(transform((2, 0, 0), matrix), (3, 2, 5))

    def test_shared_attachment_and_marked_extrema(self):
        triangle = ((1, 0, 0), (0, 1, 0), (0, 0, 0))
        link = attachment(triangle, 0.25, 0.5)
        self.assertEqual(link[3], (0.5, 0.125, 0, 1))
        self.assertEqual(extent(triangle, [1, 2]), (0, 0, 0, 0, 1, 0))
