"""Review the optional 12-button Steam Gamepad sweep from one picked endpoint."""
import argparse
import csv
from itertools import groupby
from pathlib import Path
import sys

from monitor_csv import centered, check_endpoint, read_rows, require, require_completed_capture

# Control and Action bit positions from input.hpp, in physical trial order.
# The raw mapper handles only Crouch, Walk, Help and Settings on this route.
# The two shoulders open different wheels, then cancel when released at center.
# name, physical mask, session action, raw action, wheel
SEQUENCE = (
    ("south", 0x1, 0x10000, 0, 0),
    ("east", 0x2, 0x40, 0x40, 0),
    ("west", 0x4, 0x8000, 0, 0),
    ("north", 0x8, 0x40000, 0, 0),
    ("L3", 0x40, 0x20, 0x20, 0),
    ("R3", 0x80, 0x20000, 0, 0),
    ("LB", 0x100, 0, 0, 1),
    ("RB", 0x200, 0, 0, 2),
    ("up", 0x400, 0x400, 0x400, 0),
    ("right", 0x2000, 0x100000, 0, 0),
    ("left", 0x1000, 0x80000, 0, 0),
    ("down", 0x800, 0x1000, 0x1000, 0),
)


def check_buttons(rows, *, virtual=False):
    endpoint = check_endpoint(rows, True, virtual=virtual, button_sweep=True)
    require(rows[0].get("selection") == "pick", "need a --buttons recording with a south pick")
    groups = groupby(rows, lambda row: int(row["buttons_hex"], 16))
    paused = False
    for n in range(2 * len(SEQUENCE) + 1):
        name, expected, action, raw, wheel = SEQUENCE[n // 2] if n % 2 else ("release", 0, 0, 0, 0)
        mask, group = next(groups, (None, ()))
        require(mask == expected, f"expected {name} at transition {n}, got button mask {mask}")
        samples = list(group)
        require(not mask or len(samples) >= 2, f"hold {name} for at least two samples")
        for i, row in enumerate(samples):
            step = row["step"]
            require(centered(row) and all(0 <= float(row[k]) < .40 for k in ("lt", "rt"))
                    and row["select"] == row["start"] == row["session_menu"] == "0",
                    f"step {step} unexpected motion, trigger, menu or reserved button")
            settings = name == "down"
            pause = settings and i == 0
            paused |= pause
            require(row["armed"] == str(int(not settings))
                    and row["session_paused"] == str(int(paused))
                    and row["pause_request"] == row["session_pause_request"] == str(int(pause)),
                    f"step {step} unexpected pause or readiness")
            require(int(row["pressed_hex"], 16) == (0 if i else raw)
                    and int(row["session_pressed_hex"], 16) == (0 if i else action)
                    and int(row["session_held_hex"], 16) == (0 if settings and i else action)
                    and row["session_wheel"] == str(wheel),
                    f"step {step} unexpected {name} action, hold or wheel")
    require(next(groups, None) is None, "extra input after Settings")
    return endpoint


def review(path, keyboard, routing):
    require(keyboard != "seen", "keyboard seen, stop testing")
    require(routing not in ("changed", "duplicate"), "mode change or duplicate input, stop testing")
    require(keyboard == "absent" and routing == "controller", "need both observations")
    require(path.name == "buttons.csv", "use a completed buttons.csv")
    require_completed_capture(path)
    endpoint = check_buttons(read_rows(path))
    print(path.parent.name, *endpoint, "12 positions matched, both wheels cancelled, Settings last.")
    print("Observer reported controller mode, no duplicates and no keyboard popup.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--keyboard", required=True, choices=("absent", "seen", "unobserved"))
    parser.add_argument("--routing", required=True,
                        choices=("controller", "changed", "duplicate", "unobserved"))
    args = parser.parse_args()
    try:
        review(args.capture, args.keyboard, args.routing)
    except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
        sys.exit(str(exc))
