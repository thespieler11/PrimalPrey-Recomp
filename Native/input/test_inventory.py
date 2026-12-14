"""Synthetic data only. No game files or local config paths required."""
import hashlib
import json
import unittest
from unittest.mock import Mock, patch

from binding_inventory import bindings, inventory
import check_layout as layout


def fixture():
    lines = [b"private_setting 123\r\n", b"// bind ignored\n"]
    for key in layout.KEYS:
        first = "shared" if key in ("return", "mouse1") else "dummy " + key
        second = "opaque" if key == "mouse2" else ""
        lines.append(f'bind {key} "{first}" "{second}"\r\n'.encode())
    return b"".join(lines)


def synthetic_inventory(data):
    digest = hashlib.sha256(data).hexdigest().upper()
    cfg = Mock(spec=["read_bytes"])
    cfg.read_bytes.return_value = data
    with patch.object(layout, "DIGEST", digest):
        result = inventory(cfg)
    cfg.read_bytes.assert_called_once_with()
    return result


class InventoryTests(unittest.TestCase):
    def test_join(self):
        data = fixture()
        doc = synthetic_inventory(data)
        self.assertEqual(len(doc["bindings"]), 37)
        self.assertEqual(doc["bindings"][0]["line"], 3)
        self.assertEqual(doc["identical_quoted_fields"], [["return", "mouse1"]])
        self.assertEqual(doc["shared_session_outputs"], {"Primary": ["return", "mouse1"]})
        self.assertEqual(doc["nonempty_additional_fields"], ["mouse2"])
        self.assertEqual(doc["session_ids_for_review"], layout.OUTPUTS[16:])
        self.assertEqual(doc["bindings"][11]["quoted_fields"], ["dummy mouse2", "opaque"])
        self.assertNotIn("private_setting", json.dumps(doc))
        self.assertEqual(b"".join(r["raw_line"].encode("latin1") for r in doc["bindings"]),
                         data[data.index(b"bind w"):])

    def test_opaque_fields(self):
        data = b'\tbind  x\t"a \\"quote\\" \xff" "" "three"  locked\r\nbind x "next"'
        rows = list(bindings(data))
        self.assertEqual([r["original_input"] for r in rows], ["x", "x"])
        self.assertEqual(rows[0]["quoted_fields"], ['a \\"quote\\" \xff', "", "three"])
        self.assertEqual(rows[0]["suffix"], "  locked")
        restored = json.loads(json.dumps(rows, ensure_ascii=True))
        self.assertEqual("".join(r["raw_line"] for r in restored).encode("latin1"), data)

    def test_fail_closed(self):
        cfg = Mock()
        cfg.read_bytes.return_value = fixture()
        with self.assertRaisesRegex(ValueError, "Unreviewed"):
            inventory(cfg)
        for bad in (b'bind x "unfinished', b'bind x "ok" "oops', b'bind x', b'bind "x" "a"',
                    b'bind', b'bind x unquoted "value"'):
            with self.subTest(line=bad), self.assertRaises(ValueError):
                list(bindings(bad))
        for bad in (fixture().replace(b"bind w", b"bind s"), fixture() + b'bind w "extra"',
                    fixture().replace(b"bind w", b"other w")):
            with self.assertRaisesRegex(ValueError, "coverage"):
                synthetic_inventory(bad)


if __name__ == "__main__":
    unittest.main()
