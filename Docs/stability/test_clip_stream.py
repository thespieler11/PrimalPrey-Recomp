"""Synthetic matrix, provenance and rounding controls for the EVE reader."""
from struct import pack
from unittest import TestCase

from Docs.stability import clip_stream as stream
from clip_image import decoder
from clip_records import group_destinations


def diagonal(size, translation=(0, 0, 0)):
    return ((size, 0, 0, 0), (0, size, 0, 0), (0, 0, size, 0), (*translation, 1))


class StreamTests(TestCase):
    def test_scale_applies_before_translation_and_preserves_orientation(self):
        local = diagonal(2, (1, 2, 3))
        for sign in (1, -1):
            # Unequal lengths and shear in a target to be orthogonalized.
            columns = ((4, 0, 0), (1, 5, 0), (1, 0, sign*6))
            fitted = stream.fit_incoming(local, columns, (7, 8, 9), scale=1.25)
            self.assertEqual(fitted[:3], ((1.25, 0, 0, 0), (0, 1.25, 0, 0),
                                          (0, 0, sign*1.25, 0)))
            self.assertEqual(stream.compose(local, fitted)[3], (7, 8, 9, 1))
        with self.assertRaises(ValueError):
            stream.fit_incoming(local, [(0, 0, 0)]*3, (0, 0, 0), scale=1)
        with self.assertRaises(ValueError):
            stream.fit_incoming(local, columns, (0, 0, 0), scale=0)

    def test_two_different_sum_orders(self):
        # 2**24 + 1 rounds back down in binary32. Pairing the cancelling
        # third term with translation before adding changes the answer.
        m = ((2**24, 0, 0, 0), (1, 1, 0, 0), (-2**24, 0, 1, 0), (0.5, 0, 0, 1))
        p = (1, 1, 1)
        self.assertEqual(stream.transform(p, m), (0, 1, 1))
        self.assertEqual(stream.compose(diagonal(1, p), m)[3], (0.5, 1, 1, 1))

    def test_fit_translation_and_off_diagonal_order(self):
        local = ((0, 2, 0, 0), (0, 0, -2, 0), (2, 0, 0, 0), (4, 1, 3, 1))
        incoming = diagonal(4, (7, 11, -1))
        result = stream.compose(local, incoming)
        self.assertEqual(result[3], (23, 15, 11, 1))
        rows = list(zip(*result[:3]))[:3]
        self.assertEqual(stream.fit_incoming(local, rows, result[3][:3]), incoming)
        with self.assertRaises(ValueError):
            stream.fit_incoming(diagonal(0), rows, result[3][:3])

    def test_agreement_requires_every_dispatch_cell_and_product(self):
        matrices = {a: diagonal(1) for locs in stream.PRODUCTS for a in locs}
        matrices[0x7AEA40] = diagonal(16)
        for a, b, dest in stream.PRODUCTS:
            matrices[dest] = stream.compose(matrices[a], matrices[b])
        data = {a: pack('<16f', *(x for r in m for x in r)) for a, m in matrices.items()}
        data.update({a: pack('<I', v) for a, v in stream.METHODS.items()})

        def read(a, size):
            return data[a][:size]

        self.assertEqual(stream.scratch(read), diagonal(16))
        for addr in [*stream.METHODS, *(c for _, _, c in stream.PRODUCTS)]:
            before = data[addr]
            data[addr] = bytes([before[0] ^ 1])+before[1:]
            with self.assertRaises(ValueError):
                stream.scratch(read)
            data[addr] = before

    def test_incoming_bound_with_axis_permutation_and_nonuniform_scale(self):
        points = [(0, 1, 0), (0, 0, 1), (-1, 0, 0), (0, 0, 0)]
        basis = stream.Basis(points, (0, 1, 2))
        local = ((0, 2, 0, 0), (0, 0, 1, 0), (-1, 0, 0, 0), (0, 0, 0, 1))
        bounds = stream.incoming_bounds(local, basis, range(4), (0, 10), {1: (8, 2, 2)}, 2, 0)
        self.assertEqual(list(bounds), [(1, 3)])

    def test_partial_write_invalidates_only_its_own_base(self):
        # Synthetic MOV ECX,[EBP+20h], MOV DX/CX,0, MOV [ECX],EAX.
        for part, expected in [('ba', ({0x20: 1}, set())), ('b9', ({}, {7}))]:
            data = bytes.fromhex('8b4d20 66'+part+'0000 8901')
            self.assertEqual(group_destinations(list(decoder().disasm(data, 0))), expected)

    def test_direct_copy_needs_interior_child_and_invertible_local(self):
        basis = stream.Basis([(1, 0, 0), (0, 1, 0), (0, 0, 1), (0, 0, 0)], (0, 1, 2))
        args = basis, range(4), (0, 20), {1: (7, 3, 3), 2: (20, 3, 3)}, 3, 0, 4
        self.assertEqual(list(stream.direct_copy_bounds(diagonal(2), *args)), [(1, 5, 2)])
        self.assertEqual(list(stream.direct_copy_bounds(diagonal(0), *args)), [])
