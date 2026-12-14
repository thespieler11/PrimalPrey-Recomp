"""Synthetic coverage, control-flow and queue joins, no game data."""
from struct import pack
from unittest import TestCase

from clip_image import decoder
from clip_lifetime import reaching_writes
from Docs.stability.clip_history import (BASE, PARSER, STATUS, STRIDE, X_RANGE, Y_RANGE,
                                         census, compare_queue, slot_result)


class LifetimeTests(TestCase):
    def test_reaching_writes_accepts_alternative_path_and_partial_write(self):
        # xor ebx,ebx / je join / mov bl,1 / join: ret
        block = list(decoder().disasm(bytes.fromhex('31 db 74 02 b3 01 c3'), 0))
        self.assertEqual(reaching_writes(block, 'ebx', {6}), {6: {0, 4}})

    def test_missing_definition_and_loop(self):
        # A backwards edge carries an explicit definition to the entry.
        block = list(decoder().disasm(bytes.fromhex('90 31 db 75 fb c3'), 0))
        self.assertEqual(reaching_writes(block, 'ebx', {0, 5}), {0: {None, 1}, 5: {1}})
        with self.assertRaises(ValueError):
            reaching_writes(block[:-1], 'ebx', {0})

    def test_overlapping_ranges_and_unaligned_start(self):
        payload = b'!' + pack('<4I', BASE-4, BASE+4*STRIDE, BASE+5*STRIDE, BASE+80*STRIDE)
        ranges = [(BASE-5, len(payload), 0), (BASE, 8, 5)]
        self.assertEqual(census(payload, ranges), (16, 3, 2, 1))
        self.assertEqual(census(payload, [(0, 17, 0)]), (0, 0, 0, 0))

    def test_partial_fields_and_scale_endpoints(self):
        for y in Y_RANGE:
            for x in X_RANGE:
                self.assertIn('both pose ranges match', slot_result(-2, y, x))
        self.assertIn('ordinary', slot_result(-2, 64, 64))
        self.assertIn('marker', slot_result(-1, Y_RANGE[0], X_RANGE[0]))
        self.assertEqual(slot_result(None, Y_RANGE[1], None), 'incomplete')
        self.assertEqual(slot_result(-2, Y_RANGE[0]-1, None), 'outside pose ranges')
        self.assertEqual(slot_result(-2, None, X_RANGE[1]+1), 'outside pose ranges')


class JoinTests(TestCase):
    def setUp(self):
        self.root = r = BASE+4*STRIDE
        self.data = {
            0x115A134C: pack('<4I', 0xEC59348, 372, 0xEB75020, 628),
            0xEB75020+608*12: pack('<3i', 357, 358, 359),
            0xEC59348+357*8: bytes(24),
            0x1AFB08: bytes(16), 0x1AFB78: bytes(0x34), 0x1AFC98: bytes(4),
            r+0x10: bytes(2), STATUS: pack('<H', 65535),
        }
        for address, value in ((PARSER+0x47294, BASE), (PARSER+0x47330, 6), (BASE-4, 80),
                               (r+0x70, 1), (r+0x80, 1), (r+0x84, 1), (r+0x94, 4),
                               (r+0x228, 64), (r+0x22C, 64), (r+0xC, STATUS-0x5C),
                               (r+0x98, 10), (r+STRIDE+0x98, 692),
                               (r+STRIDE+0x94, 0xFFFFFFFE),
                               (r+STRIDE+0x228, Y_RANGE[0]), (r+STRIDE+0x22C, X_RANGE[1])):
            self.data[address] = pack('<I', value)
        self.reads = []

    def compare(self):
        def memory(addr, size):
            self.reads.append(addr)
            result = self.data.get(addr)
            if result is not None:
                self.assertEqual(len(result), size)
            return result
        return '\n'.join(compare_queue(memory, lambda a, n: bytes(n)))

    def test_match_and_incomplete_candidates(self):
        text = self.compare()
        self.assertIn('candidate 5: marker and both pose ranges match', text)
        self.assertEqual(text.count('incomplete'), 3)
        self.assertIn('direct append: True', text)
        self.assertNotIn(self.root+0x7C, self.reads)

    def test_bad_or_missing_anchor_prevents_child_reads(self):
        for address in (0x115A134C, 0xEB75020+608*12, 0xEC59348+357*8, 0x1AFB78,
                        BASE-4, PARSER+0x47330, self.root+0xC, self.root+0x80,
                        self.root+0x228, self.root+0x10, STATUS):
            old = self.data[address]
            self.data[address] = bytes([7])*len(old)
            self.assertIn('no slot comparison', self.compare())
            self.data[address] = old
        self.assertNotIn(BASE+STRIDE+0x94, self.reads)
        self.data.pop(self.root+0x94)
        self.assertIn('incomplete', self.compare())
        self.assertNotIn(BASE+STRIDE+0x94, self.reads)

    def test_type_two_uses_indirect_status_field(self):
        self.data[self.root+0x10] = pack('<H', 2)
        self.data[self.root+0x8C] = pack('<I', STATUS)
        self.assertIn('one-request shape agree', self.compare())
        self.assertNotIn(self.root+0xC, self.reads)

    def test_preceding_equal_key_including_slot_zero_wins(self):
        for i in range(6):
            self.data[BASE+i*STRIDE+0x6C] = pack('<I', i % 5)
        self.assertIn('candidate 5: earlier equal key wins', self.compare())
        self.assertNotIn(self.root+STRIDE+0x94, self.reads)

    def test_later_requester_or_unreset_list_invalidates_join(self):
        for off in (0x70, 0x7C, 0x80, 0x84):
            addr = self.root+STRIDE+off
            self.data[addr] = pack('<I', 1)
            self.assertIn('conflicts with last requester', self.compare())
            self.data[addr] = bytes(4)
        self.assertIn('candidate 5: marker', self.compare())
