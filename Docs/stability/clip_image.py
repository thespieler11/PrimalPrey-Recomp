"""Read-only static checks for the documented Primal Prey 1.0.0.1 clip fault."""
import argparse
import hashlib
from pathlib import Path
import struct
import sys

import capstone as cs
from capstone.x86_const import (
    X86_EFLAGS_MODIFY_ZF, X86_EFLAGS_RESET_ZF, X86_EFLAGS_SET_ZF,
    X86_EFLAGS_UNDEFINED_ZF, X86_REG_EFLAGS,
    X86_INS_CALL, X86_INS_MOV, X86_OP_IMM, X86_OP_MEM, X86_OP_REG,
    X86_REG_EBP, X86_REG_ECX, X86_REG_EDX,
)
import pefile

from clip_axis import SSE_METHODS
from clip_flags import trace_flags
from clip_lifetime import check_lifetime
from clip_tuple_image import check_tuples
from clip_vector_image import check_vector
from clip_registration import check_registration
from clip_records import (check_alternate, check_records, check_resolver, check_settings,
                          check_stream, check_submission_order)

ROOT = Path(__file__).resolve().parents[2]
DEFAULT = ROOT.parent.parent / 'PP-bin' / 'PrimalPrey.exe'
if not DEFAULT.is_file() and ROOT.parent.name.casefold() == 'pp-lanes':
    # EVE's linked worktrees share the read-only reference installation.
    DEFAULT = ROOT.parent.parent / 'Primal Prey Recomp' / 'Primal Prey' / 'PrimalPrey.exe'
SHA256 = '4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278'
LENGTH = 2240597
BASE = 0x400000

# Static candidates from incident.py and the Mac image review. Runtime receivers are unknown.
TABLES = {
    0x5C52BC: {0x08: 0x5195A0},
    0x5C555C: {0x04: 0x524470, 0x14: 0x525F60, 0x20: 0x524060},
    0x5C5598: {0x14: 0x5263B0},
    0x5C4AE4: {0x04: 0x513A80, 0x14: 0x4E9BD0, 0x18: 0x4E9BE0, 0x1C: 0x4E9910,
               0x20: 0x4E9BA0, 0x28: 0x4DC300, 0x34: 0x4DC8D0, 0x50: 0x4DD8C0,
               0x58: 0x4DDB60, 0x1F0: 0x513A50, 0x200: 0x4E6270, 0x204: 0x4E61A0,
               0x208: 0x4E6500, 0x20C: 0x4E6310,
               0x25C: 0x512E30, 0x264: 0x511A80, 0x268: 0x5115E0,
               0x26C: 0x5121B0, 0x274: 0x5128D0,
               0x284: 0x512BB0, 0x288: 0x5124E0, 0x28C: 0x512570, 0x290: 0x510820},
    0x5C5674: {0x10: 0x529E90, 0x14: 0x529EA0, 0x18: 0x529EB0, 0x1C: 0x529EE0,
               0x20: 0x529F10, 0x24: 0x529F30, 0x28: 0x5296D3},
    0x5C56D4: {0x10: 0x529FD0, 0x14: 0x529FE0, 0x18: 0x529FF0, 0x1C: 0x52A020,
               0x20: 0x529F10, 0x24: 0x529F30, 0x28: 0x529B53},
    0x5C56A4: {0x00: 0x529E20, 0x10: 0x529F50, 0x14: 0x529F60, 0x18: 0x529F70, 0x1C: 0x529FA0,
               0x20: 0x529F10, 0x24: 0x529F30, 0x28: 0x529933},
}
CALLS = ((0x5115F5, 0x59B4BC), (0x51165B, 0x59B4BC), (0x5BD296, 0x5BBEE0),
         (0x4DC790, 0x50D200), (0x50D257, 0x59AACE), (0x4DD571, 0x59B0FC),
         (0x4DD577, 0x59A966), (0x529E23, 0x528B50), (0x529E30, 0x59A966),
         (0x528B82, 0x59A966), (0x528BA0, 0x528AC0), (0x4F7661, 0x59AACE), (0x4F7671, 0x59AACE),
         (0x4821C3, 0x482282), (0x4821E5, 0x482370), (0x482322, 0x480F26),
         (0x41C6E4, 0x410BD0), (0x513A83, 0x4DBD90), (0x50A2F1, 0x50A660),
         (0x48240B, 0x480F26), (0x48241C, 0x482927), (0x4829C3, 0x408DB0),
         (0x48105E, 0x480CCA), (0x480CEE, 0x405B7F), (0x405C11, 0x4709AA),
         (0x4812C4, 0x4DB710), (0x481310, 0x4709AA), (0x41C6D5, 0x408DB0),
         (0x47ACAE, 0x408DB0), (0x4DC46E, 0x4F3430), (0x4F363B, 0x59AACE),
         (0x470974, 0x46F9B7), (0x46FA4F, 0x470C0B), (0x470C22, 0x5B8060),
         (0x470C2E, 0x5B8490), (0x470C36, 0x5BA320), (0x4DC4BD, 0x528A80), (0x4DC4EC, 0x528AD0), (0x4DC518, 0x528BC0),
         (0x4DC53E, 0x528A80), (0x529815, 0x529310), (0x529327, 0x528E70),
         (0x529C81, 0x529595), (0x5295AC, 0x528E70), (0x4F2C39, 0x51B760), (0x4F2CC7, 0x51DF00), (0x4F2CCE, 0x51D160),
         (0x51A6BC, 0x5949E0), (0x528E9C, 0x528CB0), (0x528F08, 0x528CB0), (0x528F6E, 0x528CB0),
         (0x52946E, 0x528E70), (0x529A60, 0x529457),
         (0x5126B3, 0x59B058), (0x5126C4, 0x59B058))
