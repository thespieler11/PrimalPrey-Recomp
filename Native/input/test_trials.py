"""All data and visibility observations here are synthetic."""
from contextlib import redirect_stdout
import csv
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from check_buttons import review as review_buttons
from check_pairs import check_files
from check_recovery import check_live
from check_trials import ALL_TRIALS, check_run, review
from monitor_csv import MOTION, ROUTED
from test_pairs import STEPS, timed
from test_recovery import COLUMNS, fixture as recovery
from test_sticks import sweep as stick
from test_triggers import sweep as triggers

TEMPLATE = Path(__file__).resolve().parents[2] / "staged/controls/steam/trials.csv"


def samples(trial):
    if trial in STEPS:
        return timed(trial)
    rows = triggers() if trial == "triggers" else stick(trial, .02)
    rows += [rows[-1]] * (250 - len(rows))
    return [dict(row, step=str(i), elapsed_us=str(i * 20_000)) for i, row in enumerate(rows)]


def routed(sample):
    return dict(sample, selection="pick", **{"session_" + key: sample[key] for key in MOTION})


def fixture(parent, sdl=False):
    with TEMPLATE.open(newline="") as stream:
        trials = list(csv.DictReader(stream))
    assert tuple(row["trial"] for row in trials) == (*ALL_TRIALS, "recovery")
    path = parent / "trials.csv"
    with path.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=["trial", "run", "keyboard", "routing"])
        writer.writeheader()
        for i, row in enumerate(trials):
            assert row["keyboard"] == row["routing"] == "unobserved" and not row["run"]
            run = parent / f"pad-{i}"
            run.mkdir()
            writer.writerow(dict(row, run=run.name, keyboard="absent", routing="controller"))
            if row["trial"] == "recovery":
                with (run / "recovery.csv").open("w", newline="") as data:
                    fields = csv.DictWriter(data, fieldnames=COLUMNS)
                    fields.writeheader()
                    reconnected = False
                    for sample in recovery("SDL_live" if sdl else "XInput_live", "10"):
                        if sample["device_id"] == "" and sample["page"] == "1":
                            reconnected = True
                        if not sdl and not reconnected and sample["device_id"] != "":
                            sample.update(device_id="1")
                        fields.writerow(sample)
                continue
            with (run / "input.csv").open("w", newline="") as data:
                fields = csv.DictWriter(data, fieldnames=ROUTED)
                fields.writeheader()
                for sample in samples(row["trial"]):
                    if sdl:
                        sample.update(source="SDL_live", phase="sdl_2", device_id=str(100+i), devices="3")
                    fields.writerow(routed(sample))
    return path


