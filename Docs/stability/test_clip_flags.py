"""Synthetic instruction graphs. Decode only, without a PE or game data."""
from contextlib import redirect_stdout
from io import StringIO
from unittest import TestCase

from clip_flags import trace_flags
from clip_image import decoder, flag_review


def graph(sample):
    insns = list(decoder().disasm(bytes.fromhex(sample), 0x1000))
    return trace_flags(insns, 0x1000, insns[-1].address)


class FlagTests(TestCase):
    def test_jne_skips_last_writer_only_when_clear(self):
        # cmp / jne join / test / mov / join
        result, gaps = graph('39 c1 75 04 85 c0 89 d0 90')
        self.assertEqual(result, {False: {0x1000, 0x1004}, True: {0x1004}})
        self.assertFalse(gaps)

    def test_incoming_flag_and_unreachable_writer(self):
        result, gaps = graph('89 c1 eb 02 31 d2 90')
        self.assertEqual(result, {False: {None}, True: {None}})
        self.assertFalse(gaps)

    def test_branch_conditions(self):
        # Branch skips CMP. Only a taken branch can preserve the incoming ZF.
        for op, bits in [('74', {True}), ('75', {False}), ('7f', {False}),
                         ('77', {False}), ('7e', {False, True}), ('76', {False, True}),
                         ('7c', {False, True})]:
            result, gaps = graph(op + ' 02 39 c8 90')
            self.assertFalse(gaps)
            self.assertEqual({b for b in result if None in result[b]}, bits, op)
            self.assertEqual(result[True] - {None}, {0x1002})

    def test_self_xor_overwrites_comparison(self):
        result, gaps = graph('39 f2 31 db 8b 12')
        self.assertEqual(result, {False: set(), True: {0x1002}})
        self.assertFalse(gaps)
        self.assertEqual(graph('31 cb 90')[0], {False: {0x1000}, True: {0x1000}})

    def test_loop_merges_states(self):
        result, gaps = graph('49 75 fd 90')  # dec / jne back
        self.assertEqual(result, {False: set(), True: {0x1000}})
        self.assertFalse(gaps)

    def test_calls_shifts_indirection_and_missing_targets_remain_open(self):
        for sample in ('e8 00 00 00 00', 'd3 e7', 'ff e0', 'eb 01', 'eb ff'):
            result, gaps = graph(sample + ' 90')
            self.assertTrue(gaps, sample)
            self.assertFalse(result[False] | result[True])

    def test_branch_past_fault_to_return_or_back_to_fault(self):
        for tail, expected in [('5f c2 08 00', set()), ('eb fd', {0x1000})]:
            # cmp / jne past stop / stop / return or jmp back
            sample = bytes.fromhex('39 c1 75 01 90 ' + tail)
            result, gaps = trace_flags(decoder().disasm(sample, 0x1000), 0x1000, 0x1004)
            self.assertEqual(result, {False: expected, True: {0x1000}})
            self.assertFalse(gaps)

    def test_missing_boundary(self):
        with self.assertRaisesRegex(ValueError, 'boundary'):
            trace_flags([], 1, 2)

    def test_review_rejects_gaps_even_when_a_path_matches(self):
        sample = bytes.fromhex('74 02 ff e0') + bytes([0x90]) * 53
        out = StringIO()
        with redirect_stdout(out), self.assertRaisesRegex(ValueError, 'ZF paths'):
            flag_review(list(decoder().disasm(sample, 0x528D92)))
        self.assertIn('Incoming ZF can survive', out.getvalue())
        self.assertIn('indirect branch', out.getvalue())
