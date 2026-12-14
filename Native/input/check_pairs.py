"""Check isolated Select/Start trials and optional shortcut keyboard observations."""
import argparse
import csv
from pathlib import Path
import re
import sys

from monitor_csv import (GestureError, check_endpoint, centered, read_pick_marker, read_rows,
                         require, require_completed_capture)

# Control and Action positions in input.hpp, serialized by monitor.cpp.
SELECT, START = 0x20, 0x10
BOTH = SELECT | START
MISSION, PAUSE = 0x200, 0x800
TRIALS = {
    "select": [SELECT],
    "start": [START],
    "select-first": [SELECT, BOTH],
    "start-first": [START, BOTH],
    "together": [BOTH],
}


def check_trial(trial, rows, require_session=False, *, virtual=False):
    endpoint = check_endpoint(rows, require_session, virtual=virtual)
    recorded = "device_id" in rows[0]
    latched = False
    changes = []
    previous = None
    paused = False
    pair_samples = 0
    first_pair = last_pair = None
    for step, row in enumerate(rows):
        mask = int(row["buttons_hex"], 16)
        require(mask in (0, SELECT, START, BOTH) and row["select"] == str(int(bool(mask & SELECT)))
                and row["start"] == str(int(bool(mask & START))), f"step {step} unexpected buttons")
        require(centered(row) and all(0 <= float(row[key]) < .40 for key in ("lt", "rt")),
                f"step {step} sticks or triggers outside neutral")
        if mask != previous:
            changes.append(mask)
        if mask == BOTH:
            pair_samples += 1
            if "elapsed_us" in row:
                last_pair = int(row["elapsed_us"])
                if first_pair is None:
                    first_pair = last_pair
        # The raw monitor emits Mission on the Select edge. Pause disarms it
        # until neutral, including during a staggered release of the pair.
        action = 0
        if not mask:
            paused = False
        elif not paused and mask & START:
            action = PAUSE
            paused = True
        elif not paused and mask == SELECT and previous != SELECT:
            action = MISSION
        require(int(row["pressed_hex"], 16) == action and row["pause_request"] == str(int(action == PAUSE))
                and row["armed"] == str(int(not paused)), f"step {step} unexpected edge or pause")
        if recorded:
            # Session pause persists through neutral. Only a standalone Select
            # release can emit Mission, and that action has no held state.
            pause = bool(mask & START) and not latched
            latched |= pause
            mission = not latched and previous == SELECT and mask == 0
            pressed = PAUSE if pause else MISSION if mission else 0
            require(int(row["session_pressed_hex"], 16) == pressed
                    and int(row["session_held_hex"], 16) == (PAUSE if pause else 0)
                    and row["session_pause_request"] == str(int(pause))
                    and row["session_paused"] == str(int(latched))
                    and row["session_menu"] == row["session_wheel"] == "0",
                    f"step {step} unexpected session device, action or pause state")
        previous = mask

    def matches(order):
        tails = ([], [SELECT], [START]) if BOTH in order else ([],)
        return any(changes == [0, *order, *tail, 0] for tail in tails)

    def timing():
        # Only for one validated pair with a single overlap. These are the
        # first reported samples, not estimates of physical contact times.
        if first_pair is None:
            return ""
        first = next(row for row in rows if row["select"] == "1" or row["start"] == "1")
        lead = first_pair - int(first["elapsed_us"])
        if lead:
            button = "Select" if first["select"] == "1" else "Start"
            order = f"{button} sampled {lead / 1000:.3f} ms earlier"
        else:
            order = "both first seen in the same sample"
        return f" ({order}, sampled overlap {(last_pair - first_pair) / 1000:.3f} ms)"

    expected = TRIALS[trial]
    if not matches(expected):
        labels = {0: "neutral", SELECT: "Select", START: "Start", BOTH: "both"}
        sequence = " -> ".join(labels[value] for value in changes[:12])
        if len(changes) > 12:
            sequence += " -> ..."
        message = f"expected one {trial} trial between neutral samples, observed {sequence}"
        # A contact one sample early can turn a together press into an
        # ordered pair. Never reassign a run to a different trial.
        if BOTH in expected and any(matches(order) for order in TRIALS.values() if BOTH in order):
            raise GestureError(message + timing())
        raise ValueError(message)
    if trial == "together" and pair_samples < 2:
        raise GestureError("hold both for at least two samples" + timing())
    if first_pair is not None and last_pair - first_pair < 1_000_000:
        raise GestureError("hold both buttons together for at least one second" + timing())
    return endpoint


