"""Synthetic Windows-format data and observer responses for the host reviewer."""
import csv
from pathlib import Path
import tempfile
import unittest

from check_recovery import COLUMNS, check_sequence, review


def fixture(source, release):
    rows = []

    def add(count, device="", buttons="", paused=True, page=1, frame=False, action="0"):
        for _ in range(count):
            fields = [source, len(rows) * 20000, device, buttons, int(paused), page, int(frame),
                      action, "0", 0, 0]
            rows.append(dict(zip(COLUMNS, map(str, fields))))

    def resume(device):
        add(10, device, "0")
        add(1, device, "1", False, 0)
        add(3, device, "1", False, 0, True)
        add(10, device, "0", False, 0, True)

    first, second = (0, 0) if source == "XInput_live" else (4, 5)
    add(10, page=0)
    add(1, first)
    resume(first)
    add(10, first, "20", False, 0, True)
    add(51, first, "30")
    if release:
        add(5, first, release)
    resume(first)
    add(20)
    add(1, second)
    resume(second)
    add(10, second, "20", False, 0, True)
    add(1, second, "0", False, 0, True, "200")
    add(25, second, "0", False, 0, True)
    return rows


class RecoveryTests(unittest.TestCase):
    def test_observations(self):
        for source in ("XInput_live", "SDL_live"):
            for release in ("", "10", "20"):
                rows = fixture(source, release)
                path = Path(tempfile.mkdtemp(prefix="synthetic recovery ", dir=Path.cwd())) / "recovery.csv"
                with path.open("w", newline="") as stream:
                    writer = csv.DictWriter(stream, fieldnames=COLUMNS)
                    writer.writeheader()
                    writer.writerows(rows)
                review(path, "absent")
                for result in ("seen", "unobserved"):
                    with self.assertRaises(ValueError):
                        review(path, result)

    def test_no_substitutes(self):
        rows = fixture("XInput_live", "10")
        for changed in (rows[:10] + rows[11:], rows[:-1], rows + rows, rows[:120],
                        [dict(row, device_id="4") if row["device_id"] else row for row in rows],
                        [dict(row, buttons_hex="10") if row["buttons_hex"] == "30" else row for row in rows]):
            with self.assertRaises(ValueError):
                check_sequence(changed, "XInput_live")


if __name__ == "__main__":
    unittest.main()
