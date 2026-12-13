"""Private game snapshot and test copies."""
from pathlib import Path
import hashlib, json, stat, zipfile, re

ROOT = Path(__file__).resolve().parent
GAME = ROOT / 'Primal Prey'
LAB = ROOT / 'Lab'
ZIP = LAB / 'original.zip'
INDEX = LAB / 'manifest.json'
EXE = 'PrimalPrey.exe'
BUILD = '4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278'
PROFILES = {'baseline': None, 'windowed': 'gfx_fullscreen', 'stereo': 'snd_3denabled',
            'silent': 'snd_enabled'}

def digest(data):
    return hashlib.sha256(data).hexdigest().upper()

def inventory(folder):
    result = {}
    for f in sorted(folder.rglob('*')):
        if f.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f'Unexpected link {f}')
        if f.is_file():
            result[f.relative_to(folder).as_posix()] = digest(f.read_bytes())
    return result

def check():
    expected = json.loads(INDEX.read_text())
    if expected.get(EXE) != BUILD:
        raise ValueError('Unexpected build')
    with zipfile.ZipFile(ZIP) as z:
        if len(z.namelist()) != len(expected) or any(
                digest(z.read(name)) != sha for name, sha in expected.items()):
            raise ValueError('Backup mismatch')
    return expected

def prepare():
    LAB.mkdir(exist_ok=True)
    source = inventory(GAME)
    if source.get(EXE) != BUILD:
        raise ValueError('Unexpected game build')
    if not ZIP.exists() and not INDEX.exists():
        tmp = LAB / 'creating.zip'
        with zipfile.ZipFile(tmp, 'x', zipfile.ZIP_DEFLATED, compresslevel=1) as z:
            for name in source:
                z.write(GAME / name, name)
        tmp.rename(ZIP)
        with INDEX.open('x') as f:
            json.dump(source, f, indent=2)
    if source != check():
        raise ValueError('Installation differs from snapshot. Backup retained.')
    print(f'Backup and installation verified: {len(source)} files')

def restore(profile, target):
    key = PROFILES[profile]
    expected = check()
    target.mkdir(parents=True, exist_ok=False)
    with zipfile.ZipFile(ZIP) as z:
        z.extractall(target)
    if inventory(target) != expected:
        raise ValueError('Restore failed')
    if key:
        cfg = target / 'config.cfg'
        pattern = rb'(?m)^set ' + key.encode() + rb' "1"'
        data, count = re.subn(pattern, b'set ' + key.encode() + b' "0"', cfg.read_bytes())
        if count != 1:
            raise ValueError('Setting missing or duplicated')
        cfg.write_bytes(data)
    print('Restored and verified', target, flush=True)

if __name__ == '__main__':
    prepare()
    for profile in PROFILES:
        folder = LAB / 'profiles' / profile
        if not folder.exists():
            restore(profile, folder)
