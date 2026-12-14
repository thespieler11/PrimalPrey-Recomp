from itertools import repeat
from unittest import TestCase, main

from hunt_group_budget import verify_peak
from hunt_shared import Entry, Peak, RECORDS, WORDS, margins, measure


class SharedQueueTests(TestCase):
    def test_converted_group_sizes_feed_both_alternatives(self):
        indexed, expanded = verify_peak(((6, 4), (3, 1), (4, 2)))
        self.assertEqual(indexed, Peak(3, 1, 13, 21))
        self.assertEqual(expanded, Peak(7, 1, 21, 21))

    def test_terrain_extremes_are_independent(self):
        result = margins(1328, 7928)
        self.assertEqual(result.indexed_records, RECORDS-1328)
        self.assertEqual(result.expanded_records, RECORDS-7928)
        self.assertEqual(result.expanded_indices, WORDS-23784)
        self.assertEqual(result.triangle_appends, 2995)
        self.assertEqual(result.quad_appends, 2246)
        for count, stride in ((result.triangle_appends, 3), (result.quad_appends, 4)):
            self.assertLessEqual(23784+(count-1)*stride, 32767)
            self.assertGreater(23784+count*stride, 32767)
        self.assertEqual(margins(2000, 10923).triangle_appends, 0)
        for args in ((2000, 10924), (-1, 1), (3, 2), (True, 1)):
            with self.assertRaises(ValueError):
                margins(*args)

    def test_indexed_exact_fit_then_capacity_and_texture_flushes(self):
        entries = (Entry(2, 0x37, 4, 6), Entry(2, 0, 1446, 1500, 0, 0),
                   Entry(2, 7, 12, 24, 1, 0), Entry(3, 8, 3, 3, 2))
        self.assertEqual(measure(entries, indexed=True), Peak(4, 3, 1450, 1506))
        self.assertEqual(measure((), indexed=True), Peak())
        with self.assertRaisesRegex(ValueError, "skipped"):
            measure([Entry(2, 0, 1451, 1500, 0, 0)], indexed=True)

    def test_indexed_quads_lines_and_triangles(self):
        entries = (Entry(0, 2, 8, 12, 0), Entry(0, 3, 4, 4, 8), Entry(0, 4, 6, 6))
        self.assertEqual(measure(entries, indexed=True), Peak(3, 1, 18, 22))

    def test_later_producers_require_observed_declarations(self):
        for tag, v, i in ((1, 4, 6), (6, 4, 6), (0x47, 3, 3)):
            for declared in (None, 0, v-1, v+1):
                with self.assertRaisesRegex(ValueError, "declaration"):
                    measure([Entry(2, tag, v, i, 0, declared=declared)], indexed=True)
            entry = Entry(2, tag, v, i, 0, declared=v)
            self.assertEqual(measure([entry], indexed=True), Peak(1, 1, v, i))

    def test_expanded_order_and_repeated_texture(self):
        entries = (Entry(1, 1, 3, 3, 0), Entry(1, 2, 4, 6, 3), Entry(2, 3, 2, 2, 7),
                   Entry(1, 4, 4, 6, 0), Entry(1, 0, 4, 6, 1))
        self.assertEqual(measure(entries, indexed=False), Peak(5, 3, 8, 12))

    def test_word_capacity_is_per_batch(self):
        # Repeat one source record to isolate the consumer's output limits.
        quad = Entry(7, 0, 4, 6, 0)
        same = Entry(7, 3, 2, 2, 0)
        other = Entry(1, 3, 2, 2, 2)
        entries = [quad]*10922+[same, same]
        self.assertEqual(measure(entries, indexed=False).indices, WORDS)
        self.assertEqual(measure(entries+[other], indexed=False).batches, 2)
        with self.assertRaisesRegex(ValueError, "word"):
            measure(entries+[same], indexed=False)

    def test_fixed_record_capacity_survives_flushes(self):
        group = Entry(0, 0x37, 3, 3)
        self.assertEqual(measure(repeat(group, RECORDS), indexed=True).records, RECORDS)
        with self.assertRaisesRegex(ValueError, "queue record"):
            measure(repeat(group, RECORDS+1), indexed=True)

    def test_rejects_unknown_inconsistent_and_truncated_records(self):
        for entry in (Entry(1, 99, 3, 3), Entry(1, 0, 4, 6, 32768, 0),
                      Entry(1, 7, 4, 6, 0, 32768), Entry(1, 0, 4, 6, 0),
                      Entry(1, 2, 5, 6, 0), Entry(1, 3, 3, 3, 0),
                      Entry(1, 0x37, 3, 3, 0), Entry(1, 0x37, 8, 3),
                      Entry(1, 4, 3, 6), Entry(-1, 4, 3, 3)):
            with self.assertRaises(ValueError):
                measure([entry], indexed=True)
        for entry in (Entry(1, 1, 3, 3, 32768), Entry(1, 3, 4, 6, 0), Entry(1, 0, 4, 6)):
            with self.assertRaises(ValueError):
                measure([entry], indexed=False)


if __name__ == "__main__":
    main()
