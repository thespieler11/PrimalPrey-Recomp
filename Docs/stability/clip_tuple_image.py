"""Pinned December image checks for the group +1C and +20 builders."""
from clip_lifetime import checked
from clip_records import submission_edges


def check_tuples(decode):
    block = checked(decode, 0x51CFB7, 0x51D155, 132, {
        # Temporary allocation, including the preceding free's stack argument.
        0x51CFB7: 'movsx eax, word ptr [ebp + 0x8c]',
        0x51CFBE: 'lea ecx, [eax + eax*8]', 0x51CFC1: 'shl ecx, 2',
        0x51CFC4: 'push ecx', 0x51CFC5: 'call 0x59aace',
        0x51CFCA: 'mov dword ptr [esp + 0x24], eax', 0x51CFD1: 'add esp, 8',
        # Reset ESI and allocate three word indices per face in this group.
        0x51CFEB: 'xor esi, esi', 0x51CFF0: 'movsx eax, word ptr [edi + 0xe]',
        0x51CFF4: 'lea ecx, [eax + eax*2]', 0x51CFF7: 'shl ecx, 1',
        0x51CFFA: 'call 0x59aace', 0x51D006: 'mov dword ptr [edi + 0x20], eax',
        0x51D00D: 'jle 0x51d0ec', 0x51D013: 'mov dword ptr [esp + 0x58], esi',
        0x51D017: 'mov ecx, dword ptr [esp + 0x1c]', 0x51D01B: 'lea eax, [esi + esi*2]',
        0x51D020: 'lea eax, [ecx + eax*4 + 8]',
        # Corner ID and finite UV equality. Only append on a miss.
        0x51D028: 'mov ecx, dword ptr [edi + 0x18]', 0x51D02F: 'movsx eax, word ptr [ecx + eax*2]',
        0x51D033: 'mov ecx, dword ptr [ebp + 0x7c]', 0x51D042: 'movsx ebx, word ptr [ecx + ebx*2]',
        0x51D050: 'fld dword ptr [ebx + eax + 8]', 0x51D054: 'fld dword ptr [ecx + eax + 0xc]',
        0x51D06D: 'cmp dword ptr [ebx - 8], eax', 0x51D072: 'fcom dword ptr [ebx - 4]',
        0x51D077: 'test ah, 0x40', 0x51D07E: 'fcomp dword ptr [esp + 0x30]',
        0x51D084: 'test ah, 0x40', 0x51D087: 'jne 0x51d141',
        0x51D08E: 'add ebx, 0xc', 0x51D091: 'cmp ecx, esi',
        0x51D09D: 'mov dword ptr [eax - 8], ebx', 0x51D0A4: 'fstp dword ptr [eax - 4]',
        0x51D0A7: 'mov dword ptr [eax], ebx', 0x51D0B2: 'inc esi',
        0x51D0B3: 'mov word ptr [ebx + eax*2], cx', 0x51D0BB: 'add eax, 0xc',
        0x51D0C2: 'inc edx', 0x51D0C3: 'cmp edx, 3', 0x51D0C6: 'jl 0x51d028',
        0x51D0D9: 'add ebx, 3', 0x51D0E6: 'jl 0x51d017',
        # Publication, copy, release, and the reuse arm beyond RET.
        0x51D0EC: 'lea ebx, [esi + esi*2]', 0x51D0EF: 'shl ebx, 2',
        0x51D0F2: 'push ebx', 0x51D0F3: 'call 0x59aace', 0x51D0F8: 'mov ecx, ebx',
        0x51D0FA: 'mov dword ptr [edi + 0x1c], eax', 0x51D0FF: 'mov word ptr [edi + 0x10], si',
        0x51D103: 'mov esi, dword ptr [esp + 0x20]', 0x51D107: 'mov edi, eax',
        0x51D109: 'shr ecx, 2', 0x51D10C: 'rep movsd dword ptr es:[edi], dword ptr [esi]',
        0x51D114: 'and ecx, 3', 0x51D11A: 'rep movsb byte ptr es:[edi], byte ptr [esi]',
        0x51D126: 'jl 0x51cfe4', 0x51D12C: 'mov eax, dword ptr [esp + 0x1c]',
        0x51D131: 'call 0x59a966', 0x51D14C: 'mov word ptr [ebx + eax*2], cx',
        0x51D150: 'jmp 0x51d0c2'})
    # Both outcomes must reach the same corner increment. Treat calls as returning.
    edges = submission_edges(block)
    pending = [(0x51D028, 0, 0)]
    seen = set()
    outcomes = set()
    while pending:
        pc, appends, indices = pending.pop()
        state = pc, appends, indices
        if state in seen:
            continue
        seen.add(state)
        if pc == 0x51D0C2:
            outcomes.add((appends, indices))
            continue
        if not 0x51D028 <= pc < 0x51D0C2 and not 0x51D141 <= pc <= 0x51D150:
            raise ValueError('Review tuple corner exit')
        appends += pc == 0x51D0B2
        indices += pc in (0x51D0B3, 0x51D14C)
        if max(appends, indices) > 1:
            raise ValueError('Review repeated tuple write')
        pending.extend((target, appends, indices) for target in edges[pc])
    if outcomes != {(0, 1), (1, 1)}:
        raise ValueError('Review tuple reuse and append paths')
    print('Tuple builder: one word per corner, zero or one append. 12 bytes per published tuple.')
