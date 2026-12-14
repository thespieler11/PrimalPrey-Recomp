"""Print a local JSON review of the pinned legacy bind lines and controller routes."""
import argparse
import csv
import json
from pathlib import Path
import re
import sys

import check_layout as layout


# Treat payloads as opaque bytes. Keep backslashes, empty strings, line endings
# and unparsed suffixes. No game command is ever evaluated or written back.
BIND = re.compile(rb'^[ \t]*bind(?:[ \t]|$)', re.IGNORECASE)
ROW = re.compile(rb'[ \t]*bind[ \t]+([^ \t"]+)(.*)', re.IGNORECASE)
FIELD = re.compile(rb'[ \t]+"((?:[^"\\]|\\.)*)"')


def bindings(data):
    for number, raw in enumerate(data.splitlines(keepends=True), 1):
        line = raw.rstrip(b"\r\n")
        if not BIND.match(line):
            continue
        row = ROW.fullmatch(line)
        layout.expect(row, f"line {number} missing bind name")
        payload = row[2]
        fields = []
        offset = 0
        while True:
            match = FIELD.match(payload, offset)
            if not match:
                break
            fields.append(match[1].decode("latin1"))
            offset = match.end()
        tail = payload[offset:]
        layout.expect(fields and b'"' not in tail, f"line {number} ambiguous quoted fields")
        yield {"line": number, "original_input": row[1].decode("ascii"),
               "quoted_fields": fields, "suffix": tail.decode("latin1"),
               "raw_line": raw.decode("latin1")}


def inventory(cfg):
    rows = list(bindings(layout.reviewed_config(cfg)))
    with (layout.STAGE / "bindings.csv").open(encoding="utf8", newline="") as stream:
        routes = layout.check_bindings(stream, [row["original_input"] for row in rows])

    by_output = {}
    by_fields = {}
    for row, route in zip(rows, routes):
        row.update(route)
        key = row["original_input"]
        by_output.setdefault(row["session_output"], []).append(key)
        by_fields.setdefault(tuple(row["quoted_fields"]), []).append(key)
    return {
        "config_sha256": layout.DIGEST,
        "bindings": rows,
        "identical_quoted_fields": [group for group in by_fields.values() if len(group) > 1],
        "shared_session_outputs": {k: v for k, v in by_output.items() if len(v) > 1},
        "nonempty_additional_fields": [r["original_input"] for r in rows if any(r["quoted_fields"][1:])],
        "session_ids_for_review": [r["session_output"] for r in rows if r["native_status"] == "session"],
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path, help="reviewed original config.cfg")
    try:
        print(json.dumps(inventory(parser.parse_args().config), indent=2, ensure_ascii=True))
    except (ValueError, OSError, csv.Error) as exc:
        sys.exit(str(exc))
