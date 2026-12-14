"""Synthetic operand and span checks, without Windows execution."""
import unittest
from clip_image import decoder
from clip_records import copy_fields, record_writes, check_records, DIMENSIONS


def sample(code):
    return list(decoder().disasm(bytes.fromhex(code), 0x1000))


class RecordTests(unittest.TestCase):
    def test_copy_requires_same_register_and_width(self):
        self.assertEqual(copy_fields(sample('8b 51 18 89 50 24')), {0x18: 0x24})
        for code in ('8b 51 18 89 58 24', '8b 51 18 66 89 50 24',
                     '8b 51 18 89 52 24', '8b 51 18 90 89 50 24'):
            self.assertEqual(copy_fields(sample(code)), {})

    def test_partial_overlap_and_read(self):
        self.assertEqual(record_writes(sample('8b 90 28 02 00 00'), False), set())
        writes = record_writes(sample('89 90 26 02 00 00'), False)
        self.assertEqual(writes & DIMENSIONS, {0x228, 0x229})

    def test_copy_length_and_counter(self):
        block = sample('8d 7c 0a 14 b9 10 00 00 00 f3 a5 89 85 30 73 04 00')
        self.assertEqual(record_writes(block, True), set(range(0x14, 0x54)))

    def test_reject_unknown_side_effects(self):
        for code in ('f3 a5', 'e8 00 00 00 00', '89 10', '89 14 8a',
                     '8d 7c 0a 14 b9 90 00 00 00 f3 a5'):
            with self.assertRaises(ValueError):
                record_writes(sample(code), True)
        with self.assertRaisesRegex(ValueError, 'Incomplete'):
            check_records(lambda start, end: [])