# Start at published instruction boundaries. Stop *before* the second VA.
WINDOWS = (
    ('mode one setup', 0x4DC6CE, 0x4DC817),
    ('mode one allocator entry', 0x50D200, 0x50D24C),
    ('cleanup selection', 0x4DC8D0, 0x4DC8EF),
    ('mode two renderer cleanup', 0x4DD46C, 0x4DD4DB),
    ('mode one queue cleanup', 0x4DD4DB, 0x4DD585),
    ('cleanup mode reset', 0x4DD809, 0x4DD821),
    ('2x deleting destructor', 0x529E20, 0x529E3E),
    ('2x destructor', 0x528B50, 0x528BB5),
    ('base destructor', 0x528AC0, 0x528AC7),
    ('post-scan status lookup', 0x50AC17, 0x50AC52),
    ('DisplayGate', 0x482182, 0x4821FD),
    ('OtherDisplay', 0x482282, 0x482370),
    ('DisplayObject', 0x487020, 0x487038),
    ('GetDisplay', 0x410BD0, 0x410BE8),
    ('ParserDelete', 0x513A80, 0x513A9E),
    ('HuntEnable', 0x46E4AF, 0x46E4C0),
    ('ModeReady', 0x4DC6B0, 0x4DC6CE),
    ('Cooperative', 0x482370, 0x482461),
    ('Restore', 0x482927, 0x4829F3),
    ('ParserRestore', 0x4DDB60, 0x4DDB70),
    ('ModeRelease', 0x48105B, 0x481063),
    ('DisplayCleanup', 0x480CCA, 0x480CF3),
    ('ParserRelease', 0x405B7F, 0x405C25),
    ('ModeParser', 0x4811FD, 0x4814F3),
    ('SetParser', 0x4709AA, 0x4709CB),
    ('GetParser', 0x408DB0, 0x408DC8),
    ('ParserCtor', 0x4DB710, 0x4DBD8E),
    ('HuntRead', 0x41C68D, 0x41C6EC),
    ('HuntCall', 0x41CC27, 0x41CC34),
    ('HuntDispatch', 0x4DD8C0, 0x4DD8DE),
    ('ModeReceiver', 0x47ACA7, 0x47ACB6),
    ('HuntFree', 0x4DCDAB, 0x4DCDDE),
    ('first use and constructor', 0x47094F, 0x470994),
    ('math setup call', 0x46F9B7, 0x46FA54),
    ('math setup order', 0x470C0B, 0x470C49),
    ('CPU check common return', 0x5B833D, 0x5B8358),
    ('sine table and precision selection', 0x5BA320, 0x5BA434),
    ('model load and transforms', 0x4F2BF3, 0x4F2CDA),
    ('archive dispatch', 0x51B760, 0x51B88C),
    ('model header through face copy', 0x51A402, 0x51A747),
    ('frames, animations, group lists and tags', 0x51A747, 0x51B4E5),
    ('group vertex and corner maps', 0x51CE88, 0x51D155),
    ('prepass vertex marks', 0x512BB0, 0x512C9D),
    ('vertex equality and face remap', 0x51DF00, 0x51E12E),
    ('vertex count write', 0x51E4B2, 0x51E4DC),
    ('PreShell gate, face and vertex selection', 0x51D160, 0x51D528),
    ('PreShell group batches', 0x51D8C0, 0x51DA10),
    ('PreShell group insertion and frame masks', 0x51DD0F, 0x51DDF0),
    ('PreShell count updates', 0x51DDF0, 0x51DE3C),
    ('edge helper through documented end', 0x528CB0, 0x528E63),
    ('triangle setup and second edge arguments', 0x528E70, 0x528FD5),
    ('vertical helper through final slot update and returns', 0x528FE0, 0x529198),
    ('vertical return and span updates', 0x5291A0, 0x529309),
    ('fill frame and local writes', 0x529457, 0x529595),
    ('gather and ordinal advance', 0x529933, 0x529A79),
    ('settings constructor', 0x524260, 0x524353),
    ('settings member allocation', 0x52606A, 0x526093),
    ('key comparison and integer conversion', 0x524060, 0x524098),
    ('comparison import', 0x5739B0, 0x5739C1),
    ('shadow key and field arguments', 0x52485C, 0x5248F0),
    ('mode 2 export', 0x525F60, 0x52602A),
    ('settings dispatch', 0x5263B0, 0x5263DB),
    ('packet forwarding', 0x47BA6A, 0x47BAD3),
    ('packet to receiver', 0x47AE36, 0x47AE4B),
    ('mode and case selection', 0x4DC300, 0x4DC347),
    ('renderer fields', 0x4DC347, 0x4DC41E),
    ('shadow quality selection', 0x4DC41E, 0x4DC55A),
    ('base renderer', 0x528A80, 0x528AB5),
    ('2x renderer', 0x528AD0, 0x528B42),
    ('4x renderer', 0x528BC0, 0x528C32),
    ('base gather', 0x5297A4, 0x52982E),
    ('base fill saves', 0x529310, 0x52932C),
    ('4x gather', 0x529B53, 0x529C9A),
    ('4x fill saves', 0x529595, 0x5295B1),
    ('base scales and limits', 0x529E90, 0x529F02),
    ('4x scales and limits', 0x529FD0, 0x52A046),
    ('first submission path', 0x509CEF, 0x509D0B),
    ('second submission path', 0x4FDD94, 0x4FDDB7),
    ('object key, depth and frame selection', 0x501660, 0x50186E),
    ('position stream growth', 0x4F3190, 0x4F3225),
    ('position matrices and vertex loops', 0x50186E, 0x50211C),
    ('extra stream reservation and source addresses', 0x503073, 0x503158),
    ('child key selection', 0x503FB4, 0x503FDE),
    ('recursive submission', 0x504B9B, 0x504BD2),
    ('first record allocation and status loop', 0x4F3630, 0x4F36A1),
    ('second record allocation and status loop', 0x50D24C, 0x50D2BC),
    ('constructor loop', 0x59B21E, 0x59B239),
    ('record constructor', 0x513CA0, 0x513CE3),
    ('surface allocation and initialization', 0x4F7650, 0x4F788C),
    ('receiver count reset', 0x4FE420, 0x4FE453),
    ('reset and shadow pass calls', 0x50A280, 0x50A2F6),
    ('queue gate and record append', 0x502DCC, 0x503073),
    ('resolver frame, list construction and final queue stride', 0x50A660, 0x50AA89),
    ('root scan, dimension stores and dispatch', 0x50AA89, 0x50AC17),
    ('root saves and reused arguments', 0x512E30, 0x5131E8),
    ('projection caller cleanup', 0x512B96, 0x512BA3),
    ('size setters, allocation, emit and bind', 0x512A09, 0x512AEC),
    ('bindings, scale getters and size setters', 0x529F10, 0x529FC5),
    ('prepass extrema and child selection', 0x512C9D, 0x512E07),
    ('matrix builder and temporary operands', 0x5115E0, 0x511A7F),
    ('height ramp and surface descriptor', 0x5128D0, 0x512A09),
    ('math dispatch', 0x5B8490, 0x5BA316),
    ('receiver list append', 0x510820, 0x5109FC),
    ('receiver list construction', 0x511A80, 0x512168),
    ('shadow receiver transforms', 0x5121B0, 0x5124DB),
    ('SSE control initialization', 0x5B822C, 0x5B8249),
    ('MMX zero', 0x5BD800, 0x5BD842),
    ('MMX zero tail', 0x5BD850, 0x5BD85F),
    ('MMX fill', 0x5BD8F0, 0x5BD939),
    ('MMX fill tail', 0x5BD940, 0x5BD951),
    ('SSE corner transform', 0x5BB840, 0x5BB88D),
    ('OffsetX', 0x5BB650, 0x5BB66E),
    ('OriginX', 0x5BB470, 0x5BB48B),
    ('RotateMask', 0x5BD190, 0x5BD25D),
    ('RotateX', 0x5BD290, 0x5BD29E),
    ('AxisIdentity', 0x5BBEA0, 0x5BBED6),
    ('AxisX', 0x5BBEE0, 0x5BBF1C),
    ('Translate', 0x5BC0A0, 0x5BC0E4),
    ('Scale', 0x5BC1B0, 0x5BC1FA),
    ('AxisMin', 0x5BDB10, 0x5BDB23),
    ('AxisMax', 0x5BDB80, 0x5BDB93),
    ('AxisTrig', 0x5BA890, 0x5BA918),
    ('AxisTrigAlt', 0x5BA920, 0x5BA958),
    ('SSE affine product', 0x5BCAD0, 0x5BCBA6),
    ('count and child selection', 0x5124E0, 0x512570),
    ('projection and integer stores', 0x512570, 0x5126E8),
    ('face indices, cursor and child selection', 0x5126E8, 0x5128C8),
)


