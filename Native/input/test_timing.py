"""Replay both unevenly spaced shortcut sets. No live observations or label overrides."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import replay_trials
from check_recovery import before_disconnect, check_live, check_sequence, read_capture
from check_trials import ALL_TRIALS, check_run, load_sheet
from prepare_retry import prepare
from test_retry import create, timeout
from monitor_csv import read_rows

FIXTURE = None


class TimingTests(unittest.TestCase):
    def check_offline_pair(self, x, s):
        # Perturb one in-memory recording per case. Leave the native evidence
        # intact and require the reviewer to fail before printing a pass.
        out = io.StringIO()
        with redirect_stdout(out):
            replay_trials.main(x, s)
        self.assertIn("paired samples matched", out.getvalue())
        self.assertIn("Physical gestures, live Steam routing", out.getvalue())

        # A partial from another monitor mode invalidates this folder even
        # when both complete CSVs still agree. Leave the recording untouched.
        exists = Path.exists
        for marker in (x / "pad-5/buttons.partial", s / "pad-12/input.partial"):
            out = io.StringIO()
            with self.subTest(marker=marker.name), redirect_stdout(out), \
                    patch.object(Path, "exists", lambda path: path == marker or exists(path)):
                with self.assertRaisesRegex(ValueError, marker.name):
                    replay_trials.main(x, s)
                self.assertEqual(out.getvalue(), "")

        for trial, field, value, reason in (
            (5, "elapsed_us", None, "together sample .*elapsed_us"),
            (1, "rx", ".11", "select sample .*rx"),
            (6, "lt", ".001", "triggers sample .*lt"),
            (7, "devices", "3", "unexpected fixture roster"),
            (8, "device_id", "999", "changed fixture device"),
            (12, "elapsed_us", None, "recovery sample .*elapsed_us"),
            (12, "ly", ".02", "recovery sample .*ly"),
        ):
            reader = read_capture if trial == 12 else read_rows

            def changed(path):
                rows = reader(path)
                if path.parent != s / f"pad-{trial}":
                    return rows
                if field in ("device_id", "devices"):
                    for row in rows:
                        row[field] = value
                else:
                    if trial == 12:
                        row = next(r for r in rows if r["buttons_hex"] == "30")
                    elif trial == 5:
                        row = next(r for r in rows if r["start"] == "1")
                    elif trial == 6:
                        row = next(r for r in rows if .1 < float(r["lt"]) < .4)
                    else:
                        row = rows[25]
                    row[field] = value if value is not None else str(int(row[field]) + 1000)
                return rows

            out = io.StringIO()
            with self.subTest(trial=trial, field=field), redirect_stdout(out), \
                    patch.object(replay_trials, reader.__name__, changed):
                with self.assertRaisesRegex(ValueError, reason):
                    replay_trials.main(x, s)
                self.assertEqual(out.getvalue(), "")

        left = replay_trials.replay(x, "XInput_synthetic")
        right = replay_trials.replay(s, "SDL_virtual")
        right.ready_ms["select"] -= 1
        with self.assertRaisesRegex(ValueError, "select pick clocks"):
            replay_trials.compare(left, right)
        right.ready_ms["select"] += 1
        right.samples["recovery"].pop()
        with self.assertRaisesRegex(ValueError, "recovery sample counts"):
            replay_trials.compare(left, right)

    def test_native_retry_plans(self):
        if FIXTURE is None:
            self.skipTest("Use CTest to supply the native fixture")
        tmp = tempfile.TemporaryDirectory(prefix="timed retries ")
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        first = create(False, root / "first")
        second = create(True, root / "second")
        timeout(first)
        for i, j in ((2, 4), (4, 3)):
            (second.parent / f"pad-{i}/input.csv").write_bytes(
                (second.parent / f"pad-{j}/input.csv").read_bytes())
        plans = prepare(first, "xinput"), prepare(second, "sdl")
        folders = root / "slot", root / "sdl"
        # A cue can change after preparation. Refuse it before creating
        # either output directory or starting a synthetic retry.
        cue = first.parent / "pad-0/pick.ready"
        for invalid in (b"SDL_live,select,5000\n", b"XInput_live,select,0\n",
                        b"XInput_live,select,10001\n", b"XInput_live,select,10\nextra\n"):
            cue.write_bytes(invalid)
            result = subprocess.run([FIXTURE, *folders, *plans], capture_output=True)
            self.assertEqual(result.returncode, 1)
            self.assertIn(b"retained pick.ready", result.stderr)
            self.assertFalse(any(folder.exists() for folder in folders))
        cue.write_bytes(b"XInput_live,select,1\n")
        (second.parent / "pad-0/pick.ready").write_bytes(b"SDL_live,select,10000\n")
        subprocess.run([FIXTURE, *folders, *plans], check=True)
        for plan, folder, count in zip(plans, folders, (5, 2)):
            self.assertEqual(len(list(folder.glob("*/input.csv"))), count)
            for row in load_sheet(plan)[:-1]:
                if row["keyboard"] == "unobserved":
                    self.assertFalse((plan.parent / row["run"]).exists())
                    samples = read_rows(folder / row["run"] / "input.csv")
                    expected = samples[0]["source"] + "," + row["trial"] + ",10000\n"
                    self.assertEqual((folder / row["run"] / "pick.ready").read_text(), expected)
                    check_run(row["trial"], samples, virtual=True)
                    with self.assertRaisesRegex(ValueError, "pinned live"):
                        check_run(row["trial"], samples)
                else:
                    self.assertFalse((folder / row["run"]).exists())

    def test_both_loops(self):
        if FIXTURE is None:
            self.skipTest("Use CTest to supply the native fixture")
        tmp = tempfile.TemporaryDirectory(prefix="timed recordings ")
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        x, s = root / "slot", root / "sdl"
        subprocess.run([FIXTURE, x, s], check=True)
        self.check_offline_pair(x, s)
        for folder, label, phase in [(x, "XInput_synthetic", "slot_3"), (s, "SDL_virtual", "sdl_1")]:
            count = 0
            for index, trial in enumerate(ALL_TRIALS, 1):
                path = folder / f"pad-{index}/input.csv"
                rows = read_rows(path)
                ready = (path.parent / "pick.ready").read_text().strip().split(",")
                self.assertEqual(ready[:2], [label, trial])
                # The first pad arrives one second late. Later trials have
                # a fresh ten-second window despite the previous selection.
                if index == 1:
                    self.assertTrue(8937 <= int(ready[2]) <= 9000)
                else:
                    self.assertEqual(ready[2], "10000")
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
            # Replay the real diagnostic CSV at every growing prefix. The
            # cue must become possible only on the second South release.
            loss = next(i for i, row in enumerate(rows) if row["page"] == "1" and not row["device_id"])
            for end in range(1, loss + 1):
                stage = before_disconnect(rows[:end], label, phase)
                self.assertEqual(stage == "selection loss", int(rows[end-1]["elapsed_us"]) >= 5_000_000)
            with self.assertRaisesRegex(ValueError, "already lost"):
                before_disconnect(rows[:loss+1], label, phase)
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
            expected = {
                "pad-10": "Another controller active during recovery",
                "pad-11": "Recovery trial timed out",
                "pad-13": ("Unexpected trigger motion on a resting controller" if folder == s else
                           "Unexpected stick or trigger motion during controller pick"),
                "pad-14": ("Another controller sent a button event during trial" if folder == s else
                           "Another controller active during trial"),
            }
            expected["pad-23"] = "Sampling gap over 100 ms during recording"
            expected["pad-24"] = "Recording ended more than 100 ms short"
            expected["pad-25"] = "Sampling gap over 100 ms during recovery"
            mid = read_rows(folder / "pad-23/input.partial")
            times = [int(row["elapsed_us"]) for row in mid]
            self.assertEqual(max(b - a for a, b in zip(times, times[1:])), 100_000)
            self.assertLess(times[-1], 2_000_000)
            tail = read_rows(folder / "pad-24/input.partial")
            self.assertLess(int(tail[-1]["elapsed_us"]), 4_900_000)
            loss = (folder / "pad-25/recovery.partial").read_text().splitlines()[-1].split(",")
            self.assertTrue(loss[2] and 5_400_000 < int(loss[1]) < 5_600_000)
            for number in (31, 32):
                run = folder / f"pad-{number}"
                expected[run.name] = "South still held at pick deadline"
                self.assertEqual(read_rows(run / "input.partial"), [])
                self.assertFalse((run / "pick.timeout").exists())
            for number in (18, 31):
                self.assertFalse((folder / f"pad-{number}/pick.ready").exists())
            self.assertEqual((folder / "pad-32/pick.ready").read_text(), f"{label},late-south,10000\n")
            self.assertFalse(list(folder.glob("pad-*/pick.pending")))
            expected["pad-18"] = "No controller detected during the ten-second pick"
            self.assertEqual(read_rows(folder / "pad-18/input.partial"), [])
            if folder == x:
                for number in (26, 27):
                    expected[f"pad-{number}"] = "XInput slot read failed, cannot establish controller presence"
                self.assertEqual(read_rows(folder / "pad-26/input.partial"), [])
                last = (folder / "pad-27/recovery.partial").read_text().splitlines()[-1].split(",")
                self.assertTrue(last[2] == "3" and int(last[1]) < 5_600_000)
                expected["pad-19"] = "All controllers disappeared before the pick deadline"
                self.assertEqual(read_rows(folder / "pad-19/input.partial"), [])
            else:
                for number in (28, 29, 30):
                    run = folder / f"pad-{number}"
                    expected[run.name] = "Unsupported SDL button held during recording"
                    last = (run / "recovery.partial").read_text().splitlines()[-1].split(",")
                    self.assertEqual(last[3], "" if number == 28 else "30")
                for number, lower, upper in [(20, 0, 400), (21, 8000, 8500), (22, 2300, 4300)]:
                    run = folder / f"pad-{number}"
                    expected[run.name] = "SDL mapping changed during recovery"
                    self.assertFalse((run / "recovery.csv").exists())
                    with self.assertRaisesRegex(ValueError, "unfinished recovery.partial.*stop.txt"):
                        check_live(run / "recovery.csv")
                    last = (run / "recovery.partial").read_text().splitlines()[-1].split(",")
                    self.assertTrue(lower <= int(last[1]) / 1000 < upper)
            for number, detail in (
                (11, "picks 0, selection losses 0, unpauses 0, Mission samples 0, ended awaiting first pick"),
                (15, "expected selection loss, observed south"),
                (16, "picks 1, selection losses 1, unpauses 2, Mission samples 0, ended awaiting second pick"),
                (17, "picks 2, selection losses 1, unpauses 3, Mission samples 0, ended awaiting final Select release"),
            ):
                expected[f"pad-{number}"] = "Recovery trial timed out"
                run = folder / f"pad-{number}"
                self.assertFalse((run / "recovery.csv").exists())
                for path in (run / "recovery.partial", run / "recovery.csv"):
                    with self.assertRaisesRegex(ValueError, "unfinished recovery.partial.*stop.txt.*" + detail):
                        check_live(path)
            self.assertEqual({p.parent.name: p.read_text().strip() for p in folder.glob("*/stop.txt")}, expected)
            self.assertGreater(len(read_rows(folder / "pad-14/input.partial")), 10)
            for index in (10, 11, 13):
                path = folder / f"pad-{index}/recovery.partial"
                self.assertFalse(path.with_suffix(".csv").exists())
                self.assertGreater(len(path.read_bytes()), 100 if index == 13 else 1000)
                if index == 13:
                    # An extra squeeze during the pick stopped the recording
                    # before either controller could become selected.
                    lines = path.read_text().splitlines()[1:]
                    self.assertTrue(lines and all(line.split(",")[2] == "" for line in lines))
            print(label, count + len(rows), "samples, picks", ids, "pair us", overlap)


if __name__ == "__main__":
    FIXTURE = Path(sys.argv.pop(1)).resolve()
    unittest.main()
