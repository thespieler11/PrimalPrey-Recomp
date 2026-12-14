"""Review both timing_tests output folders offline without creating observer sheets."""
import argparse
import csv
from dataclasses import dataclass, field
from pathlib import Path
import sys

from check_recovery import check_sequence, read_capture
from check_trials import ALL_TRIALS, check_run
from monitor_csv import MOTION, read_rows, require


@dataclass
class Replay:
    results: dict = field(default_factory=dict)
    samples: dict = field(default_factory=dict)
    ready_ms: dict = field(default_factory=dict)


# The native timing fixture feeds the same signed stick counts to both
# adapters. SDL negates Y before normalization, swapping the two divisors.
# Trigger travel passes through a 16-bit virtual axis and six decimal CSV.
# Movement and camera outputs are rounded to four decimals, after deadzone
# rescaling and up to 9 degrees of camera rotation per step.
TOLERANCE = {"lx": 0, "rx": 0, "ly": 1e-7, "ry": 1e-7, "lt": .000032, "rt": .000032}
for name in MOTION:
    TOLERANCE[name] = TOLERANCE["session_" + name] = .0002 if name.startswith("move") else .0005


def same_field(key, left, right):
    if key == "device_id":
        return bool(left) == bool(right)  # IDs belong to different namespaces
    if key not in TOLERANCE or left == "" or right == "":
        return left == right
    expected = float(left)
    if key in ("ly", "ry"):
        expected *= 32767 / 32768 if expected > 0 else 32768 / 32767
    return abs(expected - float(right)) <= TOLERANCE[key]


def compare(left, right):
    """Compare synchronized native fixtures only. Human trials have independent clocks."""
    count = 0
    for trial in (*ALL_TRIALS, "recovery"):
        if trial != "recovery":
            require(left.ready_ms[trial] == right.ready_ms[trial], f"{trial} pick clocks differ")
        a, b = left.samples[trial], right.samples[trial]
        require(len(a) == len(b), f"{trial} sample counts differ")
        for step, (slot, pad) in enumerate(zip(a, b)):
            for key in slot:
                if key in ("source", "phase"):
                    continue  # checked against the backend's own fixture below
                if not same_field(key, slot[key], pad[key]):
                    raise ValueError(f"{trial} sample {step} differs across backends in {key}")
        count += len(a)
    return count


def replay(folder, source):
    # The timing fixture also emits deliberately incomplete negative cases.
    # Never promote a partial or guess which completed run a sheet would use.
    captures = list(folder.glob("pad-*/*.csv"))
    require(len(captures) == len(ALL_TRIALS) + 1, f"{source} needs nine completed captures")
    report = Replay()
    results = report.results
    phase = "slot_3" if source == "XInput_synthetic" else "sdl_1"
    device = None
    for capture in captures:
        run = capture.parent
        for marker in ("pick.pending", "pick.timeout", "stop.txt", "input.partial", "recovery.partial"):
            require(not (run / marker).exists(), f"{source} {run.name} has {marker}")
        if capture.name == "recovery.csv":
            require("recovery" not in results, f"{source} repeated recovery")
            samples = read_capture(capture)
            picks, overlap = check_sequence(samples, source)
            require(picks[0] != picks[1], f"{source} expected a new recovery endpoint")
            if source == "XInput_synthetic":
                require(tuple(picks) == (3, 0), "XInput recovery expected slots 3 then 0")
            report.samples["recovery"] = samples
            results["recovery"] = f"IDs {picks[0]} then {picks[1]}, pair {overlap / 1e6:.3f} s"
            continue
        require(capture.name == "input.csv", f"{source} unexpected capture")
        fields = (run / "pick.ready").read_text(encoding="ascii").strip().split(",")
        require(len(fields) == 3 and fields[0] == source and fields[1] in ALL_TRIALS,
                f"{source} {run.name} invalid pick marker")
        trial = fields[1]
        require(trial not in results, f"{source} repeated {trial}")
        require(fields[2].isdigit() and 0 < int(fields[2]) <= 10000,
                f"{source} {trial} invalid pick clock")
        samples = read_rows(capture)
        current, result = check_run(trial, samples, virtual=True)
        # The eight picks share one process and the same two endpoints.
        # Recovery runs separately, so SDL instance IDs there are unrelated.
        require(current == (source, phase) and samples[0]["devices"] == "2",
                f"{source} {trial} unexpected fixture roster")
        require(device in (None, samples[0]["device_id"]), f"{source} {trial} changed fixture device")
        device = samples[0]["device_id"]
        report.samples[trial] = samples
        report.ready_ms[trial] = int(fields[2])
        results[trial] = result
    require(set(results) == {*ALL_TRIALS, "recovery"}, f"{source} incomplete set")
    return report


def main(xinput, sdl):
    require(xinput.resolve() != sdl.resolve(), "need separate fixture folders")
    left = replay(xinput, "XInput_synthetic")
    right = replay(sdl, "SDL_virtual")
    count = compare(left, right)
    print("# Offline controller diagnostic")
    print("\n## Verified\n")
    print("All 18 synthetic trials matched the native recording checks.")
    print(f"All {count:,} paired samples matched across backends within fixture tolerances.\n")
    print("| Trial | Synthetic XInput | Virtual SDL |")
    print("| --- | --- | --- |")
    for trial in (*ALL_TRIALS, "recovery"):
        print(f"| {trial} | {left.results[trial]} | {right.results[trial]} |")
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
