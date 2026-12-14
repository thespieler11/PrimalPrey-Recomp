from struct import pack_into
from unittest import TestCase, main

from hunt_queue_storage import BASE, allocation_sites, request


class StorageTests(TestCase):
    def test_override_thresholds_and_common_tail(self):
        sites = [allocation_sites("override", n) for n in (1, 99, 100, 200, 249, 250, 300)]
        self.assertEqual([row[0][0] for row in sites],
                         [0x4fe228]*2+[0x4fe289]*3+[0x4fe2e0]*2)
        for row in sites:
            self.assertEqual(len(row), 8)
            self.assertEqual(row[5][1:], (0x4fe335, 0x4fe33f))
            self.assertEqual(row[6:], sites[0][6:])

    def test_setup_and_restore_have_separate_fixed_paths(self):
        for route in ("setup", "restore"):
            self.assertEqual(allocation_sites(route, 22), allocation_sites(route, 250))
        self.assertNotEqual(allocation_sites("setup", 22), allocation_sites("restore", 22))
        for route, span in (("unknown", 22), ("override", True), ("restore", 0)):
            with self.assertRaises(ValueError):
                allocation_sites(route, span)

    def test_operand_validation(self):
        data = bytearray(24)
        pack_into("<BI", data, 0, 0x68, 120)
        pack_into("<Bi", data, 8, 0xe8, 0x59aace-(BASE+13))
        pack_into("<2sI", data, 16, b"\x89\x86", 0x4728c)
        def decode():
            return request(data, BASE, BASE+8, BASE+16, 0x4728c, 12)
        self.assertEqual(decode(), 10)
        for offset in (0, 1, 8, 9, 16, 18):
            data[offset] ^= 1
            with self.assertRaises(ValueError):
                decode()
            data[offset] ^= 1


if __name__ == "__main__":
    main()
