"""December registration and attachment checks. All addresses refer to the pinned PE."""
from collections import Counter
from math import isfinite
from struct import pack, unpack

from capstone import CS_AC_WRITE
from capstone.x86_const import X86_OP_MEM, X86_REG_EBP

from clip_records import submission_edges


def normal_returns(ops, blocked=()):
    """Reachable normal returns with both branch outcomes and opaque returning calls."""
    edges = submission_edges(ops)
    seen = set(blocked)
    pending = [ops[0].address]
    exits = set()
    while pending:
        pc = pending.pop()
        if pc in seen:
            continue
        if pc not in edges:
            raise ValueError('Unreviewed descriptor callback exit')
        seen.add(pc)
        if not edges[pc]:
            exits.add(pc)
        pending.extend(edges[pc])
    return exits


def check_overrides(decode, callbacks):
    # The base result is held in a frame local across the conditional edits.
    wrappers = ((0x4CCB36, 0x4CCB53, 0x4CCC46, 0x4CCC56),
                (0x4BCE82, 0x4BCEA2, 0x4BCFA3, 0x4BCFB3),
                (0x4CC3F3, 0x4CC40D, 0x4CC4BF, 0x4CC4CF))
    expected = Counter({0x40B584: 15, 0x4D93A0: 1, 0x4DB581: 1})
    expected.update(a for a, _, _, _ in wrappers)
    if callbacks != expected:
        raise ValueError('Review descriptor overrides')
    for start, call, reload, end in wrappers:
        ops = decode(start, end+1)
        sites = {i.address: i.mnemonic+' '+i.op_str for i in ops}
        stores = {i.address for i in ops if i.address > call for op in i.operands
                  if op.type == X86_OP_MEM and op.access & CS_AC_WRITE
                  and op.mem.base == X86_REG_EBP and -4-op.size < op.mem.disp < 0}
        if (sites.get(call) != 'call 0x40b584' or stores != {call+5}
                or sites.get(call+5) != 'mov dword ptr [ebp - 4], eax'
                or sites.get(reload) != 'mov eax, dword ptr [ebp - 4]'
                or normal_returns(ops) != {end}
                or any(normal_returns(ops, (pc,)) for pc in (call, call+5, reload))):
            raise ValueError(f'Review base descriptor result at {start:08X}')
    other = decode(0x4D93A0, 0x4D97F6)
    alternate = {i.address for i in other if i.mnemonic == 'mov'
                 and i.op_str == 'word ptr [eax + 0x58], 1'}
    if (alternate != {0x4D94CF, 0x4D95CE} or normal_returns(other) != {0x4D97F5}
            or normal_returns(other, alternate)):
        raise ValueError('Review alternate descriptor selection')
    print('Three wrappers reload the base result. A fourth sets +58 to 1 on both routes.')


def face_route(index, first, second, selector=-1):
    """Model the finite-input case from 004BF4B5 through the 00504366 gate.

    The two indices are signed words. A positive result describes the choice
    of builder only. It does not validate the face index or matrix.
    """
    if not all(-32768 <= n <= 32767 for n in (index, selector)):
        raise ValueError('Expected signed word indices')
    first, second = unpack('<ff', pack('<ff', first, second))
    if not isfinite(first) or not isfinite(second):
        raise ValueError('Review unordered inputs separately')
    if first == second == 0:
        first, = unpack('<f', pack('<I', 0x3A83126F))
    return (first, second), selector < 0 and index >= 0 and first != 0 and second != 0


