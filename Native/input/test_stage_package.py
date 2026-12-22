"""Offline unit tests for stage_package.py using inert bytes in temp dirs."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import check_package
import stage_package


class StagePackageTests(unittest.TestCase):
    def test_stage_without_sdl3_passes_check_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "built.exe"
            exe.write_bytes(b"MZ-synthetic-native-stub")
            out_zip = root / "dist" / "PrimalPreyRecomp-local.zip"
            out_sums = root / "dist" / "SHA256SUMS"

            result_zip, result_sums, count = stage_package.stage_package(
                exe_path=exe,
                output_zip=out_zip,
                checksums_path=out_sums,
            )

            self.assertEqual(result_zip, out_zip)
            self.assertEqual(result_sums, out_sums)
            self.assertEqual(count, 6)
            self.assertTrue(out_zip.is_file())
            self.assertTrue(out_sums.is_file())

            with zipfile.ZipFile(out_zip) as archive:
                names = set(archive.namelist())
                self.assertEqual(names, check_package.REQUIRED | {check_package.CHECKSUMS})
                self.assertEqual(archive.read(check_package.CHECKSUMS), out_sums.read_bytes())

            entries, has_sdl = check_package.check_zip(out_zip, out_sums.read_bytes())
            self.assertEqual(entries, 6)
            self.assertFalse(has_sdl)

    def test_stage_with_sdl3_and_overrides_passes_check_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "built.exe"
            exe.write_bytes(b"MZ-synthetic-native-stub")
            sdl = root / "SDL3.dll"
            sdl.write_bytes(b"MZ-synthetic-sdl3-stub")
            readme = root / "README.txt"
            readme.write_text("Custom local README.\n", encoding="ascii")
            notices = root / "THIRD-PARTY-NOTICES.txt"
            notices.write_text("Custom notices.\n", encoding="ascii")
            defaults = root / "defaults.json"
            defaults.write_text('{"schemaVersion": 1}\n', encoding="ascii")

            out_zip = root / "PrimalPreyRecomp-sdl.zip"
            result_zip, result_sums, count = stage_package.stage_package(
                exe_path=exe,
                output_zip=out_zip,
                sdl3_path=sdl,
                readme_path=readme,
                notices_path=notices,
                defaults_path=defaults,
            )

            self.assertEqual(result_zip, out_zip)
            self.assertEqual(result_sums, root / "PrimalPreyRecomp-sdl.SHA256SUMS")
            self.assertEqual(count, 7)

            entries, has_sdl = check_package.check_zip(out_zip, result_sums.read_bytes())
            self.assertEqual(entries, 7)
            self.assertTrue(has_sdl)

    def test_stage_rejects_empty_exe(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "empty.exe"
            exe.write_bytes(b"")
            with self.assertRaises(ValueError):
                stage_package.stage_package(exe_path=exe, output_zip=root / "out.zip")

    def test_stage_rejects_tampered_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "built.exe"
            exe.write_bytes(b"MZ-synthetic-native-stub")
            bad_manifest = root / "recomplauncher.json"
            bad_manifest.write_text('{"name": "tampered"}\n', encoding="ascii")
            with self.assertRaises(ValueError):
                stage_package.stage_package(
                    exe_path=exe,
                    output_zip=root / "out.zip",
                    manifest_path=bad_manifest,
                )

    def test_stage_rejects_same_output_and_checksums_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "built.exe"
            exe.write_bytes(b"MZ-synthetic-native-stub")
            same = root / "out.zip"
            with self.assertRaises(ValueError):
                stage_package.stage_package(
                    exe_path=exe,
                    output_zip=same,
                    checksums_path=same,
                )


if __name__ == "__main__":
    unittest.main()
