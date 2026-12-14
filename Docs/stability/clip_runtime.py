"""Inspect the matching EVE x86 conversion statically, without loading the DLL."""
import argparse
import hashlib
from pathlib import Path

import capstone
import pefile

from clip_projection import signed_low, x_spills
from clip_replay import POINTS

REFERENCE = 'ee42755429a48f9101d014bfb0e6b9a8c639d28eebe954db928476d38271fc63'


def check(data):
    if hashlib.sha256(data).hexdigest() != REFERENCE:
        raise ValueError('Local DLL differs from reviewed EVE image')
    with pefile.PE(data=data) as pe:
        info = pe.VS_FIXEDFILEINFO[0]
        identity = (pe.FILE_HEADER.Machine, pe.FILE_HEADER.TimeDateStamp,
                    pe.OPTIONAL_HEADER.SizeOfImage, pe.OPTIONAL_HEADER.CheckSum,
                    info.FileVersionMS, info.FileVersionLS)
        if identity != (0x14C, 0xACFF24F7, 0xC7000, 0xD0390, 7 << 16, (26100 << 16) | 9711):
            raise ValueError('Different runtime metadata')
        entry, = (s for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name == b'_ftol')
        if entry.forwarder or entry.address != 0xA0B30:
            raise ValueError('Review conversion entry')
        code = pe.get_data(entry.address, 0x27)
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    instructions = list(decoder.disasm(code, entry.address))
    if ([i.mnemonic for i in instructions] !=
            'push mov add wait fnstcw wait mov or mov fldcw fistp fldcw mov mov leave ret'.split()
            or instructions[7].op_str != 'ah, 0xc'
            or instructions[10].op_str != 'qword ptr [ebp - 0xc]'
            or instructions[12].op_str != 'eax, dword ptr [ebp - 0xc]'
            or instructions[13].op_str != 'edx, dword ptr [ebp - 8]'):
        raise ValueError('Unexpected conversion path')
    return instructions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path)
    args = parser.parse_args()
    print('Verified')
    try:
        instructions = check(args.dll.read_bytes())
    except (OSError, ValueError, pefile.PEFormatError, capstone.CsError) as exc:
        print('Not verified')
        print(exc)
        print('Assumptions')
        print('Requires the reviewed x86 file on EVE.')
        return 1
    print('EVE disk image matches the archived runtime metadata')
    for op in instructions:
        print(f'{op.address:08X}', op.mnemonic, op.op_str)
    for negative in (False, True):
        values = [signed_low(n) for n, bits in x_spills(negative)]
        if values != [x for x, y in POINTS]:
            raise ValueError('Conversion mismatch')
        print('Negative' if negative else 'Positive', 'scale low dwords match the captured X triple')
    print('Not verified')
    print('The loaded import cell, live implementation and pre-conversion inputs are absent.')
    print('Assumptions')
    print('Same implementation and ordinary finite x87 inputs. This is a feasibility check.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
