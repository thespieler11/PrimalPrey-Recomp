"""Review both timing_tests output folders offline without creating observer sheets."""
import argparse
import csv
from pathlib import Path
import sys

from check_recovery import check_sequence, read_capture
from check_trials import ALL_TRIALS, check_run
from monitor_csv import read_rows, require


def replay(folder, source):
    # The timing fixture also emits deliberately incomplete negative cases.
    # Never promote a partial or guess which completed run a sheet would use.
    captures = list(folder.glob("pad-*/*.csv"))
    require(len(captures) == len(ALL_TRIALS) + 1, f"{source} needs nine completed captures")
    endpoint = None
    results = {}
    for capture in captures:
        run = capture.parent
        for marker in ("pick.timeout", "stop.txt", "input.partial", "recovery.partial"):
            require(not (run / marker).exists(), f"{source} {run.name} has {marker}")
        if capture.name == "recovery.csv":
            require("recovery" not in results, f"{source} repeated recovery")
            samples = read_capture(capture)
            picks, overlap = check_sequence(samples, source)
            results["recovery"] = f"IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s"
            continue
        require(capture.name == "input.csv", f"{source} unexpected capture")
        fields = (run / "pick.ready").read_text(encoding="ascii").strip().split(",")
        require(len(fields) == 3 and fields[0] == source and fields[1] in ALL_TRIALS,
                f"{source} {run.name} invalid pick marker")
        trial = fields[1]
        require(trial not in results, f"{source} repeated {trial}")
        current, result = check_run(trial, read_rows(capture), virtual=True)
        require(current[0] == source and endpoint in (None, current),
                f"{source} {trial} unexpected device")
        endpoint = current
        results[trial] = result
    require(set(results) == {*ALL_TRIALS, "recovery"}, f"{source} incomplete set")
    if source == "XInput_synthetic":
        require(endpoint[1] == f"slot_{picks[0]}", "XInput recovery changed initial slot")
    return results


def main(xinput, sdl):
    require(xinput.resolve() != sdl.resolve(), "need separate fixture folders")
    left = replay(xinput, "XInput_synthetic")
    right = replay(sdl, "SDL_virtual")
    print("# Offline controller diagnostic")
    print("\n## Verified\n")
    print("All 18 synthetic trials matched the native recording checks.\n")
    print("| Trial | Synthetic XInput | Virtual SDL |")
    print("| --- | --- | --- |")
    for trial in (*ALL_TRIALS, "recovery"):
        print(f"| {trial} | {left[trial]} | {right[trial]} |")
    print("\n## Not verified\n")
    print("Physical gestures, live Steam routing and keyboard visibility require separate observations.")
    print("\n## Assumptions\n")
    print("Inputs are the two output folders from one native timing fixture run. No live sheet is used.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xinput", type=Path)
    parser.add_argument("sdl", type=Path)
    args = parser.parse_args()
    try:
        main(args.xinput, args.sdl)
    except (OSError, ValueError, TypeError, KeyError, csv.Error) as error:
        sys.exit(f"Offline replay failed. {error}")
