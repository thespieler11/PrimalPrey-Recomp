"""Review the eight trials, then watch a new recovery up to the disconnect step."""
import argparse
import csv
import io
from pathlib import Path
import re
import sys
import time

from check_recovery import before_disconnect, parse_rows
from check_trials import BACKENDS, load_sheet, review
from monitor_csv import require


def runs(folder):
    return {path for path in folder.glob("pad-*") if re.fullmatch(r"pad-[0-9]+", path.name)}


def growing_samples(sheet, original, prior):
    """Yield only new, newline-terminated snapshots. Never keep a file open."""
    start = time.monotonic()
    run = None
    previous = b""
    last_change = start
    while True:
        time.sleep(.15)
        now = time.monotonic()
        # A later correction to the observations must also stop the watch.
        if sheet.read_bytes() != original:
            load_sheet(sheet)
            raise ValueError("observation sheet changed")
        new = runs(sheet.parent) - prior
        if run is None:
            require(now - start < 120, "no new recovery within two minutes")
            if not new:
                continue
            require(len(new) == 1, "expected a single new run")
            run, = new
            require(run.is_dir() and not run.is_symlink(), "expected a new local run folder")
            last_change = now
            print(run.name, "Checking the recovery backend. Keep the pad at rest.", flush=True)
        require(new == {run}, "new run disappeared or another run started")
        require(not (run / "stop.txt").exists(), f"{run.name} stopped, inspect stop.txt")
        require(not (run / "recovery.csv").exists(), "recovery already finished")
        require(now - last_change < 2, "no fresh recovery samples for two seconds")
        partial = run / "recovery.partial"
        if not partial.is_file():
            continue
        # Close immediately. Never tail an open file across a rename.
        data = partial.read_bytes()
        require(data.startswith(previous), "recovery changed or was truncated")
        complete = data[:data.rfind(b"\n") + 1]
        if len(complete) <= len(previous):
            continue
        previous = complete
        last_change = now
        rows = parse_rows(io.StringIO(complete.decode("ascii")))
        if rows:
            yield run, rows, complete == data


def watch(sheet, backend):
    original = sheet.read_bytes()
    source, phase = review(sheet, before_recovery=True, expect=backend)
    prior = runs(sheet.parent)
    print("Stop on any popup, mode change or duplicate response. Keep watching Steam.", flush=True)
    print(f'Waiting for a new --{backend} --recover "{sheet.parent.absolute()}" run.', flush=True)
    ready = False
    announced = False
    for run, rows, whole in growing_samples(sheet, original, prior):
        stage = before_disconnect(rows, source, phase)
        require(int(rows[-1]["elapsed_us"]) < 50_000_000, "under ten seconds left for reconnection")
        if not announced and stage == "first pick":
            print("Pick and Resume with two separate South taps.", flush=True)
            announced = True
        # Require two growing snapshots at neutral after the second Resume.
        if stage != "selection loss":
            continue
        if ready and whole:
            require((run / "recovery.partial").is_file() and not (run / "stop.txt").exists()
                    and not (run / "recovery.csv").exists(), "recording ended")
            print(run.name, "Pair and both Resumes observed. If Steam stayed in controller "
                  "mode with no popup or duplicate, disconnect now.", flush=True)
            print("Watch ended. Reconnect after two seconds, pick, Resume, then tap Select. "
                  "Record both observations and run the full review.")
            return
        ready = True


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--expect", required=True, choices=BACKENDS)
    parser.add_argument("sheet", type=Path)
    args = parser.parse_args()
    try:
        watch(args.sheet, args.expect)
    except (OSError, ValueError, csv.Error, TypeError, KeyError) as error:
        sys.exit(f"Stop. Leave the controller connected. {error}")
