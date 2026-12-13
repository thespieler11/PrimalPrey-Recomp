"""Run one isolated game session, preserving observations even on abnormal exit."""
import argparse, csv, ctypes, datetime, json, platform, subprocess, sys, time, zipfile
import psutil
from baseline import LAB, EXE, PROFILES, inventory, check, GAME

def save(path, obj):
    path.write_text(json.dumps(obj, indent=2), encoding='utf8')

def shell(command, dest):
    try:
        r = subprocess.run(['powershell.exe','-NoProfile','-NonInteractive','-Command',command],
                           capture_output=True, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW)
        dest.write_bytes(r.stdout + r.stderr)
    except Exception as exc:
        dest.write_text(str(exc))

def differences(a,b):
    return sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))

def window_status(pid):
    user = ctypes.windll.user32
    status = []
    @ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_ssize_t)
    def visit(hwnd, unused):
        handle = ctypes.c_void_p(hwnd)
        owner = ctypes.c_ulong()
        user.GetWindowThreadProcessId(handle,ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(handle):
            status.append(bool(user.IsHungAppWindow(handle)))
        return 1
    user.EnumWindows(visit,0)
    return 'hung' if any(status) else ('visible' if status else 'no-window')

def monitor(child, out, start):
    with (out/'samples.csv').open('w', newline='') as f:
        csvout = csv.writer(f)
        csvout.writerow(['seconds','private_bytes','working_set','handles','threads','cpu_seconds','window'])
        last_modules = -100
        while child.poll() is None:
            try:
                p = psutil.Process(child.pid)
                t = round(time.monotonic()-start,2)
                m = p.memory_info()
                cpu = p.cpu_times()
                status = window_status(child.pid)
                csvout.writerow([t,m.private,m.rss,p.num_handles(),p.num_threads(),cpu.user+cpu.system,status])
                f.flush()
                if status == 'hung':
                    save(out/f'threads-{t}.json',[x._asdict() for x in p.threads()])
                if t-last_modules >= (2 if t < 10 else 30):
                    last_modules = t
                    paths = sorted({x.path for x in p.memory_maps() if x.path.lower().endswith(('.dll','.exe'))})
                    save(out/f'modules-{t}.json',paths)
            except Exception as exc:
                with (out/'warnings.txt').open('a') as w:
                    print(repr(exc),file=w)
            try:
                child.wait(timeout=1 if time.monotonic()-start < 10 else 5)
            except subprocess.TimeoutExpired:
                pass
    return child.wait()

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('profile',choices=[*PROFILES,'focus-windowed','focus-fullscreen'])
    parser.add_argument('--control',action='store_true',help='Skip live sampling')
    parser.add_argument('--route',default='startup')
    args = parser.parse_args()
    base = check()
    folder = LAB/'profiles'/args.profile
    if args.profile.startswith('focus-'):
        from focus_test import prepare_focus
        folder = prepare_focus(args.profile)
    before = inventory(folder)
    if any(before.get(k)!=base.get(k) for k in before.keys() | base.keys()
           if k.lower().endswith(('.exe','.dll'))):
        sys.exit('Unexpected binaries in profile')
    if any(p.info['name'] and p.info['name'].lower()==EXE.lower() for p in psutil.process_iter(['name'])):
        sys.exit('Close the existing game before testing.')
    out = LAB/'runs'/(datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'-'+args.profile)
    out.mkdir(parents=True)
    print('Recording in',out,flush=True)
    save(out/'before.json',before)
    with zipfile.ZipFile(out/'pre-launch.zip','x',zipfile.ZIP_DEFLATED) as z:
        for k in before:
            if k.startswith('Prefs/') or k in ('config.cfg','config.bak','trophies.txt','dgVoodoo.conf') or base.get(k)!=before[k]:
                z.write(folder/k,k)
    shell('Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion,CurrentRefreshRate | Format-List',out/'gpu.txt')
    info = dict(vars(args), os=platform.platform(), build=before[EXE], initial_changes=differences(base,before),
                started=datetime.datetime.now().astimezone().isoformat())
    save(out/'session.json',info)
    start = time.monotonic()
    child = subprocess.Popen([str(folder/EXE)],cwd=folder)
    info['pid'] = child.pid
    save(out/'session.json',info)
    if args.control:
        code = child.wait()
    elif args.profile.startswith('focus-'):
        from focus_test import record
        code = record(child,out,start,monitor)
    else:
        code = monitor(child,out,start)
    info.update(seconds=round(time.monotonic()-start,2),exit_code=code,hex_exit=f'0x{code & 0xffffffff:08X}')
    save(out/'session.json',info)
    after = inventory(folder)
    save(out/'after.json',after)
    info.update(changed=differences(before,after),original_drift=differences(base,inventory(GAME)))
    save(out/'session.json',info)
    time.sleep(3)
    shell("$t=[datetimeoffset]::Parse('"+info['started']+"').LocalDateTime; "
          "Get-WinEvent -FilterHashtable @{LogName='Application';Id=1000,1001,1002;StartTime=$t} "
          "| Where-Object {$_.Message -match 'PrimalPrey\\.exe'} | Format-List TimeCreated,Id,Message",out/'events.txt')
    print(info,flush=True)
    return code

if __name__ == '__main__':
    sys.exit(main())
