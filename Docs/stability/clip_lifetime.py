"""Queue lifetime and post-draw stores in the pinned December image."""
from capstone import CS_AC_WRITE
from capstone.x86_const import X86_OP_MEM, X86_REG_EBP

from clip_records import ALIASES, group_destinations, submission_edges


def checked(decode, start, end, count, expected):
    ops = decode(start, end)
    if len(ops) != count or ops[-1].address+ops[-1].size != end:
        raise ValueError(f'Review queue lifetime extent at {start:08X}')
    actual = {i.address: i.mnemonic+' '+i.op_str for i in ops}
    for pc, text in expected.items():
        if actual.get(pc) != text:
            raise ValueError(f'Review queue lifetime instruction at {pc:08X}')
    return ops


def reaching_writes(ops, reg, sites, stop=None):
    """Last explicit definitions, assuming calls preserve the queried register."""
    edges = submission_edges(ops)
    nodes = {i.address: i for i in ops}
    pending = [(ops[0].address, None)]
    visited = set()
    result = {pc: set() for pc in sites}
    while pending:
        pc, origin = pending.pop()
        if (pc, origin) in visited:
            continue
        if pc not in nodes:
            raise ValueError(f'Unreviewed queue control transfer at {pc:08X}')
        visited.add((pc, origin))
        if pc in result:
            result[pc].add(origin)
        if pc == stop:
            continue
        insn = nodes[pc]
        names = (insn.reg_name(r) for r in insn.regs_access()[1])
        if any(ALIASES.get(name, name) == reg for name in names):
            origin = pc
        pending.extend((p, origin) for p in edges[pc])
    return result


