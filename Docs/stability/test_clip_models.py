"""Exercise the count audit with invented metadata and coordinate triples only."""
from struct import pack
from unittest import TestCase
import zlib

from ssm_counts import predict, source


def sample(kind, mode, marked):
    header = pack('<4s9h', b'SSMO', kind, int(mode != 'plain'), 4, 1, 1, 2, 1, 1, 1)
    body = pack('<3h26xh2x', 0, 1, 2, 0) + pack('<Ih', 0, 0)
    for last in (0, 1):
        # Only vertices 0 and 1 coincide throughout. Vertex 3 moves in frame two.
        body += pack('<IIhb', 0, 0, 0, 1)
        body += pack('<12f' if kind == 1 else '<12h', 0,0,0, 0,0,0, 1,0,0, 0,last,0)
    body += pack('<IIhhhI', 0, 0, 1, 0, 0, 0)
    body += pack('<IIhhh', 0x400 if marked else 0, 0, 0, 0, 0)
    body += pack('<Bh8sh', 0, 8, b'PreShell', 0)
    if mode == 'plain':
        return header + body
    stored = zlib.compress(body) if mode == 'packed' else body
    return header + pack('<II', len(body), len(stored)) + stored


class ModelCounts(TestCase):
    def test_merge_then_duplicate_only_selected_vertices(self):
        for mode in ('plain', 'packed', 'equal'):
            for kind in (1, 2):
                for marked in (False, True):
                    data = sample(kind, mode, marked)
                    raw, errors, faces, cursor = source(data)
                    self.assertEqual((raw, errors), ((4, 1), 0))
                    self.assertEqual(predict(data, faces, cursor),
                                     ((5, 2) if marked else (3, 1), marked))

    def test_reject_bad_lengths_and_flag_negative_index(self):
        data = sample(1, 'plain', True)
        self.assertEqual(source(data[:22]+b'\xff\xff'+data[24:])[1], 1)
        for broken in (data[:-1], data+b'x'):
            _, _, faces, cursor = source(broken)
            with self.assertRaises(ValueError):
                predict(broken, faces, cursor)
        with self.assertRaises(ValueError):
            source(sample(2, 'packed', True)[:-1])