def read_build(path):
    if not path.is_file():
        raise ValueError(f'Missing regular file: {path}')
    if path.stat().st_size != LENGTH:
        raise ValueError(f'Expected {LENGTH} bytes')
    data = path.read_bytes()
    if len(data) != LENGTH or hashlib.sha256(data).hexdigest().upper() != SHA256:
        raise ValueError('SHA-256 or length differs from the recorded build')
    return data


def check_header(pe):
    file, opt = pe.FILE_HEADER, pe.OPTIONAL_HEADER
    if (file.Machine, file.TimeDateStamp, opt.Magic, opt.ImageBase, opt.SizeOfImage) != (
            0x14C, 0x3B33887F, 0x10B, BASE, 0x3B2000):
        raise ValueError('Expected incident x86 PE32 header, timestamp, base and image size')


def read_va(pe, data, va, length, code=False):
    """Read one file-backed span. Never assume the RVA equals a file offset."""
    rva = va - BASE
    section = pe.get_section_by_rva(rva)
    if section is None or length <= 0:
        raise ValueError(f'Unmapped VA {va:08X} or empty span')
    if code and not section.Characteristics & 0x20000000:
        raise ValueError(f'Expected code at {va:08X}')
    delta = rva - section.VirtualAddress
    offset = section.PointerToRawData + delta
    if (delta < 0 or delta + length > section.SizeOfRawData
            or offset + length > len(data)):
        raise ValueError(f'Not fully file-backed at {va:08X}')
    return data[offset:offset + length]


