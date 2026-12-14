"""Review one controller's eight timed Windows shortcut recordings and eyes-on observations."""
import argparse
import csv
from pathlib import Path
import sys

from check_pairs import TRIALS, check_trial, review_paths
from check_sticks import check_stick
from check_triggers import check_sweep
from monitor_csv import read_rows, require

ALL_TRIALS = (*TRIALS, "triggers", "left", "right")


def check_run(trial, rows, *, virtual=False):
    require(rows and "elapsed_us" in rows[0], "need a timed shortcut recording")
    if trial in TRIALS:
        endpoint = check_trial(trial, rows, require_session=True, virtual=virtual)
        times = [int(row["elapsed_us"]) for row in rows if row["select"] == row["start"] == "1"]
        result = "Mission on release" if trial == "select" else "Pause once"
        if times:
            result += f", sampled overlap {(times[-1] - times[0]) / 1e6:.3f} s"
    elif trial == "triggers":
        endpoint, count = check_sweep(rows, virtual=virtual)
        result = f"{count} samples with both triggers held"
    else:
        endpoint, peak, resting = check_stick(rows, trial, virtual=virtual)
        result = f"clockwise, peak {peak:.4f}, other stick peak {resting:.4f}"
    require(rows[0].get("selection") == "pick",
            "need a current --record directory pick run with session motion")
    return endpoint, result


def review(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        runs = review_paths(path.parent, stream, ALL_TRIALS)
    endpoint = None
    for trial in ALL_TRIALS:
        run = runs[trial]
        try:
            current, result = check_run(trial, read_rows(run))
            require(endpoint in (None, current), "different backend or selection across trials")
            endpoint = current
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            raise ValueError(f"{trial} ({run.parent.name}): {exc}") from exc
        print(run.parent.name, trial, result)
    print("All eight picked trials and session motion matched on", *endpoint)
    print("Observer marked keyboard absent throughout. Steam routing and physical identity need manual confirmation.")
    return endpoint


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observations", type=Path, help="filled trials.csv beside the run directories")
    try:
        review(parser.parse_args().observations)
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
