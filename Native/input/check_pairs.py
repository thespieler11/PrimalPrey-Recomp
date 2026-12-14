"""Check isolated Select/Start trials and optional shortcut keyboard observations."""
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


RAW = ("source step phase devices connected armed lx ly rx ry lt rt buttons_hex select start "
       "move_x move_y yaw_deg pitch_deg pressed_hex pause_request").split()
SESSION = ("device_id session_pressed_hex session_held_hex session_pause_request session_paused "
           "session_menu session_wheel").split()


def check_trial(trial, rows, require_session=False):
    require(bool(rows), "empty capture")
    endpoint = rows[0]["source"], rows[0]["phase"]
    prefix = {"XInput_live": "slot_", "SDL_live": "sdl_"}.get(endpoint[0])
    require(prefix and re.fullmatch(prefix + "[0-3]", endpoint[1]), "expected pinned live monitor")
    recorded = "device_id" in rows[0]
    require(recorded or not require_session, "review needs a shortcut recording with session data")
    columns = RAW + SESSION if recorded else RAW
    if recorded:
        device = int(rows[0]["device_id"])
        require(device == int(endpoint[1][-1]) if prefix == "slot_" else 0 < device <= 0xffffffff,
                "wrong device ID")
    latched = False
    changes = []
    previous = None
    paused = False
    pair_samples = 0
    for step, row in enumerate(rows):
        require(list(row) == columns, f"step {step} unexpected recording fields")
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
        if recorded:
            # Session pause persists through neutral. Only a standalone Select
            # release can emit Mission, and that action has no held state.
            pause = bool(mask & START) and not latched
            latched |= pause
            mission = not latched and previous == SELECT and mask == 0
            pressed = PAUSE if pause else MISSION if mission else 0
            require(int(row["device_id"]) == device
                    and int(row["session_pressed_hex"], 16) == pressed
                    and int(row["session_held_hex"], 16) == (PAUSE if pause else 0)
                    and row["session_pause_request"] == str(int(pause))
                    and row["session_paused"] == str(int(latched))
                    and row["session_menu"] == row["session_wheel"] == "0",
                    f"step {step} unexpected session device, action or pause state")
        previous = mask

    expected = [0, *TRIALS[trial], 0]
    valid = changes == expected
    if BOTH in expected:
        valid = valid or changes in (expected[:-1] + [SELECT, 0], expected[:-1] + [START, 0])
    require(valid, f"expected one {trial} trial between neutral samples, got masks {changes}")
    require(trial != "together" or pair_samples >= 2, "hold both for at least two samples")
    return endpoint


def review_paths(parent, stream):
    reader = csv.DictReader(stream, strict=True)
    require(reader.fieldnames == ["trial", "run", "keyboard"], "expected trial,run,keyboard")
    paths = {}
    for row in reader:
        trial, run = row["trial"], row["run"]
        require(None not in row and trial in TRIALS and trial not in paths, "unknown or repeated trial")
        require(row["keyboard"] != "seen", f"{trial} keyboard seen, stop testing")
        require(row["keyboard"] == "absent", f"{trial} needs an explicit keyboard observation")
        require(run and re.fullmatch(r"pad-[0-9]+", run), f"{trial} invalid run directory")
        path = parent / run / "input.csv"
        require(path not in paths.values(), "run directory reused")
        paths[trial] = path
    require(set(paths) == set(TRIALS), "need all five keyboard observations")
    return paths


def check_files(paths, review):
    endpoint = None
    for trial, path in paths.items():
        try:
            with path.open(encoding="utf-8-sig", newline="") as stream:
                reader = csv.DictReader(stream, strict=True)
                require(reader.fieldnames in (RAW, RAW + SESSION), "unexpected monitor CSV header")
                rows = list(reader)
            current = check_trial(trial, rows, require_session=review)
            require(endpoint in (None, current), "different backend or selection across trials")
            endpoint = current
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            raise ValueError(f"{trial} ({path}): {exc}") from exc
        print(f"{trial} matched ({len(rows)} samples)")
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
            paths = review_paths(review.parent, stream)
    elif not all(paths.values()):
        parser.error("provide --review or all five input paths")
    check_files(paths, review is not None)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
