"""Negative controls for the offline Steam layout and source ledger."""
from contextlib import redirect_stdout
import hashlib
import io
import unittest

from unittest.mock import Mock

from inspect_chords import inspect, main as inspect_copy
from check_layout import STAGE, check_bindings, check_candidate, mappings, validate


class LayoutTests(unittest.TestCase):
    layout = (STAGE / "PrimalPrey_Gamepad.vdf").read_text(encoding="utf8")
    ledger = (STAGE / "bindings.csv").read_text(encoding="utf8")

    def test_staged_files(self):
        validate(mappings(self.layout))
        check_bindings(io.StringIO(self.ledger))

    def test_private_copy(self):
        renumbered = self.layout.replace('"7"', '"71"').replace('"Default"', '"Personal"')
        data = renumbered.replace("\n", "\r\n").encode("utf-8-sig")
        self.assertEqual(check_candidate(data), hashlib.sha256(data).hexdigest())
        with self.assertRaises(ValueError):
            validate(mappings(renumbered))

    def test_private_copy_refuses_unverified_sources(self):
        for original, replacement in (
            ('"7" "switch active"', '"71" "switch active"'),
            ('"7" "switch active"', '"7" "dpad active"'),
            ('"7"', '"07"'),
            ('"button_a"', '"button_x"'),
            ('"xinput_button select"', '"xinput_button start"'),
            ('"switch active"', '"switch inactive"'),
            ('"name" "Default"', '"name" "Personal" "layer" {}'),
            ('"game" "Primal Prey"', '"game" "Primal\x00Prey"'),
        ):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                check_candidate(self.layout.replace(original, replacement).encode())

    def test_candidate_diagnostic_even_for_duplicate_command(self):
        for hint in ("SHOW_KEYBOARD", "mouse_button", "key_press", "chord", "Long_Press",
                     "Double_Press", "xinput_button GUIDE", "joystick_mouse"):
            text = self.layout.replace('"xinput_button select"',
                                       f'"xinput_button select" "binding" "{hint} personal"')
            line = text[:text.index(hint)].count("\n") + 1
            with self.subTest(hint=hint), self.assertRaises(ValueError) as caught:
                check_candidate(text.encode())
            self.assertIn(f"{hint.upper()} on line {line}", str(caught.exception))
            self.assertNotIn("personal", str(caught.exception))

    def test_chord_copy(self):
        self.assertEqual(inspect(self.layout.encode()), (16, []))
        for button in ("button_escape", "button_menu", "button_x"):
            text = self.layout.replace('"button_menu"', f'"{button}"')
            text = text.replace('"Full_Press"', '"Long_Press"').replace(
                '"xinput_button select"', '"xinput_button select" "binding" "controller_action show_keyboard private"')
            line = text[:text.index("show_keyboard")].count("\n") + 1
            data = text.replace("\n", "\r\n").encode("utf-8-sig")
            self.assertEqual(inspect(data), (17, [(line, button, "long_press", "SHOW_KEYBOARD")]))
            with self.assertRaises(ValueError):
                check_candidate(data)  # never relax the strict per-game check

    def test_select_start_trace(self):
        def run(layout, code):
            path = Mock()
            path.read_bytes.return_value = layout.replace("\n", "\r\n").encode("utf-8-sig")
            output = io.StringIO()
            with redirect_stdout(output):
                self.assertEqual(inspect_copy(path, show_pair=True), code)
            path.read_bytes.assert_called_once_with()
            self.assertNotIn("PRIVATE", output.getvalue())
            return output.getvalue()

        result = run(self.layout, 0)
        for source, output in (("button_menu", "select"), ("button_escape", "start")):
            line = self.layout[:self.layout.index('"xinput_button ' + output + '"')].count("\n") + 1
            self.assertIn(f"line {line} {source} full_press output {output} expected", result)
        for old, new, why in (
            ('"button_menu"', '"PRIVATE"', "found 0"),
            ('"xinput_button select"', '"xinput_button start"', "button_menu full_press output start review"),
            ('"xinput_button start"', '"PRIVATE action"', "button_escape full_press output other review"),
            ('"xinput_button start"', '"xinput_button start" "binding" "PRIVATE"', "found 2"),
            ('"xinput_button select"', '"xinput_button select" "binding" "xinput_button select"', "found 2"),
            ('"Full_Press"', '"Chorded_Press"', "button_menu chorded_press"),
            ('"Full_Press"', '"PRIVATE"', "button_escape unknown"),
            ('"xinput_button X"', '"XINPUT_BUTTON SELECT, PRIVATE"', "button_x full_press output select review"),
            ('"xinput_button Y"', '"controller_action SHOW_KEYBOARD PRIVATE"', "SHOW_KEYBOARD")
        ):
            with self.subTest(new=new):
                self.assertIn(why, run(self.layout.replace(old, new), 2))

    def test_hidden_pair_properties_and_inactive_switches(self):
        for source, output in (("button_menu", "select"), ("button_escape", "start")):
            head, rest = self.layout.split('"' + source + '"', 1)
            for field in ('"command" "controller_action SHOW_KEYBOARD PRIVATE"',
                          '"settings" { "value" "key_press PRIVATE" }',
                          '"bindings" { "0" "xinput_button start" }',
                          '"bindings" { "alternate" "PRIVATE" }', ''):
                extra = '"Long_Press" { ' + field + ' }'
                data = (head + '"' + source + '"' + rest.replace('"Full_Press"', extra + '\n"Full_Press"', 1))
                path = Mock()
                path.read_bytes.return_value = data.encode()
                out = io.StringIO()
                with self.subTest(source=source, field=field), redirect_stdout(out):
                    self.assertEqual(inspect_copy(path, show_pair=True), 2)
                self.assertNotIn("PRIVATE", out.getvalue())
                self.assertIn(f"{source} full_press output {output} expected", out.getvalue())
                if "command" in field:
                    _, hits = inspect(path.read_bytes.return_value)
                    line = data[:data.index("SHOW_KEYBOARD")].count("\n") + 1
                    self.assertEqual(hits, [(line, source, "long_press", "SHOW_KEYBOARD")])
                if "settings" in field:
                    self.assertIn("long_press KEY_PRESS", out.getvalue())
                if '"0"' in field:
                    self.assertIn("long_press output start review", out.getvalue())
        for old, new in [("switch active", "switch inactive"), ('"id" "7"', '"id" "17"'),
                         ('"Full_Press"', '"Full_Press" {} "Full_Press"'),
                         ('"Default"', '"Private name" "layer" {}')]:
            path = Mock()
            path.read_bytes.return_value = self.layout.replace(old, new).encode()
            self.assertEqual(inspect(path.read_bytes.return_value), (16, []))
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(inspect_copy(path, show_pair=True), 2)
            self.assertIn("seven-source contract", out.getvalue())
            self.assertNotIn("Private name", out.getvalue())

    def test_chord_commands_outside_binding_values(self):
        # Locate text in a nonstandard global layout without assuming the
        # file format or the current activation of any proposed command.
        for snippet, keyword in (
            ('"settings" { "extra" "controller_action SHOW_KEYBOARD PRIVATE" }', "SHOW_KEYBOARD"),
            ('"settings" { "SHOW_KEYBOARD"\n "PRIVATE" }', "SHOW_KEYBOARD"),
            ('"settings" { "SHOW_KEYBOARD" {} }', "SHOW_KEYBOARD"),
            ('"command" "controller_action SHOW_KEYBOARD PRIVATE"', "SHOW_KEYBOARD"),
            ('"layer" { "command" "mouse_button PRIVATE" }', "MOUSE_BUTTON"),
            ('"layer" { "extra" "key_press PRIVATE" }', "KEY_PRESS"),
            ('"layer" { "command" "xinput_button   GUIDE PRIVATE" }', "XINPUT_BUTTON GUIDE"),
        ):
            text = self.layout.replace('"mode" "switches"', '"mode" "switches"\n' + snippet)
            position = text.index(snippet) + snippet.upper().index(keyword.split()[0])
            expected = text[:position].count("\n") + 1
            path = Mock()
            path.read_bytes.return_value = text.replace("\n", "\r\n").encode("utf-8-sig")
            out = io.StringIO()
            with self.subTest(snippet=snippet), redirect_stdout(out):
                self.assertEqual(inspect_copy(path), 2)
                self.assertIn(f"line {expected} unknown unknown {keyword}", out.getvalue())
                self.assertNotIn("PRIVATE", out.getvalue())
        text = self.layout.replace(
            '"xinput_button select"', '"xinput_button select"\n"show_keyboard"\n"PRIVATE"')
        line = text[:text.index("show_keyboard")].count("\n") + 1
        self.assertEqual(inspect(text.encode()), (16, [(line, "button_menu", "full_press", "SHOW_KEYBOARD")]))
        for key in ("name", "title", "description", "game"):
            text = self.layout.replace(f'"{key}" "', f'"{key}" "SHOW_KEYBOARD PRIVATE ')
            self.assertEqual(inspect(text.encode()), (16, []))

    def test_keyboard_and_mouse_text_in_other_modes(self):
        for hint, token in (
            ("mouse", "MOUSE"), ("mouse_region", "MOUSE"), ("gyro_mouse", "MOUSE"),
            ("mouse_wheel", "MOUSE"), ("relative_mouse", "MOUSE"), ("show keyboard", "KEYBOARD"),
            ("virtual_keyboard", "KEYBOARD"), ("toggle_KEYBOARD", "KEYBOARD"),
        ):
            for old in ('"xinput_button select"', '"xinput_button start"', '"joystick_move"'):
                text = self.layout.replace(old, f'"{hint} PRIVATE"', 1)
                number = text[:text.index(hint)].count("\n") + 1
                data = text.replace("\n", "\r\n").encode("utf-8-sig")
                path = Mock()
                path.read_bytes.return_value = data
                out = io.StringIO()
                with self.subTest(hint=hint, old=old), redirect_stdout(out):
                    self.assertEqual(inspect_copy(path), 2)
                    self.assertIn(f"line {number} ", out.getvalue())
                    self.assertIn(token, out.getvalue())
                    self.assertNotIn("PRIVATE", out.getvalue())
                    with self.assertRaisesRegex(ValueError, f"{token} on line {number}") as error:
                        check_candidate(data)
                    self.assertNotIn("PRIVATE", str(error.exception))
        for key in ("name", "title", "description", "game"):
            text = self.layout.replace(f'"{key}" "', f'"{key}" "keyboard and mouse PRIVATE ')
            self.assertEqual(inspect(text.encode()), (16, []))
            check_candidate(text.encode())

    def test_chord_privacy_and_format(self):
        text = self.layout.replace('"button_menu"', '"personal name"').replace(
            '"xinput_button select"', '"key_press PRIVATE" "binding" "mouse_button LEFT"')
        text = text.replace('"Primal Prey"', '"SHOW_KEYBOARD in a title"')
        count, hits = inspect(text.encode())
        self.assertEqual(count, 17)
        self.assertEqual([h[1:] for h in hits], [("unknown", "full_press", cmd)
                                                for cmd in ("KEY_PRESS", "MOUSE_BUTTON")])
        for bad in ('"controller_mappings" {}', '"private" {}', text + '}', text + ' "key"',
                    text + '\0', text + ' "key" "value"', text + ' // comment'):
            with self.assertRaises(ValueError):
                inspect(bad.encode())

    def test_output_mutations(self):
        for original in ("select", "start", "A", "JOYSTICK_RIGHT", "TRIGGER_LEFT"):
            for output in ("controller_action SHOW_KEYBOARD", "key_press TAB",
                           "mouse_button LEFT", "xinput_button GUIDE", "xinput_button B"):
                with self.subTest(original=original, output=output):
                    changed = self.layout.replace("xinput_button " + original, output)
                    self.assertNotEqual(changed, self.layout)
                    with self.assertRaises(ValueError):
                        validate(mappings(changed))

    def test_extra_commands_and_axis_changes(self):
        for original, replacement in (
            ('"Full_Press"', '"Long_Press" {} "Full_Press"'),
            ('"activators"', '"chord" "select" "activators"'),
            ('"binding"', '"binding" "controller_action SHOW_KEYBOARD" "binding"'),
            ('"joystick_move"', '"joystick_mouse"'),
            ('"output_trigger" "1"', '"output_trigger" "2"'),
            ('"id" "3"', '"id" "4"'),
            ('"switch active"', '"switch inactive"'),
            ('"title" "Primal Prey - Controller only"', '"title" {"binding" "key_press A"}'),
            ('"controller_mappings"', '"controller_mappings" "bad" "controller_mappings"'),
            ('"button_menu"', '"button_guide"'),
            ('"button_escape"', '"button_menu"'),
            ('"Default"', '"Default" "layer" {}'),
            ('"group"', '"group" "bad" "group"'),
        ):
            with self.subTest(original=original):
                changed = self.layout.replace(original, replacement, 1)
                self.assertNotEqual(changed, self.layout)
                with self.assertRaises(ValueError):
                    validate(mappings(changed))
        for suffix in ('}', '"', 'unquoted', '"key" {'):
            with self.assertRaises(ValueError):
                mappings(self.layout + suffix)

    def test_ledger_drift(self):
        for original, replacement in (("w,", "s,"), ("tab,Select", "tab,Start"),
                                      ("RT shared primary", "LT secondary"),
                                      ("lctrl,B", "lctrl,"), ("mapper", "proposed"),
                                      ("LB held + radial slot 1", "RB held + radial slot 1"),
                                      ("session", "mapper"), ("r,X", "r,Y"),
                                      ("esc,Start", "esc,Start,extra"),
                                      ("Mission", "Pause"), ("Slot10", "Slot1"),
                                      ("move.up", "look.up"), ("LegacyN", "LegacyB")):
            with self.subTest(original=original):
                with self.assertRaises(ValueError):
                    check_bindings(io.StringIO(self.ledger.replace(original, replacement, 1)))


if __name__ == "__main__":
    unittest.main()