def check_lifetime(decode):
    # check_binding_fields separately checks every literal +47294 in code.
    init = checked(decode, 0x4DB710, 0x4DBD8E, 311, {
        0x4DB729: 'mov esi, ecx', 0x4DB73B: 'xor ebx, ebx',
        0x4DBBB6: 'mov dword ptr [esi + 0x47294], ebx'})
    release = checked(decode, 0x4DC8D0, 0x4DD821, 1109, {
        0x4DC8D6: 'mov esi, ecx', 0x4DC8D9: 'mov eax, dword ptr [esi + 0x10]',
        0x4DC8DC: 'cmp eax, 2', 0x4DC8DF: 'jne 0x4dd4db', 0x4DC8EB: 'xor ebx, ebx',
        0x4DCDAB: 'mov eax, dword ptr [esi + 0x47294]', 0x4DCDB6: 'je 0x4dcdd8',
        0x4DCDBB: 'lea edi, [eax - 4]', 0x4DCDBE: 'push 0x513bc0',
        0x4DCDC4: 'push 0x230', 0x4DCDCA: 'call 0x59b0fc', 0x4DCDD0: 'call 0x59a966',
        0x4DCDD8: 'mov dword ptr [esi + 0x47294], ebx',
        0x4DD4DB: 'cmp eax, 1', 0x4DD4DE: 'jne 0x4dd812', 0x4DD4F0: 'xor ebx, ebx',
        0x4DD552: 'mov eax, dword ptr [esi + 0x47294]', 0x4DD55D: 'je 0x4dd57f',
        0x4DD562: 'lea edi, [eax - 4]', 0x4DD565: 'push 0x513bc0',
        0x4DD56B: 'push 0x230', 0x4DD571: 'call 0x59b0fc', 0x4DD577: 'call 0x59a966',
        0x4DD57F: 'mov dword ptr [esi + 0x47294], ebx'})
    for block, receiver, origins in (
            (init, 0x4DB729, {0x4DBBB6: {0x4DB73B}}),
            (release, 0x4DC8D6, {0x4DCDD8: {0x4DC8EB}, 0x4DD57F: {0x4DD4F0}})):
        if (reaching_writes(block, 'ebx', origins) != origins
                or reaching_writes(block, 'esi', origins) != {pc: {receiver} for pc in origins}):
            raise ValueError('Unconfirmed queue clear or receiver')
    # Both successful allocations publish block + 4. Treat allocation failure
    # as a different path. A null result cannot describe this captured root.
    for start, end, count, receiver, base, null, store, loop in (
            (0x4F3430, 0x4F36A1, 154, 0x4F344A, 0x4F365D, 0x4F3675, 0x4F367A, 0x4F3688),
            (0x50D200, 0x50D2BC, 48, 0x50D217, 0x50D279, 0x50D291, 0x50D296, 0x50D2A3)):
        block = checked(decode, start, end, count, {
            receiver: 'mov esi, ecx', base-12: f'je {null:#x}',
            base: 'lea edi, [eax + 4]', base+3: 'push 0x50', base+5: 'push 0x230',
            base+11: 'mov dword ptr [eax], 0x50', base+17: 'call 0x59b1f0',
            null: 'xor edi, edi', store: 'mov dword ptr [esi + 0x47294], edi',
            loop: 'mov edx, dword ptr [esi + 0x47294]', loop+6: 'add eax, 0x230',
            loop+11: 'cmp eax, 0xaf00', loop+16: 'mov dword ptr [eax + edx - 0x19c], ecx'})
        # Terminate the graph at the store before entering the status loop.
        before = [i for i in block if i.address <= store]
        if (reaching_writes(before, 'edi', {store}, stop=store)[store] != {base, null}
                or reaching_writes(before, 'esi', {store}, stop=store)[store] != {receiver}):
            raise ValueError('Unconfirmed queue publication')
    print('Queue lifetime: 3 clear sites and 2 publications with block+4 or null.')

    scan = checked(decode, 0x50A660, 0x50AC1F, 418, {
        0x50A7E8: 'mov dword ptr [esi + 4], edi', 0x50A7EB: 'mov dword ptr [esi + 0xc], edi',
        0x50A7EE: 'mov dword ptr [esi + 8], edi', 0x50A7FD: 'mov eax, dword ptr [ebx + esi + 0x70]',
        0x50A803: 'jle 0x50aa68', 0x50A81B: 'xor ecx, ecx', 0x50A81D: 'lea eax, [esi + 0x6c]',
        0x50A82F: 'cmp edi, dword ptr [eax]', 0x50A833: 'mov dword ptr [esp + 0x24], ecx',
        0x50A83C: 'add eax, 0x230', 0x50A844: 'je 0x50a820',
        0x50AA31: 'mov word ptr [ecx], 0xfffe',
        0x50AA3C: 'mov dword ptr [eax + edx + 0x94], 0xfffffffe',
        0x50AAAF: 'cmp word ptr [ebx + 0x10], 2', 0x50AAB4: 'jne 0x50aabe',
        0x50AAB6: 'mov eax, dword ptr [ebx + 0x8c]',
        0x50AABE: 'mov eax, dword ptr [ebx + 0xc]', 0x50AAC1: 'add eax, 0x5c',
        0x50AAC4: 'mov edx, eax', 0x50AAC6: 'mov dword ptr [esp + 0x28], eax',
        0x50AACA: 'cmp word ptr [edx], -1',
        0x50AACE: 'jne 0x50abf2', 0x50AB46: 'mov dword ptr [ebx + 0x94], edi',
        0x50AB4C: 'mov edx, dword ptr [ecx*4 + 0x5fce24]',
        0x50AB53: 'mov dword ptr [ebx + 0x228], edx',
        0x50AB59: 'mov ecx, dword ptr [ecx*4 + 0x5fce24]',
        0x50AB60: 'mov dword ptr [ebx + 0x22c], ecx',
        0x50ABA3: 'call dword ptr [edx + 0x25c]', 0x50ABAF: 'mov edx, dword ptr [esp + 0x28]',
        0x50ABB3: 'mov dword ptr [ebx + 0x90], eax', 0x50ABB9: 'mov word ptr [edx], di'})
    if any(i.mnemonic == 'call' for i in scan if 0x50AAC6 < i.address < 0x50ABA3):
        raise ValueError('Unexpected intervening status call')
    post = checked(decode, 0x50AC17, 0x50B151, 328, {
        0x50AC1F: 'mov esi, dword ptr [ebp + 0x47294]',
        0x50AC29: 'mov eax, dword ptr [eax + 0x94]',
        0x50AC37: 'mov edx, dword ptr [ebp + 0x47298]',
        0x50AC49: 'lea esi, [edx + eax*4]',
        0x50B133: 'add ecx, 0x230', 0x50B139: 'cmp ecx, 0x7a80',
        0x50B143: 'jl 0x50ac1f'})
    counts, other = group_destinations(post)
    fields = [o.mem.disp for i in post for o in i.operands
              if o.type == X86_OP_MEM and o.access & CS_AC_WRITE and o.mem.base == X86_REG_EBP]
    calls = [i.op_str for i in post if i.mnemonic == 'call']
    if (other or counts != {0x47290: 3, 0x47358: 33}
            or fields != [0x47350, 0x47350, 0x4732C, 0x47350]
            or calls != ['0x4f30f0']+['dword ptr [0x79e0b0]']*3):
        raise ValueError('Review post-draw stores or calls')
    print('Post-draw: 3 stores through +47290, 33 through +47358, none directly through +47294.')
