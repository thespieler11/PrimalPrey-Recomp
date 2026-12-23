"""Synthetic attachment records only."""
from struct import pack
from unittest import TestCase

from Docs.stability.clip_attachment import attachment_report, endpoints, initial_scale, records


def synthetic(kind, flags=8):
    header = pack('<4s9h', b'SSMO', kind, 0, 5, 2, 0, 2, 0, 1, 0)
    body = pack('<3h26xh2x', 0, 1, 2, 0) + pack('<3h26xh2x', 2, 4, 3, 0)
    for x in (1, 6):
        # Raw ID 4 duplicates 1. The nearer shared endpoint changes in
        # frame two, but the selected ID must remain the frame-zero ID.
        xyz = (0, 0, 0, x, 2, -1, 4, 2, -1, 0, 3, 0, x, 2, -1)
        body += pack('<IIhb', 0, 0, 0, 1)
        body += pack('<15f', *xyz) if kind == 1 else pack('<15h', *(v*64 for v in xyz))
    return header + body + pack('<IIhhh', flags, 0, 0, 0, 0)


class AttachmentTests(TestCase):
    def test_scale_endpoints_and_lower_threshold(self):
        self.assertAlmostEqual(initial_scale(0), 0.9)
        self.assertAlmostEqual(initial_scale(32767), 1.3)
        self.assertLess(initial_scale(26764), 1.22673)
        self.assertGreater(initial_scale(26765), 1.22673)
        with self.assertRaises(ValueError):
            initial_scale(32768)

    def test_fixed_order_after_merge_and_coordinate_conversion(self):
        for kind in (1, 2):
            names = []
            self.assertEqual(list(records(synthetic(kind), names)),
                             [(0, 0, (2, 1, -1), (2, 1, -4)),
                              (0, 1, (2, 1, -6), (2, 1, -4))])
            self.assertEqual(names, [b''])
            self.assertEqual(list(records(synthetic(kind, 0))), [])

    def test_ties_and_malformed_topology_stop_the_check(self):
        for last in (1, 1+2**-26):
            cols = [[(x, 0, 0)] for x in (0, -1, last, 2)]
            for second in ((1, 2, 3), (1, 1, 3), (0, 1, 2)):
                with self.assertRaises(ValueError):
                    endpoints(((0, 1, 2), second), cols)

    def test_no_negative_result_from_short_scratch(self):
        with self.assertRaisesRegex(ValueError, 'Incomplete'):
            attachment_report(None, {}, lambda address, length: bytes(length-1))
