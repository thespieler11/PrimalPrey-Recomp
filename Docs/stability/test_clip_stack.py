"""Check the optional slot joins without a game installation or minidump."""
from itertools import product
from unittest import TestCase

from clip_replay import edge_path

from incident import prior_polygon, shadow_slots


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


class PriorFaceTests(TestCase):
    def setUp(self):
        # Hypothetical counters and saves combined with the published scratch.
        r = 0x1159D310
        self.regs = {'ESP': 0x1AF754, 'EAX': r}
        self.words = {
            0x1AF754: 0, 0x1AF758: 0x1AF7A8, 0x1AF75C: r, 0x1AF760: 0x1AF828,
            0x1AF764: r, 0x1AF768: 0x528F0D, 0x1AF794: 608, 0x1AF798: r,
            0x1AF7A0: r, 0x1AF7A4: 3, 0x1AF7EC: 3, 0x1AF7FC: 0x1AF844, 0x1AF83C: 128,
        }
        for i, v in enumerate((25, 74, 34, 75, 26, 74, 25, 74)):
            self.words[0x1AF7A8+4*i] = v

    def read(self):
        def word(va):
            if va not in self.words:
                raise ValueError('absent')
            return self.words[va]
        return '\n'.join(prior_polygon(self.regs, 0x1AF844, 608, word))

    def test_rotation_and_rejection(self):
        self.assertIn('limits 127', self.read())
        self.assertIn('gather order (26, 74), (25, 74), (34, 75)', self.read())
        self.words[0x1AF7A4] = self.words[0x1AF7EC] = 0
        self.assertIn('607 candidate fully rejected', self.read())
        self.assertNotIn('gather order', self.read())

    def test_avoid_attribution(self):
        for va in list(self.words):
            if va == 0x1AF83C:
                continue
            old = self.words.pop(va)
            self.assertNotIn('gather order', self.read())
            self.words[va] = old
        for va in (0x1AF754, 0x1AF758, 0x1AF7A4, 0x1AF7EC, 0x1AF7C0):
            self.words[va] += 1
            self.assertNotIn('gather order', self.read())
            self.words[va] -= 1
        self.words[0x1AF7B0] = 0
        self.assertNotIn('gather order', self.read())
