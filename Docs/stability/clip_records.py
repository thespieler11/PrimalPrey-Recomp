"""Explicit store coverage and submission paths in the pinned image.

The base and index roles are from manual review, not inferred across calls.
"""
from collections import Counter

from capstone import CS_AC_WRITE, CS_GRP_JUMP, CS_GRP_RET
from capstone.x86_const import (
    X86_OP_MEM, X86_OP_REG, X86_OP_IMM, X86_REG_EAX, X86_REG_EBP,
    X86_REG_ECX, X86_REG_EDI, X86_REG_EDX, X86_REG_ESP,
)

STRIDE = 0x230
DIMENSIONS = set(range(0x228, STRIDE))
ALIASES = {part: 'e'+reg+'x' for reg in 'abcd'
           for part in (reg+'l', reg+'h', reg+'x')}
ALIASES.update({reg: 'e'+reg for reg in ('si', 'di', 'bp', 'sp')})


def group_destinations(ops):
    """Track direct parser-field loads in straight-line code only.

    Conservatively drop register provenance at branch targets, calls, jumps
    and partial writes. Count explicit stores, not transitive callee writes.
    """
    targets = {i.operands[0].imm for i in ops if i.group(CS_GRP_JUMP)
               and i.operands[0].type == X86_OP_IMM}
    origins, counts, other = {}, Counter(), set()
    for i in ops:
        if i.address in targets:
            origins.clear()
        for arg in i.operands:
            if arg.type != X86_OP_MEM or not arg.access & CS_AC_WRITE:
                continue
            base = arg.mem.base
            if base in (0, X86_REG_EBP, X86_REG_ESP):
                continue
            name = i.reg_name(base)
            if name in origins:
                counts[origins[name]] += 1
            else:
                other.add(i.address)
        if i.mnemonic == 'call' or i.group(CS_GRP_JUMP) or i.group(CS_GRP_RET):
            origins.clear()
        for r in i.regs_access()[1]:
            name = i.reg_name(r)
            origins.pop(ALIASES.get(name, name), None)
        if i.mnemonic == 'mov':
            dst, src = i.operands
            if (dst.type == X86_OP_REG and dst.size == 4 and src.type == X86_OP_MEM
                    and src.mem.base == X86_REG_EBP and not src.mem.index):
                origins[i.reg_name(dst.reg)] = src.mem.disp
    return counts, other


def check_stream(decode):
    """Validate the position calls, stride, later store origins and arithmetic order."""
    ops = decode(0x501660, 0x503F8B)
    if len(ops) != 2584 or ops[-1].address+ops[-1].size != 0x503F8B:
        raise ValueError('Review the submission extent')
    actual = {i.address: i.mnemonic+' '+i.op_str for i in ops}
    expected = {
        0x501693: 'mov ecx, dword ptr [ebp + 0x47218]', 0x501699: 'shl eax, 8',
        0x50169C: 'lea ebx, [ecx + eax]', 0x501E37: 'call 0x4f3190',
        0x501E40: 'mov eax, dword ptr [ebp + 0x4735c]',
        0x501E46: 'mov ecx, dword ptr [ebp + 0x47364]',
        0x501E4C: 'mov dword ptr [esp + 0x3c], eax', 0x501E5F: 'lea ecx, [ecx + eax*8]',
        0x501EED: 'push ebx', 0x501FC7: 'push ebx', 0x502061: 'push ebx',
        0x501F74: 'add edx, 0x18', 0x50202D: 'add eax, 0x18', 0x502101: 'add edx, 0x18',
        0x502ED5: 'lea esi, [eax + 4]', 0x502EED: 'lea edi, [edx + ecx + 0x14]',
        0x502FEE: 'mov eax, dword ptr [esp + 0x3c]',
        0x502FF5: 'mov dword ptr [ecx + edx + 0x98], eax',
        0x50308C: 'mov dword ptr [ebp + 0x4735c], edx',
        0x503124: 'call 0x4f3190', 0x503129: 'mov ecx, dword ptr [ebp + 0x4735c]',
        0x50312F: 'mov eax, dword ptr [ebp + 0x47364]',
        0x503138: 'lea ecx, [eax + edx*8]', 0x503155: 'mov dword ptr [ecx + 0xc], edx',
    }
    for site in (0x501EF3, 0x501F57, 0x502004, 0x50209B, 0x5020E4):
        expected[site] = 'call dword ptr [0x79e0c4]'
    for start in (0x501A72, 0x501C94):
        for j, (a, b, c) in enumerate(((0xAC0, 0xA80, 0x980), (0x980, 0xA40, 0x940),
                                       (0xA00, 0x9C0, 0x900), (0x940, 0x900, 0x8C0))):
            pos = start+j*21
            expected[pos] = f'push {0x7AE000+a:#x}'
            expected[pos+5] = f'mov edx, {0x7AE000+b:#x}'
            expected[pos+10] = f'mov ecx, {0x7AE000+c:#x}'
            expected[pos+15] = 'call dword ptr [0x79e060]'
    for site, op in expected.items():
        if actual.get(site) != op:
            raise ValueError(f'Review source stream instruction {site:08X}')
    for start, end, fields, exceptions in (
            (0x50211C, 0x502DCC, (66, 6, 6, 3), set()),
            (0x503155, 0x503F8B, (66, 10, 6, 5), {0x503155})):
        counts, other = group_destinations([i for i in ops if start <= i.address < end])
        if counts != dict(zip((0x47358, 0x47290, 0x4728C, 0x47340), fields)) or other != exceptions:
            raise ValueError(f'Review indexed writes at {start:08X}: {counts}, {other}')
    adds = [(i.address, i.op_str) for i in decode(0x5BB840, 0x5BB88D) if i.mnemonic == 'addps']
    if adds != [(0x5BB876, 'xmm0, xmm1'), (0x5BB879, 'xmm2, xmm3'), (0x5BB87C, 'xmm0, xmm2')]:
        raise ValueError('Review the point transform sum order')
    sums = [i.op_str for i in decode(0x5BCAD0, 0x5BCBA6) if i.mnemonic == 'addps']
    if sums != ['xmm0, xmm2', 'xmm0, xmm7', 'xmm6, xmm7', 'xmm6, xmm0',
                'xmm7, xmm2', 'xmm7, xmm6', 'xmm1, xmm3', 'xmm4, xmm1', 'xmm5, xmm4']:
        raise ValueError('Review the matrix product sum order')
    print('Source stream: three position loops, 24-byte stride and both group store checks match.')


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


