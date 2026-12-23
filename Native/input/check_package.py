"""Read-only controls and local RecompLauncher handoff check. Never extracts or launches."""
import argparse
import csv
import hashlib
from pathlib import Path
import re
import stat
import sys
import zipfile
import zlib

from check_layout import DIGEST, STAGE, check_bindings, expect, mappings, validate

PROGRAM = "PrimalPreyRecomp.exe"
MANIFEST = "recomplauncher.json"
CHECKSUMS = "SHA256SUMS"
REQUIRED = {PROGRAM, MANIFEST, "README.txt", "THIRD-PARTY-NOTICES.txt", "defaults.json"}
# The local draft pins the program, argument boundaries and ISO/folder prompt.
# Updated for the ISO/folder prepare-source setup manifest (commit 759bf314).
# A schema-valid change to any of them requires a fresh review.
DRAFT = "6f398106c7be9799a19757a4e8bdb21cb752fed3c9eb3de6ab5deae9841215d4"
ORIGINAL = "4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278"


def check_manifest(data):
    digest = hashlib.sha256(data.replace(b"\r\n", b"\n")).hexdigest()
    expect(digest == DRAFT, "Local launcher draft changed. Review the program and arguments.")


def check_stage():
    check_manifest((STAGE.parent / MANIFEST).read_bytes())
    validate(mappings((STAGE / "PrimalPrey_Gamepad.vdf").read_text(encoding="utf8")))
    with (STAGE / "bindings.csv").open(encoding="utf8", newline="") as stream:
        check_bindings(stream)


def inventory(data):
    # Read a separately reviewed build record, never the ZIP's own list.
    expect(0 < len(data) <= 4096, "Unexpected checksum list size")
    allowed = {}
    for line in data.replace(b"\r\n", b"\n").splitlines():
        match = re.fullmatch(rb"([0-9A-Fa-f]{64})  ([A-Za-z0-9_.-]+)", line)
        expect(match, "Expected SHA-256, two spaces and a root filename")
        digest = match[1].decode("ascii").lower()
        name = match[2].decode("ascii")
        expect(name not in allowed, "Repeated checksum name")
        expect(digest not in (ORIGINAL, DIGEST.lower()), "Known private game file in build record")
        allowed[name] = digest
    expect(set(allowed) in (REQUIRED, REQUIRED | {"SDL3.dll"}), "Unexpected local package inventory")
    return allowed


def check_zip(source, record):
    allowed = inventory(record)
    allowed[CHECKSUMS] = hashlib.sha256(record).hexdigest()
    with zipfile.ZipFile(source) as archive:
        entries = archive.infolist()
        expect(not archive.comment and not any(e.comment for e in entries),
               "Unexpected ZIP or member comment")
        # Exact, flat ASCII names also exclude case aliases, subfolders,
        # backslash normalization, NUL truncation and Windows drive paths.
        expect(len(entries) == len(allowed) and {e.orig_filename for e in entries} == set(allowed),
               "Missing, extra or repeated package member")
        for item in entries:
            mode = stat.S_IFMT(item.external_attr >> 16)
            expect(item.filename == item.orig_filename and mode in (0, stat.S_IFREG)
                   and not item.external_attr & 0x410 and not item.flag_bits & 1,
                   "Expected ordinary unencrypted files")
            expect(item.file_size > 0 and item.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED),
                   "Empty member or unsupported ZIP compression")
        for item in entries:
            digest = hashlib.sha256()
            with archive.open(item) as stream:
                if item.filename == MANIFEST:
                    expect(item.file_size <= 4096, "Unexpected launcher draft size")
                    data = stream.read()
                    check_manifest(data)
                    digest.update(data)
                else:
                    for block in iter(lambda: stream.read(65536), b""):
                        digest.update(block)
            expect(digest.hexdigest() == allowed[item.filename],
                   f"Checksum mismatch for {item.filename}")
    return len(entries), "SDL3.dll" in allowed


def main(package=None, checksums=None):
    expect((package is None) == (checksums is None), "Supply a ZIP and independent SHA256SUMS together")
    check_stage()
    if package is not None:
        with checksums.open("rb") as stream:
            count, sdl = check_zip(package, stream.read(4097))
        print(f"{count} local package entries matched the independent record.",
              "SDL3 included." if sdl else "SDL3 omitted.")
    else:
        print("Staged files only. No package supplied.")
    print("Local launcher draft, 37 input routes and seven controller sources matched.")
    print("No launch, physical input or live Steam keyboard observation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, help="local candidate ZIP")
    parser.add_argument("--checksums", type=Path, help="reviewed SHA256SUMS from outside the ZIP")
    args = parser.parse_args()
    try:
        main(args.package, args.checksums)
    except (OSError, zipfile.BadZipFile, RuntimeError, EOFError, zlib.error, csv.Error, UnicodeError):
        sys.exit("Could not read the staged inputs or package. Check files and ZIP integrity.")
    except ValueError as error:
        sys.exit(str(error))
