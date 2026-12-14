"""Synthetic parser and instruction tests only. No game files or execution."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
from unittest import TestCase, main
from unittest.mock import Mock, patch

import pefile

import clip_image as check


def header_sample():
    """One artificial section with a distinct raw offset and a virtual tail."""
    data = bytearray(0x400)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 0x3C, 0x80)
    struct.pack_into('<4sHHIIIHH', data, 0x80, b'PE\0\0', 0x14C, 1, 0x3B33887F,
                     0, 0, 0xE0, 0x102)
    struct.pack_into('<H', data, 0x98, 0x10B)
    struct.pack_into('<III', data, 0x98+28, 0x400000, 0x1000, 0x200)
    struct.pack_into('<II', data, 0x98+56, 0x3B2000, 0x200)
    struct.pack_into('<8sIIII12xI', data, 0x178, b'.test', 0x400, 0x1000,
                     0x200, 0x200, 0x60000020)
    data[0x220:0x224] = b'test'
    return bytes(data)


class ImageTests(TestCase):
    def test_private_build_when_available(self):
        if not check.DEFAULT.is_file():
            self.skipTest('Private December image absent')
        out = StringIO()
        with redirect_stdout(out):
            self.assertEqual(check.main(['--trace']), 0)
        report = out.getvalue()
        self.assertNotIn('Undecoded tail', report)
        self.assertIn('ZF=0\nNo modelled path', report)
        self.assertIn('ZF=1 (published flag)\n00528DB3  xor     ebx, ebx', report)

    def test_recorded_build(self):
        baseline = (check.ROOT / 'baseline.py').read_text(encoding='utf-8')
        self.assertIn(f"BUILD = '{check.SHA256}'", baseline)
        plan = (check.ROOT / 'STABILITY-PLAN.md').read_text(encoding='utf-8')
        self.assertIn(f'PrimalPrey.exe is {check.LENGTH:,} bytes', plan)
        self.assertIn(check.SHA256, plan)

    def test_missing_and_wrong_size_never_parsed(self):
        with patch.object(pefile, 'PE') as parse:
            for path in (Path(__file__), Path(__file__) / 'missing'):
                out = StringIO()
                with redirect_stdout(out):
                    self.assertEqual(check.main([str(path)]), 1)
                self.assertIn('Static check incomplete', out.getvalue())
            parse.assert_not_called()

    def test_wrong_digest(self):
        path = Mock()
        path.is_file.return_value = True
        path.stat.return_value.st_size = check.LENGTH
        path.read_bytes.return_value = bytes(check.LENGTH)
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            check.read_build(path)

    def test_file_mapping_and_metadata(self):
        data = header_sample()
        with pefile.PE(data=data, fast_load=True) as pe:
            check.check_header(pe)
            self.assertEqual(check.read_va(pe, data, 0x401020, 4, code=True), b'test')
            for va, n in [(0x4011FF, 2), (0x401200, 1), (0x402000, 1), (0x401020, 0)]:
                with self.assertRaises(ValueError):
                    check.read_va(pe, data, va, n)
            with self.assertRaises(ValueError):
                check.read_va(pe, data[:0x223], 0x401020, 4)
            pe.sections[0].Characteristics = 0x40000040
            with self.assertRaisesRegex(ValueError, 'Expected code'):
                check.read_va(pe, data, 0x401020, 4, code=True)
            pe.OPTIONAL_HEADER.ImageBase += 1
            with self.assertRaisesRegex(ValueError, 'header'):
                check.check_header(pe)

    def test_direct_return(self):
        # Synthetic call from 0x1010 back to 0x1000.
        engine = check.decoder()
        insn = next(engine.disasm(bytes.fromhex('e8 eb ff ff ff'), 0x1010))
        self.assertTrue(check.direct_call(insn, 0x1000))
        self.assertFalse(check.direct_call(insn, 0x1001))
        jump = next(engine.disasm(bytes.fromhex('e9 eb ff ff ff'), 0x1010))
        self.assertFalse(check.direct_call(jump, 0x1000))

    def test_flags_distinguish_read_and_write(self):
        # Synthetic CMP, JE, XOR, MOV. JE consumes the earlier ZF.
        data = bytes.fromhex('39 c0 74 02 31 db 8b 12')
        writers = [i.mnemonic for i in check.decoder().disasm(data, 0x1000)
                   if check.may_change_zf(i)]
        self.assertEqual(writers, ['cmp', 'xor'])

    def test_edge_operand_checks(self):
        # Invented operand examples with an arbitrary immediate. These are
        # unit inputs to a decoder, never assembled into an image or run.
        engine = check.decoder()
        def sample(first='8b 55 04', middle='bd 01 02 03 04', last='8b 12'):
            return list(engine.disasm(bytes.fromhex(first + middle + last), 0x528DC2))

        self.assertEqual(len(check.check_edge(sample())), 3)
        for changed in (sample(first='8b 55 08'), sample(first='8b 51 04'),
                        sample(middle='ba 01 02 03 04'), sample(middle='90'),
                        sample(last='8b 02'), sample(last='8b 52 04'), sample(last='')):
            with self.assertRaises(ValueError):
                check.check_edge(changed)


if __name__ == '__main__':
    main()
