"""Locate suspect commands in a supplied Steam layout copy. No active routing inference."""
import argparse
import hashlib
from pathlib import Path
import re
import sys

from check_layout import GROUPS, VDF_TOKENS, expect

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


def inspect(data):
    # Retain repeated "binding" properties. The strict per-game validator
    # intentionally rejects repeats, so never use this scan as validation.
    text = data.decode("utf-8-sig").replace("\r\n", "\n").replace("\r", "\n")
    expect("\0" not in text, "NUL in VDF")
    stack, hits = [], []
    key = None
    root = False
    commands = 0
    line, last = 1, 0
    for match in VDF_TOKENS.finditer(text):
        line += text.count("\n", last, match.start())
        last = match.start()
        token = match[0]
        if token == "{":
            expect(key is not None, f"missing group key on line {line}")
            if not stack:
                expect(not root and key == "controller_mappings", "unsupported layout root")
                root = True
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
                continue
            expect(stack, "property outside layout")
            if key == "binding":
                commands += 1
            if key in ("binding", "mode") or "bindings" in stack:
                for item in COMMANDS.finditer(token):
                    command = " ".join(item[0].upper().split())
                    source = label(stack, "inputs", SOURCES)
                    press = label(stack, "activators", ACTIVATORS)
                    hits.append((line + token.count("\n", 0, item.start()), source, press, command))
            key = None
    expect(root and not stack and key is None, "incomplete layout")
    expect(commands or hits, "no recognized binding properties")
    return commands, hits


def main(path):
    data = path.read_bytes()
    count, hits = inspect(data)
    print("SHA-256", hashlib.sha256(data).hexdigest())
    print(count, "binding properties,", len(hits), "text matches")
    for line, source, press, command in hits:
        print("line", line, source, press, command)
    print("Read-only hints. Check the active mapping and keyboard visibility on the device.")
    return 2 if hits else 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("copy", type=Path, help="one local quoted controller_mappings VDF")
    try:
        sys.exit(main(parser.parse_args().copy))
    except OSError:
        sys.exit("Could not read the supplied file")
    except UnicodeError:
        sys.exit("Expected a UTF-8 layout")
    except ValueError as exc:
        sys.exit(str(exc))
