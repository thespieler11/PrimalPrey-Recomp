"""Game-only window observations. No input, titles or other app names."""
import csv
import ctypes as ct
from ctypes import wintypes as wt
import threading
import time
import traceback


class MonitorInfo(ct.Structure):
    _fields_ = [('size', wt.DWORD), ('monitor', wt.RECT), ('work', wt.RECT),
                ('flags', wt.DWORD)]


def snapshot(pid):
    user = ct.windll.user32
    user.GetForegroundWindow.restype = wt.HWND
    user.MonitorFromWindow.restype = wt.HANDLE
    foreground = user.GetForegroundWindow()
    owner = wt.DWORD()
    if foreground:
        user.GetWindowThreadProcessId(wt.HWND(foreground), ct.byref(owner))
    state = 'unknown' if not owner.value else ('foreground' if owner.value == pid else 'background')
    windows = []

    @ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def visit(hwnd, unused):
        handle = wt.HWND(hwnd)
        process = wt.DWORD()
        user.GetWindowThreadProcessId(handle, ct.byref(process))
        if process.value == pid and user.IsWindowVisible(handle):
            windows.append(hwnd)
        return 1

    if not user.EnumWindows(visit, 0):
        raise ct.WinError()
    best = None
    for hwnd in windows:
        handle = wt.HWND(hwnd)
        outer, client = wt.RECT(), wt.RECT()
        mi = MonitorInfo()
        mi.size = ct.sizeof(mi)
        monitor = user.MonitorFromWindow(handle, 2)
        if not (user.GetWindowRect(handle, ct.byref(outer))
                and user.GetClientRect(handle, ct.byref(client))
                and monitor and user.GetMonitorInfoW(wt.HANDLE(monitor), ct.byref(mi))):
            continue
        rank = (hwnd == foreground, client.right * client.bottom)
        if best and rank <= best[0]:
            continue
        rect = (outer.left, outer.top, outer.right, outer.bottom)
        m = mi.monitor
        bounds = (m.left, m.top, m.right, m.bottom)
        minimized = bool(user.IsIconic(handle))
        covers = (not minimized and outer.left <= m.left and outer.top <= m.top
                  and outer.right >= m.right and outer.bottom >= m.bottom)
        style = user.GetWindowLongW(handle, -16) & 0xffffffff
        best = (rank, (state, str(rect), client.right, client.bottom, str(bounds),
                       minimized, covers, f'{style:08X}'))
    return best[1] if best else (state, '', '', '', '', '', '', '')


def record(child, out, start, monitor):
    done = threading.Event()
    with (out/'focus.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['seconds', 'game_focus', 'window_ltrb', 'client_w', 'client_h',
                         'monitor_ltrb', 'minimized', 'covers_monitor', 'style'])
        f.flush()

        def observe():
            previous = None
            try:
                ct.windll.user32.SetThreadDpiAwarenessContext(ct.c_void_p(-4))
                while not done.is_set() and child.poll() is None:
                    state = snapshot(child.pid)
                    if child.poll() is not None:
                        break
                    if state != previous:
                        writer.writerow([round(time.monotonic()-start, 3), *state])
                        f.flush()
                        previous = state
                    done.wait(.05)
            except Exception:
                with (out/'warnings.txt').open('a') as log:
                    traceback.print_exc(file=log)

        worker = threading.Thread(target=observe, daemon=True)
        worker.start()
        try:
            return monitor(child, out, start)
        finally:
            done.set()
            worker.join()
            writer.writerow([round(time.monotonic()-start, 3), 'monitor-ended', *(['']*7)])
