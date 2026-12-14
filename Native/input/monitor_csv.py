"""Common checks for isolated live monitor trials."""
import csv
import math
import re
import struct


class GestureError(ValueError):
    """Sample and output checks passed, but the requested gesture was incomplete."""


def require(condition, why):
    if not condition:
        raise ValueError(why)


RAW = ("source step phase devices connected armed lx ly rx ry lt rt buttons_hex select start "
       "move_x move_y yaw_deg pitch_deg pressed_hex pause_request").split()
SESSION = ("device_id session_pressed_hex session_held_hex session_pause_request session_paused "
           "session_menu session_wheel").split()


TIMED = RAW + SESSION + ["elapsed_us"]
MOTION = ["move_x", "move_y", "yaw_deg", "pitch_deg"]
ROUTED = TIMED + ["selection"] + ["session_" + key for key in MOTION]


def read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        require(reader.fieldnames in (RAW, RAW + SESSION, TIMED, ROUTED), "unexpected monitor CSV header")
        return list(reader)


def require_single_capture(path):
    """Recording creates a fresh folder for each input, button or recovery run."""
    for stem in ("input", "buttons", "recovery"):
        if stem != path.stem:
            for suffix in (".csv", ".partial"):
                name = stem + suffix
                require(not (path.parent / name).exists(), f"conflicting capture {name}")


def require_completed_capture(path):
    folder = path.parent
    require(not (folder / "stop.txt").exists(), "audit stopped, inspect stop.txt")
    require(not (folder / "pick.timeout").exists(), "south pick timed out, inspect pick.timeout")
    require(not (folder / "pick.pending").exists(), "unfinished pick.pending")
    if path.stem != "input":
        require(not (folder / "pick.ready").exists(), f"unexpected pick.ready during {path.stem}")
    partial = path.with_suffix(".partial")
    require(not partial.exists(), f"unfinished {partial.name}, keep for diagnosis")
    require_single_capture(path)
    require(path.suffix == ".csv" and path.is_file(), f"missing {path.stem}.csv")


def read_pick_marker(folder, source, trials, *, timeout=False):
    """Check the cue from Recording::pickReady. Standalone picks have no cue."""
    require(not (folder / "pick.pending").exists(), f"{folder.name} has unfinished pick.pending")
    try:
        with (folder / "pick.ready").open("rb") as marker:
            data = marker.read(128)
    except FileNotFoundError:
        return None
    require(trials, f"{folder.name} unexpected pick.ready during recovery")
    match = re.fullmatch(rb"([A-Za-z_]{1,24}),([a-z-]{1,24}),(0|[1-9][0-9]{0,4})\n", data)
    require(match, f"{folder.name} malformed pick.ready")
    trial = match[2].decode("ascii")
    require(match[1].decode("ascii") == source and trial in trials,
            f"{folder.name} pick.ready backend or trial mismatch")
    # A final sub-millisecond wait rounds down to zero on a missed pick.
    remaining = int(match[3])
    require((0 if timeout else 1) <= remaining <= 10000, f"{folder.name} invalid pick clock")
    return trial, remaining


def f32(value):
    return struct.unpack("f", struct.pack("f", value))[0]


def within_deadzone(x, y, limit):
    # The native mapper compares a float radius with a float limit.
    # A double-precision recomputation can disagree by a fraction of an ulp.
    return (-1 <= x <= 1 and -1 <= y <= 1 and
            f32(math.hypot(f32(x), f32(y))) <= f32(limit))


def centered(row):
    return (all(float(row[key]) == 0 for key in ("move_x", "move_y", "yaw_deg", "pitch_deg"))
            and within_deadzone(float(row["lx"]), float(row["ly"]), .20)
            and within_deadzone(float(row["rx"]), float(row["ry"]), .16))


def check_endpoint(rows, require_session, *, virtual=False, button_sweep=False):
    require(bool(rows), "empty capture")
    endpoint = rows[0]["source"], rows[0]["phase"]
    sources = ({"SDL_virtual": "sdl_", "XInput_synthetic": "slot_"} if virtual else
               {"XInput_live": "slot_", "SDL_live": "sdl_"})
    prefix = sources.get(endpoint[0])
    require(prefix and re.fullmatch(prefix + "[0-3]", endpoint[1]),
            "expected virtual fixture" if virtual else "expected pinned live monitor")
    recorded = "device_id" in rows[0]
    require(recorded or not require_session, "review needs a shortcut recording with session data")
    timed = "elapsed_us" in rows[0]
    routed = "selection" in rows[0]
    columns = ROUTED if routed else TIMED if timed else RAW + SESSION if recorded else RAW
    elapsed = 0
    if recorded:
        device = int(rows[0]["device_id"])
        require(device == int(endpoint[1][-1]) if prefix == "slot_" else 0 < device <= 0xffffffff,
                "wrong device ID")
    for step, row in enumerate(rows):
        require(list(row) == columns, f"step {step} unexpected recording fields")
        require(int(row["step"]) == step and (row["source"], row["phase"]) == endpoint
                and row["connected"] == "1" and int(row["devices"]) > 0,
                f"step {step} missing, disconnected or changed source")
        if routed:
            selection = row["selection"]
            require(selection in ("fixed", "pick") and selection == rows[0]["selection"],
                    f"step {step} unexpected selection method")
            if selection == "pick":
                count = int(row["devices"])
                require(count == int(rows[0]["devices"]) and 1 <= count <= 4 and
                        (prefix != "sdl_" or int(endpoint[1][-1]) < count),
                        f"step {step} inconsistent picked device roster")
            # All eight isolated trials use the default profile. The pair
            # and trigger checks independently require zero raw motion.
            for key in MOTION:
                actual = float(row["session_" + key])
                require(math.isfinite(actual) and actual == float(row[key]),
                        f"step {step} session {key} disagrees with mapper")
        if timed:
            value = int(row["elapsed_us"])
            require(value == 0 if step == 0 else 0 < value - elapsed <= 100_000,
                    f"step {step} invalid clock or sampling gap over 100 ms")
            elapsed = value
        if recorded:
            require(int(row["device_id"]) == device, f"step {step} device changed")
    if timed:
        if button_sweep:
            require(19_900_000 <= elapsed <= 20_100_000, "expected a complete 20-second sweep")
        else:
            require(4_900_000 <= elapsed <= 5_100_000, "expected a complete five-second trial")
    return endpoint
