"""Plan one pre-recovery retry launch, retaining only validated original rows."""
import argparse
import csv
import re
import sys
import time
from pathlib import Path

from check_trials import ALL_TRIALS, BACKENDS, check_run, load_sheet
from monitor_csv import GestureError, ROUTED, read_pick_marker, read_rows, require, require_single_capture


def prepare(path, backend):
    source = BACKENDS[backend]
    rows = load_sheet(path)  # adverse observations stop before any recording is read
    require(tuple(row["trial"] for row in rows) == (*ALL_TRIALS, "recovery"),
            "expected eight trials in series order and pending recovery")
    require(rows[-1] == dict(trial="recovery", run="", keyboard="unobserved", routing="unobserved"),
            "only prepare retries before recovery")
    seen = set()
    endpoint = None
    timeout = False
    repeat = {}
    for row in rows[:-1]:
        name, run = row["trial"], row["run"]
        require(None not in row and run and re.fullmatch(r"pad-[0-9]+", run) and run not in seen,
                f"{name} invalid or repeated run")
        seen.add(run)
        folder = path.parent / run
        if not folder.exists():
            require(timeout and row["keyboard"] == row["routing"] == "unobserved",
                    f"{name} missing run without an earlier pick timeout")
            repeat[name] = "not started after timeout"
            continue
        require(row["keyboard"] == "absent" and row["routing"] == "controller",
                f"{name} needs both direct observations, even on a timeout")
        require(not (folder / "stop.txt").exists(), f"{name} audit stopped, inspect {run}/stop.txt")
        partial = folder / "input.partial"
        marker = folder / "pick.timeout"
        capture = folder / "input.csv"
        require_single_capture(capture)
        read_pick_marker(folder, source, (name,), timeout=marker.exists())
        if partial.exists() or marker.exists():
            require(not timeout and not capture.exists() and marker.is_file() and partial.is_file()
                    and marker.read_bytes() == f"{source},{name}\n".encode("ascii")
                    and partial.read_bytes() == (",".join(ROUTED) + "\n").encode("ascii"),
                    f"{name} incomplete or inconsistent run, inspect before continuing")
            timeout = True
            repeat[name] = "south pick timed out"
            continue
        try:
            samples = read_rows(capture)
            require(samples and samples[0].get("selection") == "pick", "need a picked recording")
            current = samples[0]["source"], samples[0]["phase"]
            require(current[0] == source and endpoint in (None, current),
                    f"expected {source} on one selection, got {current}")
            endpoint = current
            # GestureError is raised only after checking every snapshot,
            # including the session output and the full timing envelope.
            check_run(name, samples)
        except GestureError as error:
            repeat[name] = str(error)
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as error:
            raise ValueError(f"{name} ({run}): {error}") from error

    require(repeat, "no eligible retries, use the normal pre-recovery check")
    stamp = time.time_ns() // 1_000_000
    target = path.with_name(f"retry-{backend}-{stamp}.csv")
    for index, row in enumerate(rows[:-1], 1):
        if row["trial"] in repeat:
            run = f"pad-{stamp}{index}"
            require(run not in seen and not (path.parent / run).exists(), "retry ID already exists")
            row.update(run=run, keyboard="unobserved", routing="unobserved")
    with target.open("x", encoding="ascii", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=["trial", "run", "keyboard", "routing"])
        writer.writeheader()
        writer.writerows(rows)
    print("Pending retries only. No passing review.")
    for name, reason in repeat.items():
        print(name, "-", reason)
    print("Confirm the gesture mistake or missed pick, same pad and unchanged controller layout first.")
    print(f'--{backend} --retry "{target.absolute()}"')
    print("Enter fresh observations for these rows in the new sheet. Use it for all subsequent checks.")
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sheet", type=Path)
    parser.add_argument("--expect", required=True, choices=BACKENDS)
    args = parser.parse_args()
    try:
        prepare(args.sheet, args.expect)
    except (OSError, ValueError, csv.Error) as error:
        sys.exit(str(error))
