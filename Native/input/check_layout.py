"""Check the staged Gamepad layout offline, optionally also against EVE's originals."""
import csv
import hashlib
from pathlib import Path
import re
import sys

STAGE = Path(__file__).resolve().parents[2] / "staged" / "controls" / "steam"
DIGEST = "F64C3F15BCB2503ED21259EEFBFBC86206E1CF63DF994194E20BFA29205CCAC9"
STOCK_DIGEST = "A69A66F77FFE18813EFE4705F52F59EB450EEBE2A58564CECE731EB9DA06F88A"

# Reviewed per-game contract. Never derive allowed outputs from the file under test.
GROUPS = {
    "0": ("button_diamond", "four_buttons", {
        "button_a": "A", "button_b": "B", "button_x": "X", "button_y": "Y"}),
    "3": ("joystick", "joystick_move", {"click": "JOYSTICK_LEFT"}),
    "4": ("left_trigger", "trigger", {"click": "TRIGGER_LEFT"}),
    "5": ("right_trigger", "trigger", {"click": "TRIGGER_RIGHT"}),
    "7": ("switch", "switches", {
        "button_escape": "start", "button_menu": "select",
        "left_bumper": "shoulder_left", "right_bumper": "shoulder_right"}),
    "8": ("right_joystick", "joystick_move", {"click": "JOYSTICK_RIGHT"}),
    "9": ("dpad", "dpad", {
        "dpad_north": "DPAD_UP", "dpad_south": "DPAD_DOWN",
        "dpad_east": "DPAD_RIGHT", "dpad_west": "DPAD_LEFT"}),
}
KEYS = ("w s a d left right down up lshift return mouse1 mouse2 lctrl esc tab f1 "
        "r q f e 1 2 3 4 5 6 7 8 9 0 m c x i b t n").split()


INTENTS = [
    "Left stick up", "Left stick down", "Left stick left", "Left stick right",
    "Right stick left", "Right stick right", "Right stick down", "Right stick up",
    "Left stick click", "RT shared primary", "RT shared primary", "LT secondary",
    "B", "Start", "Select", "D-pad up", "X", "A in gameplay", "Right stick click", "Y",
    *(f"LB held + radial slot {n}" for n in range(1, 11)), "D-pad left",
    *(f"RB held + radial slot {n}" for n in range(1, 4)), "D-pad right",
    "RB held + radial slot 4", "RB held + radial slot 5",
]


OUTPUTS = [
    "move.up", "move.down", "move.left", "move.right",
    "look.left", "look.right", "look.down", "look.up",
    "Walk", "Primary", "Primary", "Secondary", "Crouch", "Pause", "Mission", "Help",
    "LegacyR", "LegacyQ", "LegacyF", "LegacyE", *(f"Slot{n}" for n in range(1, 11)),
    "LegacyM", "LegacyC", "LegacyX", "LegacyI", "LegacyB", "LegacyT", "LegacyN",
]


def expect(ok, why):
    if not ok:
        raise ValueError(why)


def mappings(text):
    """Read the quoted KeyValues subset in the staged and stock Xbox templates."""
    tokens = re.findall(r'"(?:[^"\\]|\\.)*"|[{}]|\S', text.lstrip("\ufeff"))
    stack = [{}]
    key = None
    for token in tokens:
        if token == "}":
            expect(key is None and len(stack) > 1, "Unbalanced VDF group")
            stack.pop()
        elif token == "{":
            expect(key is not None, "Missing VDF group key")
            group = {}
            if key == "group":
                groups = stack[-1].setdefault(key, [])
                expect(isinstance(groups, list), "Invalid group list")
                groups.append(group)
            else:
                expect(key not in stack[-1], "Repeated VDF group key")
                stack[-1][key] = group
            stack.append(group)
            key = None
        else:
            expect(len(token) >= 2 and token.startswith('"') and token.endswith('"'),
                   "Expected quoted string")
            if key is None:
                key = token[1:-1]
            else:
                expect(key not in stack[-1], "Repeated VDF property")
                stack[-1][key] = token[1:-1]
                key = None
    expect(key is None and len(stack) == 1 and list(stack[0]) == ["controller_mappings"]
           and isinstance(stack[0]["controller_mappings"], dict), "Invalid controller_mappings root")
    return stack[0]["controller_mappings"]


