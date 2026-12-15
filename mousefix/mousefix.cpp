// Mouse fix v4 for PrimalPrey.exe under dgVoodoo scaling (lane/display).
//
// WHAT THE GAME REALLY DOES (static analysis of CA9615BA + the 16:31 memory dump, see analysis-mouse/INPUT-PATHS.md):
//  * Mouse messages are NOT used: the WndProc (0x401242) only switch-handles messages <= 0x112; WM_MOUSEMOVE/WM_*BUTTON* fall to
//    DefWindowProc. Clicks and look come from DirectInput (system mouse, EXCLUSIVE|FOREGROUND, buffered, c_dfDIMouse; class at 0x58BB40).
//  * The menu cursor (the engine's cursor object) is set EVERY FRAME from GetCursorPos()+ScreenToClient() in 0x482BCC (called from the
//    OnIdle loop 0x482370 via 0x4826B5), then CLAMPED to a cursor-limit rectangle stored in the object at +0xF0..+0xFC (enabled by +0x100).
//    That rectangle is hard-coded in the constructor at 0x480971 to (33,106)-(596,446): the menu panel in absolute 640x480 menu space.
//    The memory dump shows exactly those values live (this=0x1003030: +0xF0=33 +0xF4=106 +0xF8=596 +0xFC=446, +0x100=1).
//  * Our modernised build centres the 640x480 menus inside the 1720x720 screen (screens.scr group, offset 540,120) but the cursor limit is
//    NOT shifted, so the engine cursor (what clicks are tested against) cannot leave the top-left 596x446 app pixels while the real pointer
//    (and the pointer drawn by Windows) roams the whole 3440x1440 monitor -> "cursor moves everywhere but clicks land in the wrong place".
//
// v4 changes vs v2:
//  1. Bypasses the cursor-limit clamp (patches the 'je' at 0x482CD9 into 'jmp'): the engine cursor is exactly the mapped pointer.
//  2. Also covers the engine library's own GetCursorPos/ScreenToClient pair at 0x5885EF/0x588610 when its bytes match.
//  3. Verbose, rate-limited path logging (GCP / S2C / ClipCursor / DirectInput deltas+buttons / WM_MOUSE* via a thread-local message hook)
//     with raw and mapped values, so the next ppinput.log proves which path fires. Create mousefix.quiet to silence the extra logging.
// Unchanged from v2: deterministic mapping from GetCursorInfo (never the dgVoodoo-hooked GetCursorPos), ClipCursor to the visible image while
// foreground, no threads, no waits, trivial detach. Disable everything with mousefix.off; keep the engine clamp with mousefix.keepclamp.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace pp::mousefix {
namespace {
using LogFn = void (*)(const std::string&);
LogFn logf = nullptr;
int appW = 0, appH = 0;
bool enabled = false, verbose = true;
volatile HWND gameWnd = nullptr;
volatile LONG wantClip = 0;     // the game asked for a clip and has not released it
volatile LONG clippedByUs = 0;
volatile LONG hookInstalled = 0;
HHOOK msgHook = nullptr;
RECT lastClip{};

constexpr std::uintptr_t clipSlot = 0x5C0970, gcpSlot = 0x5C09E0, s2cSlot = 0x5C09E4, moveSlot = 0x5C0988;
bool forceBorderless = false;   // v5 experiment (mousefix.forcewindow): monitor-sized window breaks the game's own 1:1 windowed blits, so it is OFF by default
void applyInfoOrigin();
using ClipFn = BOOL(WINAPI*)(const RECT*);
using GcpFn = BOOL(WINAPI*)(POINT*);
using S2cFn = BOOL(WINAPI*)(HWND, POINT*);
using MoveFn = BOOL(WINAPI*)(HWND, int, int, int, int, BOOL);

void say(const std::string& s) { if (logf) logf("mousefix: " + s); }
std::string rectText(const RECT& r) { std::ostringstream o; o << r.left << "," << r.top << " " << (r.right - r.left) << "x" << (r.bottom - r.top); return o.str(); }
bool sameRect(const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
std::string hex(std::uint32_t v) { char b[16]; std::snprintf(b, sizeof b, "0x%X", v); return b; }
std::string pt(POINT p) { return "(" + std::to_string(p.x) + "," + std::to_string(p.y) + ")"; }

// ---- verbose path logging (rate limited; every path keeps counters that are summarised every 2 s while anything is happening)
struct PathStats { volatile LONG gcp = 0, s2c = 0, clip = 0, diEv = 0, wmMove = 0, wmBtn = 0; };
PathStats cnt;
ULONGLONG nextSummary = 0;
bool due(ULONGLONG& next, int periodMs) { const ULONGLONG n = GetTickCount64(); if (n < next) return false; next = n + periodMs; return true; }
void summary() {
    if (!verbose || !due(nextSummary, 2000)) return;
    const LONG g = InterlockedExchange(&cnt.gcp, 0), s = InterlockedExchange(&cnt.s2c, 0), c = InterlockedExchange(&cnt.clip, 0), d = InterlockedExchange(&cnt.diEv, 0),
               m = InterlockedExchange(&cnt.wmMove, 0), b = InterlockedExchange(&cnt.wmBtn, 0);
    if (g || s || c || d || m || b) say("paths in last 2s: GetCursorPos=" + std::to_string(g) + " ScreenToClient=" + std::to_string(s) + " ClipCursor=" + std::to_string(c) +
                                       " DirectInputEvents=" + std::to_string(d) + " WM_MOUSEMOVE=" + std::to_string(m) + " WM_*BUTTON*=" + std::to_string(b));
}
int siteSlot(std::uint32_t va) { const std::uint32_t k[] = {0x401BAA, 0x482C6E, 0x5885EF, 0x401BC6, 0x482C9C, 0x588610}; for (int i = 0; i < 6; ++i) if (k[i] == va) return i; return 6; }
ULONGLONG nextSite[8] = {};
int siteLogged[8] = {};

struct Geo { RECT win{}, mon{}, out{}, img{}; double s = 1; bool fullscreenOutput = false; };
// Aspect-preserving (dgVoodoo stretched_ar) placement of the appW x appH image inside g.out.
bool layoutImage(Geo& g) {
    const double ow = g.out.right - g.out.left, oh = g.out.bottom - g.out.top;
    if (ow <= 0 || oh <= 0 || appW <= 0 || appH <= 0) return false;
    g.s = std::min(ow / appW, oh / appH);
    const double iw = appW * g.s, ih = appH * g.s;
    g.img.left = g.out.left + LONG((ow - iw) / 2); g.img.top = g.out.top + LONG((oh - ih) / 2);
    g.img.right = g.img.left + LONG(iw); g.img.bottom = g.img.top + LONG(ih);
    return true;
}
// Raw screen point -> app pixel, clamped to the app surface.
POINT toApp(const Geo& g, POINT raw) {
    const double ax = std::floor((raw.x - g.img.left) / g.s), ay = std::floor((raw.y - g.img.top) / g.s);
    return POINT{LONG(std::clamp(ax, 0.0, double(appW - 1))), LONG(std::clamp(ay, 0.0, double(appH - 1)))};
}
bool geometry(HWND h, Geo& g) {
    if (!h || !IsWindow(h)) return false;
    if (!GetWindowRect(h, &g.win)) return false;
    MONITORINFO mi{sizeof mi};
    if (!GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    g.mon = mi.rcMonitor;
    if (appW <= 0 || appH <= 0) { RECT c; GetClientRect(h, &c); appW = c.right; appH = c.bottom; if (appW <= 0 || appH <= 0) return false; }
    const int ww = g.win.right - g.win.left, wh = g.win.bottom - g.win.top, mw = g.mon.right - g.mon.left, mh = g.mon.bottom - g.mon.top;
    const bool coversMonitor = ww * 100 >= mw * 95 && wh * 100 >= mh * 95;
    const bool appSizedAtOrigin = std::abs(ww - appW) <= 8 && std::abs(wh - appH) <= 8 && g.win.left == g.mon.left && g.win.top == g.mon.top && (mw > appW + 8 || mh > appH + 8);
    g.fullscreenOutput = coversMonitor || appSizedAtOrigin;   // dgVoodoo stretches the image over the whole monitor
    if (g.fullscreenOutput) g.out = g.mon;
    else { POINT o{0, 0}; ClientToScreen(h, &o); RECT c; GetClientRect(h, &c); g.out = RECT{o.x, o.y, o.x + c.right, o.y + c.bottom}; }
    return layoutImage(g);
}
bool ownForeground() { DWORD pid = 0; HWND f = GetForegroundWindow(); if (f) GetWindowThreadProcessId(f, &pid); return pid == GetCurrentProcessId(); }

void logGeometry(const Geo& g) {
    static Geo last; static int n = 0; static bool have = false;
    if (have && sameRect(g.win, last.win) && sameRect(g.img, last.img) && g.fullscreenOutput == last.fullscreenOutput) return;
    have = true; last = g;
    if (n++ < 24) say(std::string("geometry: window ") + rectText(g.win) + ", monitor " + rectText(g.mon) + ", image " + rectText(g.img) + ", scale " + std::to_string(g.s) + (g.fullscreenOutput ? ", fullscreen output" : ", windowed output"));
}

void applyClip(HWND h, bool force) {
    auto orig = *reinterpret_cast<ClipFn*>(clipSlot);
    if (!wantClip) return;
    Geo g;
    if (!geometry(h, g)) return;
    if (!ownForeground()) { if (clippedByUs) { orig(nullptr); InterlockedExchange(&clippedByUs, 0); } return; }   // never trap the pointer while alt-tabbed
    const RECT want = g.fullscreenOutput || g.s > 1.05 || g.s < 0.95 ? g.img : g.out;
    if (!force && clippedByUs && sameRect(want, lastClip)) return;
    if (orig(&want)) { lastClip = want; InterlockedExchange(&clippedByUs, 1); static int n = 0; if (n++ < 8) say("pointer clipped to " + rectText(want)); }
}

// Window messages seen by the game's own thread (thread-local WH_GETMESSAGE hook; it only counts and logs, never alters anything).
LRESULT CALLBACK getMsgProc(int code, WPARAM w, LPARAM l) {
    if (code >= 0 && w == PM_REMOVE && l) {
        MSG* m = reinterpret_cast<MSG*>(l);
        if (m->message >= 0x200 && m->message <= 0x20E) {
            if (forceBorderless && gameWnd && IsWindow(gameWnd)) {   // v5 forcewindow: give the engine the virtual 1x client/screen position it expects
                Geo g; if (geometry(gameWnd, g)) {
                    const POINT a = toApp(g, m->pt);
                    m->pt.x = g.win.left + a.x; m->pt.y = g.win.top + a.y;
                    if (m->message == 0x20A || m->message == 0x20E) m->lParam = MAKELPARAM(m->pt.x, m->pt.y); else m->lParam = MAKELPARAM(a.x, a.y);
                }
            }
            if (m->message == 0x200) {
                InterlockedIncrement(&cnt.wmMove);
                static ULONGLONG next = 0; static int first = 0;
                if (verbose && (first++ < 3 || due(next, 500))) say("path WM_MOUSEMOVE lParam client=(" + std::to_string(short(LOWORD(m->lParam))) + "," + std::to_string(short(HIWORD(m->lParam))) + ") screen=" + pt(m->pt));
            } else if (m->message != 0x20A) {
                InterlockedIncrement(&cnt.wmBtn);
                static int n = 0;
                if (verbose && n++ < 200) say("path WM_MOUSE button msg=" + hex(m->message) + " lParam client=(" + std::to_string(short(LOWORD(m->lParam))) + "," + std::to_string(short(HIWORD(m->lParam))) + ") screen=" + pt(m->pt));
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}
void installMsgHook() {
    if ((!verbose && !forceBorderless) || InterlockedCompareExchange(&hookInstalled, 1, 0) != 0) return;
    HMODULE self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&getMsgProc), &self)) { say("message hook: module lookup failed"); return; }
    msgHook = SetWindowsHookExA(WH_GETMESSAGE, getMsgProc, self, GetCurrentThreadId());
    say(msgHook ? "message hook installed on the game thread (logs WM_MOUSE* lParam/screen values)" : "message hook install failed, error " + std::to_string(GetLastError()));
}

BOOL WINAPI stubClip(const RECT* r) {
    auto orig = *reinterpret_cast<ClipFn*>(clipSlot);
    if (!enabled) return orig(r);
    InterlockedIncrement(&cnt.clip);
    if (!r) { InterlockedExchange(&wantClip, 0); InterlockedExchange(&clippedByUs, 0); return orig(nullptr); }
    static int n = 0; if (n++ < 4) say("path ClipCursor: game asked " + rectText(*r) + " (ignored: using the visible image rectangle)");
    InterlockedExchange(&wantClip, 1);
    HWND h = gameWnd; if (!h || !IsWindow(h)) { HWND a = GetActiveWindow(); if (a) { DWORD pid = 0; GetWindowThreadProcessId(a, &pid); if (pid == GetCurrentProcessId()) { h = a; gameWnd = a; } } }
    if (!h) { say("ClipCursor before the game window is known; clip deferred"); return TRUE; }
    applyClip(h, true);
    return TRUE;
}

BOOL WINAPI stubGcp(POINT* p) {
    auto orig = *reinterpret_cast<GcpFn*>(gcpSlot);
    BOOL r = orig(p);                  // keep the chain's side effects, but do not trust its value
    if (!enabled || !p) return r;
    const POINT hooked = *p;
    CURSORINFO ci{sizeof ci};
    const bool ok = GetCursorInfo(&ci) != 0;
    if (ok) *p = ci.ptScreenPos;
    applyInfoOrigin();
    if (ok && forceBorderless && gameWnd && IsWindow(gameWnd)) {
        // forcewindow mode: the engine does screen-space hit tests (ClientToScreen origin + its own 1x layout) with this value, so hand it the
        // *virtual* screen position (window origin + position in app pixels) instead of the raw one; ScreenToClient below then just subtracts the origin.
        Geo g; if (geometry(gameWnd, g)) { const POINT a = toApp(g, ci.ptScreenPos); p->x = g.win.left + a.x; p->y = g.win.top + a.y; }
    }
    InterlockedIncrement(&cnt.gcp);
    if (verbose) {
        installMsgHook();
        const std::uint32_t site = std::uint32_t(reinterpret_cast<std::uintptr_t>(_ReturnAddress())) - 5;
        const int i = siteSlot(site);
        if (siteLogged[i]++ < 3 || due(nextSite[i], 500)) say("path GetCursorPos @" + hex(site) + " hookedValue=" + pt(hooked) + " rawGetCursorInfo=" + pt(ok ? ci.ptScreenPos : hooked));
        summary();
    }
    return ok ? TRUE : r;
}

BOOL WINAPI stubS2c(HWND h, POINT* p) {
    auto orig = *reinterpret_cast<S2cFn*>(s2cSlot);
    if (!enabled || !p || !h) return orig(h, p);
    gameWnd = h;
    Geo g;
    if (!geometry(h, g)) return orig(h, p);
    logGeometry(g);
    if (wantClip) applyClip(h, false);   // re-clip after a mode change, release while alt-tabbed
    const POINT in = *p;
    if (forceBorderless) { p->x = std::clamp<LONG>(in.x - g.win.left, 0, appW - 1); p->y = std::clamp<LONG>(in.y - g.win.top, 0, appH - 1); }
    else *p = toApp(g, in);
    InterlockedIncrement(&cnt.s2c);
    if (verbose) {
        const std::uint32_t site = std::uint32_t(reinterpret_cast<std::uintptr_t>(_ReturnAddress())) - 5;
        const int i = siteSlot(site);
        static LONG maxX = 0, maxY = 0; if (p->x > maxX) maxX = p->x; if (p->y > maxY) maxY = p->y;
        if (siteLogged[i]++ < 3 || due(nextSite[i], 500)) { RECT c{}; GetClientRect(h, &c); say("path ScreenToClient @" + hex(site) + " raw=" + pt(in) + " -> app=" + pt(*p) + " (max app seen " + std::to_string(maxX) + "," + std::to_string(maxY) + ", windowClient=" + std::to_string(c.right) + "x" + std::to_string(c.bottom) + ", scale " + std::to_string(g.s) + ")"); }
        summary();
    }
    return TRUE;
}

// v5: the game positions its window in 0x470F23 (MoveWindow @0x471143): app-sized at 0,0 when it thinks it is fullscreen, otherwise centred
// on the work area at 1x (that is the 860,360 1720x720 window that showed no scaling). We turn that into the monitor-sized borderless window so
// dgVoodoo (windowed mode, ScalingMode stretched_ar) scales the app surface to the whole monitor, and we learn the app mode from the requested size.
BOOL WINAPI stubMove(HWND h, int x, int y, int w, int hgt, BOOL repaint) {
    auto orig = *reinterpret_cast<MoveFn*>(moveSlot);
    if (enabled && w > 0 && hgt > 0 && (w != appW || hgt != appH)) {
        appW = w; appH = hgt;
        static int m = 0; if (m++ < 40) say("path MoveWindow: game asked " + std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(hgt) + " -> app mode now " + std::to_string(appW) + "x" + std::to_string(appH));
    }
    gameWnd = h ? h : gameWnd;
    { static int k = 0; if (k++ < 60) { LONG st = h ? GetWindowLongA(h, GWL_STYLE) : 0; say("path MoveWindow call: " + std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(hgt) + " style=0x" + [&]{ char t[16]; std::snprintf(t, sizeof t, "%lX", (unsigned long)st); return std::string(t); }() + " ret=" + [&]{ char t[16]; std::snprintf(t, sizeof t, "%p", _ReturnAddress()); return std::string(t); }()); } }
    if (!enabled || !forceBorderless || !h) return orig(h, x, y, w, hgt, repaint);
    MONITORINFO mi{sizeof mi};
    // Monitor under the cursor's current window position (or the nearest to the requested rectangle).
    const RECT req{x, y, x + w, y + hgt};
    HMONITOR hm = MonitorFromRect(&req, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoA(hm, &mi)) return orig(h, x, y, w, hgt, repaint);
    if (w > 0 && hgt > 0 && (w != appW || hgt != appH)) { appW = w; appH = hgt; }
    static int n = 0;
    if (n++ < 40) say("path MoveWindow: game asked " + std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(hgt) + " -> forcing borderless monitor rect " + rectText(mi.rcMonitor) + "; app mode " + std::to_string(appW) + "x" + std::to_string(appH));
    gameWnd = h;
    return orig(h, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, repaint);
}
// v5 forcewindow mode: the game's window is made monitor-sized (dgVoodoo then scales the app surface into it), while the exe's own GetClientRect /
// GetWindowRect see the app-mode size so its windowed blit rectangles stay 1:1. Implemented by swapping the exe's import-table slots (dgVoodoo and
// this DLL use their own import tables and see the truth).
using RectFn = BOOL(WINAPI*)(HWND, RECT*);
RectFn origClientRect = nullptr, origWindowRect = nullptr;
bool isGameWindow(HWND h) { return h && h == gameWnd; }
void ensureMonitorSized(HWND h) {
    static DWORD last = 0; const DWORD now = GetTickCount();
    if (now - last < 400) return; last = now;
    HMONITOR hm = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST); MONITORINFO mi{sizeof mi};
    if (!hm || !GetMonitorInfoA(hm, &mi)) return;
    RECT r{}; if (!origWindowRect(h, &r)) return;
    if (r.left == mi.rcMonitor.left && r.top == mi.rcMonitor.top && (r.right - r.left) == (mi.rcMonitor.right - mi.rcMonitor.left) && (r.bottom - r.top) == (mi.rcMonitor.bottom - mi.rcMonitor.top)) return;
    static int n = 0; if (n++ < 20) say("v5 forcewindow: window was " + rectText(r) + ", resizing to monitor " + rectText(mi.rcMonitor));
    SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
BOOL WINAPI stubClientRect(HWND h, RECT* r) {
    if (!origClientRect) return FALSE;
    if (!enabled || !forceBorderless || !isGameWindow(h) || appW <= 0 || appH <= 0) return origClientRect(h, r);
    ensureMonitorSized(h);
    if (!r) return FALSE;
    r->left = 0; r->top = 0; r->right = appW; r->bottom = appH; return TRUE;
}
BOOL WINAPI stubWindowRect(HWND h, RECT* r) {
    if (!origWindowRect) return FALSE;
    BOOL ok = origWindowRect(h, r);
    if (ok && enabled && forceBorderless && isGameWindow(h) && appW > 0 && appH > 0 && r) { r->right = r->left + appW; r->bottom = r->top + appH; }
    return ok;
}
void swapSlot(std::uintptr_t slot, void* stubFn, void** origOut) {
    auto p = reinterpret_cast<void**>(slot); DWORD old = 0;
    if (!VirtualProtect(p, sizeof(void*), PAGE_READWRITE, &old)) return;
    *origOut = *p; *p = stubFn; VirtualProtect(p, sizeof(void*), old, &old);
}
// v5 experiment: the on-screen info panel object (global at 0x78F698; hint line rect 112,426 is offset by its +0x1C/+0x20 origin) is overridden
// every frame with the values in mousefix.infoorigin ("dx dy").
bool infoOverride = false; int infoDx = 0, infoDy = 0;
void applyInfoOrigin() {
    if (!infoOverride) return;
    auto pp = reinterpret_cast<std::uintptr_t*>(0x78F698);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(pp, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return;
    const std::uintptr_t obj = *pp; if (obj < 0x10000) return;
    auto q = reinterpret_cast<int*>(obj + 0x1C);
    if (!VirtualQuery(q, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return;
    if (q[0] != infoDx || q[1] != infoDy) { static int n = 0; if (n++ < 6) say("info panel origin was " + std::to_string(q[0]) + "," + std::to_string(q[1]) + " -> " + std::to_string(infoDx) + "," + std::to_string(infoDy)); q[0] = infoDx; q[1] = infoDy; }
}
// v5 GUI text placement. Menus are wrapped in a centred 640x480 group (origin 540,120 at 1720x720). Text that the *code* creates (mission list labels and
// star rows, the hint line such as "Begin hunting.") is positioned from screen-absolute rectangles and then parented inside that group, so the group's
// origin was added twice: the mission list text landed 540,120 to the right/below, outside the panel ("text missing" on the mission screen).
// The panel object (global 0x78F698) keeps the group origin at +0x1C/+0x20 (0,0 when the menu runs in 640x480, so these fixes are no-ops there).
//  - txtAdj: stub in front of the list-text wrapper 0x497E3B (cdecl x,y,text,font): subtract the origin from x,y.
//  - rectAdj: stub in front of the list-number wrapper 0x497F91 (rect by value first): subtract it from the whole rectangle.
//  - the hint line (0x497C0C) adds the origin to its rectangle itself, so its two loads are turned into 0.
__declspec(naked) void txtAdj() {
    __asm {
        mov eax, ds:[0x78F698]
        test eax, eax
        jz go
        mov ecx, [eax + 0x1C]
        sub [esp + 4], ecx
        mov ecx, [eax + 0x20]
        sub [esp + 8], ecx
    go:
        mov eax, 0x497E3B
        jmp eax
    }
}
__declspec(naked) void rectAdj() {
    __asm {
        mov eax, ds:[0x78F698]
        test eax, eax
        jz go
        mov ecx, [eax + 0x1C]
        sub [esp + 4], ecx
        sub [esp + 12], ecx
        mov ecx, [eax + 0x20]
        sub [esp + 8], ecx
        sub [esp + 16], ecx
    go:
        mov eax, 0x497F91
        jmp eax
    }
}
__declspec(naked) void imgAdj() {   // 0x498058 (cdecl x,y,id,image name): mission list star icons
    __asm {
        mov eax, ds:[0x78F698]
        test eax, eax
        jz go
        mov ecx, [eax + 0x1C]
        sub [esp + 4], ecx
        mov ecx, [eax + 0x20]
        sub [esp + 8], ecx
    go:
        mov eax, 0x498058
        jmp eax
    }
}
__declspec(naked) void rectAdj45() {   // 0x497F45 (rect-mode text: rect by value first, text, font)
    __asm {
        mov eax, ds:[0x78F698]
        test eax, eax
        jz go
        mov ecx, [eax + 0x1C]
        sub [esp + 4], ecx
        sub [esp + 12], ecx
        mov ecx, [eax + 0x20]
        sub [esp + 8], ecx
        sub [esp + 16], ecx
    go:
        mov eax, 0x497F45
        jmp eax
    }
}
bool patchBytes(std::uintptr_t va, const std::uint8_t* want, const std::uint8_t* put, std::size_t n) {
    auto p = reinterpret_cast<std::uint8_t*>(va);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || std::memcmp(p, want, n) != 0) return false;
    DWORD old = 0; if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(p, put, n); VirtualProtect(p, n, old, &old); FlushInstructionCache(GetCurrentProcess(), p, n); return true;
}
bool retargetCall(std::uintptr_t va, std::uintptr_t oldTarget, const void* stub) {
    std::uint8_t want[5] = {0xE8, 0, 0, 0, 0}, put[5] = {0xE8, 0, 0, 0, 0};
    const std::int32_t relOld = std::int32_t(oldTarget - (va + 5)), relNew = std::int32_t(reinterpret_cast<std::uintptr_t>(stub) - (va + 5));
    std::memcpy(want + 1, &relOld, 4); std::memcpy(put + 1, &relNew, 4);
    return patchBytes(va, want, put, 5);
}
int patchListText() {
    int ok = 0;
    const std::uint8_t h1w[3] = {0x8B, 0x48, 0x20}, h1p[3] = {0x31, 0xC9, 0x90}, h2w[3] = {0x8B, 0x42, 0x1C}, h2p[3] = {0x31, 0xC0, 0x90};
    if (patchBytes(0x497C4D, h1w, h1p, 3) && patchBytes(0x497C54, h2w, h2p, 3)) ++ok;
    for (std::uintptr_t va : {0x4998EDu, 0x499943u, 0x499972u, 0x4999A6u, 0x4999D5u}) if (retargetCall(va, 0x497E3B, reinterpret_cast<const void*>(&txtAdj))) ++ok;
    for (std::uintptr_t va : {0x499AAEu, 0x499ADFu}) if (retargetCall(va, 0x497F91, reinterpret_cast<const void*>(&rectAdj))) ++ok;
    for (std::uintptr_t va : {0x499BC5u, 0x499BE1u, 0x499C28u, 0x499C46u, 0x499C9Cu, 0x499CBBu, 0x499DADu, 0x499DDEu}) if (retargetCall(va, 0x498058, reinterpret_cast<const void*>(&imgAdj))) ++ok;
    // v6: hunter list on the New Hunter screen (function 0x48E79F): rows take their rect from the list item (vtable+0x88, absolute) -> subtract the origin.
    for (std::uintptr_t va : {0x48E873u, 0x48E892u, 0x48E8C1u, 0x48E8E0u, 0x48E90Fu, 0x48E92Eu, 0x48E95Du, 0x48E97Cu}) if (retargetCall(va, 0x498058, reinterpret_cast<const void*>(&imgAdj))) ++ok;
    for (std::uintptr_t va : {0x48E9F4u, 0x48EAB0u}) if (retargetCall(va, 0x497E3B, reinterpret_cast<const void*>(&txtAdj))) ++ok;
    for (std::uintptr_t va : {0x48EA8Eu, 0x48EB0Eu}) if (retargetCall(va, 0x497F45, reinterpret_cast<const void*>(&rectAdj45))) ++ok;
    return ok;
}
bool matchSite(std::uint32_t va, std::uintptr_t slot) {
    auto p = reinterpret_cast<std::uint8_t*>(va);
    const std::uint8_t want[6] = {0xFF, 0x15, std::uint8_t(slot), std::uint8_t(slot >> 8), std::uint8_t(slot >> 16), std::uint8_t(slot >> 24)};
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(p, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT && std::memcmp(p, want, 6) == 0;
}
void writeSite(std::uint32_t va, const void* stub) {
    auto p = reinterpret_cast<std::uint8_t*>(va);
    const std::int32_t rel = std::int32_t(reinterpret_cast<std::uintptr_t>(stub) - (va + 5));
    DWORD old = 0; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE8; std::memcpy(p + 1, &rel, 4); p[5] = 0x90;
    VirtualProtect(p, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 6);
}
// v5: OnIdle (0x482370) asks IDirectDraw7::TestCooperativeLevel; DDERR_NOEXCLUSIVEMODE (0x887600E1) sets flag 0x78F2A0 and calls WaitMessage, returning
// without running a frame. dgVoodoo reports that code right after it switches to its fullscreen output, so the whole game then sat in WaitMessage:
// frozen cursor, no hover/clicks, WM_CLOSE never acted on ("won't close"). 0x4823C7 is 'jne 0x4823E6' (75 1D); make it unconditional so the code is ignored.
bool patchExclusiveWait() {
    auto p = reinterpret_cast<std::uint8_t*>(0x4823C7);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    if (p[0] != 0x75 || p[1] != 0x1D) return false;
    DWORD old = 0; if (!VirtualProtect(p, 2, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xEB; VirtualProtect(p, 2, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 2);
    return true;
}
// v5: instead of dropping the engine's menu-cursor clamp (v4) keep it but shift its limits (33,106-596,446 in 640x480 menu space) by the panel origin
// ((appW-640)/2,(appH-480)/2 = centred-group origin, 0,0 in a real 640x480 mode). The menu cursor then stays inside the visible menu panel, so it no
// longer leaves un-erased arrow trails in the black margins. Runs at 0x482CD9 (was 'je 0x482D43', 6 bytes) with ecx = limit-enabled flag,
// [ebp-0x20] = this, [ebp-0xC]/[ebp-8] = cursor x/y.  mousefix.bypassclamp restores the v4 behaviour (no clamp at all).
__declspec(naked) void clampStub() {
    __asm {
        push esi
        mov edx, [ebp - 0x20]
        mov ecx, appW
        sub ecx, 640
        sar ecx, 1
        jns xok
        xor ecx, ecx
    xok:
        mov esi, appH
        sub esi, 480
        sar esi, 1
        jns yok
        xor esi, esi
    yok:
        mov eax, [edx + 0xF0]
        add eax, ecx
        cmp [ebp - 0xC], eax
        jge a1
        mov [ebp - 0xC], eax
    a1:
        mov eax, [edx + 0xF8]
        add eax, ecx
        cmp [ebp - 0xC], eax
        jle b1
        mov [ebp - 0xC], eax
    b1:
        mov eax, [edx + 0xF4]
        add eax, esi
        cmp [ebp - 8], eax
        jge c1
        mov [ebp - 8], eax
    c1:
        mov eax, [edx + 0xFC]
        add eax, esi
        cmp [ebp - 8], eax
        jle fin
        mov [ebp - 8], eax
    fin:
        pop esi
        mov eax, 0x482D43
        jmp eax
    }
}
bool patchClampOffset() {
    auto p = reinterpret_cast<std::uint8_t*>(0x482CD7);   // test ecx,ecx / je 0x482D43 (flag 0 -> no clamp, kept) / mov edx,[ebp-0x20] (start of the clamp block)
    const std::uint8_t want[7] = {0x85, 0xC9, 0x74, 0x68, 0x8B, 0x55, 0xE0};
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || std::memcmp(p, want, 7) != 0) return false;
    const std::int32_t rel = std::int32_t(reinterpret_cast<std::uintptr_t>(&clampStub) - (0x482CDB + 5));
    DWORD old = 0; if (!VirtualProtect(p + 4, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[4] = 0xE9; std::memcpy(p + 5, &rel, 4);
    VirtualProtect(p + 4, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), p + 4, 5);
    return true;
}
// 0x482CD7: test ecx,ecx / 0x482CD9: je 0x482D43 (skip the cursor-limit clamp when the limit flag is 0). Make the jump unconditional.
bool patchClamp() {
    auto p = reinterpret_cast<std::uint8_t*>(0x482CD7);
    const std::uint8_t want[4] = {0x85, 0xC9, 0x74, 0x68};
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || std::memcmp(p, want, 4) != 0) return false;
    DWORD old = 0; VirtualProtect(p + 2, 1, PAGE_EXECUTE_READWRITE, &old);
    p[2] = 0xEB;
    VirtualProtect(p + 2, 1, old, &old); FlushInstructionCache(GetCurrentProcess(), p + 2, 1);
    return true;
}

bool readGfxRes(const std::string& dir) {
    std::ifstream f(dir + "config.cfg"); std::string l;
    while (std::getline(f, l)) {
        if (l.rfind("set gfx_res \"", 0) == 0) { int w = 0, h = 0; if (std::sscanf(l.c_str() + 13, "%d %d", &w, &h) == 2 && w > 0 && h > 0) { appW = w; appH = h; return true; } }
    }
    return false;
}
} // namespace

#ifdef MOUSEFIX_TEST
void testSetApp(int w, int h) { appW = w; appH = h; }
POINT testMap(RECT out, POINT raw) { Geo g; g.out = out; layoutImage(g); return toApp(g, raw); }
RECT testImage(RECT out) { Geo g; g.out = out; layoutImage(g); return g.img; }
#endif
// Called from DllMain(DLL_PROCESS_DETACH): trivial, no locks, no allocation.
void releaseOnExit() { if (clippedByUs) { ClipCursor(nullptr); clippedByUs = 0; } }

// Called by the DirectInput mouse wrapper after each GetDeviceData/GetDeviceState: raw = what the real device reported, out = what the game receives.
// Rate limited; buttons are logged on every change (first 200).
void noteDi(int rawDx, int rawDy, int outDx, int outDy, int nEvents, int buttonIndex, int buttonDown) {
    if (!verbose || !enabled) return;
    static LONG sRawX = 0, sRawY = 0, sOutX = 0, sOutY = 0; static ULONGLONG next = 0; static int btnLogged = 0;
    sRawX += rawDx; sRawY += rawDy; sOutX += outDx; sOutY += outDy;
    if (nEvents) InterlockedAdd(&cnt.diEv, nEvents);
    if (buttonIndex >= 0 && btnLogged++ < 200) say("path DirectInput button " + std::to_string(buttonIndex) + (buttonDown ? " down" : " up"));
    if ((sRawX || sRawY || sOutX || sOutY) && due(next, 500)) {
        say("path DirectInput mouse deltas (last 0.5s): raw=(" + std::to_string(sRawX) + "," + std::to_string(sRawY) + ") delivered to game=(" + std::to_string(sOutX) + "," + std::to_string(sOutY) + ")");
        sRawX = sRawY = sOutX = sOutY = 0;
    }
    summary();
}

void install(const std::string& dir, void (*log)(const std::string&)) {
    logf = log;
    if (GetFileAttributesA((dir + "mousefix.off").c_str()) != INVALID_FILE_ATTRIBUTES) { say("disabled by mousefix.off"); return; }
    if (GetFileAttributesA((dir + "mousefix.quiet").c_str()) != INVALID_FILE_ATTRIBUTES) verbose = false;
    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr)) != 0x400000) { say("skipped: exe base is not 0x400000"); return; }
    struct Site { std::uint32_t va; std::uintptr_t slot; const void* stub; };
    const Site required[] = {
        {0x471570, clipSlot, reinterpret_cast<const void*>(&stubClip)}, {0x47213A, clipSlot, reinterpret_cast<const void*>(&stubClip)},
        {0x401BAA, gcpSlot, reinterpret_cast<const void*>(&stubGcp)},   {0x482C6E, gcpSlot, reinterpret_cast<const void*>(&stubGcp)},
        {0x401BC6, s2cSlot, reinterpret_cast<const void*>(&stubS2c)},   {0x482C9C, s2cSlot, reinterpret_cast<const void*>(&stubS2c)}};
    const Site optional[] = {
        {0x5885EF, gcpSlot, reinterpret_cast<const void*>(&stubGcp)},   {0x588610, s2cSlot, reinterpret_cast<const void*>(&stubS2c)}};
    for (const auto& s : required) {   // verify every required site first; patch nothing unless all six match
        if (!matchSite(s.va, s.slot)) { say("skipped: call site bytes at " + hex(s.va) + " do not match this executable; nothing patched"); return; }
    }
    for (const auto& s : required) writeSite(s.va, s.stub);
    int extra = 0;
    for (const auto& s : optional) if (matchSite(s.va, s.slot)) { writeSite(s.va, s.stub); ++extra; }
    if (GetFileAttributesA((dir + "mousefix.nolisttext").c_str()) == INVALID_FILE_ATTRIBUTES) { const int n = patchListText(); say("v5: code-created menu text fixes applied: " + std::to_string(n) + " (mission list labels/stars + hint line no longer double-offset by the centred group)"); }
    forceBorderless = GetFileAttributesA((dir + "mousefix.forcewindow").c_str()) != INVALID_FILE_ATTRIBUTES;
    { std::ifstream f(dir + "mousefix.infoorigin"); int a = 0, b = 0; if (f >> a >> b) { infoOverride = true; infoDx = a; infoDy = b; say("v5: info panel origin override " + std::to_string(a) + "," + std::to_string(b)); } }
    if (forceBorderless) {
        swapSlot(0x5C09E8, reinterpret_cast<void*>(&stubClientRect), reinterpret_cast<void**>(&origClientRect));
        { void* real = nullptr; swapSlot(0x5C0978, nullptr, &real); origWindowRect = reinterpret_cast<RectFn>(real); auto q = reinterpret_cast<void**>(0x5C0978); DWORD o = 0; if (VirtualProtect(q, sizeof(void*), PAGE_READWRITE, &o)) { *q = real; VirtualProtect(q, sizeof(void*), o, &o); } }  // GetWindowRect stays real: the game also uses it for screen-space inside-window tests on the raw pointer
        say(origClientRect && origWindowRect ? "v5 forcewindow: monitor-sized window, exe sees app-sized client/window rects" : "WARNING: forcewindow import swap failed");
        if (!origClientRect || !origWindowRect) forceBorderless = false;
    }
    if (matchSite(0x471143, moveSlot)) writeSite(0x471143, reinterpret_cast<const void*>(&stubMove));
    else say("WARNING: MoveWindow site 0x471143 did not match; app mode is not tracked per mode switch");
    readGfxRes(dir);
    enabled = true;
    if (GetFileAttributesA((dir + "mousefix.keepexclusivewait").c_str()) == INVALID_FILE_ATTRIBUTES) say(patchExclusiveWait() ? "v5: DDERR_NOEXCLUSIVEMODE idle-wait at 0x4823C7 disabled (game keeps running when dgVoodoo reports exclusive loss)" : "WARNING: 0x4823C7 bytes did not match; exclusive-loss wait NOT disabled");
    const bool keep = GetFileAttributesA((dir + "mousefix.keepclamp").c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool bypass = GetFileAttributesA((dir + "mousefix.bypassclamp").c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool clampOff = !keep && (bypass ? patchClamp() : patchClampOffset());
    say("v5 installed: ClipCursor x2, GetCursorPos x2(+" + std::to_string(extra / 1) + " extra engine sites), ScreenToClient x2 call sites re-pointed; app resolution " + std::to_string(appW) + "x" + std::to_string(appH) +
        (keep ? "; engine cursor-limit clamp KEPT (mousefix.keepclamp)" : clampOff ? "; engine cursor-limit clamp at 0x482CD9 replaced by v5 panel-shifted clamp, or bypassed with mousefix.bypassclamp (limit was 33,106-596,446 in 640x480 menu space)" : "; WARNING: clamp bytes at 0x482CD7 did not match, clamp NOT bypassed") +
        (verbose ? "; verbose path logging ON" : "; verbose logging off"));
}
} // namespace pp::mousefix
