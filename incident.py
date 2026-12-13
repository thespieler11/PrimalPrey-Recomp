"""Read-only reconstruction of the 13 Dec incident. No executable is started."""
import argparse
import difflib
import json
from pathlib import Path
import struct
import zipfile
from baseline import BUILD, GAME, LAB, EXE, check, digest, inventory

INCIDENT = LAB / 'incidents' / '20261213-161014'
DUMP_HASH = '009A7C6281A3D1E26BB572E3E915C0EA35CB80ADDFB37E23556AEDD981159858'


def check_frames(regs, captured, image, base):
    """Check this build's hand-decoded frames, not a general x86 unwinder."""
    # In the pinned PE, .text RVA and raw file offset both start at 0x1000.
    def code(va, size):
        return image[va-base:va-base+size]

    def word(va):
        return struct.unpack('<I', captured(va, 4))[0]

    ip, sp = regs['EIP'], regs['ESP']
    if base != 0x400000 or ip != 0x528DCA or digest(image) != BUILD:
        raise ValueError('Frame analysis requires the incident build and address')
    if captured(ip-128, 256) != code(ip-128, 256):
        raise ValueError('Captured code differs from archive')
    print('256 captured code bytes match the archive')

    # Two frameless routines each save five words. Each RET 8 also
    # removes two arguments. The next two functions use EBP frames.
    edge_return = sp + 5*4
    triangle_return = edge_return + 12 + 5*4
    fill_bp = triangle_return + 12 + 0x68
    loop_bp = word(fill_bp)
    for slot, expected, dest in ((edge_return, 0x528F0D, 0x528CB0),
                                 (triangle_return, 0x529473, 0x528E70),
                                 (fill_bp+4, 0x529A65, 0x529457)):
        ret = word(slot)
        opcode, disp = struct.unpack('<Bi', code(ret-5, 5))
        if ret != expected or opcode != 0xE8 or ret+disp != dest:
            raise ValueError(f'Unexpected call at return slot {slot:08X}')
        print(f'[{slot:08X}] return {ret:08X}, direct call to {dest:08X}')

    # The second edge uses adjacent pointer slots in its caller. The
    # callee overwrote both argument words, so reconstruct their addresses.
    left = triangle_return + 4
    right = left + 4
    index = word(fill_bp-0x68)  # EDI saved on entry to the byte span fill
    offset = word(loop_bp-4)
    vertices = word(fill_bp+8)
    if (word(sp+0x18) != 1 or regs['ECX'] != left or word(left) != vertices+8
            or word(right) != 0x792D68 or right+4 != fill_bp-0x68
            or word(right+4) != regs['EDX'] or offset != 12*index
            or vertices != loop_bp-0x2C or word(loop_bp+4) != 0x512AEC):
        raise ValueError('Endpoint slots or loop context disagree')
    print(f'Endpoint slots {left:08X} -> {word(left):08X}, {right:08X} -> {word(right):08X}')
    print(f'[{right+4:08X}] saved EDI = {index} = fault address, loop offset {offset:#x}')
    points = list(struct.iter_unpack('<ii', captured(vertices, 32)))
    print('Signed endpoint pairs', points)
    # Replay the lower-bound clip using x86 ADD (wrap before SAR).
    # The three scratch pairs rotate as each midpoint replaces a bound.
    lo, hi = points[2], points[1]
    for step in range(1, 34):
        mid = tuple(((a+b+2**31) % 2**32 - 2**31) >> 1 for a, b in zip(lo, hi))
        if mid[0] == 0:
            break
        if mid[0] < 0:
            lo = mid
        else:
            hi = mid
    else:
        raise ValueError('Lower-bound replay did not converge')
    for addr, pair in ((0x792DA0, lo), (0x792D58, hi), (word(right), mid)):
        if captured(addr, 8) != struct.pack('<ii', *pair):
            raise ValueError(f'Clip replay mismatch at {addr:08X}')
    print(f'Clip replay matched all three pairs after {step} midpoints, result {mid}')


def analyze(lab=LAB):
    incident = lab / 'incidents' / INCIDENT.name
    dump = (incident / 'PrimalPrey.exe.160164.dmp').read_bytes()
    dump_hash = digest(dump)
    print('SHA256', dump_hash)
    if dump[:4] != b'MDMP' or dump_hash != DUMP_HASH:
        raise ValueError('Expected the preserved December minidump')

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
    ranges = [read('QII', memory + 4 + j * 16) for j in range(read('I', memory)[0])]

    def captured(va, length):
        for start, size, pos in ranges:
            if start <= va and va + length <= start + size:
                off = pos + va - start
                return dump[off:off+length]
        raise ValueError(f'Not captured at {va:08X}')

    instruction = captured(ip, 2)
    # This single known x86 instruction is decoded explicitly, with no debugger.
    if (instruction != bytes.fromhex('8B 12') or access or ip != regs['EIP']
            or address != regs['EDX'] or not path.lower().endswith('\\' + EXE.lower())):
        raise ValueError('Unexpected context')
    print('8B 12  MOV EDX, DWORD PTR [EDX]  (32-bit read)')
    if lab == LAB:
        ref = check()
        original = inventory(GAME)
        print('Files in verified archive', len(ref), 'Original identical', original == ref)
        if original != ref:
            raise ValueError('Use preserved baseline for diff')
    else:
        ref = json.loads((lab/'manifest.json').read_text())
    names = ('config.cfg', 'dgVoodoo.conf', 'trophies.txt')
    with zipfile.ZipFile(lab/'original.zip') as archive:
        baseline = {name: archive.read(name) for name in (EXE, *names)}
    for name, data in baseline.items():
        if digest(data) != ref[name]:
            raise ValueError(f'Archive mismatch for {name}')
    check_frames(regs, captured, baseline[EXE], base)
    for name in names:
        print(name, 'same as backup', (incident/name).read_bytes() == baseline[name])
    old = baseline['config.cfg'].decode('ascii').splitlines()
    new = (incident/'config.cfg').read_text(encoding='ascii').splitlines()
    print('\n'.join(difflib.unified_diff(old, new, 'original', 'incident', n=0, lineterm='')))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lab', type=Path, default=LAB,
                        help='External Lab directory (checks only the four archive members used)')
    analyze(parser.parse_args().lab)
