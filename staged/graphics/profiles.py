"""Offline graphics deltas for pinned incident inputs. No writes or launcher."""
import argparse
import configparser
from hashlib import sha256
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
INPUTS = {
    "config.cfg": "9F579000C9C5DEE10189A96F3348E8F3A973FDA17ED72DC7BFF12663A45C94C7",
    "dgVoodoo.conf": "4F627692A1B9766FC640A5E016C68BE12A211967C5088ABFB7FADF27090830FB",
    "trophies.txt": "95C7A3206CC78C76328BC07D4444435AEF3AAC5483C6F367E26180AF40AC6799",
}
IDS = ("G0", "G1", "G2", "G3", "G4", "G5")


def digest(data):
    return sha256(data).hexdigest().upper()


def settings(profile):
    ini = configparser.ConfigParser(interpolation=None)
    ini.optionxform = str
    ini.read_string((HERE / "candidates.ini").read_text(encoding="ascii"))
    if ini.defaults() or tuple(ini.sections()) != IDS or profile not in IDS:
        raise ValueError("Unexpected profile list or ID")
    return dict(ini[profile])


def render(profile, inputs):
    """Return two byte strings keyed by filename. Keep trophies fixed."""
    for name, expected in INPUTS.items():
        if digest(inputs[name]) != expected:
            raise ValueError(f"Input drift in {name}")
    edits = settings(profile)
    outputs = {}
    for name in ("config.cfg", "dgVoodoo.conf"):
        section = ""
        result = []
        for raw in inputs[name].splitlines(keepends=True):
            line = raw.decode("ascii")
            if name == "config.cfg":
                match = re.fullmatch(r'set (gfx_fullscreen) "([01])" *\r?\n', line)
                section = "game"
            else:
                if line.startswith("["):
                    section = line.strip()[1:-1]
                match = re.fullmatch(r"(\w+)[ \t]*=[ \t]*([^\r\n]*)\r?\n", line)
            if match:
                key = f"{section}.{match[1]}"
                if key in edits:
                    line = line[:match.start(2)] + edits.pop(key) + line[match.end(2):]
            result.append(line.encode("ascii"))
        outputs[name] = b"".join(result)
    if edits:
        raise ValueError(f"Unmatched settings: {edits}")
    row = f"{profile} {digest(outputs['config.cfg'])} {digest(outputs['dgVoodoo.conf'])}"
    expected = (HERE / "expected.sha256").read_text(encoding="ascii").splitlines()
    if len(expected) != len(IDS) or expected[IDS.index(profile)] != row:
        raise ValueError(f"Unexpected output hashes for {profile}")
    return outputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("incident", type=Path, help="20261213-161014 snapshot directory")
    args = parser.parse_args()
    inputs = {name: (args.incident / name).read_bytes() for name in INPUTS}
    for profile in IDS:
        result = render(profile, inputs)
        print(profile, digest(result["config.cfg"]), digest(result["dgVoodoo.conf"]))
    print("All six in-memory pairs match. No files applied.")


if __name__ == "__main__":
    main()
