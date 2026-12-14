"""Negative controls for the offline Steam layout and source ledger."""
import hashlib
import io
import unittest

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
