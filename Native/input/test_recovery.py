"""Synthetic Windows-format data and observer responses for the host reviewer."""
import csv
from pathlib import Path
import tempfile
import unittest

from check_recovery import COLUMNS, before_disconnect, check_sequence, review


def fixture(source, release):
    rows = []

    def add(count, device="", buttons="", paused=True, page=1, frame=False, action="0"):
        for _ in range(count):
            fields = [source, len(rows) * 20000, device, buttons, int(paused), page, int(frame),
                      action, "0", 0, 0]
            fields.extend([""] * 6 if buttons == "" else [.01, -.02, .02, 0, .01, 0])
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
                with tempfile.TemporaryDirectory(prefix="synthetic recovery ") as tmp:
                    path = Path(tmp) / "recovery.csv"
                    with path.open("w", newline="") as stream:
                        writer = csv.DictWriter(stream, fieldnames=COLUMNS)
                        writer.writeheader()
                        writer.writerows(rows)
                    review(path, "absent")
                    for result in ("seen", "unobserved"):
                        with self.assertRaises(ValueError):
                            review(path, result)

    def test_analog_during_pause(self):
        rows = fixture("XInput_live", "")
        pair = next(i for i, row in enumerate(rows) if row["buttons_hex"] == "30")
        for step, fields in [(0, dict(lt="0")), (10, dict(rx="0")),
                             (pair, dict(lx=".15", ly=".15")), (pair + 1, dict(ry="-.17")),
                             (pair + 2, dict(lt=".40")), (pair + 3, dict(rt="nan")),
                             (pair + 4, dict(rx="")), (pair + 5, dict(lt="-.1"))]:
            with self.subTest(step=step), self.assertRaises(ValueError):
                changed = rows.copy()
                changed[step] = dict(rows[step], **fields)
                check_sequence(changed, "XInput_live")

    def test_first_divergence(self):
        for release in ("", "10", "20"):
            rows = fixture("SDL_live", release)
            loss = next(i for i, row in enumerate(rows) if row["page"] == "1" and not row["device_id"])
            for end, part in ((10, "first pick"), (loss, "selection loss"), (loss + 1, "second pick"),
                              (loss + 31, "Resume press after second pick"), (len(rows)-26, "final Select release")):
                with self.subTest(release=release, end=end), self.assertRaisesRegex(ValueError, "awaiting " + part):
                    check_sequence(rows[:end], "SDL_live")
            rows[35]["buttons_hex"] = "10"
            with self.assertRaisesRegex(ValueError, "0.700 s expected Select first, observed Start"):
                check_sequence(rows, "SDL_live")

    def test_before_disconnect(self):
        for source in ("SDL_live", "XInput_live"):
            for release in ("", "10", "20"):
                rows = fixture(source, release)
                loss = next(i for i, row in enumerate(rows) if row["page"] == "1" and not row["device_id"])
                for end in range(1, loss + 1):
                    with self.subTest(source=source, release=release, end=end):
                        stage = before_disconnect(rows[:end], source, "slot_0")
                        self.assertEqual(stage == "selection loss", end > loss - 10)
                        with self.assertRaises(ValueError):
                            check_sequence(rows[:end], source)
                with self.assertRaisesRegex(ValueError, "already lost"):
                    before_disconnect(rows[:loss+1], source, "slot_0")
                if source == "XInput_live":
                    with self.assertRaisesRegex(ValueError, "initial slot"):
                        before_disconnect(rows[:loss], source, "slot_1")
                else:
                    before_disconnect(rows[:loss], source, "sdl_1")  # process-local IDs
                prefix = rows[:loss]
                for step, key, value in (
                    (35, "buttons_hex", "10"), (35, "source", "SDL_virtual"),
                    (45, "paused", "0"), (46, "held_hex", "800"), (47, "rt", ".41"),
                    (48, "lx", ".21"), (49, "frame", "1"), (50, "elapsed_us", "2000000"),
                    (-1, "pressed_hex", "200"), (-1, "page", "1"), (-1, "wheel", "1")
                ):
                    changed = prefix.copy()
                    changed[step] = dict(changed[step], **{key: value})
                    with self.subTest(step=step, key=key), self.assertRaises(ValueError):
                        before_disconnect(changed, source, "slot_0")
                fast = [dict(row, elapsed_us=str(i * 19000)) for i, row in enumerate(prefix)]
                with self.assertRaisesRegex(ValueError, "950.000 ms"):
                    before_disconnect(fast, source, "slot_0")

    def test_no_substitutes(self):
        rows = fixture("XInput_live", "10")
        for changed in (rows[:10] + rows[11:], rows[:-1], rows + rows, rows[:120],
                        [dict(row, device_id="4") if row["device_id"] else row for row in rows],
                        [dict(row, buttons_hex="10") if row["buttons_hex"] == "30" else row for row in rows]):
            with self.assertRaises(ValueError):
                check_sequence(changed, "XInput_live")


if __name__ == "__main__":
    unittest.main()