def decoder():
    engine = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_32)
    engine.detail = True
    return engine


def direct_call(insn, expected):
    args = insn.operands
    return (insn.id == X86_INS_CALL and insn.size == 5 and insn.bytes[0] == 0xE8
            and len(args) == 1 and args[0].type == X86_OP_IMM and args[0].imm == expected)


def load_edx(insn, base, disp):
    args = insn.operands
    if (insn.id != X86_INS_MOV or len(args) != 2 or args[0].type != X86_OP_REG
            or args[0].reg != X86_REG_EDX or args[1].type != X86_OP_MEM
            or args[1].size != 4):
        return False
    src = args[1].mem
    return src.base == base and not src.index and not src.segment and src.disp == disp


def check_edge(instructions):
    # Decode from the helper entry so the anchors must be instruction boundaries.
    by_va = {i.address: i for i in instructions}
    try:
        adjacent, between, fault = (by_va[v] for v in (0x528DC2, 0x528DC5, 0x528DCA))
    except KeyError as exc:
        raise ValueError(f'Missing instruction boundary at {exc.args[0]:08X}') from exc
    if not load_edx(adjacent, X86_REG_EBP, 4):
        raise ValueError('Review adjacent slot operand at 00528DC2')
    if (between.address + between.size != fault.address
            or X86_REG_EDX in between.regs_access()[1]
            or X86_REG_EBP not in between.regs_access()[1]):
        raise ValueError('Review intervening register writes at 00528DC5')
    if fault.bytes != bytes.fromhex('8B 12') or not load_edx(fault, X86_REG_EDX, 0):
        raise ValueError('Review fault operand at 00528DCA')
    return adjacent, between, fault


