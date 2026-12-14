"""Review two isolated clockwise stick sweeps from default shortcut recordings."""
import argparse
import csv
import math
from pathlib import Path
import sys

from monitor_csv import GestureError, check_endpoint, read_rows, require, within_deadzone

ORDER = ("up", "up-right", "right", "down-right", "down", "down-left", "left", "up-left", "up")


def radial(x, y, deadzone):
    radius = math.hypot(x, y)
    if radius <= deadzone:
        return 0., 0.
    scale = (min(1., radius) - deadzone) / ((1. - deadzone) * radius)
    return x * scale, y * scale


def check_motion(row, left, right, step, interval=None):
    move = radial(*left, .20)
    look = radial(*right, .16)
    require(all(abs(float(row[key]) - expected) <= .0003
                for key, expected in zip(("move_x", "move_y"), move)),
            f"step {step} movement disagrees with left stick")
    # Older recordings only allow inference of a common positive interval.
    # Timed recordings can also check the actual camera rate after clamping.
    vx, vy = look[0] * 180, look[1] * 120
    yaw, pitch = float(row["yaw_deg"]), float(row["pitch_deg"])
    square = vx * vx + vy * vy
    dt = (yaw * vx + pitch * vy) / square if square else 0.
    bounded = min(.05, max(0., dt if interval is None else interval))
    require(math.hypot(yaw - bounded * vx, pitch - bounded * vy) <= .002
            and (square < 1 or dt > 0), f"step {step} camera disagrees with right stick")


def check_stick(rows, side, *, virtual=False):
    endpoint = check_endpoint(rows, require_session=True, virtual=virtual)
    require(side in ("left", "right"), "unknown stick")
    active = 0 if side == "left" else 1
    limits = (.20, .16)
    resting_peak = peak = 0.
    partial = False
    reached = 0
    for i, row in enumerate(rows):
        require(row["armed"] == "1" and all(row[key] == "0" for key in (
            "select", "start", "buttons_hex", "pressed_hex", "pause_request",
            "session_pressed_hex", "session_held_hex", "session_pause_request",
            "session_paused", "session_menu", "session_wheel"))
            and all(0 <= float(row[key]) < .05 for key in ("lt", "rt")),
            f"step {i} unexpected button, trigger, action or menu")
        sticks = [(float(row[p + "x"]), float(row[p + "y"])) for p in ("l", "r")]
        require(all(-1 <= v <= 1 for stick in sticks for v in stick),
                f"step {i} invalid axis")
        x, y = sticks[active]
        radius = math.hypot(x, y)
        resting = math.hypot(*sticks[1 - active])
        require(within_deadzone(*sticks[1 - active], limits[1 - active]),
                f"step {i} other stick outside deadzone")
        if i == 0 or i == len(rows) - 1:
            require(within_deadzone(x, y, limits[active]), "start and finish centered")
        interval = None
        if i and "elapsed_us" in row:
            interval = (int(row["elapsed_us"]) - int(rows[i-1]["elapsed_us"])) / 1e6
        check_motion(row, *sticks, i, interval)
        peak = max(peak, radius)
        resting_peak = max(resting_peak, resting)
        partial |= .30 <= radius <= .70
        if radius >= .80 and reached < len(ORDER):
            # Require an ordered visit near each direction. Ignore transitions
            # between sectors so a small wobble cannot double-count a visit.
            target = reached * math.pi / 4
            if (x * math.sin(target) + y * math.cos(target)) / radius >= math.cos(math.pi / 10):
                reached += 1
    require(peak >= .30, f"{side} stick needs intermediate travel, check routing")
    if not partial:
        raise GestureError(f"{side} stick needs intermediate travel")
    if reached < len(ORDER):
        raise GestureError(f"{side} stick missing clockwise visit to {ORDER[reached]} at radius .80")
    return endpoint, peak, resting_peak


def check_files(left, right):
    previous = None
    for side, path in (("left", left), ("right", right)):
        endpoint, peak, resting = check_stick(read_rows(path), side)
        require(previous in (None, endpoint), "different backend or selection across sweeps")
        previous = endpoint
        print(*endpoint, side, f"clockwise visits matched, peak {peak:.4f}, resting stick peak {resting:.4f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("left", type=Path)
    parser.add_argument("right", type=Path)
    args = parser.parse_args()
    try:
        check_files(args.left, args.right)
    except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
        sys.exit(str(exc))
