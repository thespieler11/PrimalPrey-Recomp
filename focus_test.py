"""Create a fresh matched copy for each focus trial and log only game foreground changes."""
import ctypes, csv, time, threading, uuid
from baseline import LAB, restore

def prepare_focus(profile):
    incident = LAB/'incidents'/'20261213-161014'
    cfg = (incident/'config.cfg').read_bytes()
    key = b'set gfx_fullscreen "1"'
    if cfg.count(key) != 1:
        raise ValueError('Expected a fullscreen incident snapshot')
    if profile == 'focus-windowed':
        cfg = cfg.replace(key,b'set gfx_fullscreen "0"')
    folder = LAB/'trials'/(profile+'-'+uuid.uuid4().hex[:12])
    restore('baseline',folder)
    for name in ('trophies.txt','dgVoodoo.conf'):
        (folder/name).write_bytes((incident/name).read_bytes())
    (folder/'config.cfg').write_bytes(cfg)
    return folder

def foreground(pid):
    user = ctypes.windll.user32
    user.GetForegroundWindow.restype = ctypes.c_void_p
    hwnd = user.GetForegroundWindow()
    owner = ctypes.c_ulong()
    if not hwnd or not user.GetWindowThreadProcessId(ctypes.c_void_p(hwnd),ctypes.byref(owner)):
        return 'unknown'
    return 'foreground' if owner.value == pid else 'background'

def record(child,out,start,monitor):
    done = threading.Event()
    with (out/'focus.csv').open('w',newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['seconds','game_focus'])
        def observe():
            prev = None
            while not done.is_set() and child.poll() is None:
                state = foreground(child.pid)
                if state != prev:
                    writer.writerow([round(time.monotonic()-start,3),state])
                    f.flush()
                    prev = state
                done.wait(.05)
        worker = threading.Thread(target=observe,daemon=True)
        worker.start()
        try:
            return monitor(child,out,start)
        finally:
            done.set()
            worker.join()
            writer.writerow([round(time.monotonic()-start,3),'monitor-ended'])
