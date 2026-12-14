"""Exercise the shortcut recorder headlessly with the local SDL fixture."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from check_trials import check_run

MONITOR = None
ARCHIVE = Path(__file__).resolve().parents[2] / "Docs/controls/evidence/virtual.csv"


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream, strict=True))


class RecordingTests(unittest.TestCase):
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
