"""Offline check of the staged controller-only Steam template and source coverage."""
import csv
import hashlib
from pathlib import Path
import re
import sys

STAGE = Path(__file__).resolve().parents[2] / "staged" / "controls" / "steam"
DIGEST = "F64C3F15BCB2503ED21259EEFBFBC86206E1CF63DF994194E20BFA29205CCAC9"


def expect(ok, why):
    if not ok:
        raise ValueError(why)


def mappings(text):
    """Read the quoted KeyValues subset in the staged and stock Xbox templates."""
    tokens = re.findall(r'"(?:[^"\\]|\\.)*"|[{}]|\S+', text.lstrip("\ufeff"))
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
                stack[-1].setdefault(key, []).append(group)
            else:
                expect(key not in stack[-1], "Repeated VDF group key")
                stack[-1][key] = group
            stack.append(group)
            key = None
        else:
            expect(token.startswith('"') and token.endswith('"'), "Expected quoted string")
            if key is None:
                key = token[1:-1]
            else:
                expect(key not in stack[-1], "Repeated VDF property")
                stack[-1][key] = token[1:-1]
                key = None
    expect(key is None and len(stack) == 1 and list(stack[0]) == ["controller_mappings"],
           "Invalid controller_mappings root")
    return stack[0]["controller_mappings"]


def validate(layout, stock):
    expected = {
        "button_diamond": {"button_a", "button_b", "button_x", "button_y"},
        "switch": {"button_menu", "button_escape", "left_bumper", "right_bumper"},
        "dpad": {"dpad_north", "dpad_south", "dpad_east", "dpad_west"},
        "left_trigger": {"click"}, "right_trigger": {"click"},
        "joystick": {"click"}, "right_joystick": {"click"}
    }
    expect(set(layout) == {"version", "title", "description", "controller_type", "game",
                           "preset", "group"}, "Unexpected layout fields")
    expect(layout["controller_type"] == stock["controller_type"] == "controller_xboxone"
           and layout["version"] == stock["version"] == "3", "Wrong template type")
    preset = layout["preset"]
    expect(set(preset) == {"name", "id", "group_source_bindings"}, "Unexpected preset")
    sources = preset["group_source_bindings"]
    refs = {g["id"]: g for g in stock["group"]}
    seen = set()
    for group in layout["group"]:
        gid = group["id"]
        expect(gid not in seen, "Repeated group id")
        seen.add(gid)
        ref = refs[gid]
        source = sources[gid].removesuffix(" active")
        expect(sources[gid] == source + " active" ==
               stock["preset"]["group_source_bindings"][gid], "Source mismatch")
        expect(set(group["inputs"]) == expected.pop(source), "Control mismatch")
        expect(set(group) <= {"inputs", "settings", "mode", "id"} and group["mode"] == ref["mode"]
               and group.get("settings") == ref.get("settings"), "Mode or axis mismatch")
        for name, control in group["inputs"].items():
            output = ref["inputs"][name]["activators"]["Full_Press"]["bindings"]["binding"]
            expect(output.startswith("xinput_button ") and control == {
                "activators": {"Full_Press": {"bindings": {"binding": output}}}
            }, f"Unexpected output, chord or extra activator on {name}")
            if name in ("button_menu", "button_escape"):
                expect(output == "xinput_button " + ("select" if name == "button_menu" else "start"),
                       "Select / Start changed")
    expect(not expected and seen == set(sources), "Missing or extra input source")


def main(cfg, template):
    data = cfg.read_bytes()
    expect(hashlib.sha256(data).hexdigest().upper() == DIGEST, "Unreviewed config.cfg")
    keys = re.findall(rb"^bind\s+(\S+)", data, flags=re.MULTILINE)
    with (STAGE / "bindings.csv").open(encoding="utf8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    expect(len(keys) == 37 and [k.decode("ascii") for k in keys] ==
           [r["original_input"] for r in rows], "Binding coverage or order mismatch")
    expect(all(r["controller_intent"] and r["native_status"] in ("mapper", "proposed")
               for r in rows), "Missing routing status")
    text = (STAGE / "PrimalPrey_Gamepad.vdf").read_text(encoding="utf8")
    stock = mappings(template.read_text(encoding="utf8"))
    validate(mappings(text), stock)
    for invalid in ("controller_action SHOW_KEYBOARD", "key_press TAB", "mouse_button LEFT"):
        try:
            validate(mappings(text.replace("xinput_button select", invalid)), stock)
        except ValueError:
            continue
        raise ValueError("Non-controller binding was accepted")
    print("37 source inputs matched. Seven gamepad groups matched. Three invalid layouts rejected.")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("check_layout.py <original config.cfg> <stock controller_xboxone_gamepad_joystick.vdf>")
    main(Path(sys.argv[1]), Path(sys.argv[2]))
