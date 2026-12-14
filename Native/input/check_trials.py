"""Review one controller's eight Windows trials, host recovery and keyboard and routing observations."""
import argparse
import csv
from pathlib import Path
import sys

from check_pairs import TRIALS, check_trial, observations_from, review_paths
from check_recovery import check_live
from check_sticks import check_stick
from check_triggers import check_sweep
from monitor_csv import read_pick_marker, read_rows, require

BACKENDS = {"xinput": "XInput_live", "sdl": "SDL_live"}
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
    # Only called after all required human observations have passed. Collect
    # independent recording errors so a second bad gesture is visible now.
    endpoint = None
    results = {}
    errors = []
    for trial in (*ALL_TRIALS, "recovery"):
        if trial == "recovery" and trial not in runs:
            continue
        run = runs[trial]
        try:
            require(not (run.parent / "pick.timeout").exists(), "south pick timed out, inspect pick.timeout")
            if trial == "recovery":
                source, picks, overlap = check_live(run)
                read_pick_marker(run.parent, source, ())
                if expected_source:
                    require(source == expected_source, f"expected {expected_source}, got {source}")
                if endpoint:
                    require(source == endpoint[0], "different backend during recovery")
                    # SDL instance IDs are local to one process. Only XInput
                    # has a comparable slot before loss.
                    if source == "XInput_live":
                        require(endpoint[1] == f"slot_{picks[0]}", "initial slot changed before recovery")
                results[trial] = f"IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s"
            else:
                require(not (run.parent / "stop.txt").exists(), "audit stopped, inspect stop.txt and partial")
                partial = run.with_suffix(".partial")
                require(not partial.exists(), f"unfinished {partial.name}, keep for diagnosis")
                require(run.is_file(), f"missing {run.name}")
                current, result = check_run(trial, read_rows(run))
                if read_pick_marker(run.parent, current[0], (trial,)) is None:
                    result += " (no series marker)"
                if expected_source:
                    require(current[0] == expected_source, f"expected {expected_source}, got {current[0]}")
                if endpoint and endpoint != current:
                    raise ValueError(f"different backend or selection {current} from {reference} {endpoint}")
                if not endpoint:
                    endpoint, reference = current, trial
                results[trial] = result
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
            errors.append(f"{trial} ({run.parent.name}): {exc}")
    if errors:
        raise ValueError("\n".join(errors))
    return endpoint, results


def review(path, *, before_recovery=False, sdl=None, expect=None):
    require(not (before_recovery and sdl), "both backends need full observation sheets")
    require(not (expect and sdl), "use --expect only with one sheet")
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
        reports, errors = [], []
        for source, files in (("XInput_live", runs), ("SDL_live", other)):
            try:
                reports.append(check_set(files, source))
            except ValueError as exc:
                errors.append(f"{source} sheet:\n{exc}")
        if errors:
            raise ValueError("\n".join(errors))
        (endpoint, first), (second, last) = reports
        print(f"Trial | XInput {endpoint[1]} | SDL {second[1]}")
        for trial in first:
            print(trial, runs[trial].parent.name + " " + first[trial],
                  other[trial].parent.name + " " + last[trial], sep=" | ")
        print("Both backends matched all nine trials. Observer marked keyboard absent on all 18.")
    else:
        endpoint, results = check_set(runs, BACKENDS.get(expect))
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
    parser.add_argument("--expect", choices=BACKENDS, help="require this backend for a single sheet")
    args = parser.parse_args()
    try:
        review(args.observations, before_recovery=args.before_recovery, sdl=args.sdl, expect=args.expect)
    except (OSError, ValueError, csv.Error) as exc:
        sys.exit(str(exc))
