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


def read_capture(path):
    require(path.name == "recovery.csv", "use a completed recovery.csv")
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        require(reader.fieldnames == COLUMNS, "unexpected host recording header")
        return list(reader)


def gesture(row):
    if not row["device_id"]:
        require(row["buttons_hex"] == "", "input without selection")
        return WAIT
    if row["buttons_hex"] == "":
        return PICK
    return int(row["buttons_hex"], 16)


def check_sequence(rows, source):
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
    # The two picks are separate from the three Resume confirmations.
    expected = [WAIT, PICK, 0, SOUTH, 0, SELECT, BOTH, 0, SOUTH, 0,
                WAIT, PICK, 0, SOUTH, 0, SELECT, 0]
    if len(groups) > 7 and groups[7][0] in (SELECT, START):
        expected.insert(7, groups[7][0])  # staggered pair release
    actual = [key for key, group in groups]
    require(actual == expected, f"unexpected button or selection order {actual}")
    pair = groups[6][1]
    overlap = int(pair[-1]["elapsed_us"]) - int(pair[0]["elapsed_us"])
    require(overlap >= 1_000_000,
            f"need one second of sampled Select and Start overlap, recorded {overlap / 1000:.3f} ms")
    require(mission == len(rows) - len(groups[-1][1]),
            "expected Mission on the first Select release after reconnect")
    require(previous - int(rows[mission]["elapsed_us"]) >= 500_000,
            "need half a second of quiet after Mission")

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
    return picks, overlap


def check_live(path):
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
