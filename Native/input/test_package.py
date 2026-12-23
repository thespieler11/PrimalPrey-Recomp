"""Offline handoff tests using only inert bytes and the staged manifest."""
from contextlib import redirect_stdout
import hashlib
import io
import stat
import unittest
from unittest.mock import Mock
import warnings
import zipfile

from check_package import (CHECKSUMS, DIGEST, MANIFEST, ORIGINAL, PROGRAM, STAGE,
                           check_stage, check_zip, inventory, main)


def files(sdl=False):
    items = {PROGRAM: b"synthetic marker", MANIFEST: (STAGE.parent / MANIFEST).read_bytes(),
             "README.txt": b"test guide", "THIRD-PARTY-NOTICES.txt": b"test notices", "defaults.json": b"{}"}
    if sdl:
        items["SDL3.dll"] = b"synthetic SDL marker"
    return items


def record(items):
    return b"".join(hashlib.sha256(data).hexdigest().encode() + b"  " + name.encode() + b"\n"
                    for name, data in items.items())


def archive(items, checksums, extra=None, mode=None):
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", compression=zipfile.ZIP_DEFLATED) as output:
        for name, data in items.items():
            if name == PROGRAM and mode is not None:
                name = zipfile.ZipInfo(name)
                name.external_attr = mode
            output.writestr(name, data)
        output.writestr(CHECKSUMS, checksums)
        if extra:
            output.writestr(extra, b"unapproved")
    return stream


class PackageTests(unittest.TestCase):
    def test_stage_and_two_package_shapes(self):
        check_stage()
        for sdl in (False, True):
            for newline in (b"\n", b"\r\n"):
                items = files(sdl)
                items[MANIFEST] = items[MANIFEST].replace(b"\r\n", b"\n").replace(b"\n", newline)
                trusted = record(items).replace(b"\n", newline)
                stream = archive(items, trusted)
                before = stream.getvalue()
                self.assertEqual(check_zip(stream, trusted), (7 if sdl else 6, sdl))
                self.assertEqual(stream.getvalue(), before)

    def test_manifest_drift_despite_matching_checksums(self):
        for old, new in ((b"PrimalPreyRecomp.exe", b"PrimalPrey.exe"),
                         (b"{input:game}", b"local-path"),
                         (b'"--play"', b'"--play", "--keyboard"'),
                         (b'"start":', b'"start": {}, "start":')):
            items = files()
            items[MANIFEST] = items[MANIFEST].replace(old, new)
            trusted = record(items)
            with self.assertRaisesRegex(ValueError, "launcher draft"):
                check_zip(archive(items, trusted), trusted)

    def test_members(self):
        items = files()
        trusted = record(items)
        for extra in ("PrimalPrey.exe", "Home/data", "Lab/file", "config.cfg", "controls.txt",
                      "pad_monitor.exe", "SDL3.dll", "README.TXT", "../file", "dir\\file", "private-note"):
            with self.assertRaisesRegex(ValueError, "package member") as error:
                check_zip(archive(items, trusted, extra), trusted)
            self.assertNotIn(extra, str(error.exception))
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            duplicate = archive(items, trusted, PROGRAM)
        with self.assertRaisesRegex(ValueError, "package member"):
            check_zip(duplicate, trusted)
        for mode in (stat.S_IFLNK << 16, stat.S_IFDIR << 16, 0x400, 0x10):
            with self.assertRaisesRegex(ValueError, "ordinary"):
                check_zip(archive(items, trusted, mode=mode), trusted)
        for name in items:
            partial = {k: v for k, v in items.items() if k != name}
            with self.assertRaisesRegex(ValueError, "package member"):
                check_zip(archive(partial, trusted), trusted)
        items[PROGRAM] = b""
        with self.assertRaisesRegex(ValueError, "Empty"):
            check_zip(archive(items, record(items)), record(items))

    def test_unlisted_notes(self):
        items = files()
        trusted = record(items)
        for member in (False, True):
            stream = archive(items, trusted)
            with zipfile.ZipFile(stream, "a") as candidate:
                if member:
                    candidate.getinfo(PROGRAM).comment = b"test-note"
                    candidate.comment = b""  # republish the edited directory
                else:
                    candidate.comment = b"test-note"
            with self.assertRaisesRegex(ValueError, "comment") as error:
                check_zip(stream, trusted)
            self.assertNotIn("test-note", str(error.exception))

    def test_external_record(self):
        items = files()
        trusted = record(items)
        for bad in (b"", trusted + trusted, trusted + b"x" * 4096,
                    trusted.replace(b"README.txt", b"config.cfg"),
                    trusted.replace(b"  ", b" "),
                    trusted.replace(b"README.txt", b"../README.txt")):
            with self.assertRaises(ValueError):
                inventory(bad)
        for forbidden in (ORIGINAL, DIGEST):
            with self.assertRaisesRegex(ValueError, "private"):
                inventory(forbidden.encode() + trusted[64:])
        items[PROGRAM] = b"different bytes"
        with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
            check_zip(archive(items, record(items)), trusted)
        with self.assertRaisesRegex(ValueError, "SHA256SUMS"):
            check_zip(archive(items, trusted), record(items))

    def test_no_partial_pass(self):
        items = files()
        trusted = record(items)
        checksums = Mock()
        checksums.open.return_value = io.BytesIO(trusted)
        stream = archive(items, trusted, "private-note")
        for package, reference in ((stream, None), (None, checksums), (stream, checksums)):
            output = io.StringIO()
            with redirect_stdout(output), self.assertRaises(ValueError):
                main(package, reference)
            self.assertEqual(output.getvalue(), "")
        checksums.open.return_value = io.BytesIO(trusted)
        output = io.StringIO()
        with redirect_stdout(output):
            main(archive(items, trusted), checksums)
        self.assertIn("6 local package entries", output.getvalue())
        self.assertIn("37 input routes", output.getvalue())


if __name__ == "__main__":
    unittest.main()
