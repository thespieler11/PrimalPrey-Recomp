"""Synthetic trials use analytical outputs and the archived recording schema."""
import math
import unittest
from unittest.mock import patch

from check_sticks import check_files, check_stick
from monitor_csv import within_deadzone
from test_pairs import recorded


def sweep(side, dt=.016):
    rows = []
    base = recorded("select")[0]
    for i, radius in enumerate([0, .5] + [1.] * 9 + [0]):
        angle = (i - 2) * math.pi / 4
        x, y = math.sin(angle), math.cos(angle)
        row = dict(base, step=str(i), lx=".01", ly="-.01", rx=".01", ry="-.01")
        row[side[0] + "x"] = f"{x * radius:.4f}"
        row[side[0] + "y"] = f"{y * radius:.4f}"
        if side == "left":
            amount = max(radius - .2, 0) / .8
            row.update(move_x=f"{x * amount:.4f}", move_y=f"{y * amount:.4f}")
        else:
            amount = max(radius - .16, 0) / .84
            row.update(yaw_deg=f"{x * amount * 180 * dt:.4f}",
                       pitch_deg=f"{y * amount * 120 * dt:.4f}")
        rows.append(row)
    return rows


class StickTests(unittest.TestCase):
    def test_float_deadzone(self):
        for x, y, limit in [(795, 6505, .20), (1327, 5072, .16)]:
            self.assertTrue(within_deadzone(x / 32767, y / 32767, limit))
            self.assertFalse(within_deadzone(x / 32767, (y + 1) / 32767, limit))
            self.assertFalse(within_deadzone(float("inf"), 0, limit))
            self.assertFalse(within_deadzone(float("nan"), 0, limit))

    def test_sweeps(self):
        for side in ("left", "right"):
            for dt in (.001, .016, .05):
                rows = sweep(side, dt)
                endpoint, peak, resting = check_stick(rows, side)
                self.assertEqual(endpoint, ("XInput_live", "slot_1"))
                self.assertAlmostEqual(peak, 1, places=4)
                self.assertAlmostEqual(resting, math.sqrt(.0002))
                for row in rows:
                    row.update(source="SDL_live", phase="sdl_0", device_id="53")
                check_stick(rows, side)

    def test_recorded_camera_rate(self):
        for dt in (.02, .08):
            rows = sweep("right", min(dt, .05))
            rows += [rows[-1]] * (round(5 / dt) - len(rows) + 1)
            rows = [dict(row, step=str(i), elapsed_us=str(round(i * dt * 1e6)))
                    for i, row in enumerate(rows)]
            check_stick(rows, "right")
            # A plausible but halved camera speed used to fit an inferred dt.
            for row in rows:
                for key in ("yaw_deg", "pitch_deg"):
                    row[key] = str(float(row[key]) / 2)
            with self.assertRaisesRegex(ValueError, "camera"):
                check_stick(rows, "right")

    def test_invalid_output(self):
        for side, i, key, value in (
            ("left", 3, "move_x", "1"), ("left", 3, "ry", ".17"),
            ("left", 1, "lx", "nan"), ("left", 2, "start", "1"),
            ("left", 1, "session_wheel", "1"), ("left", 1, "lt", ".5"),
            ("right", 2, "pitch_deg", "-1"), ("right", 3, "yaw_deg", ".02"),
            ("right", 3, "pitch_deg", "nan"), ("right", 4, "yaw_deg", "10"),
            ("right", 2, "rx", "1.1"), ("right", 2, "pitch_deg", "0"),
            ("right", 4, "device_id", "3"), ("right", 0, "session_paused", "1"),
        ):
            with self.subTest(key=key), self.assertRaises(ValueError):
                rows = sweep(side)
                rows[i][key] = value
                check_stick(rows, side)

    def test_order_and_partial_travel(self):
        for indices in ([0, *range(2, 12)], [0, 1, *range(10, 1, -1), 11],
                        [*range(10), 11], [*range(11)], [*range(1, 12)]):
            rows = sweep("left")
            bad = [dict(rows[i], step=str(n)) for n, i in enumerate(indices)]
            with self.subTest(indices=indices), self.assertRaises(ValueError):
                check_stick(bad, "left")

    def test_same_endpoint(self):
        left, right = sweep("left"), sweep("right")
        for row in right:
            row.update(phase="slot_2", device_id="2")
        with patch("check_sticks.read_rows", side_effect=[left, right]), \
                self.assertRaisesRegex(ValueError, "different backend"):
            check_files("left.csv", "right.csv")


if __name__ == "__main__":
    unittest.main()
