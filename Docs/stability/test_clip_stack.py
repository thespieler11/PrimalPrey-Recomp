"""Check the optional slot joins without a game installation or minidump."""
from itertools import product
from unittest import TestCase

from clip_replay import edge_path

from incident import shadow_slots


class ShadowStackTests(TestCase):
    def setUp(self):
        # Invented register values at independently calculated December slots.
        self.words = {
            0x1AFB18: 8, 0x1AFB1C: 8*60, 0x1AFB20: 0x10002300,
            0x1AFB60: 0x50ABA9, 0x1AFB64: 0xDEADBEEF, 0x1AFB74: 8,
            0x1AFB88: 16, 0x1AFB98: 0x2300, 0x1AFB9C: 1, 0x1AFBC8: 0x50A2F6,
            0x1AF7D8: 3, 0x1AF7DC: 0x1AF860, 0x1AF7E0: 0x1AF870,
            0x1AF7E4: 0x20000000, 0x1AF7F0: 0xDEADBEEF, 0x1AF844: 0x10002300,
        }

    def read(self):
        def word(address):
            if address not in self.words:
                raise ValueError('not captured')
            return self.words[address]
        return shadow_slots(0x1AF850, 0x10002300, 0x20000000, word)

    def test_preceding_clip_writes_stop_before_saved_edi(self):
        # For a returning triangle with no upper copies, a rejected edge
        # appends nothing. An ascending lower clip appends two, others one.
        # Include the final closure copy even for an empty output polygon.
        counts = set()
        for xs in product((-2, -1, 0, 1, 2, 3, 4), repeat=3):
            pairs = list(zip(xs, xs[1:] + xs[:1]))
            paths = [edge_path(a, b, 3) for a, b in pairs]
            if any('upper' in path for path in paths):
                continue
            emitted = sum((path != 'reject') + (path == 'lower' and a < b)
                          for path, (a, b) in zip(paths, pairs))
            counts.add(emitted)
            self.assertLessEqual(0x1AF7A8 + 8*(emitted+1), 0x1AF7D8)
        self.assertEqual(max(counts), 5)

    def test_matches(self):
        self.assertEqual(self.read(), {
            'root ordinal': 16, 'candidate record base': 0x10000000,
            'surface slot': 8, 'surface class': 1, 'candidate table size': 32,
            'candidate child list position': 3})

    def test_size_breaks(self):
        for slot, size_class in ((0, 0), (7, 0), (8, 1), (23, 1), (24, 2), (55, 2)):
            self.words[0x1AFB18] = self.words[0x1AFB74] = slot
            self.words[0x1AFB1C] = 60*slot
            self.words[0x1AFB9C] = size_class
            self.assertEqual(self.read()['surface class'], size_class)
        self.words[0x1AFB9C] = 0
        self.assertNotIn('candidate table size', self.read())

    def test_missing_and_reused_slots(self):
        del self.words[0x1AF7DC]
        self.words[0x1AFB98] += 1
        self.words[0x1AFB74] = 9
        self.assertEqual(self.read(), {})

    def test_reject_unmatched_outer_return_and_bad_position(self):
        self.words[0x1AFBC8] = 0
        self.words[0x1AF7D8] = 0x8000
        self.assertEqual(self.read(), {})
