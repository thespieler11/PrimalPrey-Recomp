"""Match synthetic host dispatch to the reviewed original without emitting command text."""
import argparse
import csv
from pathlib import Path
import sys

from binding_inventory import inventory
from check_layout import expect


def read_trace(path, sources):
    traces = {name: {} for name in sources}
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        expect(reader.fieldnames == ["source", "controller_intent", "session_output"],
               "Unexpected trace header")
        for row in reader:
            source, intent = row["source"], row["controller_intent"]
            expect(None not in row and source in traces and intent and row["session_output"],
                   "Expected complete synthetic route")
            expect(intent not in traces[source], "Repeated host route")
            traces[source][intent] = row["session_output"]
    return traces


def review(cfg, default, sdl):
    original = inventory(cfg)
    rows = [row for row in original["bindings"] if row["native_status"] == "session"]
    expected = {row["controller_intent"]: row["session_output"] for row in rows}
    expect(len(rows) == len(expected) == len(set(expected.values())) == 21,
           "Expected 21 distinct host routes")
    fields = {tuple(row["quoted_fields"]) for row in rows}
    expect(len(fields) == 21 and all(len(pair) == 2 and pair[0] and not pair[1] for pair in fields),
           "Expected distinct single-command entries with empty second fields")
    for group in original["identical_quoted_fields"]:
        expect(not any(row["original_input"] in group for row in rows),
               "Additional route aliases another binding")
    traces = read_trace(default, ["XInput_synthetic"])
    both = read_trace(sdl, ["XInput_synthetic", "SDL_virtual"])
    for name, actual in (("Default XInput", traces["XInput_synthetic"]), *both.items()):
        expect(actual == expected, f"{name} trace differs from the reviewed binding inventory")

    print("# Host route diagnostic")
    print("\n## Verified\n")
    print("Each of the 21 original rows below has a distinct command field and an empty second field.")
    print("All host outputs matched the staged ledger in three traces.\n")
    print("| Config line | Original input | Controller gesture | Observed action |")
    print("| ---: | --- | --- | --- |")
    for row in rows:
        gesture = row["controller_intent"]
        print(f"| {row['line']} | {row['original_input']} | {gesture} | {both['SDL_virtual'][gesture]} |")
    print("\n## Not verified\n")
    print("Original gameplay effects, hardware input, Steam routing and keyboard visibility remain open.")
    print("\n## Assumptions\n")
    print("The default build uses synthetic XInput. The SDL build adds a virtual SDL gamepad.")
    print("The original input names identify rows only. No original commands were executed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("default_trace", type=Path)
    parser.add_argument("sdl_trace", type=Path)
    args = parser.parse_args()
    try:
        review(args.config, args.default_trace, args.sdl_trace)
    except (ValueError, OSError, csv.Error) as exc:
        sys.exit(str(exc))