def may_change_zf(insn):
    # The dump has ZF set. Mark candidates for manual path review, including
    # undefined results. A conditional branch reading ZF is not a writer.
    changes = (X86_EFLAGS_MODIFY_ZF | X86_EFLAGS_RESET_ZF |
               X86_EFLAGS_SET_ZF | X86_EFLAGS_UNDEFINED_ZF)
    return X86_REG_EFLAGS in insn.regs_access()[1] and bool(insn.eflags & changes)


def listing(insns):
    for insn in insns:
        print(f'{insn.address:08X}  {insn.mnemonic:<7} {insn.op_str}')


def flag_review(insns):
    start, stop = 0x528D92, 0x528DCA
    writers, gaps = trace_flags(insns, start, stop)
    print(f'Local paths from {start:08X} to {stop:08X}, allowing unknown operand values')
    for bit in (False, True):
        label = ' (published flag)' if bit else ''
        print(f'Candidate last writers for ZF={int(bit)}{label}')
        if not writers[bit]:
            print('No modelled path')
        if None in writers[bit]:
            print('Incoming ZF can survive')
        listing(i for i in insns if i.address in writers[bit])
    for gap in sorted(gaps):
        print(f'Incomplete path, review {gap}')
    if gaps or not writers[True]:
        raise ValueError('Review ZF paths before interpreting the saved flag')


def check_upper_scratch(pe, data):
    """Account for literal scratch addresses, including pointer initializers."""
    region = pe.get_section_by_rva(0x792D48 - BASE)
    if not (region and region.VirtualAddress + region.SizeOfRawData <= 0x792D48 - BASE
            and region.VirtualAddress + region.Misc_VirtualSize >= 0x792D98 - BASE):
        raise ValueError('Expected upper scratch in the zero-filled tail')
    # Include every byte alignment in the file. These operand locations
    # use the .text section's raw offsets, checked against their RVAs.
    expected = {
        0x792D48: (0x528DC6, 0x528DD8), 0x792D60: (0x528DB6, 0x528DBE),
        0x792D90: (0x528DEE,), 0x792D50: (0x5290DD, 0x5290E9),
        0x792D78: (0x5290F0, 0x529101), 0x792D80: (0x5290E2,),
        0x792D4C: (0x528DE3,), 0x792D64: (0x528DCE,), 0x792D94: (),
        0x792D54: (0x5290F8,), 0x792D7C: (0x52910E,), 0x792D84: (),
    }
    for va, sites in expected.items():
        literal = struct.pack('<I', va)
        cursor = 0
        for site in sites:
            if (data.find(literal, cursor) != site-BASE
                    or read_va(pe, data, site, 4, code=True) != literal):
                raise ValueError(f'Review scratch reference {va:08X} at {site:08X}')
            cursor = site-BASE+1
        if data.find(literal, cursor) >= 0:
            raise ValueError(f'Additional literal reference to {va:08X}')
    print('All 12 upper scratch dwords in zero-fill, literal addresses confined to clip helpers.')


