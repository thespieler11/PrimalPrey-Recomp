"""Read monitor CSV without any controller access. A visible overlay needs a human check."""
import csv
import math
from pathlib import Path
import sys


def summarize(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    if not rows or len({row["source"] for row in rows}) != 1:
        raise ValueError("Expected one nonempty monitor capture")
    if any(int(row["step"]) != i for i, row in enumerate(rows)):
        raise ValueError("Missing or out-of-order sample")
    live = [row for row in rows if int(row["connected"])]
    print(f"{path.name}  {rows[0]['source']}  {len(live)}/{len(rows)} connected")
    if not live:
        return False
    print("  Reported devices", sorted({int(r["devices"]) for r in live}))
    for prefix in ("l", "r"):
        values = {(float(r[prefix+"x"]), float(r[prefix+"y"])) for r in live}
        print(f"  {prefix.upper()} stick   {len(values)} distinct pairs   "
              f"max radius {max(math.hypot(*p) for p in values):.4f}")
    print("  Peak LT / RT", *(max(float(r[k]) for r in live) for k in ("lt", "rt")))
    print("  Movement or look samples", sum(any(float(r[k]) for k in
          ("move_x", "move_y", "yaw_deg", "pitch_deg")) for r in live))
    print("  Action edges", sum(bin(int(r["pressed_hex"], 16)).count("1") for r in rows),
          "  Pause requests", sum(int(r["pause_request"]) for r in rows))
    orders = set()
    prior = None
    for r in rows:
        pair = (r["select"], r["start"])
        if not int(r["connected"]):
            prior = None
            continue
        if pair == ("1", "1") and pair != prior:
            orders.add({("1", "0"): "Select first", ("0", "1"): "Start first",
                        ("0", "0"): "same sample"}.get(prior, "unknown initial state"))
        prior = pair
    print("  Select + Start", sorted(orders) or "absent")
    return True


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("summarize_capture.py <capture.csv> ...")
    results = [summarize(Path(arg)) for arg in sys.argv[1:]]
    print("Keyboard overlay visibility cannot be determined from input samples.")
    sys.exit(0 if all(results) else 2)
