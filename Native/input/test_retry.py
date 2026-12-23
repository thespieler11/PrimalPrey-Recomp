"""Synthetic observations only. No keyboard, desktop, Steam or hardware."""
import csv
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from check_trials import load_sheet, review
from monitor_csv import ROUTED, read_rows
from prepare_retry import prepare
from test_trials import fixture

STAMP = 1797212413529


def save(path, rows):
    with path.open("w", newline="") as stream:
        fields = csv.DictWriter(stream, fieldnames=list(rows[0]))
        fields.writeheader()
        fields.writerows(rows)


def create(sdl=False, root=None):
    if root is None:
        root = Path(tempfile.mkdtemp(prefix="retry test "))
    root.mkdir(parents=True, exist_ok=True)
    sheet = fixture(root, sdl)
    entries = load_sheet(sheet)
    entries[-1].update(run="", keyboard="unobserved", routing="unobserved")
    save(sheet, entries)
    return sheet


def timeout(path):
    # The fourth pick times out before any samples. The later four
    # planned runs never start. Keep the simulated good files for retries.
    rows = load_sheet(path)
    for i in range(3, 8):
        folder = path.parent / rows[i]["run"]
        folder.rename(folder.with_name(f"spare-{i}"))
        if i == 3:
            folder.mkdir()
            (folder / "input.partial").write_bytes((",".join(ROUTED) + "\n").encode("ascii"))
            (folder / "pick.timeout").write_bytes(b"XInput_live,start-first\n")
        else:
            rows[i].update(keyboard="unobserved", routing="unobserved")
    save(path, rows)