def check_tail_writers(decode):
    """Check the register lifetime assumptions on the pinned December path."""
    def block(a, b):
        ops = decode(a, b)
        if not ops or ops[-1].address+ops[-1].size != b:
            raise ValueError(f'Incomplete decode at {a:08X}')
        return ops

    # Track physical destinations assuming an empty x87 stack with TOP=0.
    # FSTP and FADDP empty their old slot but do not write its payload.
    depth = 0
    last = {}
    for op in block(0x5125B8, 0x5125FD):
        name = op.mnemonic
        if name == 'fld':
            depth += 1
        elif name in ('faddp', 'fstp'):
            depth -= 1
        elif name == 'fxch':
            if op.op_str != 'st(1)':
                raise ValueError('Review x87 exchange')
            last[9-depth] = op.address
        elif name not in ('fmul', 'fadd', 'mov', 'lea'):
            raise ValueError('Review dot product')
        if name.startswith('f') and name != 'fstp':
            last[8-depth] = op.address
    if depth or tuple(last.get(j) for j in (3, 4, 5)) != (0x5125D8, 0x5125DC, 0x5125EA):
        raise ValueError('Review final dot-product writes')

    post = block(0x5125FD, 0x5128C8) + block(0x512AA1, 0x512AEC)
    if ([op.address for op in post if op.mnemonic == 'call'] !=
            [0x51266D, 0x512696, 0x5126B3, 0x5126C4, 0x5128AB,
             0x512AAF, 0x512AC0, 0x512ADD, 0x512AE9]
            or [op.mnemonic for op in post if op.mnemonic.startswith('f')] !=
            ['fld', 'fcomp', 'fnstsw']*4 +
            'fild fsub fmulp fmul fstp fild fsub fmulp fmul fld fld fsubr fmul'.split()):
        raise ValueError('Review calls and floating operations after projection')
    calls = []
    for a, b in ((0x529933, 0x529A79), (0x529457, 0x529595), (0x528E70, 0x528FD5),
                 (0x528CB0, 0x528E63), (0x5291A0, 0x529309), (0x528FE0, 0x529198)):
        for op in block(a, b):
            if op.mnemonic.startswith('f') or 'mm' in op.op_str:
                raise ValueError('Review gather register lifetime')
            if op.mnemonic == 'call':
                calls.append(op.op_str)
    if calls != (['dword ptr [0x79e0d4]']*2 + ['dword ptr [0x79e0d0]', '0x529457',
                 '0x528e70', '0x5291a0'] + ['0x528cb0']*3 + ['0x528fe0']):
        raise ValueError('Review gather dispatch')
    for a, b in ((0x5BD800, 0x5BD85F), (0x5BD8F0, 0x5BD951)):
        ops = block(a, b)
        mm = {op.reg_name(arg.reg) for op in ops for arg in op.operands
              if arg.type == X86_OP_REG and 'mm' in op.reg_name(arg.reg)}
        if mm != {'mm6', 'mm7'} or not any(op.mnemonic == 'emms' for op in ops):
            raise ValueError('Review clear register use')
    print('Final x87 slot writers 3/4/5 match. Gather clears use only MM6 and MM7.')


def check_binding_fields(pe, data, decode):
    """Match literal offsets throughout executable sections to reviewed operands.

    A literal census cannot see computed aliases or establish a live receiver.
    """
    writers = {
        0x47294: {0x4DBBB6, 0x4DCDD8, 0x4DD57F, 0x4F367A, 0x50D296},
        0x47330: {0x4FE44C, 0x50306D},
        0x472A0: {0x4DC554},
        0x403C: {0x528A9C, 0x529F18}, 0x4040: {0x528AA2, 0x529F1E},
        0x4044: {0x528AA8, 0x529F38}, 0x4048: {0x528AAE, 0x529F3E},
    }
    # False matches checked separately in the pinned image. The first
    # seven cross a +40 byte displacement and its immediate. The others
    # are stack offsets except for a relative CALL at 004A88A7.
    unrelated = {
        0x4040: {0x43CF13, 0x43DC3B, 0x43E0C6, 0x47087B, 0x4BBA9C, 0x4BCF94,
                 0x4D531D, 0x539CC8, 0x53A1AD},
        0x4044: {0x4A88A8, 0x539BF5, 0x539D16, 0x53A200},
    }
    references = {field: {} for field in writers}
    for _, start, end in WINDOWS:
        for insn in decode(start, end):
            if insn.disp_size != 4 or insn.disp not in writers:
                continue
            mem, = (op for op in insn.operands if op.type == X86_OP_MEM)
            references[insn.disp][insn.address + insn.disp_offset] = (insn.address, mem.access)
    for field, expected in writers.items():
        sites = set()
        for section in pe.sections:
            if not section.Characteristics & 0x20000000:
                continue
            start = section.PointerToRawData
            stop = start + section.SizeOfRawData
            pos = start
            while True:
                pos = data.find(struct.pack('<I', field), pos, stop)
                if pos < 0:
                    break
                sites.add(BASE + section.VirtualAddress + pos - start)
                pos += 1
        refs = references[field]
        if sites != set(refs) | unrelated.get(field, set()):
            raise ValueError(f'Unaccounted literal for +{field:X}')
        if any(access not in (cs.CS_AC_READ, cs.CS_AC_WRITE) for _, access in refs.values()):
            raise ValueError(f'Review operand access for +{field:X}')
        actual = {pc for pc, access in refs.values() if access == cs.CS_AC_WRITE}
        if actual != expected:
            raise ValueError(f'Review direct writes at +{field:X}')
        print(f'+{field:X} has {len(refs)} reviewed references, direct stores',
              ' '.join(f'{pc:08X}' for pc in sorted(actual)))


