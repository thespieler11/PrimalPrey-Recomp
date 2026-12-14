"""Synthetic receiver fixtures. No game files needed."""
from struct import pack
from unittest import TestCase

from clip_image import decoder
from clip_vector_image import branch_calls
from model_counts import mark_bounds
from Docs.stability.clip_vector import branch_two, capacity, check_spans, compare_vector


class VectorTests(TestCase):
    def test_prepass_end_exclusive_and_count(self):
        self.assertEqual(mark_bounds((4, 2), [[(0, 1, 2)], [(3, 2, 1)]]), (6, 16, 16, 3))
        self.assertEqual(mark_bounds((4, 0), [[]]), (0, 0, 16, 0))
        for faces in ([], [[(0, 1, 4)]], [[(-1, 1, 2)]], [[(0, 1)]]):
            with self.assertRaises(ValueError):
                mark_bounds((4, 1), faces)

    def test_default_growth(self):
        self.assertEqual([capacity(n) for n in range(7)], [0, 1, 5, 5, 5, 5, 9])
        self.assertEqual(capacity(483), 518)
        for n in (-1, 484):
            with self.assertRaises(ValueError):
                capacity(n)

    def test_all_admitted_counts(self):
        for n in range(1, 484):
            self.assertGreaterEqual(capacity(n), n)
            self.assertEqual(capacity(n) != capacity(n-1), n > capacity(n-1))
            end = 0x10000 + 36*n
            words = (end, 32*n, 0x2000 + 32*n - 12, end-30, 3*(n-1))
            self.assertEqual(branch_two(words), (n, 0x2000, 0x10000))

    def test_wrong_branch_and_stale_offset(self):
        for words in ((0x202A, 0x1034, 64, 0x2048, 3), (0x2048, 32, 0x1034, 0x202A, 3)):
            with self.assertRaises(ValueError):
                branch_two(words)

    def test_collision_in_spare_capacity(self):
        n, src, dst = branch_two((0x1088, 64, 0x1034, 0x106A, 3))
        with self.assertRaisesRegex(ValueError, 'Overlapping'):
            check_spans([(src, capacity(n)*32, 'input'), (dst, n*36, 'output')], [])

    def test_dump_intersection_at_edges(self):
        spans = [(100, 160, 'input'), (260, 72, 'output')]
        self.assertEqual(check_spans(spans, [(99, 1, 0), (332, 4, 1)]), [])
        self.assertEqual(check_spans(spans, [(259, 2, 0)]), ['input', 'output'])
        with self.assertRaises(ValueError):
            check_spans([(2**32-4, 160, 'input')], [])

    def test_both_edges_and_invalid_selector(self):
        # Conditional skip over a call, then return.
        block = list(decoder().disasm(bytes.fromhex('75 05 e8 00 00 00 00 c3'), 0))
        self.assertEqual(branch_calls(block, {}), {2})
        self.assertEqual(branch_calls(block, {0: 7}), set())
        self.assertEqual(branch_calls(block, {0: 2}), {2})
        for invalid in ({0: 8}, {0: 7, 2: 7}):
            with self.assertRaises(ValueError):
                branch_calls(block, invalid)

    def test_optional_header_comparison_never_follows_pointers(self):
        stack = {0x1AFAF0: pack('<5I', 0x2048, 64, 0x1034, 0x202A, 3),
                 0x1AFB60: pack('<I', 0x50ABA9), 0x1AFB70: pack('<2I', 0x30F0, 4)}
        fields = {0x57268: 2, 0x57298: 0x3000, 0x4210: 0x1000, 0x4214: 2,
                  0x4218: 5, 0x421C: 0, 0x3120: 2, 0x3128: 0x2000, 0x3124: 0x7000}

        def compare():
            def memory(addr, size):
                if addr in stack:
                    return stack[addr]
                self.assertEqual(size, 4)
                return None if fields[addr] is None else pack('<I', fields[addr])
            return compare_vector(memory, lambda a, n: stack[a], 0x10000, 0x4000, 560, 0x4000)

        self.assertIn('seven modeled spans', compare())
        fields[0x3124] = 0x1080
        self.assertIn('conflict', compare())
        fields[0x3124] = None
        self.assertIn('missing 1', compare())
        fields[0x4218] = 2
        self.assertIn('differs', compare())
