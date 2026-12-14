"""Explicit store coverage in two straight-line blocks of the pinned image.

The base and index roles are from manual review, not inferred across calls.
"""
from capstone import CS_AC_WRITE
from capstone.x86_const import (
    X86_OP_MEM, X86_OP_REG, X86_OP_IMM, X86_REG_EAX, X86_REG_EBP,
    X86_REG_ECX, X86_REG_EDI, X86_REG_EDX,
)

STRIDE = 0x230
DIMENSIONS = set(range(0x228, STRIDE))


def record_writes(block, queue):
    """Collect byte offsets. The queue has one forward copy and one count store."""
    covered = set()
    for k, i in enumerate(block):
        args = i.operands
        if i.mnemonic == 'rep movsd' and queue and k >= 2:
            setup, length = block[k-2:k]
            dest, src = setup.operands
            reg, n = length.operands
            if not (setup.mnemonic == 'lea' and dest.type == X86_OP_REG
                    and dest.reg == X86_REG_EDI and src.type == X86_OP_MEM
                    and src.mem.base == X86_REG_EDX and src.mem.index == X86_REG_ECX
                    and src.mem.scale == 1 and length.mnemonic == 'mov'
                    and reg.type == X86_OP_REG and reg.reg == X86_REG_ECX
                    and n.type == X86_OP_IMM):
                raise ValueError('Review copy setup')
            offset, size = src.mem.disp, 4*n.imm
        elif i.mnemonic == 'mov' and args[0].type == X86_OP_MEM:
            mem = args[0].mem
            if queue and (mem.base, mem.index, mem.disp) == (X86_REG_EBP, 0, 0x47330):
                continue  # Receiver count, outside the record
            if queue:
                valid = {mem.base, mem.index} in (
                    {X86_REG_EAX, X86_REG_ECX}, {X86_REG_ECX, X86_REG_EDX},
                    {X86_REG_EDX, X86_REG_EAX})
            else:
                valid = mem.base == X86_REG_EAX and not mem.index
            if not valid or mem.segment or mem.scale != 1:
                raise ValueError(f'Review store base at {i.address:08X}')
            offset, size = mem.disp, args[0].size
        elif (i.mnemonic in ('mov', 'lea', 'shl', 'sub', 'inc', 'xor', 'movsx', 'ret')
              and not any(a.type == X86_OP_MEM and a.access & CS_AC_WRITE for a in args)):
            continue
        else:
            raise ValueError(f'Review unexpected instruction at {i.address:08X}')
        if offset < 0 or size < 1 or offset + size > STRIDE:
            raise ValueError('Store outside reviewed record')
        covered.update(range(offset, offset+size))
    return covered


def check_records(decode):
    for name, start, end, queue in (
            ('Constructor', 0x513CA0, 0x513CE3, False),
            ('Queue append', 0x502E20, 0x503073, True)):
        block = decode(start, end)
        if not block or block[-1].address + block[-1].size != end:
            raise ValueError(f'Incomplete {name} block')
        writes = record_writes(block, queue)
        if writes & DIMENSIONS:
            raise ValueError(f'{name} touched a dimension')
        print(f'{name} writes {len(writes)} record bytes, none at +228..+22F.')
