from unittest import TestCase, main

from shadow_light import FLOOR, codes, interval, light, ordinal, window


class ShadowLightTests(TestCase):
    def test_fixed_february(self):
        self.assertEqual(ordinal(1, 1), 1)
        self.assertEqual(ordinal(2, 28), 59)
        self.assertEqual(ordinal(2, 29), ordinal(3, 1))
        self.assertEqual(ordinal(3, 1), 60)
        self.assertEqual(ordinal(12, 31), 365)

    def test_symmetric_window_and_late_year_offset(self):
        self.assertEqual(window(180), (300, 1200))
        self.assertEqual(window(90), window(270))
        self.assertEqual(window(365), (485, 1015))
        self.assertEqual(window(1), (479, 1021))

    def test_no_lower_time_clamp_but_elapsed_stops_at_end(self):
        self.assertEqual(light(180, 0).scalar, FLOOR)
        self.assertEqual(light(180, 0).fill, 247)
        self.assertAlmostEqual(light(180, 250).scalar, .1, places=6)
        self.assertEqual(light(180, 1200), light(180, 1439))
        self.assertEqual(light(180, 1439).fill, 229)

    def test_transitions_on_both_sides(self):
        self.assertEqual(interval(180), (358, 1142))
        self.assertEqual([light(180, m).fill for m in (357, 358, 1142, 1143)],
                         [65, 191, 191, 98])
        self.assertEqual(light(180, 358).scalar, .25)
        self.assertAlmostEqual(light(180, 357).scalar, 1-.006*43, places=6)
        self.assertAlmostEqual(light(180, 1143).scalar, 1-.009*43, places=6)

    def test_calendar_edges_and_common_minutes(self):
        intervals = [interval(day) for day in range(1, 366)]
        self.assertEqual(max(a for a, b in intervals), 519)
        self.assertEqual(min(b for a, b in intervals), 981)
        for day, (a, b) in enumerate(intervals, 1):
            self.assertEqual([light(day, m).plateau for m in (a-1, a, 519, 981, b, b+1)],
                             [False, True, True, True, True, False])

    def test_precision_at_start(self):
        self.assertEqual(light(90, 390).fill, 152)
        self.assertEqual(light(90, 390, narrow=True).fill, 153)

    def test_distinct_words_depend_on_weight(self):
        for weight, count in ((64, (3, 3)), (128, (5, 6)), (255, (5, 12))):
            g1, q2 = (codes(191, weight, q) for q in (1, 2))
            self.assertEqual(g1, q2[::4])
            self.assertEqual((len(set(g1)), len(set(q2))), count)
        self.assertEqual(set(codes(0, 255, 2)), {0xf000})

    def test_out_of_domain(self):
        for fn, args in ((ordinal, (2, 30)), (ordinal, (13, 1)), (ordinal, (4, 31)),
                         (light, (True, 60)), (light, (366, 60)), (light, (180, -1)),
                         (light, (180, 1440)), (light, (180, 1.5)),
                         (codes, (256, 10, 2)), (codes, (191, 0, 0))):
            with self.assertRaises(ValueError):
                fn(*args)


if __name__ == "__main__":
    main()
