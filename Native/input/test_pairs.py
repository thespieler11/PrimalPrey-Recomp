"""Construct isolated trials from the existing virtual trace. No live input."""
import csv
from pathlib import Path
import unittest

from check_pairs import check_trial

FIXTURE = Path(__file__).resolve().parents[2] / "Docs/controls/evidence/virtual.csv"
STEPS = {
    "select": [0, 4, 0],
    "start": [0, 8, 0],
    "select-first": [0, 4, 5, 6, 0],
    "start-first": [0, 8, 9, 6, 0],
    "together": [0, 11, 6, 0],
}


def synthetic(trial):
    with FIXTURE.open(encoding="utf-8-sig", newline="") as stream:
        trace = list(csv.DictReader(stream))
    return [dict(trace[i], source="XInput_live", phase="slot_1", step=str(n))
            for n, i in enumerate(STEPS[trial])]


class PairTests(unittest.TestCase):
    def test_patterns(self):
        for trial in STEPS:
            with self.subTest(trial=trial):
                rows = synthetic(trial)
                self.assertEqual(check_trial(trial, rows), ("XInput_live", "slot_1"))
                for row in rows:
                    row.update(source="SDL_live", phase="sdl_0")
                self.assertEqual(check_trial(trial, rows), ("SDL_live", "sdl_0"))
                with self.assertRaises(ValueError):
                    check_trial(trial, rows[:-1])

    def test_staggered_release(self):
        for button in ("select", "start"):
            rows = synthetic("together")
            release = dict(synthetic(button)[1], step="3", armed="0", pressed_hex="0", pause_request="0")
            rows.insert(3, release)
            rows[-1]["step"] = "4"
            check_trial("together", rows)

    def test_reject_missing_or_repeated_events(self):
        for field, value in (("pressed_hex", "800"), ("pause_request", "1"), ("armed", "1"),
                             ("buttons_hex", "31"), ("step", "1"), ("phase", "slot_0"),
                             ("select", "0"), ("source", "SDL_virtual"), ("connected", "0"),
                             ("lt", "0.5"), ("rx", "nan"), ("yaw_deg", "1")):
            with self.subTest(field=field):
                rows = synthetic("together")
                rows[2][field] = value
                with self.assertRaises(ValueError):
                    check_trial("together", rows)
        with self.assertRaises(ValueError):
            check_trial("select-first", synthetic("start-first"))
        rows = synthetic("together")
        rows.pop(2)
        rows[-1]["step"] = "2"
        with self.assertRaises(ValueError):
            check_trial("together", rows)

    def test_archives_are_not_live_trials(self):
        for name in ("xinput", "sdl", "virtual"):
            with FIXTURE.with_name(name + ".csv").open(encoding="utf-8-sig", newline="") as stream:
                with self.assertRaises(ValueError):
                    check_trial("together", list(csv.DictReader(stream)))


if __name__ == "__main__":
    unittest.main()
