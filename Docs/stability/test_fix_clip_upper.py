"""Emulated checks for the upper X clip pointer fix. No game execution."""
import hashlib
import random
import struct
import tempfile
from pathlib import Path
from unittest import TestCase, skipUnless

from Docs.stability import fix_clip_upper as fix

try:
    from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EIP, UC_X86_REG_ESP
except ImportError:  # pragma: no cover - optional emulator
    Uc = None

try:
    import capstone
except ImportError:  # pragma: no cover - optional decoder
    capstone = None

EXE = fix.DEFAULT
HAVE_EXE = EXE.is_file()
IMAGE = EXE.read_bytes() if HAVE_EXE else b''
OBJ, STACK, SENTINEL = 0x10000000, 0x1A0000, 0x00DEAD00
# December layout: adjacent point-pointer slots, then the caller's saved EDI.
SLOT1, SLOT2, BESIDE = 0x1AF78C, 0x1AF790, 0x1AF794
POINT1, POINT2, POINT0 = 0x1AF820, 0x1AF828, 0x1AF818
DECEMBER = ((0x7F36A300, 0x4074B700), (0x80222100, 0x4224AB00))


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def sar(v):
    return s32(v) >> 1


def bisect(lo, hi, target):
    for _ in range(64):
        mid = (sar(lo[0] + hi[0]), sar(lo[1] + hi[1]))
        if mid[0] == target:
            return mid
        if mid[0] < target:
            lo = mid
        else:
            hi = mid
    raise RuntimeError('no convergence')


def reference(p1, p2, limit):
    """Intended helper: returns (accepted, endpoint for slot 1, slot 2, flags)."""
    p1, p2 = tuple(map(s32, p1)), tuple(map(s32, p2))
    order = 1 if p1[0] >= p2[0] else 0
    low, high = (p2, p1) if order else (p1, p2)
    if low[0] > limit or high[0] < 0:
        return 0, None, None, 0
    flags = 0
    if low[0] <= 0:
        low = high if high[0] == 0 else bisect(low, high, 0)
        flags = order ^ 1
    if high[0] >= limit:
        high = high if high[0] == limit else bisect(low, high, limit)
        flags |= order
    return 1, *((high, low) if order else (low, high)), flags


def emulate(image, p1, p2, limit, beside=0x260):
    mu = Uc(UC_ARCH_X86, UC_MODE_32)
    start, end = fix.HELPER
    at = fix.offset(image, start, end - start)
    mu.mem_map(start & ~0xFFF, 0x1000)
    mu.mem_write(start, bytes(image[at:at + end - start]))
    mu.mem_map(0x792000, 0x1000)
    mu.mem_map(OBJ, 0x5000)
    mu.mem_write(OBJ + 0x4024, struct.pack('<i', limit))
    mu.mem_map(STACK, 0x10000)
    for address, point in ((POINT1, p1), (POINT2, p2), (POINT0, (5, 6))):
        mu.mem_write(address, struct.pack('<II', *(v & 0xFFFFFFFF for v in point)))
    mu.mem_write(SLOT1 - 4, struct.pack('<IIII', POINT0, POINT1, POINT2, beside))
    esp = 0x1AF700
    mu.mem_write(esp, struct.pack('<III', SENTINEL, SLOT1, SLOT2))
    mu.reg_write(UC_X86_REG_ESP, esp)
    mu.reg_write(UC_X86_REG_ECX, OBJ)
    try:
        mu.emu_start(start, SENTINEL, count=100000)
    except UcError:
        return 'fault', mu.reg_read(UC_X86_REG_EIP)
    read = lambda a: struct.unpack('<I', mu.mem_read(a, 4))[0]
    pair = lambda a: (s32(read(a)), s32(read(a + 4)))
    eax = mu.reg_read(UC_X86_REG_EAX)
    if not eax:
        return 0, None, None, 0
    return eax, pair(read(SLOT1)), pair(read(SLOT2)), read(OBJ + 0x402C)


