"""Check isolated Select/Start trials from the Windows monitor's raw Mapper CSV."""
import argparse
import csv
import math
from pathlib import Path
import re
import sys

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


def require(condition, why):
    if not condition:
        raise ValueError(why)


def check_trial(trial, rows):
    require(bool(rows), "empty capture")
    endpoint = rows[0]["source"], rows[0]["phase"]
    prefix = {"XInput_live": "slot_", "SDL_live": "sdl_"}.get(endpoint[0])
    require(prefix and re.fullmatch(prefix + "[0-3]", endpoint[1]), "expected pinned live monitor")
    changes = []
    previous = None
    paused = False
    pair_samples = 0
    for step, row in enumerate(rows):
        require(int(row["step"]) == step and (row["source"], row["phase"]) == endpoint
                and row["connected"] == "1" and int(row["devices"]) > 0,
                f"step {step} missing, disconnected or changed source")
        mask = int(row["buttons_hex"], 16)
        require(mask in (0, SELECT, START, BOTH) and row["select"] == str(int(bool(mask & SELECT)))
                and row["start"] == str(int(bool(mask & START))), f"step {step} unexpected buttons")
        require(all(float(row[key]) == 0 for key in ("move_x", "move_y", "yaw_deg", "pitch_deg"))
                and all(0 <= float(row[key]) < .40 for key in ("lt", "rt"))
                and math.hypot(float(row["lx"]), float(row["ly"])) <= .20
                and math.hypot(float(row["rx"]), float(row["ry"])) <= .16,
                f"step {step} sticks or triggers outside neutral")
        if mask != previous:
            changes.append(mask)
        pair_samples += mask == BOTH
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
        previous = mask

    expected = [0, *TRIALS[trial], 0]
    valid = changes == expected
    if BOTH in expected:
        valid = valid or changes in (expected[:-1] + [SELECT, 0], expected[:-1] + [START, 0])
    require(valid, f"expected one {trial} trial between neutral samples, got masks {changes}")
    require(trial != "together" or pair_samples >= 2, "hold both for at least two samples")
    return endpoint


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for trial in TRIALS:
        parser.add_argument("--" + trial, dest=trial, type=Path, required=True)
    paths = vars(parser.parse_args())
    print("Steam keyboard visibility needs a separate eyes-on observation.")
    endpoint = None
    for trial, path in paths.items():
        try:
            with path.open(encoding="utf-8-sig", newline="") as stream:
                rows = list(csv.DictReader(stream, strict=True))
            current = check_trial(trial, rows)
            require(endpoint in (None, current), "different backend or selection across trials")
            endpoint = current
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            sys.exit(f"{trial} ({path}): {exc}")
        print(f"{trial} matched ({len(rows)} samples)")
    print("All five raw input patterns matched on", *endpoint)


if __name__ == "__main__":
    main()
