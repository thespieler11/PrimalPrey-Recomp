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


class OwnerChecks(TestCase):
    def test_order_after_merge_and_shell(self):
        from ssm_counts import prepare
        data = sample(1, 'plain', True)
        # Last vertex becomes a distinct trajectory in frame two.
        data = data[:22] + pack('<3h', 3, 1, 2) + data[28:]
        _, _, faces, cursor = source(data)
        self.assertEqual(prepare(data, faces, cursor),
                         ((6, 2), True, [[(2, 0, 1)], [(3, 5, 4)]]))

    def test_conditional_boundary_and_exact_indices(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        # Five positive visits. Earlier model repeats four times.
        records = {'large': ((90, 153), [a*152, a]), 'small': ((12, 20), [a*20])}
        self.assertEqual(list(owners(records)), [('small', 0, 0, 608, 1 << 360)])
        self.assertTrue(list(owners(records, (360, 361, 362))))
        self.assertFalse(list(owners(records, (361, 360, 362))))
        self.assertFalse(list(owners(records, (359, 360, 361))))
        records['large'] = ((90, 153), [a*153])
        self.assertFalse(list(owners(records)))

    def test_last_24_and_chain_inside_group(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        b = [(2, 3, 4)]
        c = [(4, 5, 0)]
        records = {'one': ((372, 632), [a*607+b+c*20, a*4])}
        self.assertFalse(list(owners(records)))
        records['one'] = ((372, 632), [a*607+b+[(4, 5, 6)]*20, a*4])
        self.assertEqual(list(owners(records)), [('one', 0, 608, 0, 1)])

    def test_omitted_earlier_group_and_suffix_cursor(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        # The sole removable group connects the corners if left in.
        records = {'start': ((340, 608), [a*608]),
                   'owner': ((18, 12), [a*4, a*8]),
                   'last': ((14, 12), [a*12])}
        self.assertEqual(list(owners(records, (340, 341, 342))),
                         [('owner', 1, 0, 608, 1 << 340), ('last', 0, 0, 608, 1 << 340)])

    def test_two_visits_fix_the_root_cursor_and_leave_no_suffix(self):
        from clip_owner import paired_children
        a = [(0, 1, 2)]
        records = {'root': ((360, 610), [a*608, a*2]),
                   'leaf': ((12, 22), [a*2, a*20])}
        expected = [('root', 'leaf', 1, 0, 608, (360, 361, 362))]
        self.assertEqual(list(paired_children(records)), expected)
        self.assertEqual(list(paired_children(records, (360, 361, 362))), expected)
        self.assertFalse(list(paired_children(records, (359, 360, 361))))
        # Moving both omitted faces to the root would require splitting
        # the group of 608, which the emission loop cannot do.
        records['leaf'] = ((12, 22), [a*22])
        self.assertFalse(list(paired_children(records)))
        records['root'] = ((360, 610), [a*606, a*4])
        records['leaf'] = ((12, 22), [[(3, 4, 5)]*2+a*20])
        self.assertEqual(list(paired_children(records)),
                         [('root', 'leaf', 0, 2, 606, (360, 361, 362))])