def inspect_image(pe, data, trace):
    check_header(pe)
    engine = decoder()

    def decode(start, end):
        return list(engine.disasm(read_va(pe, data, start, end-start, code=True), start))

    if trace:
        for label, start, end in WINDOWS:
            print(f'Linear decode for review: {label}')
            insns = decode(start, end)
            listing(insns)
            if start == 0x528CB0:
                print('Possible ZF writers from the slot update to the fault (linear order)')
                listing(i for i in insns if 0x528D92 <= i.address < 0x528DCA and may_change_zf(i))
            stop = insns[-1].address + insns[-1].size if insns else start
            if stop < end:
                print(f'Undecoded tail {stop:08X}..{end-1:08X}')

    setup = decode(0x5B9F0D, 0x5BA106)
    methods = {}
    for load, store in zip(setup, setup[1:]):
        if (load.id == store.id == X86_INS_MOV and load.operands[1].type == X86_OP_IMM
                and store.operands[0].type == X86_OP_MEM and store.operands[1].type == X86_OP_REG
                and load.operands[0].type == X86_OP_REG
                and load.operands[0].reg == store.operands[1].reg):
            address = store.operands[0].mem
            if not address.base and not address.index and address.disp in SSE_METHODS:
                methods[address.disp] = load.operands[1].imm
    if methods != SSE_METHODS:
        raise ValueError('Check the SSE methods used by the projection reader')
    print(f'{len(methods)} projection methods match the SSE initialization branch')
    check_upper_scratch(pe, data)
    check_binding_fields(pe, data, decode)
    check_lifetime(decode)
    check_tuples(decode)
    check_vector(decode, lambda va: struct.unpack('<I', read_va(pe, data, va, 4))[0])
    check_tail_writers(decode)
    check_stream(decode)
    check_submission_order(decode)
    check_alternate(decode)
    check_registration(decode, lambda va: struct.unpack('<I', read_va(pe, data, va, 4))[0])
    check_records(decode)
    check_resolver(decode)
    check_settings(decode, lambda va, size: read_va(pe, data, va, size))
    helper = decode(0x528CB0, 0x528E63)
    if len(helper) != 145 or helper[-1].address + helper[-1].size != 0x528E63:
        raise ValueError('Review helper extent')
    edge = check_edge(helper)
    by_va = {i.address: i for i in helper}
    for va, reg, disp in ((0x528D14, X86_REG_EBP, 0), (0x528D21, X86_REG_EDX, 4),
                          (0x528D3C, X86_REG_ECX, 0), (0x528D44, X86_REG_EDX, 4),
                          (0x528DDC, X86_REG_ECX, 4), (0x528DDF, X86_REG_EDX, 0)):
        if va not in by_va or not load_edx(by_va[va], reg, disp):
            raise ValueError(f'Review endpoint load at {va:08X}')
    for site, dest in CALLS:
        insns = decode(site, site+5)
        if len(insns) != 1 or not direct_call(insns[0], dest):
            raise ValueError(f'Direct call mismatch at {site:08X}')
    for table, slots in TABLES.items():
        for slot, dest in slots.items():
            if struct.unpack('<I', read_va(pe, data, table+slot, 4))[0] != dest:
                raise ValueError(f'Table mismatch at {table:08X}+{slot:X}')

    for va, fmt, expected in (
            (0x5FFB60, '<5s', (b'SSMO\0',)), (0x5FFB7C, '<9s', (b'PreShell\0',)),
            (0x5C5360, '<d', (1/64,)),
            (0x5FCE30, '<3I', (8, 16, 32)),
            (0x5FCE40, '<3I', (8, 24, 56)),
            (0x4DC818, '<5I', (0x4DC347, 0x4DC5AF, 0x4DC5BB, 0x4DC6A4, 0x4DC6B0)),
            (0x5FCE24, '<3I', (64, 32, 16)), (0x5C1630, '<f', (2.0,)),
            (0x5C0EE8, '<f', (1.0,)), (0x5C1F9C, '<f', (4.0,)),
            (0x5C0EE0, '<d', (1.0,)), (0x5C0BF8, '<d', (0.0,)),
            (0x5C5258, '<d', (0.99,)), (0x51262D, '<I', (0x3F7D70A4,)),
            (0x512661, '<I', (0x3F7D70A4,))):
        if struct.unpack(fmt, read_va(pe, data, va, struct.calcsize(fmt))) != expected:
            raise ValueError(f'Image constant mismatch at {va:08X}')
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_IMPORT']])
    imports = {(lib.dll.lower(), sym.name or sym.ordinal): sym.address
               for lib in pe.DIRECTORY_ENTRY_IMPORT for sym in lib.imports}
    if tuple(imports.get((b'msvcrt.dll', name)) for name in
             (b'strtok', b'atof', b'rand', b'_stricmp')) != (0x5C07A4, 0x5C07AC, 0x5C07B0, 0x5C07C4):
        raise ValueError('Review size lookup imports')
    for va in (0x4F3630, 0x50D24C):
        size, store, call = decode(va, va+16)
        if (size.mnemonic != 'push' or size.op_str != '0xaf04'
                or store.mnemonic != 'mov' or call.address != va+11):
            raise ValueError('Review shadow array allocation size')
    allocation, = decode(0x59AACE, 0x59AAD4)
    if (allocation.mnemonic != 'jmp' or allocation.operands[0].type != X86_OP_MEM
            or allocation.operands[0].mem.disp != 0x5C0534
            or imports.get((b'mfc42.dll', 823)) != 0x5C0534):
        raise ValueError('Review the imported array allocator')
    print('Both AF04 requests use MFC42 ordinal 823.')
    find, = decode(0x59AC8A, 0x59AC90)
    if (find.mnemonic != 'jmp' or find.operands[0].type != X86_OP_MEM
            or find.operands[0].mem.disp != imports.get((b'mfc42.dll', 2761))):
        raise ValueError('Review MFC child search import')
    for va, lib, name in ((0x5739B8, b'kernel32.dll', b'lstrcmpiA'),
                          (0x52407C, b'msvcrt.dll', b'atoi'),
                          (0x50A6CB, b'winmm.dll', b'timeGetTime'),
                          (0x50ABA9, b'winmm.dll', b'timeGetTime')):
        call, = decode(va, va+6)
        if (call.id != X86_INS_CALL or call.operands[0].type != X86_OP_MEM
                or call.operands[0].mem.disp != imports.get((lib, name))):
            raise ValueError(f'Review import at {va:08X}')
    print('Refresh age and post-draw timestamp both use WINMM timeGetTime.')
    asin, = decode(0x59B4BC, 0x59B4C2)
    if (asin.mnemonic != 'jmp' or asin.operands[0].type != X86_OP_MEM
            or asin.operands[0].mem.disp != imports.get((b'msvcrt.dll', b'_CIasin'))):
        raise ValueError('Review the imported rotation helper at 0059B4BC')
    thunk = decode(0x59B058, 0x59B05E)
    if (len(thunk) != 1 or thunk[0].mnemonic != 'jmp'
            or thunk[0].operands[0].type != X86_OP_MEM
            or thunk[0].operands[0].mem.disp != 0x5C07E0
            or thunk[0].operands[0].mem.disp != imports.get((b'msvcrt.dll', b'_ftol'))):
        raise ValueError('Review the imported conversion at 0059B058')
    print(f'PE32 x86 header, {len(CALLS)} direct calls and {sum(map(len, TABLES.values()))} static slots match.')
    print('Size table, projection constants and MSVCRT _ftol import match.')
    for site, dest in CALLS:
        print(f'{site:08X} calls {dest:08X}, return {site+5:08X}')
    listing(edge)
    if trace:
        flag_review(helper)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path', nargs='?', type=Path, default=DEFAULT)
    parser.add_argument('--trace', action='store_true', help='Show fixed review windows locally')
    args = parser.parse_args(argv)
    print('Verified')
    try:
        data = read_build(args.path)
        print(f'{len(data)} bytes, SHA-256 {SHA256}')
        with pefile.PE(data=data, fast_load=True) as pe:
            inspect_image(pe, data, args.trace)
    except (OSError, ValueError, pefile.PEFormatError, cs.CsError) as exc:
        print('Static check incomplete.')
        print('Not verified')
        print(exc)
        status = 1
    else:
        print('Not verified')
        print('Stack values, branch execution, live dispatch, projection inputs and heap contents.')
        status = 0
    print('Assumptions')
    print('Uses the December build and published x86 locations. No game execution.')
    return status


if __name__ == '__main__':
    sys.exit(main())