def observations_from(stream, *, routing=False):
    reader = csv.DictReader(stream, strict=True)
    fields = ["trial", "run", "keyboard"]
    if routing:
        fields.append("routing")
    require(reader.fieldnames == fields, "expected " + ",".join(fields))
    observations = list(reader)
    # Check adverse observations even on unfinished runs without a folder.
    for row in observations:
        require(row["keyboard"] != "seen", f"{row['trial']} keyboard seen, stop testing")
    if routing:
        for row in observations:
            require(row["routing"] != "changed", f"{row['trial']} mode changed, stop testing")
            require(row["routing"] != "duplicate", f"{row['trial']} duplicate input, stop testing")
    return observations


def review_paths(parent, observations, trials=TRIALS, *, before_recovery=False, routing=False):
    paths = {}
    if before_recovery:
        recovery = [row for row in observations if row["trial"] == "recovery"]
        if recovery:
            blank = {"trial": "recovery", "run": "", "keyboard": "unobserved", "routing": "unobserved"}
            require(recovery == [blank], "recovery entered, review the full sheet")
            observations = [row for row in observations if row["trial"] != "recovery"]
    for row in observations:
        trial, run = row["trial"], row["run"]
        require(None not in row and trial in trials and trial not in paths, "unknown or repeated trial")
        require(row["keyboard"] == "absent", f"{trial} needs an explicit keyboard observation")
        if routing:
            require(row["routing"] == "controller", f"{trial} needs an explicit controller routing observation")
        require(run and re.fullmatch(r"pad-[0-9]+", run), f"{trial} invalid run directory")
        folder = parent / run
        require(all(other.parent != folder for other in paths.values()), "run directory reused")
        path = folder / ("recovery.csv" if trial == "recovery" else "input.csv")
        paths[trial] = path
    require(set(paths) == set(trials), f"need all {len(trials)} keyboard observations")
    return paths


def check_files(paths, review):
    endpoint = None
    results = []
    for trial, path in paths.items():
        try:
            rows = read_rows(path)
            current = check_trial(trial, rows, require_session=review)
            if review:
                require("elapsed_us" in rows[0], "keyboard review needs a timed shortcut recording")
                require_completed_capture(path)
                read_pick_marker(path.parent, current[0], (trial,))
            require(endpoint in (None, current), "different backend or selection across trials")
            endpoint = current
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            raise ValueError(f"{trial} ({path}): {exc}") from exc
        times = [int(row["elapsed_us"]) for row in rows
                 if "elapsed_us" in row and row["select"] == row["start"] == "1"]
        duration = f", both held across {(times[-1] - times[0]) / 1e6:.3f} s" if times else ""
        results.append(f"{trial} matched ({len(rows)} samples{duration})")
    for result in results:
        print(result)
    print("All five input patterns matched on", *endpoint)
    if review:
        print("Session outputs matched. Observer recorded keyboard absent for all five trials.")
    else:
        print("Input only. Keyboard visibility was not reviewed.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--review", type=Path, help="trial,run,keyboard CSV beside recorded runs")
    for trial in TRIALS:
        parser.add_argument("--" + trial, dest=trial, type=Path)
    paths = vars(parser.parse_args())
    review = paths.pop("review")
    if review:
        if any(paths.values()):
            parser.error("--review uses the run directories listed in the observation file")
        with review.open(encoding="utf-8-sig", newline="") as stream:
            paths = review_paths(review.parent, observations_from(stream))
    elif not all(paths.values()):
        parser.error("provide --review or all five input paths")
    check_files(paths, review is not None)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