def submission_edges(block):
    """Local edges, assuming calls return and taking both conditional branches."""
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
    return edges


def check_submission_order(decode):
    """Check the object +58 == 0 arm. Calls may return, branches may go either way."""
    start, append, recurse = 0x501660, 0x50306D, 0x504BAD
    block = decode(start, 0x504C05)
    edges = submission_edges(block)
    exits = {pc for targets in edges.values() for pc in targets if pc not in edges}
    if exits != {0x504C05, 0x509A88}:
        raise ValueError('Unexpected exit from the reviewed arm')

    def reachable(pc, skip=(), forced=None):
        seen = set()
        pending = [pc]
        while pending:
            address = pending.pop()
            if address not in seen and address not in skip:
                seen.add(address)
                if forced and address in forced:
                    pending.append(forced[address])
                else:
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
    # One mandatory advance and one optional advance, neither in a local
    # cycle. Stop at the first child call. Calls are opaque here.
    cursor = {i.address: i.mnemonic+' '+i.op_str for i in block
              if any(op.type == X86_OP_MEM and op.mem.disp == 0x4735C
                     and op.access & CS_AC_WRITE for op in i.operands)}
    if cursor != {0x50308C: 'mov dword ptr [ebp + 0x4735c], edx',
                  0x503320: 'add dword ptr [ebp + 0x4735c], ecx'}:
        raise ValueError('Review source cursor writes')
    if (append in reachable(start, (0x501E4C,))
            or recurse in reachable(append, (0x50308C,))
            or recurse not in reachable(append, (0x503320,))
            or 0x503320 not in reachable(append, (recurse,))
            or recurse not in reachable(0x503320)
            or any(site in reachable(edges[site][0], (recurse,)) for site in cursor)):
        raise ValueError('Review cursor paths before recursion')
    print('Before the first child call an appended parent advances the source cursor once or twice.')
    # Only normal exits in this arm, with returning calls. A later observation
    # of the packet can show restored values even when a child was submitted.
    terminal = exits | {pc for pc, successors in edges.items() if not successors}
    for entry in (append, 0x504BB2):
        if (reachable(entry) & terminal != {0x504C02}
                or reachable(entry, (0x504BD2,)) & terminal
                or reachable(entry, (0x504BF5,)) & terminal):
            raise ValueError('Review normal exits after submission')
    print('After append or child return the only normal exit passes packet restoration.')
    # 004FDDB2 submits a temporary type-2 descriptor without children. Check
    # the local consequences of stable +58/+5A/+5C and the reviewed SI = 0.
    sites = {i.address: i.mnemonic+' '+i.op_str for i in
             block + decode(0x4FDCC9, 0x4FDDB7)}
    expected = {
        0x4FDCC9: 'xor eax, eax', 0x4FDCCB: 'lea edi, [esp + 0x7c]',
        0x4FDD4A: 'mov word ptr [esp + 0xd8], ax',
        0x4FDD67: 'mov word ptr [esp + 0xd4], ax',
        0x4FDD6F: 'mov word ptr [esp + 0xd6], 2',
        0x4FDD9E: 'lea edx, [esp + 0x80]', 0x4FDDAB: 'mov dword ptr [esp + 0xf0], edx',
        0x4FDDB2: 'call 0x501660', 0x5016BA: 'jne 0x504c05',
        0x502DE8: 'cmp dx, 1', 0x502DEC: 'je 0x502e07',
        0x502DFE: 'cmp dx, si', 0x502E01: 'jne 0x503073',
        0x503FBE: 'cmp word ptr [ecx + 0x5c], ax', 0x503FC6: 'jle 0x504bd2',
    }
    if any(sites.get(pc) != op for pc, op in expected.items()):
        raise ValueError('Review temporary descriptor and gate')
    forced = {0x5016BA: 0x5016C0, 0x502DEC: 0x502DEE,
              0x502E01: 0x503073, 0x503FC6: 0x504BD2}
    path = reachable(start, forced=forced)
    if (not forced.keys() <= path or path & {append, recurse, 0x504C05}
            or any(dst not in edges[pc] for pc, dst in forced.items())):
        raise ValueError('Review temporary submission paths')
    print('Stable 004FDDB2 descriptor (0, 2, 0) excludes local append and child calls.')
    # Check the direct address references on each route up to the *first*
    # child call. This does not exclude indirect aliases or callee writes.
    def scratch_refs(entry):
        path = reachable(entry, (recurse,))
        refs = set()
        for i in block:
            if i.address in path:
                refs.update(op.imm for op in i.operands if op.type == X86_OP_IMM)
                refs.update(op.mem.disp for op in i.operands if op.type == X86_OP_MEM)
        return refs & {0x7AE400, 0x7AE440}

    if (scratch_refs(0x503FEB) != {0x7AE400, 0x7AE440}
            or scratch_refs(0x50439C)
            or scratch_refs(0x50491B) != {0x7AE440}):
        raise ValueError('Review attachment scratch references')
    ratios = {i.address for i in block if i.mnemonic == 'fdiv'
              and any(op.type == X86_OP_MEM and op.mem.disp == 0xB8 for op in i.operands)}
    if ratios != {0x50412B, 0x504258, 0x504849, 0x504865, 0x5049CA, 0x504A66}:
        raise ValueError('Review attachment scale denominators')
    print('Six +B8 divisions. No direct 007AE400/440 base reference on the face route.')
    print(f'{len(block)} instructions in the first submission arm. An append can precede')
    print('the child call or be skipped. No local path returns from that call to append.')


