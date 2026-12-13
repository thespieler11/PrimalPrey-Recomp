"""Read-only reconstruction of the 13 Dec incident. No executable is started."""
import difflib
import struct
from baseline import GAME, LAB, EXE, check, digest, inventory

INCIDENT = LAB / 'incidents' / '20261213-161014'


def analyze():
    dump = (INCIDENT / 'PrimalPrey.exe.160164.dmp').read_bytes()
    print('SHA256', digest(dump))
    if dump[:4] != b'MDMP':
        raise ValueError('Expected Windows minidump')

    def read(fmt, pos):
        return struct.unpack_from('<' + fmt, dump, pos)

    count, directory = read('II', 8)
    streams = {kind: start for kind, size, start in
               (read('III', directory + i * 12) for i in range(count))}
    ex = streams[6]
    thread, _, code, _, _, ip, nargs, _, access, address = read('IIIIQQIIQQ', ex)
    size, ctx = read('II', ex + 160)
    if code != 0xc0000005 or nargs < 2 or size != 716 or read('H', streams[7])[0] != 0:
        raise ValueError('Expected x86 access violation')
    print(f'Thread {thread:#x}, {code:#x}, access {access}, address {address:#010x}')
    names = 'EDI ESI EBX EDX ECX EAX EBP EIP CS EFLAGS ESP SS'.split()
    regs = dict(zip(names, read('12I', ctx + 156)))
    print(' '.join(f'{k}={v:08X}' for k, v in regs.items()))
    modules = streams[4]
    for j in range(read('I', modules)[0]):
        base, length, _, stamp, name = read('QIIII', modules + 4 + j * 108)
        if base <= ip < base + length:
            path = dump[name+4:name+4+read('I', name)[0]].decode('utf-16-le')
            print(f'{path.split(chr(92))[-1]} base {base:#010x}, offset {ip-base:#010x}, stamp {stamp:#x}')
            break
    else:
        raise ValueError('No containing image')
    memory = streams[5]
    for j in range(read('I', memory)[0]):
        start, size, pos = read('QII', memory + 4 + j * 16)
        if start <= ip and ip + 2 <= start + size:
            off = pos + ip - start
            instruction = dump[off:off+2]
            break
    else:
        raise ValueError('Instruction not captured')
    # This single known x86 instruction is decoded explicitly, with no debugger.
    if (instruction != bytes.fromhex('8B 12') or access or ip != regs['EIP']
            or address != regs['EDX'] or not path.lower().endswith('\\' + EXE.lower())):
        raise ValueError('Unexpected context')
    print('8B 12  MOV EDX, DWORD PTR [EDX]  (32-bit read)')
    ref = check()
    original = inventory(GAME)
    print('Files in verified archive', len(ref), 'Original identical', original == ref)
    for name in ('config.cfg', 'dgVoodoo.conf', 'trophies.txt'):
        print(name, 'same as backup', digest((INCIDENT/name).read_bytes()) == ref[name])
    if original != ref:
        raise ValueError('Use preserved baseline for diff')
    old, new = [(p/'config.cfg').read_text().splitlines() for p in (GAME, INCIDENT)]
    print('\n'.join(difflib.unified_diff(old, new, 'original', 'incident', n=0, lineterm='')))


if __name__ == '__main__':
    analyze()
