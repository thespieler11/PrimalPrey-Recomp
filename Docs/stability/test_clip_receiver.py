"""Rebuild both receiver loop tails from artificial addresses."""
from struct import pack
from unittest import TestCase

from clip_receiver import receiver_layout, receiver_sample


def simulate(n, branch, src=0x210000, dst=0x330000):
    offset = 0
    for face in range(n):
        ids = dst
        corner = src + offset + 8
        base = face*3
        for _ in range(3):
            ids += 2
            corner += 4
        offset += 32
        dst += 36
    return (ids, corner, offset, dst, base) if branch == 1 else (dst, offset, corner, ids, base)


def sample_data():
    root, parser = 0x10000000, 0x50000000
    words = {0x1AFB04: 0x5131A0, 0x1AFB08: root, 0x1AFB20: root, 0x1AF844: root,
             0x1AF810: parser, 0x1AFAE0: 0, 0x1AFAE4: root, 0x1AFAEC: parser,
             0x79E0C4: 0x5BB840}
    for i, w in enumerate(simulate(2, 2)):
        words[0x1AFAF0+4*i] = w
    data = {a: pack('<I', v) for a, v in words.items()}
    data.update({0x7AE5C0: pack('<f', -399), 0x7AE580: pack('<f', 0.5)})
    return data


class ReceiverTests(TestCase):
    def test_cursor_history_and_cap(self):
        for branch in (1, 2):
            for n in range(1, 484):
                self.assertEqual(receiver_layout(simulate(n, branch)), (branch, n))
            self.assertIsNone(receiver_layout(simulate(484, branch)))
            self.assertIsNone(receiver_layout(simulate(2, branch, dst=0x210000)))
            self.assertIsNone(receiver_layout(simulate(2, branch, src=0x210001)))
            for j in range(5):
                altered = list(simulate(42, branch))
                altered[j] += 1
                self.assertIsNone(receiver_layout(altered))

    def test_require_every_anchor_and_nonzero_output(self):
        data = sample_data()
        def captured(address, size):
            if address not in data:
                raise ValueError('Missing')
            self.assertEqual(size, 4)
            return data[address]
        self.assertEqual(receiver_sample(0x1AF850, captured), (2, 2, -399, 0.5))
        for addr in list(data):
            old = data.pop(addr)
            self.assertIsNone(receiver_sample(0x1AF850, captured))
            data[addr] = old
        for value in (0, 2**-130, float('inf'), float('nan')):
            data[0x7AE580] = pack('<f', value)
            self.assertIsNone(receiver_sample(0x1AF850, captured))

    def test_unique_inverse_only_for_cancellation(self):
        from clip_receiver import invert_receiver
        from clip_projection import f32
        from random import Random

        self.assertEqual(invert_receiver(0.5, -399, 0.5), 200)
        self.assertIsNone(invert_receiver(0.5, -399, f32(0.51)))
        self.assertIsNone(invert_receiver(0.5, -399, 51))
        rng = Random(483)
        for _ in range(5000):
            x = f32(rng.uniform(-10000, 10000))
            scale = f32(2**rng.uniform(-10, 5))
            product = f32(x*scale)
            tx = f32(-product*rng.uniform(0.76, 1.24))
            q = f32(product+tx)
            if q:
                self.assertEqual(invert_receiver(scale, x, q), tx)