def packet_uses(block, exit_pc, cleanup, required=()):
    """Track direct uses of the packet argument in the alternate submission arm.

    Track a separate state for each stack depth and set of packet registers.
    Require full-width packet loads and stop on unreviewed pointer arithmetic.
    Derived addresses (the two copy sources) are checked separately by the caller.
    """
    edges = submission_edges(block)
    ops = {i.address: i for i in block}
    pending = [(block[0].address, 0, frozenset(), frozenset())]
    seen, uses, loads = set(), {}, set()
    while pending:
        pc, depth, bases, partial = pending.pop()
        if pc == exit_pc and depth == 0:
            continue
        if pc not in ops or not 0 <= depth <= 8:
            raise ValueError(f'Unexpected packet stack or exit at {pc:08X}')
        if (pc, depth, bases, partial) in seen:
            continue
        seen.add((pc, depth, bases, partial))
        i = ops[pc]
        args = i.operands
        read, written = i.regs_access()
        if pc in required and X86_REG_EDI not in bases:
            raise ValueError(f'Expected packet in EDI at {pc:08X}')
        # Some branches spill the low-word index in a whole register.
        # Count only direct packet addressing, including after partial writes.
        if any(a.type == X86_OP_MEM and (a.mem.base in partial or a.mem.index in partial)
               for a in args):
            raise ValueError(f'Partial packet base reused at {pc:08X}')
        used = bases.intersection(read)
        if used:
            mem = [a for a in args if a.type == X86_OP_MEM and a.mem.base in used]
            if i.mnemonic == 'push':
                uses[pc] = ('push', args[0].reg)
            elif len(mem) == 1 and not mem[0].mem.index and len(used) == 1:
                op = mem[0]
                mode = 'write' if op.access & CS_AC_WRITE else 'read'
                if i.mnemonic == 'lea':
                    mode = 'address'
                uses[pc] = mode, op.mem.disp
            else:
                raise ValueError(f'Unreviewed packet use at {pc:08X}')
        # FNSTSW AX can replace part of an old pointer. Do not mistake a
        # register holding a new low word for a valid packet address.
        partial = partial.difference(written)
        for reg in written:
            parent = ALIASES.get(i.reg_name(reg))
            if parent:
                partial = partial.union(r for r in bases if i.reg_name(r) == parent)
        after = bases.difference(written, partial)
        for op in args:
            if op.type != X86_OP_MEM or op.mem.base != X86_REG_ESP:
                continue
            if op.mem.index:
                raise ValueError('Indexed packet stack reference')
            offset = op.mem.disp-depth
            if offset < 0x130 and offset+op.size > 0x12C:
                if (i.mnemonic != 'mov' or offset != 0x12C or op.size != 4
                        or args[0].type != X86_OP_REG):
                    raise ValueError('Unexpected packet argument access')
                loads.add(pc)
                after = after.union((args[0].reg,))
        if i.mnemonic == 'push' and args[0].size == 4:
            depth += 4
        elif i.mnemonic == 'call' and i.op_str in cleanup:
            depth -= cleanup[i.op_str]
            after = after.difference((X86_REG_EAX, X86_REG_ECX, X86_REG_EDX))
            partial = partial.difference((X86_REG_EAX, X86_REG_ECX, X86_REG_EDX))
        elif X86_REG_ESP in written:
            raise ValueError(f'Unreviewed packet stack effect at {pc:08X}')
        pending.extend((target, depth, after, partial) for target in edges[pc])
    if ops.keys() != {pc for pc, _, _, _ in seen}:
        raise ValueError('Unvisited alternate submission instructions')
    return loads, uses


