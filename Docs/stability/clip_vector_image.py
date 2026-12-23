"""Check the two receiver passes in the pinned PE. No game code is run."""
from collections import Counter

from capstone import CS_AC_WRITE
from capstone.x86_const import X86_OP_MEM, X86_REG_ESP

from clip_lifetime import checked, reaching_writes
from clip_records import submission_edges


def branch_calls(block, choices):
    """Keep both local edges except the reviewed branch-two selectors."""
    edges = submission_edges(block)
    pending = [block[0].address]
    seen = set()
    while pending:
        pc = pending.pop()
        if pc in seen:
            continue
        seen.add(pc)
        if pc not in edges:
            raise ValueError(f'Unexpected receiver edge to {pc:08X}')
        if pc in choices:
            if choices[pc] not in edges[pc]:
                raise ValueError(f'Review receiver selector at {pc:08X}')
            pending.append(choices[pc])
        else:
            pending.extend(edges[pc])
    if not seen.issuperset(choices):
        raise ValueError('Unreachable receiver selector')
    return {i.address for i in block if i.address in seen and i.mnemonic == 'call'}


def destinations(block):
    for i in block:
        for op in i.operands:
            if op.type == X86_OP_MEM and op.access & CS_AC_WRITE and op.mem.base != X86_REG_ESP:
                yield i, op


def check_writers(block, reg, definition):
    stores = Counter()
    copies = []
    sites = set()
    for i, op in destinations(block):
        if i.mnemonic.startswith('rep '):
            copies.append(i.mnemonic)
        else:
            sites.add(i.address)
            stores[i.reg_name(op.mem.base), op.mem.index, op.mem.disp, op.size] += 1
    expected = {(reg, 0, 0x210, 4): 3, (reg, 0, 0x214, 4): 4, (reg, 0, 0x218, 4): 3}
    if (stores != expected or any(v != {definition} for v in
                                  reaching_writes(block, reg, sites).values())
            or copies != ['rep stosd', 'rep stosb']*2 + ['rep movsd', 'rep movsb',
                                                        'rep stosd', 'rep stosb', 'rep movsd']):
        raise ValueError('Review receiver append destinations')