def check_registration(decode, word):
    # Candidate object tables sharing the +80 initialization method.
    tables = (0x5C0F1C, 0x5C1510, 0x5C15A8, 0x5C1A3C, 0x5C1CCC, 0x5C1DBC, 0x5C1EA4,
              0x5C2024, 0x5C21C8, 0x5C264C, 0x5C26D8, 0x5C2B10, 0x5C43A0, 0x5C44D4,
              0x5C4620, 0x5C46FC, 0x5C479C, 0x5C485C, 0x5C493C, 0x5C4A3C)
    if any((word(t+0x44), word(t+0x50), word(t+0x80)) != (0x40D46C, 0x40D7E4, 0x409C4A)
           for t in tables):
        raise ValueError('Review object list dispatch')
    callbacks = Counter(word(t+0x24) for t in tables)
    check_overrides(decode, callbacks)

    def verify(start, end, expected):
        ops = decode(start, end)
        if not ops or ops[-1].address+ops[-1].size != end:
            raise ValueError(f'Incomplete registration block at {start:08X}')
        sites = {i.address: (i.mnemonic+' '+i.op_str).rstrip() for i in ops}
        for pc, instruction in expected.items():
            if sites.get(pc) != instruction:
                raise ValueError(f'Review registration site {pc:08X}')

    verify(0x413C0C, 0x413D15, {
        0x413C40: 'call 0x410aa0', 0x413C4C: 'jne 0x413d04',
        0x413CB8: 'push 3', 0x413CD5: 'call dword ptr [edx + 0x20c]',
        0x413CFA: 'push 1', 0x413CFF: 'call 0x40e9c6'})
    verify(0x424F10, 0x424F61, {
        0x424F2B: 'and eax, 2', 0x424F42: 'call dword ptr [edx + 0x24]'})
    verify(0x4DB581, 0x4DB595, {0x4DB58F: 'xor eax, eax'})
    verify(0x40D46C, 0x40D5BD, {
        0x40D4FF: 'push 0', 0x40D50E: 'call 0x59ac8a', 0x40D515: 'jne 0x40d58e',
        0x40D524: 'call 0x40f950', 0x40D530: 'call 0x40ee14',
        0x40D598: 'call dword ptr [eax + 0x24]'})
    verify(0x40D7E4, 0x40D8F7, {
        0x40D882: 'je 0x40d8a8', 0x40D88E: 'call dword ptr [edx + 0x24]',
        0x40D89B: 'mov dword ptr [ecx], eax', 0x40D8A0: 'add edx, 4'})
    verify(0x40B584, 0x40BA13, {
        0x40B785: 'mov dword ptr [ecx], eax', 0x40B887: 'mov word ptr [edx + 0x5a], 0',
        0x40B899: 'mov eax, dword ptr [edx + 0xe4]', 0x40B89F: 'mov dword ptr [ecx + 0x48], eax',
        0x40B970: 'call dword ptr [eax + 0x50]', 0x40B9AD: 'mov word ptr [ecx + 0x5c], dx',
        0x40B9C0: 'mov dword ptr [ecx + 0x64], eax', 0x40B9C6: 'mov edx, dword ptr [ecx + 0x110]'})
    if tuple(word(0x5C44D4+slot) for slot in (0x24, 0x68, 0x9C, 0xAC)) != (
            0x4BCE82, 0x4BD265, 0x4BEB0D, 0x4BF42E):
        raise ValueError('Review attachment dispatch table')
    verify(0x4BC51E, 0x4BC685, {
        0x4BC55C: 'mov dword ptr [eax], 0x5c44d4', 0x4BC57A: 'je 0x4bc661',
        0x4BC583: 'mov ecx, dword ptr [ebp + 8]', 0x4BC586: 'mov dword ptr [eax + 0x1b0], ecx',
        0x4BC5E3: 'mov ecx, dword ptr [eax + 0x1b0]', 0x4BC5EC: 'mov eax, dword ptr [ecx + 0x84]',
        0x4BC5F2: 'mov dword ptr [edx + 0x1cc], eax'})
    verify(0x4BCE82, 0x4BCFB4, {
        0x4BCEAD: 'cmp dword ptr [eax + 0x1cc], 1', 0x4BCEB4: 'jne 0x4bcfa3',
        0x4BCF76: 'mov word ptr [eax + 0x5a], 1'})
    verify(0x4BD265, 0x4BD578, {
        0x4BD299: 'mov dword ptr [ebp - 0xb8], ecx', 0x4BD2C5: 'jne 0x4bd2e7',
        0x4BD2F0: 'mov edx, dword ptr [eax + 0x1b4]', 0x4BD2F6: 'cmp edx, dword ptr [ecx]',
        0x4BD2F8: 'jne 0x4bd31a', 0x4BD37E: 'and edx, 0x10', 0x4BD383: 'je 0x4bd3af',
        0x4BD3B5: 'and edx, 2', 0x4BD3BA: 'je 0x4bd3e6', 0x4BD3EC: 'and edx, 0x100',
        0x4BD3F4: 'je 0x4bd420', 0x4BD426: 'and edx, 0x400', 0x4BD42E: 'je 0x4bd4fd',
        0x4BD500: 'mov ecx, dword ptr [eax + 4]', 0x4BD503: 'and ecx, 0x20',
        0x4BD508: 'je 0x4bd52f', 0x4BD50C: 'mov edx, dword ptr [ebp + 8]',
        0x4BD50F: 'push edx', 0x4BD513: 'push eax', 0x4BD51C: 'mov ecx, dword ptr [ebp - 0xb8]',
        0x4BD522: 'call dword ptr [edx + 0x9c]'})
    verify(0x416900, 0x41691A, {0x416911: 'add eax, 0x12c'})
    verify(0x4BEB0D, 0x4BF13C, {
        0x4BEB41: 'mov dword ptr [ebp - 0x154], ecx', 0x4BEBA6: 'mov ecx, dword ptr [ebp + 0xc]',
        0x4BEBA9: 'mov edx, dword ptr [ecx]', 0x4BEBBD: 'cmp ecx, dword ptr [eax + 0x1b4]',
        0x4BEBC3: 'jne 0x4bebeb', 0x4BF03A: 'call 0x416900', 0x4BF03F: 'cmp dword ptr [eax], 0',
        0x4BF042: 'je 0x4bf076', 0x4BF046: 'mov ecx, dword ptr [ebp + 0xc]',
        0x4BF049: 'push ecx', 0x4BF052: 'mov ecx, dword ptr [ebp - 0x154]',
        0x4BF058: 'call dword ptr [eax + 0xac]', 0x4BF080: 'call 0x4bfbb0'})
    verify(0x4BF42E, 0x4BF527, {
        0x4BF465: 'mov eax, dword ptr [ebp + 8]', 0x4BF468: 'mov ecx, dword ptr [eax]',
        0x4BF48C: 'je 0x4bf763',
        0x4BF4A0: 'call dword ptr [edx + 0x44]', 0x4BF4B5: 'mov dx, word ptr [ecx + 0xb4]',
        0x4BF4BC: 'mov word ptr [eax + 0x60], dx', 0x4BF4CB: 'mov edx, dword ptr [ecx + 0xa4]',
        0x4BF4D1: 'mov dword ptr [eax + 0x24], edx', 0x4BF4DF: 'mov edx, dword ptr [ecx + 0xa8]',
        0x4BF4E5: 'mov dword ptr [eax + 0x28], edx', 0x4BF4FE: 'je 0x4bf527',
        0x4BF516: 'je 0x4bf527', 0x4BF520: 'mov dword ptr [eax + 0x24], 0x3a83126f'})
    verify(0x504366, 0x50439C, {
        0x504374: 'jne 0x50490a', 0x504388: 'jne 0x50490a', 0x504396: 'jle 0x50490a'})
    verify(0x50439C, 0x5046A0, {
        0x5043A3: 'mov edx, dword ptr [ecx + 0x7c]', 0x5043A6: 'lea eax, [eax + eax*8]',
        0x5043A9: 'mov cx, word ptr [edx + eax*4]', 0x504462: 'fmul dword ptr [ecx + 0xbc]',
        0x504572: 'fmul dword ptr [eax + 0x24]', 0x5045B8: 'fmul dword ptr [eax + 0x28]',
        0x5045EF: 'fsubr dword ptr [esp + 0xf8]', 0x504698: 'fsqrt',
        0x50469A: 'fdivr qword ptr [0x5c0ee0]'})
    if word(0x5C0F10) != 0:
        raise ValueError('Review comparison constant')
    print('Registration: 20 candidate tables share list methods, 15 use the base descriptor callback.')
    for weights in ((0, 0), (0, 1), (1, 0), (0.5, 0.5)):
        stored, selected = face_route(0, *weights)
        print(f'Synthetic face 0, selector -1, stored weights {stored}, face route {selected}')
