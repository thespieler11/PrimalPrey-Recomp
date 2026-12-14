"""Synthetic controls for the alternate submission packet audit."""
from unittest import TestCase

from clip_image import decoder
from clip_records import packet_uses


def trace(hexadecimal, *, required=(), cleanup=None):
    data = bytes.fromhex(hexadecimal)
    ops = list(decoder().disasm(data, 0))
    return packet_uses(ops, len(data), cleanup or {}, required)


class PacketTests(TestCase):
    def test_both_paths_and_overwrite(self):
        # EDI = packet. A conditional jump skips the descriptor store.
        # Replacing EDI ends tracking before the unrelated final store.
        loads, uses = trace('8bbc24 2c010000 7402 8907 8b4704 8bfa 894704')
        self.assertEqual(loads, {0})
        self.assertEqual(uses, {9: ('write', 0), 11: ('read', 4)})

    def test_packet_required_on_every_path(self):
        # One predecessor skips the load. A union of register sets
        # at the join would incorrectly accept this as definite.
        with self.assertRaisesRegex(ValueError, 'Expected packet'):
            trace('7407 8bbc24 2c010000 8907', required=(9,))

    def test_partial_register_must_be_replaced_before_addressing(self):
        prefix = '8b8424 2c010000 dfe0 '  # load EAX, then FNSTSW AX
        with self.assertRaisesRegex(ValueError, 'Partial packet'):
            trace(prefix+'8b08')
        self.assertEqual(trace(prefix+'8bc2 8b08')[1], {})

    def test_argument_offset_during_push_and_cleanup(self):
        # Push a four-byte argument.
        # The synthetic call at 8 targets address 13 and pops that argument.
        code = '50 8bbc24 30010000 e800000000 8b4704'
        self.assertEqual(trace(code, cleanup={'0xd': 4}), ({1}, {13: ('read', 4)}))
        with self.assertRaisesRegex(ValueError, 'stack'):
            trace(code, cleanup={'0xd': 0})

    def test_unreviewed_packet_alias_stops_the_check(self):
        with self.assertRaisesRegex(ValueError, 'Unreviewed packet use'):
            trace('8bbc24 2c010000 8bc7')


class SurfaceTests(TestCase):
    def test_retention_bound_against_exhaustive_small_scans(self):
        from itertools import product
        from incident import minimum_retained

        for root in range(2, 6):
            for child in (1, root+1):
                # A mark can be inherited from before the root scan.
                # Each unmarked prior record can fill at most one gap.
                observed = {}
                for held in product((0, 1), repeat=5):
                    for draw in product((0, 1), repeat=root):
                        slots = list(held) + [0]*6
                        for i, active in enumerate(draw):
                            if active and i != child:
                                slots[slots.index(0)] = 1
                        slot = slots.index(0)
                        if slot <= 5:
                            observed[slot] = min(observed.get(slot, 6), sum(held[:slot]))
                for slot, n in observed.items():
                    self.assertEqual(minimum_retained(root, slot, child), n)

    def test_missing_threshold_is_unknown_and_zero_is_valid(self):
        from incident import surface_history
        lines = surface_history(4, 4, [1, 2, 3, 5], {0x792460: 0}.get)
        self.assertIn('IDs: [5]', lines[1])
        self.assertIn('threshold: 0 ms', lines[2])
        self.assertNotIn('type 1', ' '.join(lines))
        self.assertFalse(surface_history(4, None, [5], None))
