from struct import pack, pack_into
from unittest import TestCase, main

from hunt_group_budget import verify_peak
from hunt_placements import Summary, parse_sections
from hunt_shared import Peak


def fixture(primary, other, *, extra=b"", points=2, size=16):
    names = pack("<IHcIHc", 1, 1, b"a", 1, 1, b"b")
    definition = bytearray(97)
    pack_into("<H", definition, 0, 12)
    pack_into("<5H", definition, 17, *primary)
    pack_into("<5H", definition, 27, *other)
    pack_into("<H", definition, 95, points)
    body = pack("<I", 1)+definition+bytes(size)
    return pack("<BBI", 12, 0, len(names))+names+pack("<BBI", 13, 0, len(body))+body+extra


class PlacementTests(TestCase):
    def test_choices_have_overlapping_routes(self):
        summary = parse_sections(fixture([0, 1, 0, 1, 0], [0]*5))
        self.assertEqual(summary, Summary((1, 1), 1, 2, 12, 12, 12, 12))
        self.assertEqual(summary.quad_records, 24)

    def test_fallback_may_be_the_only_direct_choice(self):
        self.assertEqual(parse_sections(fixture([1]*5, [1]*5)).direct, 0)
        self.assertEqual(parse_sections(fixture([1]*5, [1, 1, 1, 1, 0])).direct, 12)
        self.assertEqual(parse_sections(fixture([0]*5, [1]*5)).possible_objects, 0)

    def test_reject_unknown_choices_and_lengths(self):
        for payload in (fixture([0]*5, [2]*5), fixture([0]*5, [0]*5, size=8),
                        fixture([0]*5, [0]*5, points=1, size=8),
                        fixture([0]*5, [0]*5, extra=b"x"), b""):
            with self.assertRaises(ValueError):
                parse_sections(payload)

    def test_expanded_stress_includes_both_halves(self):
        indexed, expanded = verify_peak(((4, 2),), split_sources=3)
        self.assertEqual(indexed, Peak(1, 1, 4, 6))
        self.assertEqual(expanded, Peak(8, 1, 30, 42))


if __name__ == "__main__":
    main()
