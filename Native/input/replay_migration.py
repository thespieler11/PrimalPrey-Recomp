"""EVE offline diagnostic. Exercise cross-backend settings in fresh build folders."""
import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

LOCK = Path(r"C:\Users\clint\codex-mgr\unity-lock.ps1")
X, SDL = "XInput_synthetic", "SDL_virtual"
DIRECTIONS = ((X, SDL), (SDL, X))


def invoke(program, mode, folder):
    state = subprocess.run(["powershell", "-File", LOCK, "-Action", "check", "-Lane", "controls"],
                           capture_output=True, text=True)
    if state.returncode or state.stdout.strip() != "NOT_GAMING":
        raise SystemExit(state.stdout.strip() or "Gaming lock check failed")
    result = subprocess.run([program, mode, folder], stdout=subprocess.PIPE, text=True, check=True)
    if mode == "--no-valid":
        if result.stdout.strip() != "No verified generation, explicit defaults only, skipped 3":
            raise ValueError("Expected all three unusable generations to be reported")
    else:
        lines = result.stdout.splitlines()
        if [line.split()[0] for line in lines] != [X, SDL]:
            raise ValueError("Both synthetic XInput and virtual SDL are required")
        if mode == "--recover" and any("skipped 3," not in line for line in lines):
            raise ValueError("Expected three skipped generations on both backends")
    return result.stdout


def encode(body):
    checksum = 2166136261
    for byte in body:
        checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
    return body + f"FNV1a {checksum}\n".encode("ascii")


def formats(saved, source, version):
    # Preserve the driver's menu swap. Give each source distinct tuning so
    # loading from the wrong directory cannot accidentally pass the comparison.
    body = saved[:saved.index(b"FNV1a ")]
    if encode(body) != saved or b"South Crouch\nEast LegacyQ\n" not in body:
        raise ValueError("Expected a verified menu swap")
    for field in (b"PP-Controller 4", b"Yaw 180", b"LTPress 55", b"MoveCurve 0",
                  b"ToggleWalk 0", b"ToggleCrouch 1"):
        if field not in body.splitlines():
            raise ValueError(f"Unexpected baseline for migration fixture: {field!r}")
    body = body.replace(b"Yaw 180\n", b"Yaw 215\n" if source == X else b"Yaw 245\n")
    if version >= 2:
        body = body.replace(b"LTPress 55\n", b"LTPress 70\n")
    if version >= 3:
        body = body.replace(b"MoveCurve 0\n", b"MoveCurve 2\n")
    # Old versions lack toggles. Apply changes just Crouch from Hold to Toggle.
    first_omitted = {1: b"LTRelease ", 2: b"MoveCurve ", 3: b"ToggleWalk "}[version]
    legacy = body[:body.index(first_omitted)] + body[body.index(b"South "):]
    return encode(legacy.replace(b"PP-Controller 4", f"PP-Controller {version}".encode())), encode(body)


def publish(player, number, content):
    generation = player / f"pad-profile-{number}"
    generation.mkdir(parents=True, exist_ok=False)
    if content is not None:
        (generation / "controls.txt").write_bytes(content)


def verify(player, expected):
    actual = {}
    for entry in player.iterdir():
        files = list(entry.iterdir())
        if not files:
            actual[entry.name] = None
        elif len(files) == 1 and files[0].name == "controls.txt":
            actual[entry.name] = files[0].read_bytes()
        else:
            raise ValueError(f"Unexpected profile output in {entry}")
    if actual != {f"pad-profile-{n}": data for n, data in expected.items()}:
        raise ValueError(f"Unexpected generation or content change in {player}")


def invalid_generations(saved):
    # Generation 2 reserved without a file, 3 corrupt, 4 unsupported but checksummed.
    future = saved[:saved.index(b"FNV1a ")].replace(b"PP-Controller 4", b"PP-Controller 5")
    return {2: None, 3: saved[:-6], 4: encode(future)}


def calibration(audit, root, saved):
    stage, restart = root / "calibrate", root / "calibrated-restart"
    profiles = {}
    for source, target in DIRECTIONS:
        body = saved[source].split(b"FNV1a ", 1)[0]
        body = body.replace(b"Swap 0\n", b"Swap 1\n")
        body = body.replace(b"Yaw 180\n", b"Yaw 215\n" if source == X else b"Yaw 245\n")
        original = encode(body)
        publish(stage / source, 1, original)
        # Predict the canonical float32 values independently of the menu.
        # InvertY is a prior manual edit which must survive the grouped Undo.
        for field, value in ((b"MoveDeadzone", .32), (b"LookDeadzone", .21),
                             (b"LTRelease", 45), (b"RTRelease", 50), (b"InvertY", 1)):
            line, = [row for row in body.splitlines() if row.startswith(field + b" ")]
            number = struct.unpack("<f", struct.pack("<f", value))[0]
            body = body.replace(line + b"\n", field + f" {number:.9g}\n".encode("ascii"))
        profiles[source] = {1: original, 2: encode(body)}

    results = [invoke(audit, "--calibrate", stage)]
    for source, target in DIRECTIONS:
        verify(stage / source, profiles[source])
        for number in (1, 2):
            actual = (stage / source / f"pad-profile-{number}" / "controls.txt").read_bytes()
            publish(restart / target, number, actual)
    results.append(invoke(audit, "--check-calibration", restart))
    for source, target in DIRECTIONS:
        verify(restart / target, profiles[source])
    return results


def run(build):
    audit = build / "Release" / "host_route_audit.exe"
    root = Path(tempfile.mkdtemp(prefix="migration-", dir=build))
    original = root / "source"
    report = [invoke(audit, "--save", original)]
    saved = {name: (original / name / "pad-profile-1" / "controls.txt").read_bytes()
             for name in (X, SDL)}
    report += calibration(audit, root, saved)
    for version in (1, 2, 3):
        stage = root / f"v{version}"
        restart = root / f"restart-{version}"
        profiles = {}
        for source, target in DIRECTIONS:
            legacy, expected = formats(saved[source], source, version)
            publish(stage / target, 1, legacy)
            profiles[target] = {1: legacy, 2: expected}
        report += [f"Format {version} to 4\n", invoke(audit, "--migrate", stage)]
        for source, target in DIRECTIONS:
            verify(stage / target, profiles[target])
            # Put the actual new bytes back on the initial backend in a fresh profile.
            upgraded = (stage / target / "pad-profile-2" / "controls.txt").read_bytes()
            publish(restart / source, 1, upgraded)
        report.append(invoke(audit, "--reload", restart))
        for source, target in DIRECTIONS:
            verify(restart / source, {1: profiles[target][2]})

    recovery = root / "recovery"
    for source, target in DIRECTIONS:
        publish(recovery / target, 1, saved[source])
        for number, data in invalid_generations(saved[source]).items():
            publish(recovery / target, number, data)
    report.append(invoke(audit, "--recover", recovery))
    for source, target in DIRECTIONS:
        verify(recovery / target, {1: saved[source], **invalid_generations(saved[source])})
        verify(original / source, {1: saved[source]})

    broken = root / "unavailable"
    invalid = invalid_generations(saved[X])
    for number, data in invalid.items():
        publish(broken, number, data)
    report.append(invoke(audit, "--no-valid", broken))
    verify(broken, invalid)
    log = root / "diagnostic.txt"
    log.write_text("".join(report), encoding="ascii")
    print("".join(report), end="")
    print("Diagnostic log", log)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", choices=("eve-sdl", "sdl"), default="eve-sdl")
    run(Path(__file__).resolve().parent / "build" / parser.parse_args().build)
