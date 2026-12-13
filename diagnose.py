"""Run one isolated game session, preserving observations even on abnormal exit."""
import traceback, csv, ctypes, datetime, json, platform, subprocess, sys, time, zipfile
import psutil
from incident import INCIDENT
from focus_test import record
from baseline import ROOT, LAB, EXE, restore, digest, inventory, check, GAME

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

# Pin every incident override. The two routes never change profile inputs.
OVERRIDES = {
    'config.cfg': '9F579000C9C5DEE10189A96F3348E8F3A973FDA17ED72DC7BFF12663A45C94C7',
    'trophies.txt': '95C7A3206CC78C76328BC07D4444435AEF3AAC5483C6F367E26180AF40AC6799',
}
WRAPPER = '4F627692A1B9766FC640A5E016C68BE12A211967C5088ABFB7FADF27090830FB'


def play(arm):
    if arm not in ('A', 'B'):
        raise ValueError('Unknown route')
    run_id = datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '-' + arm
    out = LAB / 'runs' / run_id
    out.mkdir(parents=True, exist_ok=False)
    print('Run ID', run_id, flush=True)
    info = dict(route='focus-'+arm, profile='incident-fullscreen-request', control=False,
                os=platform.platform(), status='preparing', run_id=run_id)
    save(out/'session.json', info)
    try:
        return _session(out, info)
    except (Exception, KeyboardInterrupt):
        info['status'] = 'interrupted'
        with (out/'warnings.txt').open('a') as log:
            traceback.print_exc(file=log)
        raise
    finally:
        save(out/'session.json', info)
        try:
            from report import refresh
            refresh()
        except Exception as exc:
            print('Report refresh failed. Run files retained.', exc)


def _session(out, info):
    if any((p.info['name'] or '').lower() == EXE.lower() for p in psutil.process_iter(['name'])):
        raise RuntimeError('Close the existing game before testing.')
    base = check()
    if base['dgVoodoo.conf'] != WRAPPER or digest((INCIDENT/'dgVoodoo.conf').read_bytes()) != WRAPPER:
        raise RuntimeError('Wrapper config changed')
    folder = LAB / 'trials' / info['run_id']
    restore('baseline', folder)
    for name, expected in OVERRIDES.items():
        data = (INCIDENT/name).read_bytes()
        if digest(data) != expected:
            raise RuntimeError('Incident snapshot changed')
        (folder/name).write_bytes(data)
    before = inventory(folder)
    if before != {**base, **OVERRIDES}:
        raise RuntimeError('Trial differs from the pinned file set')
    save(out/'before.json', before)
    with zipfile.ZipFile(out/'pre-launch.zip', 'x', zipfile.ZIP_DEFLATED) as z:
        for k in before:
            if k.startswith('Prefs/') or k in (*OVERRIDES, 'config.bak', 'dgVoodoo.conf'):
                z.write(folder/k, k)
    shell('Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion,CurrentRefreshRate | Format-List',out/'gpu.txt')
    info.update(build=before[EXE], initial_changes=differences(base,before),
                requested='fullscreen in config and wrapper', wrapper_hash=WRAPPER,
                config_hash=before['config.cfg'], status='launching',
                started=datetime.datetime.now().astimezone().isoformat())
    save(out/'session.json',info)
    start = time.monotonic()
    child = subprocess.Popen([str(folder/EXE)],cwd=folder)
    info.update(pid=child.pid, status='running')
    save(out/'session.json',info)
    code = record(child,out,start,monitor)
    info.update(seconds=round(time.monotonic()-start,2),exit_code=code,
                hex_exit=f'0x{code & 0xffffffff:08X}', status='collecting')
    save(out/'session.json',info)
    after = inventory(folder)
    save(out/'after.json',after)
    info.update(changed=differences(before,after),original_drift=differences(base,inventory(GAME)))
    time.sleep(3)
    shell("$t=[datetimeoffset]::Parse('"+info['started']+"').LocalDateTime; "
          "Get-WinEvent -FilterHashtable @{LogName='Application';Id=1000,1001,1002;StartTime=$t} "
          "| Where-Object {$_.Message -match 'PrimalPrey\\.exe'} | Format-List TimeCreated,Id,Message",out/'events.txt')
    # The text log above contains candidates, including WER and hangs.
    # Only PID + path + time matched Application Error records get signatures.
    path = str(folder/EXE).replace("'", "''")
    key = (f"$since=[datetimeoffset]::Parse('{info['started']}').LocalDateTime; "
           f"$gamePath='{path}'; $gameProcess={child.pid}; ")
    result = out/'faults.json'
    shell(key + (ROOT/'event_query.ps1').read_text(encoding='utf-8-sig'), result)
    try:
        faults = json.loads(result.read_text(encoding='utf-8-sig'))
        if not isinstance(faults, list):
            raise ValueError('unexpected event query format')
        info['matched_faults'] = faults
    except (ValueError, OSError):
        with (out/'warnings.txt').open('a') as log:
            print('Event correlation unavailable. Review faults.json locally.', file=log)
    info.update(status='closed', warnings=(out/'warnings.txt').exists())
    print('Run ID', info['run_id'], 'exit', info['hex_exit'], 'warnings', info['warnings'])
    return code


if __name__ == '__main__':
    sys.exit('Use Play-Test.cmd. No session was started.')
