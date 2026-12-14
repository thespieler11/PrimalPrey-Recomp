"""Locate suspect commands in a supplied Steam layout copy. No active routing inference."""
import argparse
import hashlib
from pathlib import Path
import re
import sys

from check_layout import GROUPS, VDF_TOKENS, check_candidate, expect

# Output only fixed labels. Never print private titles, paths, keys or command arguments.
SOURCES = {key for _, _, inputs in GROUPS.values() for key in inputs} | {"button_guide"}
ACTIVATORS = {"full_press", "double_press", "long_press", "chord", "chorded_press",
              "start_press", "release_press"}
COMMANDS = re.compile(r"SHOW_KEYBOARD|KEY_PRESS|MOUSE_BUTTON|JOYSTICK_MOUSE|XINPUT_BUTTON\s+GUIDE", re.I)


def label(stack, parent, allowed):
    for i in range(len(stack) - 1, 0, -1):
        if stack[i-1] == parent and stack[i] in allowed:
            return stack[i]
    return "unknown"


def properties(data):
    # Retain repeated "binding" properties. The strict per-game validator
    # intentionally rejects repeats, so never use this scan as validation.
    text = data.decode("utf-8-sig").replace("\r\n", "\n").replace("\r", "\n")
    expect("\0" not in text, "NUL in VDF")
    stack = []
    key = None
    root = False
    line, last, key_line = 1, 0, 0
    for match in VDF_TOKENS.finditer(text):
        line += text.count("\n", last, match.start())
        last = match.start()
        token = match[0]
        if token == "{":
            expect(key is not None, f"missing group key on line {line}")
            if not stack:
                expect(not root and key == "controller_mappings", "unsupported layout root")
                root = True
            # Even an empty block can have a suspect command as its key.
            yield tuple(stack), key, None, key_line, line
            stack.append(key)
            key = None
        elif token == "}":
            expect(stack and key is None, f"unexpected group end on line {line}")
            stack.pop()
        else:
            expect(len(token) >= 2 and token[0] == token[-1] == '"',
                   f"unsupported KeyValues syntax on line {line}")
            if key is None:
                key = token[1:-1].lower()
                key_line = line
                continue
            expect(stack, "property outside layout")
            yield tuple(stack), key, token[1:-1], key_line, line
            key = None
    expect(root and not stack and key is None, "incomplete layout")


PAIR = {"button_menu": "select", "button_escape": "start"}


def scan(data):
    hits, pair = [], []
    commands = 0
    for stack, key, value, key_line, line in properties(data):
        source = label(stack, "inputs", SOURCES)
        press = label(stack, "activators", ACTIVATORS)
        # A separate chord copy may use other command fields. Inspect keys
        # and block names too, but never echo unknown text or scan metadata.
        metadata = (stack == ("controller_mappings",) and key in ("title", "description", "game")
                    or stack == ("controller_mappings", "preset") and key == "name")
        for text, start in ((key, key_line), (value, line)):
            if text is None or metadata:
                continue
            for item in COMMANDS.finditer(text):
                command = " ".join(item[0].upper().split())
                hits.append((start + text.count("\n", 0, item.start()), source, press, command))
        if value is None or metadata:
            continue
        if key == "binding":
            commands += 1
        # Also show an assignment TO either output from some other source.
        # Never print an arbitrary binding, even a partly recognized one.
        match = re.search(r"\bxinput_button\s+(select|start)\b", value, re.I)
        if source in PAIR or match:
            output = match[1].lower() if match else "other"
            regular = key == "binding" and stack == (
                "controller_mappings", "group", "inputs", source, "activators", "full_press", "bindings")
            expected = regular and PAIR.get(source) == output and value == "xinput_button " + output
            pair.append((line, source, press, output, expected))
    expect(commands or hits, "no recognized binding properties")
    return commands, hits, pair


def inspect(data):
    commands, hits, _ = scan(data)
    return commands, hits


def main(path, *, show_pair=False):
    data = path.read_bytes()
    count, hits, pair = scan(data)
    print("SHA-256", hashlib.sha256(data).hexdigest())
    print(count, "binding properties,", len(hits), "text matches")
    for line, source, press, command in hits:
        print("line", line, source, press, command)
    if show_pair:
        for line, source, press, output, expected in pair:
            print("line", line, source, press, "output", output, "expected" if expected else "review")
        for source, output in PAIR.items():
            count = sum(row[1] == source for row in pair)
            if count != 1:
                print(source, "expected one input property for", output, "found", count)
        if len(pair) != 2 or not all(row[-1] for row in pair) or {row[1] for row in pair} != set(PAIR):
            print("Review Select and Start assignments before testing.")
            return 2
        # Two plausible values can still be under an inactive switch,
        # an unreferenced group or an extra layer. Validate this same copy
        # before reporting a clean per-game trace. Plain global scans stay
        # independent of the Xbox per-game contract.
        try:
            check_candidate(data)
        except ValueError:
            print("Per-game layout differs from the seven-source contract. Check the copy with check_layout.py.")
            return 2
        print("Both regular assignments and all seven per-game sources matched.")
    print("Read-only hints. Check the active mapping and keyboard visibility on the device.")
    return 2 if hits else 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("copy", type=Path, help="one local quoted controller_mappings VDF")
    parser.add_argument("--pair", action="store_true", help="also trace per-game Select and Start bindings")
    args = parser.parse_args()
    try:
        sys.exit(main(args.copy, show_pair=args.pair))
    except OSError:
        sys.exit("Could not read the supplied file")
    except UnicodeError:
        sys.exit("Expected a UTF-8 layout")
    except ValueError as exc:
        sys.exit(str(exc))
