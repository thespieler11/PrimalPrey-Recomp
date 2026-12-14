"""Inspect the matching EVE x86 conversion statically, without loading the DLL."""
import argparse
import hashlib
from pathlib import Path

import capstone
import pefile

from clip_projection import signed_low, x_spills
from clip_replay import POINTS

REFERENCE = 'ee42755429a48f9101d014bfb0e6b9a8c639d28eebe954db928476d38271fc63'
MFC_REFERENCE = '893811154ddef2f99c2e91ccc46c942243afb64573a079d64852348306545194'


def allocation(crt, mfc):
    """Check the successful mode-one path only. Never load either image."""
    if (hashlib.sha256(crt).hexdigest() != REFERENCE
            or hashlib.sha256(mfc).hexdigest() != MFC_REFERENCE):
        raise ValueError('Unreviewed allocation runtime')

    def imports(pe):
        return {(lib.dll.lower(), i.name): i.address for lib in pe.DIRECTORY_ENTRY_IMPORT
                for i in lib.imports}

    def path(pe, blocks):
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        for start, end in blocks:
            ops = list(decoder.disasm(pe.get_data(start, end-start), start))
            if not ops or ops[-1].address+ops[-1].size != end:
                raise ValueError('Incomplete allocation block')
            yield from ops

    with pefile.PE(data=mfc) as pe:
        entry, = (s for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.ordinal == 823)
        if (entry.forwarder or entry.address != 0x2D4A0
                or imports(pe).get((b'msvcrt.dll', b'malloc')) != 0x1011AA44):
            raise ValueError('Review MFC allocation entry')
        wrapper = list(path(pe, [(0x2D4A0, 0x2D4BE), (0x2D4F3, 0x2D4FA)]))
        search, = (s for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.ordinal == 2761)
        if search.forwarder or search.address != 0x32310:
            raise ValueError('Review MFC child list search')
        lookup = list(path(pe, [(0x32310, 0x32339)]))
        reads = {i.address: i.mnemonic+' '+i.op_str for i in lookup}
        expected_search = {0x3231C: 'lea eax, [ecx + 4]', 0x3231F: 'mov eax, dword ptr [eax]',
                           0x32328: 'cmp dword ptr [eax + 8], ecx', 0x3232B: 'je 0x32335',
                           0x3232D: 'mov eax, dword ptr [eax]', 0x32331: 'jne 0x32328',
                           0x32333: 'xor eax, eax'}
        if any(reads.get(k) != v for k, v in expected_search.items()):
            raise ValueError('Review MFC child list comparison')
    with pefile.PE(data=crt) as pe:
        entry, = (s for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name == b'malloc')
        if (entry.forwarder or entry.address != 0x48A30 or imports(pe).get(
                (b'api-ms-win-core-heap-l1-1-0.dll', b'HeapAlloc')) != 0x100C013C):
            raise ValueError('Review CRT allocation entry')
        malloc = list(path(pe, [(0x48A30, 0x48A3E), (0x48A49, 0x48A61), (0x48A79, 0x48A8A),
                                (0x48AB7, 0x48ACC), (0x48AF6, 0x48AFC), (0x48B10, 0x48B13)]))
    ops = {i.address: i.mnemonic+' '+i.op_str for i in wrapper+malloc}
    expected = {0x2D4AF: 'call dword ptr [0x1011aa44]', 0x2D4BC: 'jne 0x2d4f3',
                0x48A79: 'mov eax, dword ptr [0x100beba4]', 0x48A7E: 'cmp eax, 1',
                0x48A85: 'cmovne eax, esi', 0x48A88: 'jmp 0x48ab7',
                0x48AB7: 'push eax', 0x48AB8: 'push 0', 0x48ABA: 'push dword ptr [0x100bdb68]',
                0x48AC0: 'call dword ptr [0x100c013c]', 0x48ACA: 'jne 0x48af6'}
    if any(ops.get(k) != v for k, v in expected.items()):
        raise ValueError('Review allocation path')
    return wrapper + malloc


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
        draw, = (s for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name == b'rand')
        if draw.forwarder or draw.address != 0x5E300:
            raise ValueError('Review scale draw entry')
        tail = pe.get_data(draw.address+0x18, 9)
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    if [(i.mnemonic, i.op_str) for i in decoder.disasm(tail, draw.address+0x18)] != [
            ('and', 'ecx, 0x7fff'), ('mov', 'eax, ecx'), ('ret', '')]:
        raise ValueError('Review scale draw mask')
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
    parser.add_argument('--mfc', type=Path, help='Also inspect the EVE x86 array allocation path')
    args = parser.parse_args()
    print('Verified')
    try:
        crt = args.dll.read_bytes()
        instructions = check(crt)
        alloc = allocation(crt, args.mfc.read_bytes()) if args.mfc else []
    except (OSError, ValueError, pefile.PEFormatError, capstone.CsError) as exc:
        print('Not verified')
        print(exc)
        print('Assumptions')
        print('Requires the reviewed x86 file on EVE.')
        return 1
    print('EVE disk image matches the archived runtime metadata')
    for op in instructions:
        print(f'{op.address:08X}', op.mnemonic, op.op_str)
    if alloc:
        print('MFC42 ordinal 823 to MSVCRT malloc, mode 1, successful HeapAlloc flags 0')
        print('MFC42 ordinal 2761 compares list node +8 to the requested pointer.')
        for op in alloc:
            print(f'{op.address:08X}', op.mnemonic, op.op_str)
    for negative in (False, True):
        values = [signed_low(n) for n, bits in x_spills(negative)]
        if values != [x for x, y in POINTS]:
            raise ValueError('Conversion mismatch')
        print('Negative' if negative else 'Positive', 'scale low dwords match the captured X triple')
    print('Not verified')
    print('The loaded import cell, live implementation and pre-conversion inputs are absent.')
    if alloc:
        print('Allocation-time selector, prior contents and actual child dimensions are unknown.')
    print('Assumptions')
    print('Same implementation and ordinary finite x87 inputs. This is a feasibility check.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
