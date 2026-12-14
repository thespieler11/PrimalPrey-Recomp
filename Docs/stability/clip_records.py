"""Explicit store coverage in two straight-line blocks of the pinned image.

The base and index roles are from manual review, not inferred across calls.
"""
from capstone import CS_AC_WRITE, CS_GRP_JUMP, CS_GRP_RET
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


def copy_fields(block, width=4):
    """Recover adjacent matched-width load/store pairs between two record bases."""
    result = {}
    for load, store in zip(block, block[1:]):
        if load.mnemonic != 'mov' or store.mnemonic != 'mov':
            continue
        reg, src = load.operands
        dest, value = store.operands
        if (reg.type != X86_OP_REG or src.type != X86_OP_MEM
                or dest.type != X86_OP_MEM or value.type != X86_OP_REG
                or value.reg != reg.reg or src.size != width or dest.size != width):
            continue
        if any(m.index or m.segment or not m.base for m in (src.mem, dest.mem)):
            continue
        if dest.mem.base == reg.reg or src.mem.base == dest.mem.base:
            continue
        if src.mem.disp in result:
            raise ValueError('Ambiguous source field')
        result[src.mem.disp] = dest.mem.disp
    return result


def check_settings(decode, read):
    """Join key names to their destination fields on the mode-2 copy path."""
    packet = copy_fields(decode(0x525FF3, 0x52600E))
    receiver = copy_fields(decode(0x4DC3F8, 0x4DC413))
    packet.update(copy_fields(decode(0x52600E, 0x526019), 2))
    receiver.update(copy_fields(decode(0x4DC413, 0x4DC41E), 2))
    for va, name, field, out, dest in (
            (0x52485C, 'gfx_shadowstatics', 0x9C, 0x70, 0x4284),
            (0x524881, 'gfx_shadowactors', 0x98, 0x74, 0x4288),
            (0x5248A6, 'gfx_shadowtree', 0xA0, 0x78, 0x428C),
            (0x5248CB, 'gfx_shadowquality', 0xA4, 0x68, 0x427C)):
        load, _, addr = decode(va, va+14)
        key = load.operands[1]
        arg = addr.operands[1]
        if (load.mnemonic != 'mov' or key.type != X86_OP_MEM
                or key.mem.index or key.mem.base or addr.mnemonic != 'lea'
                or arg.type != X86_OP_MEM or arg.mem.disp != field or arg.mem.index
                or addr.reg_name(arg.mem.base) != 'esi'
                or packet.get(field) != out or receiver.get(out) != dest):
            raise ValueError(f'Review field chain for {name}')
        string = int.from_bytes(read(key.mem.disp, 4), 'little')
        if read(string, len(name)+1) != name.encode('ascii') + b'\0':
            raise ValueError(f'Review key at {string:08X}')
        print(f'{name} +{field:X} -> packet +{out:X} -> receiver +{dest:X}')


def check_submission_order(decode):
    """Check the object +58 == 0 arm. Calls may return, branches may go either way."""
    start, append, recurse = 0x501660, 0x50306D, 0x504BAD
    block = decode(start, 0x504C05)
    edges = {}
    for i in block:
        targets = []
        if i.group(CS_GRP_JUMP):
            if i.operands[0].type != X86_OP_IMM:
                raise ValueError(f'Indirect jump at {i.address:08X}')
            targets.append(i.operands[0].imm)
        if i.mnemonic != 'jmp' and not i.group(CS_GRP_RET):
            targets.append(i.address+i.size)
        edges[i.address] = targets
    exits = {pc for targets in edges.values() for pc in targets if pc not in edges}
    if exits != {0x504C05, 0x509A88}:
        raise ValueError('Unexpected exit from the reviewed arm')

    def reachable(pc, skip=()):
        seen = set()
        pending = [pc]
        while pending:
            address = pending.pop()
            if address not in seen and address not in skip:
                seen.add(address)
                pending.extend(edges.get(address, ()))
        return seen

    call = next((i for i in block if i.address == recurse), None)
    if (call is None or call.mnemonic != 'call' or call.operands[0].type != X86_OP_IMM
            or call.operands[0].imm != start or call.address+call.size != 0x504BB2
            or not {append, recurse} <= reachable(start)
            or append in reachable(start, (0x502DD2,))
            or recurse not in reachable(append)
            or recurse not in reachable(start, (append,))
            or recurse in reachable(start, (0x503FD4,))
            or recurse in reachable(start, (0x504BA7,))
            or append in reachable(0x504BB2)):
        raise ValueError('Review parent append and recursive child order')
    print(f'{len(block)} instructions in the first submission arm. An append can precede')
    print('the child call or be skipped. No local path returns from that call to append.')


