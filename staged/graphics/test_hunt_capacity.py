from unittest import TestCase, main

from hunt_capacity import preflight, select, slots
from hunt_sampling import list_slots


class CapacityTests(TestCase):
    def test_routes_have_different_extents(self):
        self.assertEqual(slots(22, "setup"), 559)
        self.assertEqual(slots(22, "restore"), 187)
        self.assertEqual(slots(23, "override"), 187)
        self.assertEqual(slots(200, "override"), 8942)
        self.assertEqual(slots(1, "override"), 14)
        for n in range(2, 257):
            self.assertEqual(slots(n, "setup"), list_slots(n))
            for route in ("restore", "override"):
                self.assertEqual(slots(n, route), list_slots(n//2))

    def test_unknown_route_and_bad_span(self):
        for span, route in ((22, "unknown"), (0, "restore"), (True, "setup"), (257, "setup")):
            with self.assertRaises(ValueError):
                slots(span, route)

    def test_reject_entire_extension_at_boundary(self):
        original = list(range(123, -1, -1))
        snapshot = original.copy()
        other = list(range(124, 186))
        columns = list(range(186, 203))
        with self.assertRaises(ValueError):
            preflight(original, other, columns, (64, 64), 187)
        self.assertEqual(original, snapshot)
        full = preflight(original, other, columns, (64, 64), 203)
        self.assertEqual(full, tuple(snapshot + other + columns))
        with self.assertRaises(ValueError):
            preflight(original, other, columns, (64, 64), 202)

    def test_masked_duplicates_and_bounds(self):
        self.assertEqual(preflight((5, 1), (5, 2, 3, 3), (3, 0), (3, 2), 5),
                         (5, 1, 2, 3, 0))
        for extra in ((6,), (-1,), (True,)):
            with self.assertRaises(ValueError):
                preflight((1,), (), extra, (3, 2), 6)
        with self.assertRaises(ValueError):
            preflight((1, 1), (), (), (3, 2), 6)

    def test_subsets_can_overlap_without_reordering(self):
        flags = (1, 0, 0, 2, 0)
        links = (True, True, False, False, False)
        result = select((3, 1, 0, 2), flags, links)
        self.assertEqual(result.flagged, (3, 0))
        self.assertEqual(result.linked, (1, 0))
        self.assertEqual(result.primary, (3, 1, 0, 2))

    def test_missing_state_is_not_inferred(self):
        for flags, links in (((1,), ()), ((None,), (True,)), ((1,), (None,))):
            with self.assertRaises(ValueError):
                select((0,), flags, links)
        self.assertEqual(select((0,), (1, None), (False, None)).flagged, (0,))


if __name__ == "__main__":
    main()
