"""Review one integrated host run and a separate eyes-on keyboard observation."""
import argparse
import csv
from itertools import groupby
from pathlib import Path
import sys

from check_pairs import SELECT, START, BOTH, MISSION
from monitor_csv import require, within_deadzone

AXES = "lx ly rx ry lt rt".split()
COLUMNS = "source elapsed_us device_id buttons_hex paused page frame pressed_hex held_hex wheel motion".split() + AXES
SOUTH = 1
WAIT, PICK = "wait", "pick"


def parse_rows(stream):
    reader = csv.DictReader(stream, strict=True)
    require(reader.fieldnames == COLUMNS, "unexpected host recording header")
    return list(reader)


def _read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return parse_rows(stream)


def read_capture(path):
    require(path.name == "recovery.csv", "use a completed recovery.csv")
    return _read_rows(path)


def gesture(row):
    if not row["device_id"]:
        require(row["buttons_hex"] == "", "input without selection")
        return WAIT
    if row["buttons_hex"] == "":
        return PICK
    return int(row["buttons_hex"], 16)


def expected_order(groups):
    # The same order drives both acceptance and explanations of short traces.
    expected = [
        (WAIT, "initial wait"), (PICK, "first pick"), (0, "neutral after pick"),
        (SOUTH, "first Resume press"), (0, "south release"),
        (SELECT, "Select first"), (BOTH, "Start while holding Select"),
        (0, "release both"), (SOUTH, "Resume press after pair"), (0, "south release"),
        (WAIT, "selection loss"), (PICK, "second pick"), (0, "neutral after second pick"),
        (SOUTH, "Resume press after second pick"), (0, "south release"),
        (SELECT, "standalone Select"), (0, "final Select release"),
    ]
    if len(groups) > 7 and groups[7][0] in (SELECT, START):
        expected.insert(7, (groups[7][0], "staggered release"))
    return expected


def order_problem(groups, *, allow_short=False):
    expected = expected_order(groups)
    labels = {WAIT: "no selection", PICK: "pick", SOUTH: "south", 0: "neutral",
              SELECT: "Select", START: "Start", BOTH: "both"}
    for i, (key, group) in enumerate(groups):
        target, stage = expected[i] if i < len(expected) else (None, "quiet after Mission")
        if key != target:
            when = int(group[0]["elapsed_us"]) / 1e6
            return f"at {when:.3f} s expected {stage}, observed {labels.get(key, 'other buttons')}"
    if not allow_short and len(groups) < len(expected):
        return f"ended awaiting {expected[len(groups)][1]}"
    return None


def partial_progress(path):
    # A timeout can include the sample at or just beyond 60 seconds.
    # Describe transitions only. Never promote a partial to a completed run.
    rows = _read_rows(path)
    if not rows:
        return "no samples"
    source = rows[0]["source"]
    require(source in ("XInput_live", "SDL_live", "XInput_synthetic", "SDL_virtual"), "unknown source")
    previous = -1
    resumes = missions = 0
    for i, row in enumerate(rows):
        require(list(row) == COLUMNS and None not in row.values() and row["source"] == source
                and row["paused"] in ("0", "1"), f"malformed sample {i}")
        stamp = int(row["elapsed_us"])
        require(previous < stamp, f"invalid clock at sample {i}")
        previous = stamp
        resumes += int(i > 0 and rows[i-1]["paused"] == "1" and row["paused"] == "0")
        missions += int(row["pressed_hex"], 16) == MISSION
    groups = [(key, list(group)) for key, group in groupby(rows, gesture)]
    keys = [key for key, group in groups]
    detail = order_problem(groups) or "button order present, completion unverified"
    losses = keys.count(WAIT) - int(keys[0] == WAIT)
    return (f"{source} through {previous / 1e6:.3f} s, picks {keys.count(PICK)}, "
            f"selection losses {losses}, unpauses {resumes}, Mission samples {missions}, {detail}")