def check_alternate(decode):
    ops = decode(0x504C05, 0x509A88)
    cleanup = dict.fromkeys(('0x4f30f0', '0x4f3230', 'dword ptr [0x79e07c]',
                             'dword ptr [0x79e080]', 'dword ptr [0x79e084]'), 4)
    cleanup['0x501660'] = 8
    loads, uses = packet_uses(ops, 0x509A88, cleanup, (0x509A73, 0x509A77))
    reads = Counter(offset for kind, offset in uses.values() if kind == 'read')
    other = {pc: pair for pc, pair in uses.items() if pair[0] != 'read'}
    expected = {0x504C28: ('address', 4), 0x504C2D: ('address', 0x44),
                0x509A73: ('write', 0), 0x509A77: ('push', X86_REG_EDI)}
    expected_reads = dict.fromkeys((*range(0x88, 0xA0, 4), 0xA4, 0xA8), 7)
    expected_reads[0x84] = 9
    copies = [i.mnemonic if i.mnemonic == 'rep movsd' else i.mnemonic+' '+i.op_str
              for i in ops if 0x504C21 <= i.address < 0x504C3A]
    if (len(loads) != 10 or other != expected or reads != expected_reads
            or copies != ['mov ecx, 0x10', 'mov edi, ebx', 'lea esi, [eax + 4]', 'rep movsd',
                          'lea esi, [eax + 0x44]', 'mov ecx, 0x10', 'lea edi, [ebx + 0x40]', 'rep movsd']
            or any(op.type == X86_OP_MEM and op.mem.disp in (0x47294, 0x47330, 0x4735C, 0x47364)
                   for i in ops for op in i.operands)):
        raise ValueError('Review alternate packet use or queue access')
    print(f'Alternate arm: {len(ops)} instructions, {sum(reads.values())} packet reads, '
          'only direct packet store is the child descriptor.')


def resolver_accesses(block, cleanup, offsets_to_check=(0x2C, 0x30)):
    """Track explicit ESP references to the selected resolver locals.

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
            if any(offset < k+4 and offset+op.size > k for k in offsets_to_check):
                if i.mnemonic != 'mov' or offset not in offsets_to_check or op.size != 4:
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
    if resolver_accesses(block, cleanup, (0x28,)) != {
            0x50A7F9: (0x28, True), 0x50A80B: (0x28, False), 0x50AA51: (0x28, False),
            0x50AA5C: (0x28, True), 0x50AAC6: (0x28, True), 0x50ABAF: (0x28, False)}:
        raise ValueError('Review root status pointer lifetime')
    print('326 resolver and scan instructions, four possible stores and two reloads at +2C/+30.')
