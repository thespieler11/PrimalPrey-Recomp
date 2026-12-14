from unittest import TestCase, main

from hunt_declarations import field_mask
from hunt_shared import Entry, Peak, measure, split_quads


class DeclarationTests(TestCase):
    def test_wide_store_includes_declaration(self):
        self.assertEqual(field_mask([(0, 4), (4, 1), (8, 2)]), "WWWWW...WW..")
        self.assertEqual(field_mask([(4, 1), (8, 2), (0, 2)]), "WW..W...WW..")
        for bad in ((11, 2), (-1, 2), (0, 3)):
            with self.assertRaises(ValueError):
                field_mask([bad])

    def test_one_source_two_records(self):
        pair = split_quads(9, 17, .5, indexed=True, declarations=(4, 4))
        self.assertEqual([e.tag for e in pair], [1, 6])
        self.assertEqual([e.source for e in pair], [17, 17])
        self.assertEqual(measure(pair, indexed=True), Peak(2, 1, 8, 12))
        expanded = split_quads(9, 17, .5, indexed=False)
        self.assertEqual([e.tag for e in expanded], [0, 4])
        self.assertEqual(measure(expanded, indexed=False), Peak(2, 1, 8, 12))

    def test_stored_float_controls_endpoint_selection(self):
        for fraction, first in ((0., True), (1.e-60, True), (1., False), (1.-1.e-10, False)):
            self.assertEqual([e.tag for e in split_quads(2, 8, fraction, indexed=False)],
                             [0] if first else [4])
            records = split_quads(2, 8, fraction, indexed=True, declarations=(4,))
            self.assertEqual([e.tag for e in records], [1] if first else [6])

    def test_two_records_can_cross_the_batch_boundary(self):
        pair = split_quads(7, 2, .25, indexed=True, declarations=(4, 4))
        entries = (Entry(7, 0, 1446, 1446, 0, 0), *pair)
        self.assertEqual(measure(entries, indexed=True), Peak(3, 2, 1450, 1452))

    def test_unknown_values_stop_replay(self):
        for bad in (-1., 1.1, float("nan"), None, True):
            with self.assertRaises(ValueError):
                split_quads(3, 8, bad, indexed=False)
        for counts in ((), (4,), (4, 0), (3, 4), (4, 4, 4)):
            with self.assertRaises(ValueError):
                split_quads(3, 8, .5, indexed=True, declarations=counts)
        with self.assertRaises(ValueError):
            split_quads(3, 8, .5, indexed=False, declarations=(4, 4))


if __name__ == "__main__":
    main()
