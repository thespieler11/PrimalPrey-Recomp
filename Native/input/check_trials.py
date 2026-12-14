"""Review one controller's eight Windows trials, host recovery and keyboard observations."""
import argparse
import csv
from pathlib import Path
import sys

from check_pairs import TRIALS, check_trial, review_paths
from check_recovery import check_live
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


def review(path, *, before_recovery=False):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        expected = ALL_TRIALS if before_recovery else (*ALL_TRIALS, "recovery")
        runs = review_paths(path.parent, stream, expected, before_recovery=before_recovery)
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
    if before_recovery:
        print("Partial review only. Recovery and its keyboard observation are still due.")
    else:
        run = runs["recovery"]
        try:
            source, picks, overlap = check_live(run)
            require(source == endpoint[0], "different backend during recovery")
            # SDL instance IDs are local to one process. Only XInput has a
            # comparable slot before loss. Both may change on reconnection.
            if source == "XInput_live":
                require(endpoint[1] == f"slot_{picks[0]}", "initial slot changed before recovery")
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            raise ValueError(f"recovery ({run.parent.name}): {exc}") from exc
        print(run.parent.name, f"recovery IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s")
        print("Nine trials matched. Observer marked keyboard absent on all nine.")
    print("Confirm Steam routing, pad identity and physical disconnect separately.")
    return endpoint


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observations", type=Path, help="filled trials.csv beside the run directories")
    parser.add_argument("--before-recovery", action="store_true", help="check only the initial eight runs")
    args = parser.parse_args()
    try:
        review(args.observations, before_recovery=args.before_recovery)
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
