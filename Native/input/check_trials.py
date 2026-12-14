"""Review one controller's eight Windows trials, host recovery and keyboard and routing observations."""
import argparse
import csv
from pathlib import Path
import sys

from check_pairs import TRIALS, check_trial, observations_from, review_paths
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


def load_sheet(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return observations_from(stream, routing=True)


def check_set(runs, expected_source=None):
    endpoint = None
    results = {}
    for trial in ALL_TRIALS:
        run = runs[trial]
        try:
            current, result = check_run(trial, read_rows(run))
            if expected_source:
                require(current[0] == expected_source, f"expected {expected_source}, got {current[0]}")
            require(endpoint in (None, current), "different backend or selection across trials")
            endpoint = current
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            raise ValueError(f"{trial} ({run.parent.name}): {exc}") from exc
        results[trial] = result
    if "recovery" in runs:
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
        results["recovery"] = f"IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s"
    return endpoint, results


def review(path, *, before_recovery=False, sdl=None):
    require(not (before_recovery and sdl), "both backends need full observation sheets")
    # Check both observation sheets before opening any recording or printing
    # results. A reported keyboard popup stops the whole handoff.
    first_sheet = load_sheet(path)
    second_sheet = load_sheet(sdl) if sdl else None
    full = (*ALL_TRIALS, "recovery")
    runs = review_paths(path.parent, first_sheet, ALL_TRIALS if before_recovery else full,
                        before_recovery=before_recovery, routing=True)
    if sdl:
        other = review_paths(sdl.parent, second_sheet, full, routing=True)
        require(path.parent.resolve() != sdl.parent.resolve(), "use separate backend folders")
        reports = []
        for source, files in (("XInput_live", runs), ("SDL_live", other)):
            try:
                reports.append(check_set(files, source))
            except ValueError as exc:
                raise ValueError(f"{source} sheet: {exc}") from exc
        (endpoint, first), (second, last) = reports
        print(f"Trial | XInput {endpoint[1]} | SDL {second[1]}")
        for trial in first:
            print(trial, runs[trial].parent.name + " " + first[trial],
                  other[trial].parent.name + " " + last[trial], sep=" | ")
        print("Both backends matched all nine trials. Observer marked keyboard absent on all 18.")
    else:
        endpoint, results = check_set(runs)
        for trial, result in results.items():
            print(runs[trial].parent.name, trial, result)
        print("All eight picked trials and session motion matched on", *endpoint)
        if before_recovery:
            print("Partial review only. Recovery and its keyboard observation are still due.")
        else:
            print("Nine trials matched. Observer marked keyboard absent on all nine.")
    print("Observer reported controller mode without duplicate responses on all reviewed runs.")
    print("Confirm the active Steam layout, pad identity and physical disconnect separately.")
    return endpoint


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observations", type=Path, help="filled trials.csv beside the run directories")
    options = parser.add_mutually_exclusive_group()
    options.add_argument("--sdl", type=Path, help="second full sheet for SDL, with XInput first")
    options.add_argument("--before-recovery", action="store_true", help="check only the initial eight runs")
    args = parser.parse_args()
    try:
        review(args.observations, before_recovery=args.before_recovery, sdl=args.sdl)
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
