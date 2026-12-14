"""Exercise the shortcut recorder headlessly with the local SDL fixture."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from check_trials import ALL_TRIALS, check_run
from monitor_csv import MOTION, ROUTED
from check_recovery import check_sequence, read_capture, review

MONITOR = None
ARCHIVE = Path(__file__).resolve().parents[2] / "Docs/controls/evidence/virtual.csv"


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream, strict=True))


class RecordingTests(unittest.TestCase):
    def test_integrated_recovery(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = Path(tempfile.mkdtemp(prefix="recovery ", dir=Path.cwd()))
        result = subprocess.run([MONITOR, "--virtual", "--recover", parent],
                                check=True, capture_output=True)
        self.assertEqual(result.stdout, b"")
        path, = parent.glob("pad-*/recovery.csv")
        rows = read_capture(path)
        self.assertEqual(len(rows), 246)
        devices, duration = check_sequence(rows, "SDL_virtual")
        self.assertNotEqual(*devices)
        self.assertEqual(duration, 1_280_000)
        for row in rows[40:105]:
            self.assertEqual(row["paused"], "1")
            self.assertAlmostEqual(float(row["lx"]), .125, delta=.0001)
            self.assertAlmostEqual(float(row["ry"]), -.0625, delta=.0001)
            self.assertAlmostEqual(float(row["lt"]), .0625, delta=.0001)
        for keyboard, message in [("absent", "live host"), ("seen", "stop testing"),
                                  ("unobserved", "explicit keyboard")]:
            with self.assertRaisesRegex(ValueError, message):
                review(path, keyboard)
        for step, key, bad in [
            (10, "lt", "0"), (40, "rt", "1"), (50, "ly", "1"), (120, "rx", ".17"),
            (15, "frame", "1"), (40, "paused", "0"), (45, "frame", "1"),
            (49, "elapsed_us", "0"), (50, "pressed_hex", "200"),
            (60, "buttons_hex", "0"), (65, "buttons_hex", "31"),
            (100, "held_hex", "800"), (110, "page", "2"), (120, "paused", "1"),
            (130, "device_id", "33"), (141, "frame", "1"), (170, "buttons_hex", "1"),
            (230, "pressed_hex", "200"), (230, "buttons_hex", "1"),
            (180, "frame", "1"), (201, "motion", "1"), (220, "pressed_hex", "0"),
        ]:
            with self.subTest(step=step, key=key), self.assertRaises(ValueError):
                changed = rows.copy()
                changed[step] = dict(rows[step], **{key: bad})
                check_sequence(changed, "SDL_virtual")
        with self.assertRaisesRegex(ValueError, "half a second"):
            check_sequence(rows[:-1], "SDL_virtual")
        with self.assertRaisesRegex(ValueError, "one second"):
            check_sequence([dict(row, elapsed_us=str(i * 10000)) for i, row in enumerate(rows)],
                           "SDL_virtual")

    def test_eight_patterns(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = Path(tempfile.mkdtemp(prefix="virtual trials ", dir=Path.cwd()))
        for trial in ALL_TRIALS:
            with self.subTest(trial=trial):
                folder = parent / trial
                folder.mkdir()
                result = subprocess.run([MONITOR, "--virtual", "--record", folder, "pick", trial],
                                        capture_output=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                path, = folder.glob("pad-*/input.csv")
                rows = read(path)
                self.assertEqual(len(rows), 250)
                for key in ("lt", "rt"):
                    self.assertTrue(all(len(row[key].split(".")[1]) == 6 for row in rows))
                endpoint, _ = check_run(trial, rows, virtual=True)
                self.assertEqual(endpoint, ("SDL_virtual", "sdl_1"))
                with self.assertRaisesRegex(ValueError, "pinned live"):
                    check_run(trial, rows)

    def test_two_pad_selection(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = Path(tempfile.mkdtemp(prefix="virtual pick ", dir=Path.cwd()))
        result = subprocess.run([MONITOR, "--virtual", "--record", parent, "pick"],
                                check=True, capture_output=True)
        self.assertEqual(result.stdout, b"")
        path, = parent.glob("pad-*/input.csv")
        rows = read(path)
        self.assertEqual(len(rows), 250)
        self.assertEqual(list(rows[0]), ROUTED)
        self.assertTrue(all(row["selection"] == "pick" for row in rows))
        for i, row in enumerate(rows):
            self.assertEqual((row["source"], row["phase"], row["devices"]),
                             ("SDL_virtual", "sdl_1", "2"))
            self.assertEqual(row["device_id"], rows[0]["device_id"])
            self.assertEqual(int(row["elapsed_us"]), i * 20_000)
            self.assertEqual(int(row["buttons_hex"], 16),
                             32 * (25 <= i < 175) + 16 * (50 <= i < 150))
            self.assertEqual(row["pressed_hex"], {25: "200", 50: "800"}.get(i, "0"))
            self.assertEqual(row["session_pressed_hex"], "800" if i == 50 else "0")
            self.assertEqual(row["session_held_hex"], row["session_pressed_hex"])
            self.assertEqual(row["session_pause_request"], str(int(i == 50)))
            self.assertEqual(row["session_paused"], str(int(i >= 50)))
            self.assertEqual((row["session_menu"], row["session_wheel"]), ("0", "0"))
        with self.assertRaisesRegex(ValueError, "pinned live"):
            check_run("select-first", rows)

    def test_recording(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = Path(tempfile.mkdtemp(prefix="pad test ", dir=Path.cwd()))
        before = {}
        for _ in range(2):
            result = subprocess.run([MONITOR, "--virtual", "--record", parent],
                                    check=True, capture_output=True)
            self.assertEqual(result.stdout, b"")
            self.assertFalse(list(parent.glob("*/input.partial")))
            paths = set(parent.glob("pad-*/input.csv"))
            self.assertEqual(len(paths - before.keys()), 1)
            for old, data in before.items():
                self.assertEqual(old.read_bytes(), data)
            path, = paths - before.keys()
            before[path] = path.read_bytes()
            rows = read(path)
            archive = read(ARCHIVE)
            self.assertEqual(len(rows), len(archive))
            device = rows[0]["device_id"]
            self.assertGreater(int(device), 0)
            for i, (row, expected) in enumerate(zip(rows, archive)):
                for key, value in expected.items():
                    if key in ("lx", "ly", "rx", "ry", "lt", "rt", "move_x", "move_y",
                               "yaw_deg", "pitch_deg"):
                        self.assertAlmostEqual(float(row[key]), float(value), delta=.0003)
                    else:
                        self.assertEqual(row[key], value)
                self.assertEqual(row["selection"], "fixed")
                for key in MOTION:
                    self.assertEqual(float(row["session_" + key]), float(row[key]))
                self.assertEqual(row["device_id"], device)
                self.assertEqual(int(row["elapsed_us"]), round(i * 1_000_000 / 60))
                self.assertEqual(row["session_pressed_hex"], {1: "180", 5: "800"}.get(i, "0"))
                self.assertEqual(row["session_held_hex"], {1: "180", 2: "180", 5: "800"}.get(i, "0"))
                self.assertEqual(row["session_pause_request"], str(int(i == 5)))
                self.assertEqual(row["session_paused"], str(int(i >= 5)))
                self.assertEqual((row["session_menu"], row["session_wheel"]), ("0", "0"))
        for args in ([], [parent / "missing"], [parent, "1"]):
            result = subprocess.run([MONITOR, "--virtual", "--record", *args], capture_output=True)
            self.assertEqual(result.returncode, 1)
        self.assertEqual(set(parent.glob("*")), {p.parent for p in before})


if __name__ == "__main__":
    MONITOR = Path(sys.argv.pop(1)).resolve()
    unittest.main()
