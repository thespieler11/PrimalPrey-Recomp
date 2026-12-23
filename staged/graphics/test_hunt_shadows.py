from unittest import TestCase, main

from hunt_mesh import Mesh
from hunt_shadows import LIMIT, SLOTS, capacity, demand, receiver_masks, windows
from hunt_shared import BATCH, Entry, MAX_BASE, RECORDS, measure


class ShadowTests(TestCase):
    def test_cap_and_individual_batch_boundary(self):
        self.assertEqual(LIMIT, 483)
        self.assertEqual(3*LIMIT, BATCH-1)
        entries = [Entry(1, 0x47, 3, 3, i*3, declared=3) for i in range(LIMIT+1)]
        self.assertEqual(measure(entries[:-1], indexed=True).batches, 1)
        self.assertEqual(measure(entries, indexed=True).batches, 2)
        with self.assertRaises(ValueError):
            measure([Entry(1, 0x47, 3, 3, 0)], indexed=True)

    def test_emission_counts_references_even_when_slots_repeat(self):
        refs = [0, 1, -1, 0, -2]+[-1]*(SLOTS-5)
        slots = [4, None]+[0]*(SLOTS-2)
        row = demand(refs, slots, vertices_used=9, indexed_used=11)
        self.assertEqual((row.triangles, row.source_vertices, row.indexed_records), (8, 24, 8))
        self.assertEqual(row.last_base, 30)
        self.assertTrue(row.fits)

    def test_rejects_incomplete_or_invalid_snapshot(self):
        refs = list(range(SLOTS))
        counts = [0]*SLOTS
        for r, c in ((refs[:2], counts), (refs, counts[:-1]), (refs+[0], counts),
                     (refs, [LIMIT+1]+counts[1:]), (refs, [-1]+counts[1:]),
                     ([SLOTS]+refs[1:], counts), ([False]+refs[1:], counts)):
            with self.assertRaises(ValueError):
                demand(r, c)

    def test_signed_source_and_record_limits_are_independent(self):
        refs = list(range(SLOTS))
        counts = [2]+[0]*(SLOTS-1)
        self.assertTrue(demand(refs, counts, vertices_used=MAX_BASE-3).fits)
        self.assertFalse(demand(refs, counts, vertices_used=MAX_BASE-2).fits)
        self.assertTrue(demand(refs, counts, indexed_used=RECORDS-2).fits)
        self.assertFalse(demand(refs, counts, indexed_used=RECORDS-1).fits)
        self.assertEqual(capacity(0, 0), 10923)
        self.assertEqual(capacity(23784, 0), 2995)
        self.assertEqual(capacity(MAX_BASE+1, 0), 0)
        self.assertIsNone(demand(refs, [None]*SLOTS).last_base)
        for invalid in ((-1, 0), (0, RECORDS+1), (True, 0)):
            with self.assertRaises(ValueError):
                capacity(*invalid)

    def test_all_saturated_is_only_a_structural_ceiling(self):
        row = demand(range(SLOTS), [LIMIT]*SLOTS)
        self.assertEqual((row.triangles, row.source_vertices), (27048, 81144))
        self.assertFalse(row.fits)

    def test_shared_faces_count_once_and_code_bit_filters(self):
        mesh = Mesh((3, 2), 1., (), (), ((0, 1), (0, 2), (), (3,), (2,), (4,)),
                    face_codes=(7, 2, 1, 7, 3))
        masks = receiver_masks(mesh)
        self.assertEqual(list(windows(masks, mesh.size, 1)), [1, 2, 0, 1, 1, 1])
        self.assertEqual(list(windows(masks, mesh.size, 2)), [3, 3])
        for side in (0, 3, True):
            with self.assertRaises(ValueError):
                list(windows(masks, mesh.size, side))


if __name__ == "__main__":
    main()
