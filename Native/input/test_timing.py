"""Replay both unevenly spaced shortcut sets. No live observations or label overrides."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from check_recovery import check_live, check_sequence, read_capture
from check_trials import ALL_TRIALS, check_run
from monitor_csv import read_rows

FIXTURE = None


class TimingTests(unittest.TestCase):
    def test_both_loops(self):
        if FIXTURE is None:
            self.skipTest("Use CTest to supply the native fixture")
        root = Path(tempfile.mkdtemp(prefix="timed recordings ", dir=Path.cwd()))
        x, s = root / "slot", root / "sdl"
        subprocess.run([FIXTURE, x, s], check=True)
        for folder, label, phase in [(x, "XInput_synthetic", "slot_3"), (s, "SDL_virtual", "sdl_1")]:
            count = 0
            for index, trial in enumerate(ALL_TRIALS, 1):
                path = folder / f"pad-{index}/input.csv"
                rows = read_rows(path)
                count += len(rows)
                times = [int(row["elapsed_us"]) for row in rows]
                gaps = {b - a for a, b in zip(times, times[1:])}
                self.assertEqual((min(gaps), max(gaps)), (16000, 63000))
                self.assertEqual(check_run(trial, rows, virtual=True)[0], (label, phase))
                with self.assertRaisesRegex(ValueError, "pinned live"):
                    check_run(trial, rows)
            path = folder / "pad-12/recovery.csv"
            rows = read_capture(path)
            ids, overlap = check_sequence(rows, label)
            self.assertNotEqual(*ids)
            if folder == x:
                self.assertEqual(ids, [3, 0])
            self.assertGreater(overlap, 1_900_000)
            with self.assertRaisesRegex(ValueError, "live host"):
                check_live(path)
            self.assertEqual(len(list(folder.glob("pad-*/*.csv"))), 9)
            self.assertEqual(read_rows(folder / "pad-9/input.partial"), [])
            self.assertEqual((folder / "pad-9/pick.timeout").read_text(), f"{label},idle\n")
            self.assertEqual(len(list(folder.glob("pad-*/pick.timeout"))), 1)
            for index in (10, 11):
                path = folder / f"pad-{index}/recovery.partial"
                self.assertFalse(path.with_suffix(".csv").exists())
                self.assertGreater(len(path.read_bytes()), 1000)
            print(label, count + len(rows), "samples, picks", ids, "pair us", overlap)


if __name__ == "__main__":
    FIXTURE = Path(sys.argv.pop(1)).resolve()
    unittest.main()