class RetryTests(unittest.TestCase):
    def _create(self, sdl=False):
        tmp = tempfile.TemporaryDirectory(prefix="retry test ")
        self.addCleanup(tmp.cleanup)
        return create(sdl, Path(tmp.name))

    def test_cues_checked_before_planning_or_starting_recovery(self):
        path = self._create()
        ready = path.parent / "pad-0/pick.ready"
        ready.write_bytes(b"XInput_live,start,10000\n")
        with self.assertRaisesRegex(ValueError, "select .*mismatch"):
            review(path, before_recovery=True, expect="xinput")
        timeout(path)
        with self.assertRaisesRegex(ValueError, "pad-0 .*mismatch"):
            prepare(path, "xinput")
        ready.write_bytes(b"XInput_live,select,1\n")
        timed_out = path.parent / "pad-3/pick.ready"
        timed_out.write_bytes(b"SDL_live,start-first,5000\n")
        with self.assertRaisesRegex(ValueError, "pad-3 .*mismatch"):
            prepare(path, "xinput")
        self.assertFalse(list(path.parent.glob("retry-*.csv")))
        timed_out.write_bytes(b"XInput_live,start-first,0\n")
        self.assertTrue(prepare(path, "xinput").is_file())

    def test_timeout_and_complete_joint_review(self):
        first, second = self._create(), self._create(True)
        timeout(first)
        # A sampled pair in the wrong order precedes the timeout.
        pair = first.parent / "pad-2/input.csv"
        pair.rename(pair.with_name("spare.csv"))
        pair.write_bytes((first.parent / "spare-4/input.csv").read_bytes())
        original = {p: p.read_bytes() for p in first.parent.rglob("*") if p.is_file()}
        with patch("prepare_retry.time.time_ns", return_value=STAMP * 1_000_000):
            fresh = prepare(first, "xinput")
            with self.assertRaises(FileExistsError):
                prepare(first, "xinput")
        self.assertEqual(fresh.name, f"retry-xinput-{STAMP}.csv")
        rows = load_sheet(fresh)
        self.assertEqual(rows[:2], load_sheet(first)[:2])
        self.assertEqual(rows[-1], load_sheet(first)[-1])
        for i in range(2, 8):
            self.assertEqual(rows[i]["run"], f"pad-{STAMP}{i+1}")
            self.assertEqual((rows[i]["keyboard"], rows[i]["routing"]), ("unobserved", "unobserved"))
            folder = first.parent / rows[i]["run"]
            folder.mkdir()
            sample = pair.with_name("spare.csv") if i == 2 else first.parent / f"spare-{i}/input.csv"
            (folder / "input.csv").write_bytes(sample.read_bytes())
        with self.assertRaisesRegex(ValueError, "explicit keyboard"):
            review(fresh, before_recovery=True)
        for row in rows[2:8]:
            row.update(keyboard="absent", routing="controller")
        save(fresh, rows)
        review(fresh, before_recovery=True, expect="xinput")
        for sheet in (fresh, second):
            entries = load_sheet(sheet)
            entries[-1].update(run="pad-8", keyboard="absent", routing="controller")
            save(sheet, entries)
        review(fresh, sdl=second)
        self.assertEqual(original, {p: p.read_bytes() for p in original})

    def test_gesture_subset(self):
        path = self._create(True)
        with self.assertRaisesRegex(ValueError, "no eligible"):
            prepare(path, "sdl")
        pair = path.parent / "pad-4/input.csv"
        pair.write_bytes((path.parent / "pad-2/input.csv").read_bytes())
        triggers = path.parent / "pad-5/input.csv"
        rows = read_rows(triggers)
        for row in rows:
            for key in ("lt", "rt"):
                row[key] = str(int(float(row[key]) > .4))
        save(triggers, rows)
        left = path.parent / "pad-6/input.csv"
        rows = read_rows(left)
        for key in ("lx", "ly", "move_x", "move_y", "session_move_x", "session_move_y"):
            rows[4][key] = rows[3][key]
        save(left, rows)
        result = load_sheet(prepare(path, "sdl"))
        self.assertEqual([r["trial"] for r in result if r["keyboard"] == "unobserved"],
                         ["together", "triggers", "left", "recovery"])
        self.assertTrue(all(r["routing"] == "unobserved" for r in result if r["keyboard"] == "unobserved"))

    def test_stopped_recording_cannot_be_reused(self):
        path = self._create()
        for marker in ("stop.txt", "pick.timeout"):
            flag = path.parent / "pad-2" / marker
            flag.write_text("fixture")
            with self.assertRaisesRegex(ValueError, marker):
                review(path, before_recovery=True)
            with self.assertRaisesRegex(ValueError, "audit stopped|inconsistent"):
                prepare(path, "xinput")
            flag.rename(path.parent / marker)
        timeout(path)
        (path.parent / "pad-3/stop.txt").write_text("fixture")
        with self.assertRaisesRegex(ValueError, "audit stopped"):
            prepare(path, "xinput")
        self.assertFalse(list(path.parent.glob("retry-*.csv")))

    def test_mixed_capture_cannot_be_retained_or_retried(self):
        path = self._create()
        timeout(path)
        for run in ("pad-2", "pad-3"):  # retained and timed out
            for name in ("buttons.partial", "recovery.partial", "buttons.csv", "recovery.csv"):
                flag = path.parent / run / name
                flag.write_bytes(b"fixture")
                with self.subTest(run=run, name=name), self.assertRaisesRegex(ValueError, name):
                    prepare(path, "xinput")
                flag.rename(path.parent / (run + "-" + name))
        self.assertFalse(list(path.parent.glob("retry-*.csv")))

    def test_block_unsafe_or_incomplete_attempts(self):
        path = self._create()
        timeout(path)
        initial = path.read_text()
        for old, bad in [("absent", "seen"), ("controller", "duplicate"), ("controller", "changed"),
                         ("pad-3,absent", "pad-3,unobserved"), ("pad-5,unobserved", "pad-5,seen"),
                         ("pad-1", "pad-0"), ("pad-3", "../pad-3"), ("pad-0", "pad-999"),
                         ("recovery,,", "recovery,pad-8,")]:
            path.write_text(initial.replace(old, bad, 1))
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                prepare(path, "xinput")
        path.write_text(initial)
        with self.assertRaisesRegex(ValueError, "expected SDL_live"):
            prepare(path, "sdl")
        folder = path.parent / "pad-3"
        for name, bad in [("pick.timeout", b"SDL_live,start-first\n"), ("input.partial", b"extra row")]:
            file = folder / name
            original = file.read_bytes()
            file.write_bytes(bad)
            with self.assertRaisesRegex(ValueError, "inconsistent"):
                prepare(path, "xinput")
            file.write_bytes(original)
        first = path.parent / "pad-0/input.csv"
        rows = read_rows(first)
        for key, bad in (("session_pressed_hex", "800"), ("selection", "fixed"),
                         ("source", "SDL_virtual"), ("elapsed_us", "1000999")):
            save(first, [dict(rows[0], **{key: bad}), *rows[1:]])
            with self.assertRaises(ValueError):
                prepare(path, "xinput")
        save(first, rows)
        (folder / "pick.timeout").rename(folder / "unknown")
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            prepare(path, "xinput")
        self.assertEqual(list(path.parent.glob("retry-*.csv")), [])


if __name__ == "__main__":
    unittest.main()
