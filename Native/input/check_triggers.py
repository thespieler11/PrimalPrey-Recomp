"""Review an isolated LT, both, RT, release sweep from a shortcut recording."""
import argparse
import csv
from pathlib import Path
import sys

from monitor_csv import GestureError, centered, check_endpoint, read_rows, require

# Native Action bits, independent of the raw button mask.
LT, RT = 0x100, 0x80
BOTH = LT | RT


def check_sweep(rows, *, virtual=False):
    endpoint = check_endpoint(rows, require_session=True, virtual=virtual)
    previous = 0
    changes = []
    partial = set()
    overlaps = 0
    for i, row in enumerate(rows):
        require(centered(row) and int(row["buttons_hex"], 16) == 0 and row["armed"] == "1"
                and all(row[k] == "0" for k in ("select", "start", "pause_request",
                        "session_pause_request", "session_paused", "session_menu", "session_wheel")),
                f"step {i} expected isolated triggers")
        held = int(row["session_held_hex"], 16)
        require(held in (0, LT, RT, BOTH), f"step {i} unexpected action")
        for channel, bit in (("lt", LT), ("rt", RT)):
            value = float(row[channel])
            require(0 <= value <= 1, f"step {i} invalid {channel}")
            if i in (0, len(rows) - 1):
                require(value < .40, "start and finish with both triggers released")
            # Earlier four-decimal traces can round to a boundary from
            # either side. Six decimals resolve both backends at .40 and .55.
            threshold = .40 if previous & bit else .55
            ambiguous = "selection" not in row and value == threshold
            require(ambiguous or (value >= threshold) == bool(held & bit),
                    f"step {i} {channel} disagrees with held actions")
            if .05 < value < .95:
                partial.add(channel)
        require(int(row["pressed_hex"], 16) == int(row["session_pressed_hex"], 16)
                == (held & ~previous), f"step {i} missing or repeated trigger edge")
        if not i or held != previous:
            changes.append(held)
        overlaps += held == BOTH
        previous = held
    require(changes == [0, LT, BOTH, RT, 0],
            "need LT alone, both across at least two samples, RT alone, then release")
    if overlaps < 2:
        raise GestureError("need both triggers held across at least two samples")
    if len(partial) != 2:
        raise GestureError("need intermediate travel on each trigger, squeeze slowly")
    return endpoint, overlaps


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    try:
        endpoint, count = check_sweep(read_rows(parser.parse_args().recording))
        print(*endpoint, "matched LT, both, RT and release with", count, "overlapping samples")
    except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
        sys.exit(str(exc))
