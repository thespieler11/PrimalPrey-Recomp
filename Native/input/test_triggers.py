"""Synthetic shortcut sweeps. No controller or Steam required."""
import unittest

from check_triggers import check_sweep
from test_pairs import recorded


def sweep():
    base = recorded("select")[0]
    samples = []
    for i, (left, right, held, edge) in enumerate((
        (0, 0, "0", "0"), (.3, 0, "0", "0"), (.8, 0, "100", "100"),
        (1, .2, "100", "0"), (1, .7, "180", "80"), (1, 1, "180", "0"),
        (.47, 1, "180", "0"), (.35, 1, "80", "0"), (0, .45, "80", "0"),
        (0, 0, "0", "0"),
    )):
        samples.append(dict(base, step=str(i), lt=str(left), rt=str(right),
                            session_held_hex=held, session_pressed_hex=edge, pressed_hex=edge))
    return samples


class TriggerTests(unittest.TestCase):
    def test_hysteresis(self):
        rows = sweep()
        self.assertEqual(check_sweep(rows), (("XInput_live", "slot_1"), 3))
        for row in rows:
            row.update(source="SDL_live", phase="sdl_1", device_id="42")
        rows[6]["lt"] = rows[7]["lt"] = ".4000"
        self.assertEqual(check_sweep(rows), (("SDL_live", "sdl_1"), 3))

    def test_bad_samples(self):
        for i, key, value in ((4, "rt", "0"), (4, "lt", ".3"), (8, "rt", ".39"),
                              (3, "session_held_hex", "80"), (4, "pressed_hex", "180"),
                              (5, "session_pressed_hex", "80"), (2, "session_paused", "1"),
                              (0, "connected", "0"), (0, "buttons_hex", "1"),
                              (6, "device_id", "3"), (8, "rx", ".8"), (7, "lt", "nan"),
                              (9, "rt", ".6"), (3, "rt", "1.01")):
            with self.subTest(step=i, field=key), self.assertRaises(ValueError):
                rows = sweep()
                rows[i][key] = value
                check_sweep(rows)

    def test_needs_overlap_and_analog_travel(self):
        rows = sweep()
        rows[5:7] = []
        for i, row in enumerate(rows):
            row["step"] = str(i)
        with self.assertRaisesRegex(ValueError, "at least two"):
            check_sweep(rows)
        rows = sweep()
        for row in rows:
            row["lt"] = "1" if row["session_held_hex"] in ("100", "180") else "0"
        with self.assertRaisesRegex(ValueError, "intermediate"):
            check_sweep(rows)


if __name__ == "__main__":
    unittest.main()