def cases(seed, count):
    rng = random.Random(seed)
    for _ in range(count):
        limit = rng.choice((15, 31, 63, 127, 255))
        def coord():
            kind = rng.random()
            if kind < 0.6:
                return rng.randint(-2 * limit, 3 * limit)
            if kind < 0.7:
                return rng.choice((0, limit, limit - 1, limit + 1))
            return rng.randint(-2**31, 2**31 - 1)
        yield (coord(), rng.randint(-2**31, 2**31 - 1)), (coord(), rng.randint(-2**31, 2**31 - 1)), limit


class PatchTableTests(TestCase):
    def test_replacements_keep_length_and_site_boundaries(self):
        for va, old, new, _ in fix.SITES:
            self.assertEqual(len(old), len(new))
            self.assertTrue(fix.HELPER[0] <= va and va + len(old) <= fix.HELPER[1])
        (a, old, _, _), (b, _, _, _) = fix.SITES
        self.assertLessEqual(a + len(old), b)

    def test_reference_matches_published_lower_clip(self):
        ok, first, second, flags = reference(*DECEMBER, 127)
        self.assertEqual(ok, 1)
        self.assertEqual(second, (0, s32(0xC1A00E99)))
        self.assertEqual(first[0], 127)
        self.assertEqual(flags, 1)

    def test_reference_rejects_wholly_outside_edges(self):
        self.assertEqual(reference((200, 0), (128, 0), 127)[0], 0)
        self.assertEqual(reference((-1, 0), (-5, 0), 127)[0], 0)

    @skipUnless(capstone, 'capstone not installed')
    def test_replacement_reads_y_inside_the_pointed_pair(self):
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        text = [' '.join((i.mnemonic, i.op_str)) for va, _, new, _ in fix.SITES
                for i in md.disasm(new, va)]
        self.assertIn('mov edx, dword ptr [ebp]', text)
        self.assertEqual(text.count('mov edx, dword ptr [edx + 4]'), 2)
        self.assertNotIn('mov edx, dword ptr [ebp + 4]', text)
        self.assertNotIn('mov edx, dword ptr [ecx + 4]', text)
        self.assertIn('mov dword ptr [0x792d60], edi', text)
        self.assertIn('mov dword ptr [0x792d64], edx', text)
        self.assertIn('mov ebp, 0x792d48', text)
        self.assertIn('mov esi, 0x792d60', text)


class WriteGuardTests(TestCase):
    def test_refuses_installed_and_source_folders(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = Path(tmp) / 'Primal Prey'
            game.mkdir()
            source = game / 'PrimalPrey.exe'
            source.write_bytes(b'MZ')
            for target in (source, game / 'Patched.exe', game / 'sub' / 'PrimalPrey.exe'):
                with self.assertRaises(PermissionError):
                    fix.write_copy(source, target, protected=())
            other = Path(tmp) / 'other'
            with self.assertRaises(PermissionError):
                fix.write_copy(Path(tmp) / 'x' / 'PrimalPrey.exe', other / 'a.exe', protected=(other,))

    def test_refuses_existing_destination_and_wrong_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'src' / 'PrimalPrey.exe'
            source.parent.mkdir()
            source.write_bytes(b'MZ not the game')
            existing = Path(tmp) / 'out' / 'PrimalPrey.exe'
            existing.parent.mkdir()
            existing.write_bytes(b'')
            with self.assertRaises(FileExistsError):
                fix.write_copy(source, existing, protected=())
            with self.assertRaises(ValueError):
                fix.write_copy(source, Path(tmp) / 'new' / 'PrimalPrey.exe', protected=())


@skipUnless(HAVE_EXE, 'original executable not present')
class ImageTests(TestCase):
    def test_installed_build_is_original(self):
        self.assertEqual(hashlib.sha256(IMAGE).hexdigest().upper(), fix.BUILD_SHA256)
        self.assertEqual(fix.status(IMAGE), 'original')

    def test_patch_changes_only_the_two_sites_and_is_idempotent(self):
        patched = fix.patch(IMAGE)
        self.assertEqual(fix.status(patched), 'patched')
        self.assertEqual(fix.patch(patched), patched)
        allowed = set()
        for va, old, _, _ in fix.SITES:
            at = fix.offset(IMAGE, va, len(old))
            allowed.update(range(at, at + len(old)))
        changed = {i for i, (a, b) in enumerate(zip(IMAGE, patched)) if a != b}
        self.assertTrue(changed)
        self.assertLessEqual(changed, allowed)
        self.assertEqual(len(IMAGE), len(patched))

    def test_unknown_bytes_are_refused(self):
        broken = bytearray(IMAGE)
        broken[fix.offset(IMAGE, 0x528DDC)] ^= 0xFF
        self.assertEqual(fix.status(bytes(broken)), 'mixed')
        with self.assertRaises(ValueError):
            fix.patch(bytes(broken))

    def test_write_copy_outside_game_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / 'stage' / 'PrimalPrey.exe'
            digest = fix.write_copy(EXE, target)
            data = target.read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest().upper(), digest)
            self.assertEqual(fix.status(data), 'patched')
        self.assertEqual(fix.status(EXE.read_bytes()), 'original')


