"""Exercise the optional recovery cue with synthetic growing files only."""
from contextlib import redirect_stdout
import csv
import io
import unittest
from unittest.mock import patch

from check_trials import BACKENDS
from test_recovery import COLUMNS, fixture
from test_retry import create
from watch_recovery import watch


def prefix(backend, release, slot="1", offset=0):
    rows = fixture(BACKENDS[backend], release)
    data = io.StringIO()
    writer = csv.DictWriter(data, COLUMNS, lineterminator="\n")
    writer.writeheader()
    for row in rows:
        if not row["device_id"] and row["page"] == "1":
            break
        if backend == "xinput" and row["device_id"]:
            row["device_id"] = slot
        row["elapsed_us"] = str(int(row["elapsed_us"]) + offset)
        writer.writerow(row)
    return data.getvalue().encode("ascii")


class WatchTests(unittest.TestCase):
    def simulate(self, backend, chunks, failure=None):
        sheet = create(backend == "sdl")
        root = sheet.parent
        # An identical earlier run must never generate the cue.
        prior = root / "pad-456"
        prior.mkdir()
        (prior / "recovery.partial").write_bytes(prefix(backend, ""))
        run = root / "pad-789"
        data = iter(chunks)
        clock = 0.
        out = io.StringIO()

        def advance(interval):
            nonlocal clock
            clock += interval
            chunk = next(data, None)
            if chunk is None:
                return
            run.mkdir(exist_ok=True)
            if chunk == "stop":
                (run / "stop.txt").write_text("fixture")
            elif chunk == "seen":
                sheet.write_text(sheet.read_text().replace("absent", "seen", 1))
            elif chunk == "other":
                (root / "pad-999").mkdir()
            elif chunk == "finished":
                (run / "recovery.csv").touch()
            else:
                (run / "recovery.partial").write_bytes(chunk)

        with redirect_stdout(out), patch("watch_recovery.time.monotonic", lambda: clock), \
                patch("watch_recovery.time.sleep", advance):
            if failure:
                with self.assertRaisesRegex(ValueError, failure):
                    watch(sheet, backend)
            else:
                watch(sheet, backend)
        self.assertEqual(out.getvalue().count("disconnect now"), int(not failure))
        self.assertNotIn("pad-456", out.getvalue())
        self.assertNotIn("Nine trials matched", out.getvalue())
        self.assertIsNone(next(data, None))

    def test_steady_progress(self):
        for backend in BACKENDS:
            for release in ("", "10", "20"):
                data = prefix(backend, release)
                self.simulate(backend, [b"", data[:19], data[:700], data[:-140], data[:-2], data])

    def test_no_stale_or_unsafe_cue(self):
        data = prefix("xinput", "10")
        for chunks, why in [
            ([], "no new recovery"), ([data], "no fresh"), ([data, "stop"], "stop.txt"),
            ([data, "seen"], "keyboard seen"), ([data, "other"], "another run"),
            ([data, "finished"], "already finished"), ([data, data[:50]], "truncated"),
            ([prefix("sdl", "")], "source"), ([data.replace(b"XInput_live", b"XInput_synthetic")], "source"),
            ([data.replace(b",1,20,", b",1,10,")], "expected Select first"),
            ([prefix("xinput", "10", slot="3")], "slot"),
            ([prefix("xinput", "", offset=49_000_000)], "ten seconds"),
        ]:
            with self.subTest(why=why):
                self.simulate("xinput", chunks, why)


if __name__ == "__main__":
    unittest.main()
