"""December registration and attachment checks. All addresses refer to the pinned PE."""
from collections import Counter
from math import isfinite
from struct import pack, unpack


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
    if callbacks[0x40B584] != 15 or len(callbacks) != 6:
        raise ValueError('Review descriptor overrides')

    def verify(start, end, expected):
        ops = decode(start, end)
        if not ops or ops[-1].address+ops[-1].size != end:
            raise ValueError(f'Incomplete registration block at {start:08X}')
        sites = {i.address: i.mnemonic+' '+i.op_str for i in ops}
        for pc, instruction in expected.items():
            if sites.get(pc) != instruction:
                raise ValueError(f'Review registration site {pc:08X}')

    verify(0x413C0C, 0x413D15, {
        0x413C40: 'call 0x410aa0', 0x413C4C: 'jne 0x413d04',
        0x413CB8: 'push 3', 0x413CD5: 'call dword ptr [edx + 0x20c]',
        0x413CFA: 'push 1', 0x413CFF: 'call 0x40e9c6'})
    verify(0x424F10, 0x424F61, {
        0x424F2B: 'and eax, 2', 0x424F42: 'call dword ptr [edx + 0x24]'})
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
    verify(0x4BF42E, 0x4BF527, {
        0x4BF4A0: 'call dword ptr [edx + 0x44]', 0x4BF4B5: 'mov dx, word ptr [ecx + 0xb4]',
        0x4BF4BC: 'mov word ptr [eax + 0x60], dx', 0x4BF4CB: 'mov edx, dword ptr [ecx + 0xa4]',
        0x4BF4D1: 'mov dword ptr [eax + 0x24], edx', 0x4BF4DF: 'mov edx, dword ptr [ecx + 0xa8]',
        0x4BF4E5: 'mov dword ptr [eax + 0x28], edx', 0x4BF4FE: 'je 0x4bf527',
        0x4BF516: 'je 0x4bf527', 0x4BF520: 'mov dword ptr [eax + 0x24], 0x3a83126f'})
    verify(0x504366, 0x50439C, {
        0x504374: 'jne 0x50490a', 0x504388: 'jne 0x50490a', 0x504396: 'jle 0x50490a'})
    if word(0x5C0F10) != 0:
        raise ValueError('Review comparison constant')
    print('Registration: 20 candidate tables share list methods, 15 use the base descriptor callback.')
    for weights in ((0, 0), (0, 1), (1, 0), (0.5, 0.5)):
        stored, selected = face_route(0, *weights)
        print(f'Synthetic face 0, selector -1, stored weights {stored}, face route {selected}')