@skipUnless(HAVE_EXE and Uc, 'needs the original executable and unicorn')
class EmulationTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = IMAGE
        cls.patched = fix.patch(IMAGE)
        first = bytearray(IMAGE)
        va, old, new, _ = fix.SITES[0]
        at = fix.offset(IMAGE, va, len(old))
        first[at:at + len(new)] = new
        cls.first_only = bytes(first)

    def test_december_edge_faults_on_original_at_published_pc(self):
        self.assertEqual(emulate(self.original, *DECEMBER, 127), ('fault', 0x528DCA))

    def test_december_edge_is_clipped_by_fixed_helper(self):
        result = emulate(self.patched, *DECEMBER, 127)
        self.assertEqual(result, reference(*DECEMBER, 127))
        self.assertEqual(result[2], (0, s32(0xC1A00E99)))

    def test_increasing_order_moves_fault_to_second_site_without_full_fix(self):
        p1, p2 = DECEMBER[1], DECEMBER[0]
        self.assertEqual(emulate(self.first_only, p1, p2, 127), ('fault', 0x528DDF))
        self.assertEqual(emulate(self.original, p1, p2, 127), ('fault', 0x528DDF))
        self.assertEqual(emulate(self.patched, p1, p2, 127), reference(p1, p2, 127))

    def test_equality_with_limit_still_reads_neighbour_on_original(self):
        # The bad copy runs before the equality exit, so X exactly at the limit is enough.
        self.assertEqual(emulate(self.original, (127, 9), (3, 4), 127), ('fault', 0x528DCA))
        self.assertEqual(emulate(self.patched, (127, 9), (3, 4), 127), reference((127, 9), (3, 4), 127))

    def test_fixed_helper_matches_reference_for_random_edges(self):
        checked = 0
        for p1, p2, limit in cases(20261214, 1500):
            try:
                expected = reference(p1, p2, limit)
            except RuntimeError:
                continue
            self.assertEqual(emulate(self.patched, p1, p2, limit), expected, (p1, p2, limit))
            checked += 1
        self.assertGreater(checked, 1400)

    def test_original_agrees_whenever_upper_clip_is_not_taken(self):
        agreed = taken = 0
        for p1, p2, limit in cases(608, 1500):
            if max(s32(p1[0]), s32(p2[0])) >= limit:
                taken += 1
                continue
            self.assertEqual(emulate(self.original, p1, p2, limit, beside=POINT0),
                             reference(p1, p2, limit))
            agreed += 1
        self.assertGreater(agreed, 300)
        self.assertGreater(taken, 300)

    def test_original_upper_clip_with_readable_neighbour_gives_wrong_y(self):
        p1, p2 = (300, 1000), (10, 20)
        expected = reference(p1, p2, 127)
        result = emulate(self.original, p1, p2, 127, beside=POINT0)
        self.assertNotEqual(result, expected)
        self.assertEqual(result[1][0], expected[1][0])
        self.assertEqual(emulate(self.patched, p1, p2, 127, beside=POINT0), expected)
