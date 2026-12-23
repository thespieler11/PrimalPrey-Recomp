"""Stage a local offline RecompLauncher package ZIP and external SHA256SUMS.

Matches Docs/controls/PACKAGING_PLAN.md and validates the output with
check_package.py without touching game assets or launching any executable.
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import zipfile

from check_layout import DIGEST, STAGE, expect
from check_package import (
    CHECKSUMS,
    MANIFEST,
    ORIGINAL,
    PROGRAM,
    check_manifest,
    main as verify_package,
)

DEFAULT_README = """Primal Prey Recomp - Local Package
==================================

This portable package contains no original game files, media, or saves.

Use with RecompLauncher (recommended):
  1. Supply your own Primal-Prey-V100.iso, an extracted/mounted ISO folder
     containing /Setup/Home, or an installed game folder containing Home.
  2. RecompLauncher runs:
       PrimalPreyRecomp.exe --prepare-source <source> --data-dir <data>
     to copy /Setup/* (excluding /Crack/) into <data>/Home without modifying
     your source or running the 2001 installer or dgVoodoo.
  3. Launch runs:
       PrimalPreyRecomp.exe --home <data>/Home --play

Manual CLI usage:
  PrimalPreyRecomp.exe --prepare-source <iso-or-folder> --data-dir <data>
  PrimalPreyRecomp.exe --home <data>/Home --play
"""

DEFAULT_NOTICES = """THIRD-PARTY NOTICES
===================

This package is built from clean-room C++17 code targeting Windows x64 and
Direct3D 11. It does not include copyrighted game assets, original binaries,
or third-party wrappers.

When SDL3.dll is bundled in an SDL variant build, SDL3 is distributed under
the zlib License (https://libsdl.org/).
"""


def default_settings_bytes():
    payload = {
        "schemaVersion": 1,
        "display": {
            "mode": "windowed",
            "aspect": "preserve",
            "hudScale": "auto",
        },
        "input": {
            "preferredBackend": "auto",
            "xinputDeadzone": 0.15,
            "mouseSensitivity": 1.0,
        },
        "audio": {
            "enabled": True,
            "masterVolume": 1.0,
        },
        "assets": {
            "preferUprez": True,
            "readOnlySource": True,
        },
    }
    return (json.dumps(payload, indent=2) + "\n").encode("ascii")


def _read_nonempty(path, label):
    data = path.read_bytes()
    expect(len(data) > 0, f"{label} is empty: {path}")
    return data


def _reject_private_digest(data, label):
    digest = hashlib.sha256(data).hexdigest()
    expect(
        digest not in (ORIGINAL, DIGEST.lower()),
        f"{label} matches a known private game file digest",
    )
    return digest


def _make_zip_info(filename):
    info = zipfile.ZipInfo(filename=filename, date_time=(2026, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o100644 << 16
    info.flag_bits = 0
    return info


def stage_package(
    exe_path,
    output_zip,
    checksums_path=None,
    sdl3_path=None,
    readme_path=None,
    notices_path=None,
    defaults_path=None,
    manifest_path=None,
):
    exe_path = Path(exe_path)
    output_zip = Path(output_zip)
    if checksums_path is None:
        checksums_path = output_zip.parent / f"{output_zip.stem}.SHA256SUMS"
    else:
        checksums_path = Path(checksums_path)

    expect(
        output_zip.resolve() != checksums_path.resolve(),
        "External SHA256SUMS path must be distinct from the output ZIP",
    )

    if manifest_path is None:
        manifest_path = STAGE.parent / MANIFEST
    else:
        manifest_path = Path(manifest_path)

    manifest_bytes = _read_nonempty(manifest_path, "Manifest")
    check_manifest(manifest_bytes)

    exe_bytes = _read_nonempty(exe_path, PROGRAM)
    _reject_private_digest(exe_bytes, PROGRAM)

    readme_bytes = (
        _read_nonempty(Path(readme_path), "README.txt")
        if readme_path is not None
        else DEFAULT_README.encode("ascii")
    )
    notices_bytes = (
        _read_nonempty(Path(notices_path), "THIRD-PARTY-NOTICES.txt")
        if notices_path is not None
        else DEFAULT_NOTICES.encode("ascii")
    )
    defaults_bytes = (
        _read_nonempty(Path(defaults_path), "defaults.json")
        if defaults_path is not None
        else default_settings_bytes()
    )

    members = [
        (PROGRAM, exe_bytes),
        (MANIFEST, manifest_bytes),
        ("README.txt", readme_bytes),
        ("THIRD-PARTY-NOTICES.txt", notices_bytes),
        ("defaults.json", defaults_bytes),
    ]

    if sdl3_path is not None:
        sdl3_bytes = _read_nonempty(Path(sdl3_path), "SDL3.dll")
        _reject_private_digest(sdl3_bytes, "SDL3.dll")
        members.append(("SDL3.dll", sdl3_bytes))

    members.sort(key=lambda item: item[0])

    lines = []
    for name, data in members:
        digest = _reject_private_digest(data, name)
        lines.append(f"{digest}  {name}")
    checksums_bytes = ("\n".join(lines) + "\n").encode("ascii")
    expect(0 < len(checksums_bytes) <= 4096, "Generated SHA256SUMS exceeds 4 KiB")

    output_zip.parent.mkdir(parents=True, exist_ok=True)
    checksums_path.parent.mkdir(parents=True, exist_ok=True)

    checksums_path.write_bytes(checksums_bytes)
    with zipfile.ZipFile(output_zip, mode="w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.comment = b""
        for name, data in members:
            archive.writestr(_make_zip_info(name), data)
        archive.writestr(_make_zip_info(CHECKSUMS), checksums_bytes)

    verify_package(output_zip, checksums_path)
    return output_zip, checksums_path, len(members) + 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True, help=f"Path to built {PROGRAM}")
    parser.add_argument("--output", type=Path, required=True, help="Output package ZIP path")
    parser.add_argument(
        "--checksums",
        type=Path,
        default=None,
        help="Output external SHA256SUMS path (defaults to <output-stem>.SHA256SUMS)",
    )
    parser.add_argument("--sdl3", type=Path, default=None, help="Optional SDL3.dll for SDL variant")
    parser.add_argument("--readme", type=Path, default=None, help="Optional README.txt override")
    parser.add_argument(
        "--notices", type=Path, default=None, help="Optional THIRD-PARTY-NOTICES.txt override"
    )
    parser.add_argument(
        "--defaults", type=Path, default=None, help="Optional defaults.json override"
    )
    parser.add_argument(
        "--manifest", type=Path, default=None, help="Optional recomplauncher.json override"
    )
    args = parser.parse_args(argv)
    try:
        out_zip, out_sums, count = stage_package(
            exe_path=args.exe,
            output_zip=args.output,
            checksums_path=args.checksums,
            sdl3_path=args.sdl3,
            readme_path=args.readme,
            notices_path=args.notices,
            defaults_path=args.defaults,
            manifest_path=args.manifest,
        )
        print(f"Staged {count} entries to {out_zip} with external checksums at {out_sums}.")
    except (OSError, zipfile.BadZipFile, ValueError) as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