def _check_samples(rows, source):
    require(rows, "empty recovery recording")
    previous = -1
    device = None
    picks = []
    mission = None
    for i, row in enumerate(rows):
        require(list(row) == COLUMNS and None not in row.values() and row["source"] == source,
                f"sample {i} malformed or changed source")
        time = int(row["elapsed_us"])
        require(previous < time < 60_000_000, f"sample {i} invalid clock")
        if device is not None:
            require(time - previous <= 100_000, f"sample {i} gap over 100 ms while selected")
        previous = time
        key = gesture(row)
        if key in (WAIT, PICK):
            require(all(row[k] == "" for k in AXES), f"sample {i} axes without a selected sample")
        else:
            # Pausing filters gameplay motion and holds. Inspect the raw
            # sample, including on the exact Pause and Resume ticks.
            lx, ly, rx, ry, lt, rt = (float(row[k]) for k in AXES)
            require(within_deadzone(lx, ly, .20) and within_deadzone(rx, ry, .16),
                    f"sample {i} sticks outside neutral")
            require(0 <= lt < .40 and 0 <= rt < .40, f"sample {i} triggers outside neutral")
        if key == WAIT:
            device = None
        elif key == PICK:
            require(device is None, f"sample {i} repeated pick")
            device = int(row["device_id"])
            require(0 <= device < 4 if source in ("XInput_live", "XInput_synthetic") else 0 < device <= 0xffffffff,
                    f"sample {i} invalid device ID")
            picks.append(device)
        else:
            require(int(row["device_id"]) == device, f"sample {i} changed device without a pick")
        require(row["wheel"] == row["motion"] == "0" and int(row["held_hex"], 16) == 0,
                f"sample {i} unexpected held action, motion or wheel")
        pressed = int(row["pressed_hex"], 16)
        if pressed:
            require(pressed == MISSION and mission is None, f"sample {i} unexpected gameplay action")
            mission = i

    groups = [(key, list(group)) for key, group in groupby(rows, gesture)]
    return groups, picks, mission


def _check_host(groups):
    paused = True
    for group_index, (key, group) in enumerate(groups):
        if key in (WAIT, PICK, BOTH):
            paused = True
        elif key == SOUTH:
            paused = False
        for j, row in enumerate(group):
            frame = not paused and not (key == SOUTH and j == 0)
            # Before the first pick there is no session or pause page.
            page = int(paused and group_index > 0)
            require((row["paused"], row["page"], row["frame"]) ==
                    (str(int(paused)), str(page), str(int(frame))),
                    f"at {row['elapsed_us']} us unexpected pause, menu or simulation tick")


def _check_overlap(groups):
    pair = groups[6][1]
    overlap = int(pair[-1]["elapsed_us"]) - int(pair[0]["elapsed_us"])
    require(overlap >= 1_000_000,
            f"need one second of sampled Select and Start overlap, recorded {overlap / 1000:.3f} ms")
    return overlap


def before_disconnect(rows, source, phase):
    """Return the next expected step while observing a growing run. No pass."""
    groups, picks, mission = _check_samples(rows, source)
    problem = order_problem(groups, allow_short=True)
    require(problem is None, f"unexpected button or selection order, {problem}")
    require(mission is None, "unexpected Mission before reconnect")
    if picks and source == "XInput_live":
        require(phase == f"slot_{picks[0]}", "initial slot changed before recovery")
    expected = expected_order(groups)
    loss = expected.index((WAIT, "selection loss"))
    require(len(groups) <= loss, "selection already lost")
    if len(groups) > 7:
        _check_overlap(groups)
    _check_host(groups)
    return expected[len(groups)][1]


def check_sequence(rows, source):
    groups, picks, mission = _check_samples(rows, source)
    problem = order_problem(groups)
    require(problem is None, f"unexpected button or selection order, {problem}")
    overlap = _check_overlap(groups)
    previous = int(rows[-1]["elapsed_us"])
    require(mission == len(rows) - len(groups[-1][1]),
            "expected Mission on the first Select release after reconnect")
    require(previous - int(rows[mission]["elapsed_us"]) >= 500_000,
            "need half a second of quiet after Mission")

    _check_host(groups)
    return picks, overlap


def check_live(path):
    require(path.name in ("recovery.csv", "recovery.partial"), "use a completed recovery.csv")
    partial = path.with_suffix(".partial")
    stopped = (path.parent / "stop.txt").exists()
    if partial.exists():
        try:
            detail = partial_progress(partial)
        except (OSError, ValueError, csv.Error, TypeError, KeyError):
            detail = "cannot interpret partial samples"
        note = ", inspect stop.txt" if stopped else ""
        raise ValueError(f"unfinished recovery.partial{note} — {detail}")
    require(not stopped, "audit stopped, inspect stop.txt")
    rows = read_capture(path)
    require(rows and rows[0]["source"] in ("SDL_live", "XInput_live"), "expected a live host recording")
    source = rows[0]["source"]
    return source, *check_sequence(rows, source)


def review(path, keyboard):
    require(keyboard != "seen", "keyboard seen, stop testing")
    require(keyboard == "absent", "need an explicit keyboard observation")
    source, picks, overlap = check_live(path)
    print(path.parent.name, source, f"IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s")
    print("Pause, selection loss, three explicit Resumes and final Mission matched.")
    print("Observer marked keyboard absent. Confirm physical disconnect and Steam routing separately.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--keyboard", required=True, choices=("absent", "seen", "unobserved"))
    args = parser.parse_args()
    try:
        review(args.capture, args.keyboard)
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