class ReviewTests(unittest.TestCase):
    def test_conflicting_recording_files_never_pass_review(self):
        sheet = fixture(Path(tempfile.mkdtemp(prefix="mixed captures ", dir=Path.cwd())))
        paths = {trial: sheet.parent / f"pad-{i}/input.csv" for i, trial in enumerate(STEPS)}
        pair = paths["together"]
        recovery_run = sheet.parent / "pad-8/recovery.csv"
        buttons = sheet.parent / "pad-9/buttons.csv"
        buttons.parent.mkdir()
        buttons.write_bytes(b"")  # reject markers before parsing any button samples
        for run, check, markers in (
            (pair, lambda: check_files(paths, review=True),
             ("stop.txt", "pick.timeout", "input.partial", "recovery.partial", "buttons.csv")),
            (pair, lambda: review(sheet), ("buttons.partial", "recovery.csv")),
            (recovery_run, lambda: check_live(recovery_run),
             ("pick.timeout", "pick.pending", "pick.ready", "input.csv", "buttons.partial")),
            (buttons, lambda: review_buttons(buttons, "absent", "controller"),
             ("stop.txt", "pick.timeout", "pick.pending", "pick.ready", "buttons.partial", "input.csv")),
        ):
            for marker in markers:
                flag = run.parent / marker
                flag.write_bytes(b"PRIVATE")
                out = io.StringIO()
                with self.subTest(run=run.name, marker=marker), redirect_stdout(out):
                    with self.assertRaisesRegex(ValueError, marker) as caught:
                        check()
                    self.assertEqual(out.getvalue(), "")
                    self.assertNotIn("PRIVATE", str(caught.exception))
                flag.rename(sheet.parent / (run.parent.name + "-" + marker))
        # The untouched standalone inputs still qualify without a series cue.
        with redirect_stdout(io.StringIO()):
            check_files(paths, review=True)
            review(sheet)

    def test_series_cues_match_both_sheets_before_reporting(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="cue x ", dir=Path.cwd())))
        second = fixture(Path(tempfile.mkdtemp(prefix="cue s ", dir=Path.cwd())), True)
        for index, trial in enumerate(ALL_TRIALS):
            marker = second.parent / f"pad-{index}/pick.ready"
            marker.write_bytes(f"SDL_live,{trial},10000\n".encode("ascii"))
        out = io.StringIO()
        with redirect_stdout(out):
            review(first, sdl=second)
        self.assertEqual(out.getvalue().count("no series marker"), 8)
        folder = second.parent / "pad-4"
        marker = folder / "pick.ready"
        for data, reason in (
            (b"XInput_live,together,10000\n", "mismatch"),
            (b"SDL_live,start-first,10000\n", "mismatch"),
            (b"SDL_live,together,0\n", "clock"),
            (b"SDL_live,together,10001\n", "clock"),
            (b"SDL_live,together,5", "malformed"),
            (b"SDL_live,together,5\nunrelated_label\n", "malformed"),
        ):
            marker.write_bytes(data)
            out = io.StringIO()
            with redirect_stdout(out), self.assertRaisesRegex(ValueError, "together .*" + reason) as caught:
                review(first, sdl=second)
            self.assertEqual(out.getvalue(), "")
            self.assertNotIn("unrelated_label", str(caught.exception))
        marker.write_bytes(b"SDL_live,together,1\n")
        (folder / "pick.pending").write_bytes(b"")
        (second.parent / "pad-8/pick.ready").write_bytes(b"SDL_live,select,1\n")
        with self.assertRaisesRegex(ValueError, "unfinished pick.pending") as caught:
            review(second)
        self.assertIn("unexpected pick.ready during recovery", str(caught.exception))
        paths = {trial: second.parent / f"pad-{i}/input.csv" for i, trial in enumerate(ALL_TRIALS[:5])}
        out = io.StringIO()
        with redirect_stdout(out), self.assertRaisesRegex(ValueError, "pick.pending"):
            check_files(paths, review=True)
        self.assertEqual(out.getvalue(), "")

    def test_windows_sets(self):
        for sdl in (False, True):
            parent = Path(tempfile.mkdtemp(prefix="synthetic trials ", dir=Path.cwd()))
            path = fixture(parent, sdl)
            self.assertEqual(review(path), ("SDL_live", "sdl_2") if sdl else ("XInput_live", "slot_1"))
            content = path.read_text()
            for bad, why in (
                (content.replace("right,pad-7,absent", "right,pad-7,seen"), "keyboard seen"),
                (content.replace("absent", "unobserved"), "explicit keyboard"),
                (content.replace("pad-6", "pad-5"), "reused"),
                (content.replace("pad-8", "pad-5"), "reused"),
                (content.replace("pad-8,absent", ",seen"), "recovery keyboard seen"),
                (content.replace("pad-8,absent", ",unobserved"), "explicit keyboard"),
                (content.split("recovery")[0], "need all 9"),
                (content.replace("pad-0", "pad-99"), "select .*pad-99"),
            ):
                path.write_text(bad)
                with self.assertRaisesRegex(ValueError, why):
                    review(path)
            path.write_text(content)
            # The trigger file alone is internally consistent but comes
            # from a different endpoint than the pair trials.
            trigger = parent / "pad-5/input.csv"
            data = trigger.read_text().replace("sdl_2", "sdl_0") if sdl else \
                trigger.read_text().replace("XInput_live", "SDL_live").replace("slot_1", "sdl_0")
            trigger.write_text(data)
            with self.assertRaisesRegex(ValueError, "triggers .*different backend"):
                review(path)

    def test_both_backends(self):
        def sheet(sdl):
            return fixture(Path(tempfile.mkdtemp(prefix="backend ", dir=Path.cwd())), sdl)
        first, second = sheet(False), sheet(True)
        out = io.StringIO()
        with redirect_stdout(out):
            review(first, sdl=second)
        self.assertIn("keyboard absent on all 18", out.getvalue())
        self.assertEqual(out.getvalue().count("1.520 s"), 6)
        for left, right, why in [(first, first, "separate"), (second, first, "expected XInput"),
                                 (first, sheet(False), "expected SDL")]:
            with self.assertRaisesRegex(ValueError, why):
                review(left, sdl=right)
        # No successful first-set output if the other sheet reports a popup.
        first.write_text(first.read_text().replace("pad-0", "pad-999"))
        second.write_text(second.read_text().replace("pad-8,absent", ",seen"))
        out = io.StringIO()
        with redirect_stdout(out), self.assertRaisesRegex(ValueError, "recovery keyboard seen"):
            review(first, sdl=second)
        self.assertEqual(out.getvalue(), "")

    def test_each_observation_stops_both_sheets_before_reading_runs(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="observations x ", dir=Path.cwd())))
        second = fixture(Path(tempfile.mkdtemp(prefix="observations s ", dir=Path.cwd())), True)
        for path in (first, second):
            original = path.read_text()
            for i, trial in enumerate((*ALL_TRIALS, "recovery")):
                for replacement, reason in (("seen,controller", "keyboard seen"),
                                            ("absent,changed", "mode changed"),
                                            ("absent,duplicate", "duplicate input")):
                    with self.subTest(sheet=path.parent.name, trial=trial, issue=reason):
                        changed = original.replace(f"{trial},pad-{i},absent,controller",
                                                   f"{trial},pad-{i},{replacement}")
                        self.assertNotEqual(changed, original)
                        path.write_text(changed)
                        out = io.StringIO()
                        with patch("check_trials.check_set") as check, redirect_stdout(out), \
                                self.assertRaisesRegex(ValueError, trial + " " + reason):
                            review(first, sdl=second)
                        check.assert_not_called()
                        self.assertEqual(out.getvalue(), "")
            path.write_text(original)

    def test_routing_observations(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="mode ", dir=Path.cwd())))
        second = fixture(Path(tempfile.mkdtemp(prefix="mode ", dir=Path.cwd())), True)
        content = second.read_text()
        first.write_text(TEMPLATE.read_text())  # unfinished cannot hide a stop on the other sheet
        for value, why in (("changed", "mode changed"), ("duplicate", "duplicate input")):
            for trial, run in (("together", "pad-4"), ("recovery", "pad-8")):
                second.write_text(content.replace(run + ",absent,controller", ",unobserved," + value))
                out = io.StringIO()
                with redirect_stdout(out), self.assertRaisesRegex(ValueError, trial + " " + why):
                    review(first, sdl=second)
                self.assertEqual(out.getvalue(), "")
                with self.assertRaisesRegex(ValueError, why):
                    review(second, before_recovery=True)
        for bad in ("unobserved", "", "mouse", "CONTROLLER"):
            second.write_text(content.replace("pad-8,absent,controller", "pad-8,absent," + bad))
            with self.assertRaisesRegex(ValueError, "explicit controller"):
                review(second)
        second.write_text(content.replace(",routing", "").replace(",controller", ""))
        with self.assertRaisesRegex(ValueError, "expected trial,run,keyboard,routing"):
            review(second)

    def test_all_recording_failures_without_partial_pass(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="retry ", dir=Path.cwd())))
        second = fixture(Path(tempfile.mkdtemp(prefix="retry ", dir=Path.cwd())), True)
        original = first.read_text()
        first.write_text(original.replace("pad-0", "pad-999"))
        # Two gestures in the wrong order on one sheet plus an incomplete
        # recovery on the other. Neither sheet should print passing rows.
        a = first.parent / "pad-2/input.csv"
        b = first.parent / "pad-4/input.csv"
        a_bytes, b_bytes = a.read_bytes(), b.read_bytes()
        a.write_bytes(b_bytes)
        b.write_bytes(a_bytes)
        capture = second.parent / "pad-8/recovery.csv"
        capture.rename(capture.with_suffix(".partial"))
        out = io.StringIO()
        with redirect_stdout(out), self.assertRaises(ValueError) as report:
            review(first, sdl=second)
        self.assertEqual(out.getvalue(), "")
        for fragment in ("XInput_live sheet", "select (pad-999)", "select-first (pad-2)",
                         "together (pad-4)", "neutral -> Select -> both", "SDL_live sheet",
                         "recovery (pad-8)", "recovery.partial"):
            self.assertIn(fragment, str(report.exception))
        self.assertNotIn("start (pad-1)", str(report.exception))
        self.assertEqual(a.read_bytes(), b_bytes)
        self.assertEqual(b.read_bytes(), a_bytes)

    def test_partial_diagnosis_never_passes_or_hides_popups(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="partial x ", dir=Path.cwd())))
        second = fixture(Path(tempfile.mkdtemp(prefix="partial s ", dir=Path.cwd())), True)
        complete = first.parent / "pad-8/recovery.csv"
        partial = complete.with_suffix(".partial")
        partial.write_bytes(complete.read_bytes())  # even if the whole sequence is there
        original = second.read_text()
        for issue in ("seen,controller", "absent,duplicate", "absent,changed"):
            second.write_text(original.replace("absent,controller", issue, 1))
            with self.assertRaisesRegex(ValueError, "stop testing") as report:
                review(first, sdl=second)
            self.assertNotIn("partial", str(report.exception))
        second.write_text(original)
        out = io.StringIO()
        with redirect_stdout(out), self.assertRaisesRegex(ValueError, "completion unverified"):
            review(first, sdl=second)
        self.assertEqual(out.getvalue(), "")
        partial.write_text("truncated")
        with self.assertRaisesRegex(ValueError, "cannot interpret partial"):
            review(first)

    def test_preflight_expected_backend(self):
        first = fixture(Path(tempfile.mkdtemp(prefix="backend check ", dir=Path.cwd())))
        first.write_text(first.read_text().replace("pad-8,absent,controller", ",unobserved,unobserved"))
        self.assertEqual(review(first, before_recovery=True, expect="xinput"), ("XInput_live", "slot_1"))
        with self.assertRaisesRegex(ValueError, "expected SDL_live"):
            review(first, before_recovery=True, expect="sdl")

    def test_recovery_contract(self):
        parent = Path(tempfile.mkdtemp(prefix="synthetic recovery set ", dir=Path.cwd()))
        path = fixture(parent)
        filled = path.read_text()
        path.write_text(filled.replace("pad-8,absent,controller", ",unobserved,unobserved"))
        self.assertEqual(review(path, before_recovery=True), ("XInput_live", "slot_1"))
        path.write_text(filled.replace("pad-8,absent", ",seen"))
        with self.assertRaisesRegex(ValueError, "keyboard seen"):
            review(path, before_recovery=True)
        path.write_text(filled)
        with self.assertRaisesRegex(ValueError, "full sheet"):
            review(path, before_recovery=True)
        capture = parent / "pad-8/recovery.csv"
        for source, reason in (("SDL_live", "different backend"), ("XInput_live", "initial slot")):
            with capture.open("w", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=COLUMNS)
                writer.writeheader()
                writer.writerows(recovery(source, ""))
            with self.assertRaisesRegex(ValueError, reason):
                review(path)

    def test_picked_session(self):
        for trial in ALL_TRIALS:
            before = samples(trial)
            with self.assertRaisesRegex(ValueError, "pick"):
                check_run(trial, before)
            rows = [routed(row) for row in before]
            with self.assertRaisesRegex(ValueError, "pick"):
                check_run(trial, [dict(row, selection="fixed") for row in rows])
            for key, value in (("selection", "fixed"), ("devices", "2"),
                               ("session_move_x", "5"), ("session_pitch_deg", "nan")):
                with self.subTest(trial=trial, key=key), self.assertRaises(ValueError):
                    changed = rows.copy()
                    changed[2] = dict(rows[2], **{key: value})
                    check_run(trial, changed)
            if trial in ("left", "right"):
                with self.assertRaisesRegex(ValueError, "session"):
                    check_run(trial, [dict(row, **{"session_" + key: "0" for key in MOTION})
                                      for row in rows])

    def test_resolved_trigger_threshold(self):
        rows = [routed(row) for row in samples("triggers")]
        rows[6]["lt"] = "0.400000"
        rows[7]["lt"] = "0.399976"
        check_run("triggers", rows)
        rows[7]["lt"] = "0.400000"
        with self.assertRaisesRegex(ValueError, "lt disagrees"):
            check_run("triggers", rows)

    def test_template(self):
        with self.assertRaisesRegex(ValueError, "explicit keyboard"):
            review(TEMPLATE)


if __name__ == "__main__":
    unittest.main()