def validate(layout, stock=None):
    expect(set(layout) == {"version", "title", "description", "controller_type", "game",
                           "preset", "group"}, "Unexpected layout fields")
    expect(all(isinstance(layout[k], str) for k in ("game", "title", "description")),
           "Unexpected metadata block")
    expect(layout["controller_type"] == "controller_xboxone" and layout["version"] == "3",
           "Wrong template type")
    sources = {gid: source + " active" for gid, (source, _, _) in GROUPS.items()}
    expect(layout["preset"] == {"id": "0", "name": "Default", "group_source_bindings": sources},
           "Unexpected preset or sources")
    expect(isinstance(layout["group"], list), "Expected groups")
    seen = set()
    for group in layout["group"]:
        gid = group.get("id")
        expect(isinstance(gid, str) and gid in GROUPS and gid not in seen, "Invalid group id")
        seen.add(gid)
        source, mode, outputs = GROUPS[gid]
        expected = {"id": gid, "mode": mode, "inputs": {
            key: {"activators": {"Full_Press": {"bindings": {"binding": "xinput_button " + out}}}}
            for key, out in outputs.items()}}
        if mode == "trigger":
            expected["settings"] = {"output_trigger": "1" if source == "left_trigger" else "2"}
        expect(group == expected, f"Unexpected mode, axis, activator or output on {source}")
    expect(seen == set(GROUPS), "Missing group")
    if stock is None:
        return
    expect(stock["controller_type"] == layout["controller_type"]
           and stock["version"] == layout["version"], "Wrong stock template")
    refs = {g["id"]: g for g in stock["group"]}
    for group in layout["group"]:
        gid = group["id"]
        ref = refs[gid]
        expect(stock["preset"]["group_source_bindings"][gid] == sources[gid]
               and ref["mode"] == group["mode"] and ref.get("settings") == group.get("settings"),
               "Stock source or axis mismatch")
        for name, control in group["inputs"].items():
            def output(item):
                return item["activators"]["Full_Press"]["bindings"]["binding"]
            expect(output(control) == output(ref["inputs"][name]), f"Stock mismatch on {name}")


def check_bindings(stream, keys=KEYS):
    reader = csv.DictReader(stream, strict=True)
    expect(reader.fieldnames == ["original_input", "controller_intent", "native_status", "session_output"],
           "Unexpected ledger columns")
    rows = list(reader)
    expect([row["original_input"] for row in rows] == keys == KEYS, "Binding coverage or order mismatch")
    for i, row in enumerate(rows):
        expect(None not in row and row["controller_intent"] == INTENTS[i]
               and row["session_output"] == OUTPUTS[i]
               and row["native_status"] == ("mapper" if i < 16 else "session"),
               f"Incorrect intent or routing status for {keys[i]}")
    return rows


def reviewed_config(cfg):
    data = cfg.read_bytes()
    expect(hashlib.sha256(data).hexdigest().upper() == DIGEST, "Unreviewed config.cfg")
    return data


def main(cfg=None, template=None):
    keys, stock = KEYS, None
    if cfg is not None:
        data = reviewed_config(cfg)
        keys = [k.decode("ascii") for k in re.findall(rb"^bind\s+(\S+)", data, flags=re.MULTILINE)]
        raw = template.read_bytes()
        expect(hashlib.sha256(raw).hexdigest().upper() == STOCK_DIGEST, "Unreviewed stock layout")
        stock = mappings(raw.decode("utf8"))
    with (STAGE / "bindings.csv").open(encoding="utf8", newline="") as stream:
        check_bindings(stream, keys)
    validate(mappings((STAGE / "PrimalPrey_Gamepad.vdf").read_text(encoding="utf8")), stock)
    print("37 inputs and seven controller-only groups matched",
          "the offline contract." if stock is None else "the contract and original files.")


if __name__ == "__main__":
    if len(sys.argv) not in (1, 3):
        sys.exit("check_layout.py [<original config.cfg> <stock controller_xboxone_gamepad_joystick.vdf>]")
    try:
        main(*(Path(arg) for arg in sys.argv[1:]))
    except (ValueError, OSError, csv.Error) as error:
        sys.exit(str(error))