def check_vector(decode, word):
    slots = {0x25C: 0x512E30, 0x260: 0x510A00, 0x264: 0x511A80, 0x268: 0x5115E0,
             0x26C: 0x5121B0, 0x270: 0x512170, 0x274: 0x5128D0, 0x280: 0x512E10,
             0x284: 0x512BB0, 0x290: 0x510820}
    if any(word(0x5C4AE4+k) != v for k, v in slots.items()):
        raise ValueError('Review candidate receiver dispatch')
    checked(decode, 0x4F7650, 0x4F7676, 11, {
        0x4F765C: 'push 0xd20', 0x4F7661: 'call 0x59aace',
        0x4F766B: 'mov dword ptr [esi + 0x47298], eax'})
    checked(decode, 0x50A775, 0x50A7AA, 14, {
        0x50A777: 'mov edx, dword ptr [ebp + 0x47298]',
        0x50A77D: 'cmp word ptr [esi + edx + 0x10], 2',
        0x50A78E: 'call dword ptr [edx + 0x270]', 0x50A79F: 'add esi, 0x3c',
        0x50A7A2: 'cmp esi, 0xd20'})
    checked(decode, 0x512170, 0x5121A3, 20, {
        0x512178: 'cmp dword ptr [esi + 0x30], edi', 0x51217B: 'je 0x51219e',
        0x51217D: 'mov eax, dword ptr [esi + 0x34]', 0x512187: 'call 0x59a966',
        0x51218C: 'mov ecx, dword ptr [esi + 0x38]', 0x512193: 'call 0x59a966'})
    checked(decode, 0x50AB35, 0x50ABA9, 28, {
        0x50AB35: 'lea esi, [edi + edi*2]', 0x50AB38: 'push edi',
        0x50AB39: 'lea esi, [esi + esi*4]', 0x50AB3C: 'shl esi, 2',
        0x50AB76: 'mov ecx, esi', 0x50AB7C: 'add ecx, dword ptr [ebp + 0x47298]',
        0x50AB8F: 'push ecx', 0x50ABA3: 'call dword ptr [edx + 0x25c]'})
    checked(decode, 0x512BB0, 0x512E07, 199, {
        0x512BD7: 'movsx eax, word ptr [ebx + 0x8a]', 0x512BDE: 'shl eax, 2',
        0x512BE2: 'call 0x59aace', 0x512BF5: 'xor eax, eax',
        0x512BFC: 'rep stosd dword ptr es:[edi], eax',
        0x512C54: 'mov eax, dword ptr [eax + 0x1c]', 0x512C57: 'mov edi, dword ptr [esp + 0x18]',
        0x512C5C: 'mov eax, dword ptr [eax + ecx]', 0x512C5F: 'add ecx, 0xc',
        0x512C62: 'mov dword ptr [edi + eax*4], 1', 0x512D9C: 'call 0x59a966',
        0x512DEF: 'call dword ptr [edx + 0x284]'})
    outer = checked(decode, 0x512E30, 0x5131E8, 264, {
        0x512E3D: 'lea ecx, [esp + 0xb]', 0x512E43: 'lea edx, [esp + 0x28]',
        0x512E47: 'lea ecx, [esp + 0x1c]', 0x512E5A: 'call dword ptr [eax + 0x284]',
        0x512E7C: 'mov dword ptr [esi + 0x194], eax',
        0x512EC7: 'mov dword ptr [esi + 0x1a8], ecx',
        0x512E37: 'mov esi, dword ptr [esp + 0x48]', 0x512ECD: 'xor ebp, ebp',
        0x512ECF: 'lea edi, [esi + 0x1ac]', 0x512ED7: 'push -1', 0x512EDC: 'push 0',
        0x512EF2: 'fstp dword ptr [edi]', 0x512F03: 'fstp dword ptr [edi + 4]',
        0x512F13: 'lea ecx, [esi + 0x20c]', 0x512F1F: 'fstp dword ptr [edi + 8]',
        0x512F22: 'call 0x516b50', 0x512F2D: 'push esi',
        0x512F37: 'call dword ptr [edx + 0x260]', 0x513034: 'inc ebp',
        0x513035: 'add edi, 0xc', 0x513038: 'cmp ebp, 8', 0x51303B: 'jl 0x512ed5',
        0x513048: 'je 0x5131a2', 0x51304E: 'mov eax, dword ptr [esi + 0x210]',
        0x513054: 'xor edi, edi', 0x513060: 'je 0x513071', 0x513063: 'call 0x59a966',
        0x51306B: 'mov dword ptr [esi + 0x210], edi',
        0x513075: 'mov dword ptr [esi + 0x218], edi',
        0x51307B: 'mov dword ptr [esi + 0x214], edi',
        0x513087: 'call dword ptr [edx + 0x268]', 0x513167: 'push esi',
        0x51316E: 'call dword ptr [edx + 0x264]', 0x513174: 'mov ecx, dword ptr [esp + 0x58]',
        0x51317A: 'push ecx', 0x51317B: 'push esi', 0x51317E: 'call dword ptr [eax + 0x26c]',
        0x51319A: 'call dword ptr [edx + 0x274]', 0x5131BA: 'call dword ptr [edx + 0x280]'})
    sites = (0x512ECF, 0x512F13, 0x512F2D, 0x51306B, 0x513167, 0x51317B, 0x51319A)
    if any(v != {0x512E37} for v in reaching_writes(outer, 'esi', sites).values()):
        raise ValueError('Review receiver root argument')
    checked(decode, 0x516B50, 0x516B8C, 27, {
        0x516B57: 'cmp eax, -1', 0x516B5D: 'je 0x516b62', 0x516B66: 'xor esi, esi',
        0x516B68: 'cmp ebp, esi', 0x516B6A: 'jne 0x516b8c', 0x516B74: 'call 0x59a966',
        0x516B7C: 'mov dword ptr [ebx + 4], esi', 0x516B7F: 'mov dword ptr [ebx + 0xc], esi',
        0x516B82: 'mov dword ptr [ebx + 8], esi'})
    checked(decode, 0x5115E0, 0x511A7F, 281, {
        0x511600: 'fstp dword ptr [esi + 0x220]', 0x511662: 'fst dword ptr [esi + 0x224]',
        0x5119B7: 'lea edi, [esi + 0xdc]', 0x5119BD: 'mov ecx, 0x10',
        0x511A74: 'rep movsd dword ptr es:[edi], dword ptr [esi]'})
    checked(decode, 0x512E10, 0x512E23, 5, {
        0x512E19: 'mov ecx, dword ptr [eax + 0xc]', 0x512E1C: 'mov word ptr [ecx + 0x5c], dx'})

    corner = checked(decode, 0x510A00, 0x5115DE, 925, {
        0x510ABA: 'mov eax, dword ptr [ebp + 0x47268]', 0x510AC0: 'cmp eax, 1',
        0x510EEB: 'cmp eax, 2', 0x511011: 'mov edx, dword ptr [esp + 0x90]',
        0x51101B: 'push edx', 0x51126C: 'mov eax, dword ptr [ebp + 0x47268]',
        0x511279: 'cmp eax, 1', 0x511513: 'cmp eax, 2',
        0x5115A4: 'mov ecx, dword ptr [esp + 0x90]', 0x5115AE: 'push ecx'})
    collect = checked(decode, 0x511A80, 0x512168, 538, {
        0x511B9F: 'mov eax, dword ptr [edi + 0x47268]', 0x511BAA: 'cmp eax, 1',
        0x511FA2: 'cmp eax, 2', 0x5120F3: 'mov ebx, dword ptr [esp + 0x50]',
        0x512103: 'push ebx', 0x512104: 'call dword ptr [edx + 0x290]'})
    early = branch_calls(corner, {0x510AC7: 0x510EEB, 0x510EEE: 0x510EF4,
                                  0x511282: 0x511513, 0x511516: 0x51151C})
    late = branch_calls(collect, {0x511BB1: 0x511FA2, 0x511FA5: 0x511FAB})
    direct = {i.address for i in corner if i.mnemonic == 'call' and i.op_str == '0x510540'}
    virtual = {i.address for i in collect if i.mnemonic == 'call' and '+ 0x290]' in i.op_str}
    if (len(direct) != 8 or early & direct != {0x51101C, 0x5115AF}
            or len(virtual) != 4 or late & virtual != {0x512104}
            or list(destinations(corner+collect))):
        raise ValueError('Review receiver paths and writes')

    first = checked(decode, 0x510540, 0x51081D, 234, {
        0x510544: 'mov ebp, dword ptr [esp + 0x2c]',
        0x510548: 'cmp dword ptr [ebp + 0x214], 0x1e2', 0x510552: 'jle 0x51055b',
        0x510679: 'lea ebx, [esi + 1]', 0x5106C4: 'shl edi, 5', 0x5106C8: 'call 0x59aace',
        0x510734: 'mov ecx, dword ptr [ebp + 0x21c]', 0x510746: 'sar ecx, 3',
        0x51074E: 'mov ecx, 4', 0x510762: 'lea eax, [edi + ecx]', 0x510775: 'shl eax, 5',
        0x510779: 'call 0x59aace', 0x5107FA: 'shl edi, 5', 0x5107FF: 'mov ecx, 8'})
    second = checked(decode, 0x510820, 0x5109FC, 149, {
        0x510824: 'mov ebx, dword ptr [esp + 0x28]',
        0x510828: 'cmp dword ptr [ebx + 0x214], 0x1e2', 0x510832: 'jg 0x5109f5',
        0x510866: 'inc ebp', 0x5108AC: 'shl edi, 5', 0x5108B0: 'call 0x59aace',
        0x5108D4: 'mov dword ptr [ebx + 0x218], ebp', 0x5108ED: 'jg 0x51091c',
        0x51091C: 'mov ecx, dword ptr [ebx + 0x21c]', 0x51092E: 'sar ecx, 3',
        0x510936: 'mov ecx, 4', 0x51094A: 'lea eax, [edi + ecx]', 0x51095D: 'shl eax, 5',
        0x510961: 'call 0x59aace', 0x510972: 'shl ecx, 5', 0x510998: 'shl ecx, 5',
        0x5109B6: 'call 0x59a966', 0x5109E2: 'shl edi, 5', 0x5109E7: 'mov ecx, 8'})
    check_writers(first, 'ebp', 0x510544)
    check_writers(second, 'ebx', 0x510824)
    checked(decode, 0x5121B0, 0x5124DB, 222, {
        0x5121C6: 'mov edi, dword ptr [eax + 0x214]', 0x5121DA: 'lea ecx, [edi + edi*8]',
        0x5121DD: 'mov dword ptr [ebp + 0x30], edi', 0x5121E0: 'shl ecx, 3',
        0x5121E4: 'call 0x59aace', 0x5121E9: 'lea edx, [edi + edi*8]',
        0x5121EE: 'shl edx, 2', 0x5121F2: 'mov dword ptr [ebp + 0x34], ebx',
        0x5121F5: 'call 0x59aace', 0x5121FA: 'mov dword ptr [ebp + 0x38], eax',
        0x512382: 'cmp ecx, 2', 0x5123A3: 'lea edi, [ebx + 8]',
        0x5123BD: 'mov eax, dword ptr [edx + 0x210]', 0x5123E5: 'mov word ptr [eax], dx',
        0x5123F9: 'fst dword ptr [edi - 8]', 0x51245A: 'mov dword ptr [edi + 0xc], edx',
        0x512478: 'mov dword ptr [ebp - 4], ecx', 0x512485: 'mov dword ptr [ebp], edx',
        0x51248F: 'add edi, 0x18', 0x512492: 'add ebp, 8', 0x512495: 'cmp ebx, 3',
        0x5124A0: 'jl 0x5123d7', 0x5124B7: 'add ebx, 0x20', 0x5124BA: 'add edx, 0x24'})
    print('Vector: branch 2 reaches 2/8 corner and 1/4 collection append sites. '
          'Direct header stores only at +210/+214/+218.')
