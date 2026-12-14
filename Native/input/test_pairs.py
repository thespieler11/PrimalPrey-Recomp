"""Construct isolated trials from the existing virtual trace. No live input."""
import csv
import io
from pathlib import Path
import unittest

from unittest.mock import patch

from check_pairs import check_trial, observations_from, review_paths, check_files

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


def recorded(trial):
    rows = synthetic(trial)
    edge = {"select": 2, "start": 1, "select-first": 2, "start-first": 1, "together": 1}[trial]
    for i, row in enumerate(rows):
        pause = trial != "select" and i == edge
        row.update(device_id="1", session_pressed_hex=("200" if trial == "select" else "800")
                   if i == edge else "0", session_held_hex="800" if pause else "0",
                   session_pause_request=str(int(pause)),
                   session_paused=str(int(trial != "select" and i >= edge)),
                   session_menu="0", session_wheel="0")
    return rows


def timed(trial, extra=75):
    rows = recorded(trial)
    # The penultimate frame of every pair fixture is a quiet held pair.
    if trial not in ("select", "start"):
        rows[-1:-1] = [rows[-2]] * extra
    rows = [rows[0]] * 25 + rows
    rows += [dict(rows[-1], session_pressed_hex="0")] * (250 - len(rows))
    return [dict(row, step=str(i), elapsed_us=str(i * 20_000)) for i, row in enumerate(rows)]


class PairTests(unittest.TestCase):
    def test_timed_review(self):
        for trial in STEPS:
            check_trial(trial, timed(trial), require_session=True)
            if trial in ("select", "start"):
                continue
            check_trial(trial, timed(trial, 49))  # exactly one second
            with self.assertRaisesRegex(ValueError, "one second"):
                check_trial(trial, timed(trial, 48))
        with patch("check_pairs.read_rows", return_value=recorded("select")):
            with self.assertRaisesRegex(ValueError, "timed shortcut"):
                check_files({"select": "untimed.csv"}, review=True)

    def test_sampled_order_diagnostics(self):
        for trial, first in (("select-first", "Select"), ("start-first", "Start")):
            rows = timed(trial)
            rows[26]["elapsed_us"] = "507877"
            with self.assertRaisesRegex(ValueError, first + r" sampled 32.123 ms earlier, sampled overlap 1520.000 ms"):
                check_trial("together", rows)
        with self.assertRaisesRegex(ValueError, "both first seen in the same sample"):
            check_trial("start-first", timed("together"))
        rows = timed("together", 49)
        rows[76]["elapsed_us"] = "1519999"
        with self.assertRaisesRegex(ValueError, r"one second.*999.999 ms"):
            check_trial("together", rows)
        with self.assertRaises(ValueError) as error:
            check_trial("together", recorded("select-first"))
        self.assertNotIn(" ms", str(error.exception))

    def test_clock(self):
        for step, stamp in ((0, 1), (1, 0), (2, 19_000), (2, 120_001)):
            rows = timed("together")
            rows[step]["elapsed_us"] = str(stamp)
            with self.assertRaisesRegex(ValueError, "clock"):
                check_trial("together", rows)
        with self.assertRaisesRegex(ValueError, "five-second"):
            check_trial("select", timed("select")[:-5])

    def test_shortcut_session(self):
        for trial in STEPS:
            with self.subTest(trial=trial):
                rows = recorded(trial)
                check_trial(trial, rows, require_session=True)
                for row in rows:
                    row.update(source="SDL_live", phase="sdl_2", device_id="251")
                check_trial(trial, rows, require_session=True)
                with self.assertRaises(ValueError):
                    check_trial(trial, synthetic(trial), require_session=True)

    def test_shortcut_rejects_misdirected_input(self):
        for step, field, value in (
            (1, "session_pressed_hex", "200"), (2, "session_pressed_hex", "a00"),
            (3, "session_pressed_hex", "800"), (2, "session_pause_request", "0"),
            (3, "session_pause_request", "1"), (4, "session_paused", "0"),
            (4, "session_pressed_hex", "200"), (1, "session_menu", "1"),
            (3, "session_wheel", "1"), (3, "session_held_hex", "800"),
            (2, "device_id", "0"), (2, "extra", "0")
        ):
            with self.subTest(step=step, field=field):
                rows = recorded("select-first")
                rows[step][field] = value
                with self.assertRaises(ValueError):
                    check_trial("select-first", rows)
        rows = recorded("select")
        rows[-1]["session_pressed_hex"] = "0"
        with self.assertRaises(ValueError):
            check_trial("select", rows)

    def test_keyboard_review(self):
        header = "trial,run,keyboard\n"
        lines = [f"{trial},pad-{i},absent\n" for i, trial in enumerate(STEPS)]
        def review(data):
            return review_paths(Path("trials"), observations_from(io.StringIO(header + data)))
        content = "".join(lines)
        self.assertEqual(review(content)["select"], Path("trials/pad-0/input.csv"))
        for bad in ("".join(lines[:-1]), content + lines[0], content.replace("pad-1", "pad-0"),
                    content.replace("pad-0", "../pad-0"), content.replace("absent", "unobserved"),
                    content.replace("absent", ""), content.replace("absent", "absent,seen"),
                    content.replace("select,", "other,")):
            with self.assertRaises(ValueError):
                review(bad)
        with self.assertRaisesRegex(ValueError, "keyboard seen"):
            review("select,pad-1,seen\n")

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