def resolver_accesses(block, cleanup):
    """Track explicit ESP references to the two surviving resolver locals.

    Targets in cleanup are returning calls with manually checked stack pops.
    Both conditional successors are visited. No heap aliases are inferred.
    """
    from capstone.x86_const import X86_REG_ESP
    instructions = {i.address: i for i in block}
    pending = [(block[0].address, 0)]
    offsets, accesses = {}, {}
    while pending:
        pc, delta = pending.pop()
        if pc in offsets:
            if delta != offsets[pc]:
                raise ValueError(f'Inconsistent resolver stack at {pc:08X}')
            continue
        offsets[pc] = delta
        if pc not in instructions:
            if delta or pc not in (0x50AC17, 0x50AC19):
                raise ValueError(f'Unexpected resolver exit at {pc:08X}')
            continue
        i = instructions[pc]
        args = i.operands
        for op in args:
            if op.type != X86_OP_MEM or op.mem.base != X86_REG_ESP:
                continue
            offset = delta + op.mem.disp
            if op.mem.index or op.mem.segment:
                raise ValueError(f'Unknown resolver stack address at {pc:08X}')
            if offset < 0x34 and offset + op.size > 0x2C:
                if (i.mnemonic != 'mov' or offset not in (0x2C, 0x30) or op.size != 4):
                    raise ValueError(f'Unexpected resolver access at {pc:08X}')
                accesses[pc] = offset, bool(op.access & CS_AC_WRITE)
        if i.mnemonic == 'push' and args[0].size == 4:
            delta -= 4
        elif i.mnemonic == 'call' and pc in cleanup:
            delta += cleanup[pc]
        elif (i.mnemonic == 'add' and args[0].type == X86_OP_REG
              and args[0].reg == X86_REG_ESP and args[1].type == X86_OP_IMM):
            delta += args[1].imm
        elif X86_REG_ESP in i.regs_access()[1]:
            raise ValueError(f'Unreviewed stack effect at {pc:08X}')
        if i.group(CS_GRP_JUMP):
            if args[0].type != X86_OP_IMM:
                raise ValueError(f'Unknown resolver jump at {pc:08X}')
            pending.append((args[0].imm, delta))
        if i.mnemonic != 'jmp':
            pending.append((pc+i.size, delta))
    if instructions.keys() - offsets.keys():
        raise ValueError('Unvisited resolver instructions')
    return accesses


def check_resolver(decode):
    block = decode(0x50A7B0, 0x50AC17)
    cleanup = dict.fromkeys((0x50A7E0, 0x50A876, 0x50A8B2, 0x50A987, 0x50A9D4, 0x50ABA9), 0)
    cleanup[0x50ABA3] = 0x14
    if len(block) != 326 or {i.address for i in block if i.mnemonic == 'call'} != cleanup.keys():
        raise ValueError('Review resolver extent or calls')
    if resolver_accesses(block, cleanup) != {
            0x50A872: (0x30, True), 0x50A8F3: (0x30, True), 0x50A930: (0x30, True),
            0x50A996: (0x2C, True), 0x50A9D9: (0x30, False), 0x50A9DD: (0x2C, False)}:
        raise ValueError('Review resolver growth slots')
    print('326 resolver and scan instructions, four possible stores and two reloads at +2C/+30.')
