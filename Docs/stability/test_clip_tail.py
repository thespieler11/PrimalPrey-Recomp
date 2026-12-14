"""Synthetic contexts and bounded, in-memory point comparisons."""
from math import frexp
from struct import pack, pack_into
from unittest import TestCase

from Docs.stability.clip_tail import (POINTS, compare_tail, corner_sources, predict,
                                      residues, unique_source, y_bounds)
from Docs.stability.clip_projection import f32, signed_low


BOX = (4069.783447265625, 1663.555908203125, 4759.748046875,
       4167.9326171875, 1702.430419921875, 4800.75390625)
TERMS = ((f32(1/(BOX[3]-BOX[0])), 0.012518760748207569, 0.0074702114798128605),
         (-41.46528625488281, 39.27383041381836, -47.983436584472656))


def fixture():
    context = bytearray(716)
    pack_into('<III', context, 28, 127, 0x120, 0xffff)
    pack_into('<HHB', context, 204, 127, 0x120, 0)
    px = f32(4134.83935546875*TERMS[0][0])
    products = px, f32(px+TERMS[1][0]), f32(-4792.60595703125*TERMS[0][1])
    for j in range(3, 8):
        mantissa, exponent = 0, 0xffff
        if j < 6:
            value = products[j-3]
            fraction, power = frexp(abs(value))
            mantissa = int(fraction * 2**64)
            exponent = power+16382+(0x8000 if value < 0 else 0)
        for offset in (56+10*j, 236+16*j):
            pack_into('<QH', context, offset, mantissa, exponent)
    memory = {0x79e0d0: pack('<II', 0x5bd800, 0x5bd8f0),
              0x1af80c: pack('<I', 0xec59348),
              0x1af860: pack('<5I', 628, 372, 632, 0xeb75020, 372)}
    return context, memory


class TailTests(TestCase):
    def test_cross_layout_mismatch_or_live_tag_suppresses_result(self):
        context, _ = fixture()
        self.assertEqual(residues(context), (42.12811279296875, 0.6628265380859375,
                                             -59.99748611450195))
        for pos in (28, 32, 36, 204, 206, 208, 86, 96, 106, 116, 126, 284, 300, 316, 332, 348):
            changed = context.copy()
            changed[pos] ^= 1
            self.assertIsNone(residues(changed))
        self.assertIsNone(residues(context[:-1]))

    def test_forward_inverse_and_projection_checks(self):
        context, memory = fixture()
        read = lambda a, n: memory[a][:n]
        x, z, ys, mapping = predict(context, read, BOX, TERMS)
        self.assertEqual((x, z), (4134.83935546875, 4792.60595703125))
        self.assertTrue(0 < ys[0] < ys[1] < 1)
        self.assertEqual(len(mapping), 26)
        self.assertTrue(all(len(v) == 1 for v in mapping.values()))
        self.assertFalse(set(mapping).intersection(a for a, _ in POINTS))
        self.assertIsNone(predict(context, read, BOX, (TERMS[0], (-41, 39, -48))))
        self.assertIsNone(unique_source(1, 2, 0.25, 1))
        self.assertIsNone(unique_source(1, 2, 0.75, 1.5-2**-23 * 2))
        for a in memory:
            original = memory[a]
            memory[a] = bytes(len(original))
            self.assertIsNone(predict(context, read, BOX, TERMS))
            memory[a] = original

    def test_tail_lookup_requires_distinct_matching_corners_and_binding(self):
        context, saved = fixture()
        result = predict(context, lambda a, n: saved[a][:n], BOX, TERMS)
        point = 0xec59348+371*8
        binding = 0x115a134c
        face = 0xeb75020+608*12
        data = {binding: pack('<4I', 0xec59348, 372, 0xeb75020, 628)}
        for i, pair in enumerate(POINTS):
            data[face+4*i] = pack('<i', i)
            data[0xec59348+8*i] = pack('<ii', *pair)
        visited = set()

        def read(address, size):
            visited.update(range(address, address+size))
            return data.get(address)

        self.assertIn('unavailable', compare_tail(read, result))
        self.assertEqual(len(visited), 56)
        for value, (scale,) in result[3].items():
            data[point] = pack('<i', value)
            self.assertIn(f'scale {scale},', compare_tail(read, result))
        data[point] = pack('<i', 0)
        self.assertIn('contradicts', compare_tail(read, result))
        for address, replacement in ((binding, None), (face, None), (face+4, pack('<i', -1)),
                                     (face+8, pack('<i', 372)), (face+4, pack('<i', 0)),
                                     (0xec59348, bytes(8))):
            original = data[address]
            data[address] = replacement
            visited.clear()
            compare_tail(read, result)
            self.assertNotIn(point, visited)
            data[address] = original

    def test_each_scale_recovers_one_ordered_source_triple(self):
        context, saved = fixture()
        result = predict(context, lambda a, n: saved[a][:n], BOX, TERMS)
        sources = corner_sources(BOX, TERMS, result)
        self.assertEqual(len({x for xyz in sources.values() for x in xyz}), 78)
        for scale, triple in sources.items():
            normalized = [f32(f32(x*TERMS[0][0])+TERMS[1][0]) for x in triple]
            self.assertTrue(all(0 < n < 0.99 for n in normalized))
            self.assertEqual([signed_low(int(f32(n*scale*2))) for n in normalized],
                             [x for x, _ in POINTS])

    def test_last_y_excludes_ordinary_coordinates_under_shared_scale(self):
        context, saved = fixture()
        ys = predict(context, lambda a, n: saved[a][:n], BOX, TERMS)[2]
        self.assertEqual(y_bounds(ys), (115651528, 2389729792, 2))
        self.assertIsNone(y_bounds((-1, 0.5)))
