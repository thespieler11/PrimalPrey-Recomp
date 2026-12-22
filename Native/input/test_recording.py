"""Exercise the shortcut recorder headlessly with the local SDL fixture."""
import csv
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from check_buttons import check_buttons, review as review_buttons
from check_trials import ALL_TRIALS, check_run
from monitor_csv import MOTION, ROUTED
from check_recovery import check_sequence, read_capture, review

MONITOR = None
ARCHIVE = Path(__file__).resolve().parents[2] / "Docs/controls/evidence/virtual.csv"


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream, strict=True))


class RecordingTests(unittest.TestCase):
    def _tempdir(self, prefix):
        tmp = tempfile.TemporaryDirectory(prefix=prefix)
        self.addCleanup(tmp.cleanup)
        return Path(tmp.name)

    def test_integrated_recovery(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        with tempfile.TemporaryDirectory(prefix="recovery ") as tmp:
            parent = Path(tmp)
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

    def test_buttons(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = self._tempdir("button sweep ")
        result = subprocess.run([MONITOR, "--virtual", "--buttons", parent], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        path, = parent.glob("pad-*/buttons.csv")
        rows = read(path)
        self.assertEqual(len(rows), 1000)
        self.assertEqual(check_buttons(rows, virtual=True), ("SDL_virtual", "sdl_1"))
        with self.assertRaisesRegex(ValueError, "pinned live"):
            review_buttons(path, "absent", "controller")
        for keyboard, routing, why in [
            ("seen", "controller", "keyboard seen"), ("absent", "changed", "mode change"),
            ("unobserved", "duplicate", "duplicate"), ("absent", "unobserved", "both observations")
        ]:
            with self.assertRaisesRegex(ValueError, why):
                review_buttons(parent / "missing", keyboard, routing)
        for source, phase in (("SDL_live", "sdl_1"), ("XInput_live", "slot_2")):
            synthetic = [dict(row, source=source, phase=phase) for row in rows]
            if source == "XInput_live":
                for row in synthetic:
                    row["device_id"] = "2"
            self.assertEqual(check_buttons(synthetic), (source, phase))
        for step, key, value in (
            (1, "buttons_hex", "1"), (50, "session_pressed_hex", "0"),
            (51, "session_pressed_hex", "10000"), (52, "session_held_hex", "0"),
            (125, "pressed_hex", "0"), (200, "buttons_hex", "8"), (275, "buttons_hex", "18"),
            (350, "lx", ".3"), (425, "rt", ".6"), (500, "session_wheel", "2"),
            (525, "session_pressed_hex", "200000"), (575, "session_wheel", "0"),
            (650, "start", "1"), (725, "session_menu", "1"), (800, "session_move_x", ".1"),
            (875, "session_pause_request", "0"), (876, "armed", "1"),
            (900, "session_paused", "0"), (999, "buttons_hex", "20")
        ):
            with self.subTest(step=step, key=key), self.assertRaises(ValueError):
                changed = rows.copy()
                changed[step] = dict(rows[step], **{key: value})
                check_buttons(changed, virtual=True)
        with self.assertRaisesRegex(ValueError, "20-second"):
            check_buttons(rows[:-20], virtual=True)
        with self.assertRaisesRegex(ValueError, "five-second"):
            check_run("select", rows, virtual=True)
        for args in (["--buttons"], ["--buttons", parent, "1"], ["--record", parent, "pick", "buttons"]):
            result = subprocess.run([MONITOR, "--virtual", *args], capture_output=True)
            self.assertEqual(result.returncode, 1)
        self.assertEqual(list(parent.iterdir()), [path.parent])

    def test_series(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        directory = self._tempdir("virtual series ") / "new folder"
        command = [MONITOR, "--virtual", "--series", directory]
        for extra in (["pick"], ["select"], ["0"]):
            self.assertEqual(subprocess.run(command + extra, capture_output=True).returncode, 1)
            self.assertFalse(directory.exists())
        result = subprocess.run(command, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"")
        sheet = directory / "trials.csv"
        entries = read(sheet)
        template = read(ARCHIVE.parents[3] / "staged/controls/steam/trials.csv")
        self.assertEqual([dict(entry, run="") for entry in entries], template)
        self.assertEqual(entries[-1]["run"], "")
        self.assertEqual(len(set(entry["run"] for entry in entries)), 9)
        ids = set()
        for trial, entry in zip(ALL_TRIALS, entries):
            self.assertEqual(entry["trial"], trial)
            marker = directory / entry["run"] / "pick.ready"
            self.assertEqual(marker.read_bytes(), f"SDL_virtual,{trial},10000\n".encode("ascii"))
            rows = read(directory / entry["run"] / "input.csv")
            self.assertEqual(len(rows), 250)
            self.assertEqual(check_run(trial, rows, virtual=True)[0], ("SDL_virtual", "sdl_1"))
            ids.add(rows[0]["device_id"])
            with self.assertRaisesRegex(ValueError, "pinned live"):
                check_run(trial, rows)
        self.assertEqual(len(ids), 1)
        self.assertFalse(list(directory.rglob("*.partial")))
        prior = {p: p.read_bytes() for p in directory.rglob("*") if p.is_file()}
        self.assertEqual(subprocess.run(command, capture_output=True).returncode, 1)
        self.assertEqual(prior, {p: p.read_bytes() for p in directory.rglob("*") if p.is_file()})

    def test_retry(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        directory = self._tempdir("virtual retry ") / "series"
        subprocess.run([MONITOR, "--virtual", "--series", directory], check=True, capture_output=True)
        original = {p: p.read_bytes() for p in directory.rglob("*") if p.is_file()}
        rows = read(directory / "trials.csv")
        pending = (3, 5, 8)
        for i, row in enumerate(rows[:-1], 1):
            if i in pending:
                row.update(run=f"pad-1797212413529{i}")
            else:
                row.update(keyboard="absent", routing="controller")
        sheet = directory / "retry-virtual-1797212413529.csv"
        with sheet.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        content = sheet.read_bytes()
        command = [MONITOR, "--virtual", "--retry", sheet]
        for old, bad in [(b"pad-17972124135298", b"pad-8"), (b"pad-1,", b"pad-2,"),
                         (b"pad-6,", b"pad-999,"), (b"recovery,", b"right,"),
                         (b"absent,controller", b"seen,controller"),
                         (b"absent,controller", b"absent,duplicate"),
                         (b"right,", b"left,"), (b"pad-7,", b"../pad-7,")]:
            sheet.write_bytes(content.replace(old, bad, 1))
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 1)
            self.assertEqual(len(list(directory.glob("pad-*"))), 8)
        # A pair of swapped folders still has unique IDs and valid files.
        swapped = content.replace(b"pad-1,", b"temp,").replace(b"pad-2,", b"pad-1,").replace(b"temp,", b"pad-2,")
        sheet.write_bytes(swapped)
        result = subprocess.run(command, capture_output=True)
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"retained pick.ready", result.stderr)
        self.assertEqual(len(list(directory.glob("pad-*"))), 8)
        sheet.write_bytes(content)
        for marker in ("stop.txt", "pick.timeout", "pick.pending", "input.partial",
                       "recovery.partial", "buttons.partial", "recovery.csv", "buttons.csv"):
            flag = directory / "pad-1" / marker
            flag.write_text("fixture")
            result = subprocess.run(command, capture_output=True)
            self.assertEqual(result.returncode, 1)
            self.assertIn(b"incomplete retained run", result.stderr)
            self.assertEqual(len(list(directory.glob("pad-*"))), 8)
            flag.rename(directory / (marker + ".fixture"))
        wrong = directory / sheet.name.replace("virtual", "xinput")
        wrong.write_bytes(content)
        self.assertEqual(subprocess.run(command[:-1] + [wrong], capture_output=True).returncode, 1)
        result = subprocess.run(command, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sheet.read_bytes(), content)
        self.assertEqual(len(list(directory.glob("pad-*"))), 11)
        for i in pending:
            row = rows[i-1]
            samples = read(directory / row["run"] / "input.csv")
            self.assertEqual(len(samples), 250)
            check_run(row["trial"], samples, virtual=True)
            with self.assertRaisesRegex(ValueError, "pinned live"):
                check_run(row["trial"], samples)
        self.assertEqual(subprocess.run(command, capture_output=True).returncode, 1)
        self.assertEqual(original, {p: p.read_bytes() for p in original})
        self.assertFalse(list(directory.rglob("*.partial")))

    def test_eight_patterns(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = self._tempdir("virtual trials ")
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
                if trial == "together":
                    for prefix, limit in (("l", .2), ("r", .16)):
                        xy = [float(rows[25][prefix + key]) for key in ("x", "y")]
                        self.assertLess(math.hypot(*xy), limit)
                        self.assertGreater(math.hypot(*(round(v, 4) for v in xy)), limit)
                endpoint, _ = check_run(trial, rows, virtual=True)
                self.assertEqual(endpoint, ("SDL_virtual", "sdl_1"))
                with self.assertRaisesRegex(ValueError, "pinned live"):
                    check_run(trial, rows)

    def test_two_pad_selection(self):
        if MONITOR is None:
            self.skipTest("Pass pad_monitor via CTest for the SDL fixture")
        parent = self._tempdir("virtual pick ")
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
        parent = self._tempdir("pad test ")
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
