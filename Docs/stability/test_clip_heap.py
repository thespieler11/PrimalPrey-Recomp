"""Exercise the optional dump join with in-memory, non-game data."""
from io import BytesIO
from struct import pack, pack_into
from unittest import TestCase

from clip_heap import compare, matched_memory


def fixture(kind, indices=(0, 1, 371)):
    # Deliberately split a frame and binding across descriptors. Make the
    # memory64 payload order differ from address order.
    binding = pack('<4I', 0xEC59348, 372, 0xEB75020, 628)
    stack = bytes(range(256))*2
    code = bytes(range(256))
    def archived(va, size):
        if va == 0x528DCA-128:
            return code
        return stack[va-0x1AF760:va-0x1AF760+size]

    blocks = [(0x528DCA-128, code), (0x1AF760, stack[:160]), (0x1AF800, stack[160:]),
              (0x115A134C, binding[:11]), (0x115A1357, binding[11:]),
              (0xEB76CA0, pack('<3i', *indices)), (0xEC59348, archived(0x1AF818, 16)),
              (0xEC59348+371*8, archived(0x1AF828, 8))]
    data = bytearray(1536)
    pack_into('<4sIII', data, 0, b'MDMP', 0, 3, 32)
    pack_into('<9I', data, 32, 7, 2, 70, 6, 168, 72, kind, 160, 1024)
    pack_into('<IIIIQQIIQQ', data, 72, 42, 0, 0xC0000005, 0, 0, 0x528DCA, 2, 0, 0, 608)
    pack_into('<II', data, 232, 716, 256)
    if kind == 5:
        pack_into('<I', data, 1024, len(blocks))
    else:
        pack_into('<QQ', data, 1024, len(blocks), len(data))
    for i, (va, block) in enumerate(blocks):
        if kind == 5:
            pack_into('<QII', data, 1028+16*i, va, len(block), len(data))
        else:
            pack_into('<QQ', data, 1040+16*i, va, len(block))
        data.extend(block)
    return data, archived


class ComparisonTests(TestCase):
    def test_budget_order_and_invalid_ids(self):
        for kind in (5, 9):
            for ids, expected in (((0, 1, 371), 52), ((-1, 372, 2**31-1), 28)):
                data, archived = fixture(kind, ids)
                memory = matched_memory(BytesIO(data), archived, 42, bytes(48))
                reads = []
                def record(va, size):
                    reads.append((va, size))
                    return memory(va, size)
                lines = '\n'.join(compare(record, archived))
                self.assertEqual(reads[:2], [(0x115A134C, 16), (0xEB76CA8, 4)])
                self.assertEqual(sum(n for va, n in reads), expected)
                self.assertIn('All three extreme pairs' if expected == 52 else 'All IDs outside', lines)

    def test_conflicts_and_missing_memory(self):
        data, archived = fixture(5)
        for offset in (0, 72, 120, 412, 1536, 1536+256+160):
            data[offset] ^= 1
            with self.assertRaises(ValueError):
                matched_memory(BytesIO(data), archived, 42, bytes(48))
            data[offset] ^= 1
        # Last range now disagrees with the point copy of corner one.
        pack_into('<Q', data, 1028+16*7, 0xEC59348)
        memory = matched_memory(BytesIO(data), archived, 42, bytes(48))
        with self.assertRaisesRegex(ValueError, 'Conflicting'):
            compare(memory, archived)
        for value in (None, bytes(16)):
            def absent(va, size):
                self.assertEqual((va, size), (0x115A134C, 16))
                return value
            self.assertEqual(len(compare(absent, archived)), 1)
