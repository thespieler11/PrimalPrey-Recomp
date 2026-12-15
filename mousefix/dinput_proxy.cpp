// dinput.dll proxy for PrimalPrey.exe (x86). Wraps the system DirectInput,
// adds an XInput-backed virtual joystick with separate triggers and rumble,
// injects right-stick look into the mouse and left-stick movement into the
// keyboard, scales mouse X/Y, and retargets the scope sensitivity commands.
#define DIRECTINPUT_VERSION 0x0700
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dinput.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include "bridge_core.hpp"

using namespace pp::bridge;
namespace pp::mousefix { void install(const std::string& dir, void (*log)(const std::string&)); void releaseOnExit(); void noteDi(int rawDx, int rawDy, int outDx, int outDy, int nEvents, int buttonIndex, int buttonDown); }

// {6A3C1D20-5F0E-4E8B-9B7A-50505052494D}
static const GUID GUID_PPVirtualPad = {0x6a3c1d20, 0x5f0e, 0x4e8b, {0x9b, 0x7a, 0x50, 0x50, 0x50, 0x52, 0x49, 0x4d}};
static const GUID GUID_PPProduct = {0x028e045e, 0x0000, 0x0000, {0x00, 0x00, 0x50, 0x49, 0x44, 0x56, 0x49, 0x44}};

namespace {
HMODULE self = nullptr, realDll = nullptr;
std::string dir;
std::mutex mtx;
Settings settings;
Mapper* mapper = nullptr;
Output out{};
Rumble rumble;
std::uint64_t lastPollMs = 0;
LARGE_INTEGER lastPollQpc{}, qpcFreq{};
int pendingX = 0, pendingY = 0;
std::uint32_t lastSeq = 0;
bool initDone = false;
using PadSource = int(__cdecl*)(RawPad*);
PadSource testPad = nullptr;
float lastRumble = -1;
int activeSlot = -1;
std::uint64_t nextScanMs = 0;

typedef DWORD(WINAPI* XGetState)(DWORD, void*);
typedef DWORD(WINAPI* XSetState)(DWORD, void*);
XGetState xget = nullptr;
XSetState xset = nullptr;
struct XGamepad { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; };
struct XState { DWORD dwPacketNumber; XGamepad Gamepad; };
struct XVibration { WORD left, right; };

std::uint64_t nowMs() { return GetTickCount64(); }

void log(const std::string& s) {
    std::ofstream f(dir + "ppinput.log", std::ios::app);
    SYSTEMTIME t; GetLocalTime(&t);
    char ts[32]; std::snprintf(ts, sizeof ts, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    f << ts << s << "\n";
}

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream o; o << f.rdbuf();
    return o.str();
}

bool ownForeground() {
    HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}

void applyScopePatch() {
    if (!settings.scopePatch) return;
    auto base = reinterpret_cast<std::uint8_t*>(GetModuleHandleA(nullptr));
    auto read = [&](std::uint32_t va, int n) {
        std::vector<std::uint8_t> v;
        MEMORY_BASIC_INFORMATION mbi{};
        auto p = base + (va - 0x400000);
        if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return v;
        v.assign(p, p + n);
        return v;
    };
    if (reinterpret_cast<std::uintptr_t>(base) != 0x400000 || !scopeSitesMatch(read)) {
        log("scope patch skipped: sites do not match this executable");
        return;
    }
    static std::string cmds[3];
    for (int i = 0; i < 3; ++i) cmds[i] = scopeCommand(i, settings);
    for (const auto& site : scopeSites()) {
        auto p = base + (site.va - 0x400000) + 1;
        DWORD old = 0;
        VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old);
        const auto imm = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(cmds[site.which].c_str()));
        std::memcpy(p, &imm, 4);
        VirtualProtect(p, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 4);
    }
    log("scope patch: hip '" + cmds[0] + "', zoom 1 '" + cmds[1] + "', zoom 2 '" + cmds[2] + "'");
}

void init() {
    if (initDone) return;
    initDone = true;
    QueryPerformanceFrequency(&qpcFreq);
    const std::string iniPath = dir + "ppinput.ini";
    std::string ini = readFile(iniPath);
    if (ini.empty()) {
        std::ofstream(iniPath, std::ios::binary) << defaultIni();
        ini = defaultIni();
        log("wrote default ppinput.ini");
    }
    for (const auto& w : parseIni(ini, settings)) log("ppinput.ini " + w);
    const auto binds = parseBinds(readFile(dir + "config.cfg"));
    mapper = new Mapper(settings, binds);
    for (std::size_t i = 0; i < padControls; ++i)
        log(std::string("pad ") + padName(PadControl(i)) + " -> " + targetText(mapper->resolved()[i]));
    const char* libs[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    for (auto l : libs) {
        if (HMODULE x = LoadLibraryA(l)) {
            xget = reinterpret_cast<XGetState>(GetProcAddress(x, "XInputGetState"));
            xset = reinterpret_cast<XSetState>(GetProcAddress(x, "XInputSetState"));
            if (xget) { log(std::string("using ") + l); break; }
        }
    }
    applyScopePatch();
    pp::mousefix::install(dir, log);
}

RawPad readPad() {
    RawPad p;
    if (testPad) { testPad(&p); return p; }
    if (!xget) return p;
    auto tryslot = [&](int slot) {
        XState st{};
        if (xget(DWORD(slot), &st) != ERROR_SUCCESS) return false;
        p.connected = true;
        p.buttons = st.Gamepad.wButtons; p.lt = st.Gamepad.bLeftTrigger; p.rt = st.Gamepad.bRightTrigger;
        p.lx = st.Gamepad.sThumbLX; p.ly = st.Gamepad.sThumbLY; p.rx = st.Gamepad.sThumbRX; p.ry = st.Gamepad.sThumbRY;
        return true;
    };
    if (settings.padSlot >= 0) { tryslot(settings.padSlot); return p; }
    if (activeSlot >= 0 && tryslot(activeSlot)) return p;
    activeSlot = -1;
    if (nowMs() < nextScanMs) return p;      // polling absent slots is slow; rescan once a second
    nextScanMs = nowMs() + 1000;
    for (int s = 0; s < 4; ++s) if (tryslot(s)) { activeSlot = s; break; }
    return p;
}

void setRumble(float v) {
    if (v == lastRumble) return;
    lastRumble = v;
    if (!xset || testPad) return;
    XVibration vib{WORD(v * 65535), WORD(v * 65535 * .7f)};
    xset(DWORD(activeSlot >= 0 ? activeSlot : (settings.padSlot >= 0 ? settings.padSlot : 0)), &vib);
}

// Polls at most once per millisecond; every device sees the same snapshot.
void poll() {
    init();
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    const std::uint64_t ms = nowMs();
    if (lastPollQpc.QuadPart && double(q.QuadPart - lastPollQpc.QuadPart) / qpcFreq.QuadPart < .001) return;
    const double dt = lastPollQpc.QuadPart ? double(q.QuadPart - lastPollQpc.QuadPart) / qpcFreq.QuadPart : 0;
    lastPollQpc = q; lastPollMs = ms;
    RawPad pad = readPad();
    const bool fg = testPad || ownForeground();
    if (!fg) pad = RawPad{};                     // never act while another window has focus
    out = mapper->update(pad, dt);
    pendingX += out.lookX; pendingY += out.lookY;
    if (out.firePressed) rumble.fire(ms, settings);
    setRumble(fg ? rumble.value(ms, settings) : 0.f);
}

// ---------------------------------------------------------------- devices
template<class Base> struct DeviceForward : Base {
    IDirectInputDevice7A* real;
    std::atomic<ULONG> refs{1};
    explicit DeviceForward(IDirectInputDevice7A* r) : real(r) {}
    virtual ~DeviceForward() { real->Release(); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDirectInputDeviceA || id == IID_IDirectInputDevice2A || id == IID_IDirectInputDevice7A) {
            *out = this; AddRef(); return S_OK;
        }
        return real->QueryInterface(id, out);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --refs; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS a) override { return real->GetCapabilities(a); }
    HRESULT STDMETHODCALLTYPE EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA a, LPVOID b, DWORD c) override { return real->EnumObjects(a, b, c); }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID a, LPDIPROPHEADER b) override { return real->GetProperty(a, b); }
    HRESULT STDMETHODCALLTYPE SetProperty(REFGUID a, LPCDIPROPHEADER b) override { return real->SetProperty(a, b); }
    HRESULT STDMETHODCALLTYPE Acquire() override { return real->Acquire(); }
    HRESULT STDMETHODCALLTYPE Unacquire() override { return real->Unacquire(); }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD a, LPVOID b) override { return real->GetDeviceState(a, b); }
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD a, LPDIDEVICEOBJECTDATA b, LPDWORD c, DWORD d) override { return real->GetDeviceData(a, b, c, d); }
    HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT a) override { return real->SetDataFormat(a); }
    HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE a) override { return real->SetEventNotification(a); }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND a, DWORD b) override { return real->SetCooperativeLevel(a, b); }
    HRESULT STDMETHODCALLTYPE GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA a, DWORD b, DWORD c) override { return real->GetObjectInfo(a, b, c); }
    HRESULT STDMETHODCALLTYPE GetDeviceInfo(LPDIDEVICEINSTANCEA a) override { return real->GetDeviceInfo(a); }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND a, DWORD b) override { return real->RunControlPanel(a, b); }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE a, DWORD b, REFGUID c) override { return real->Initialize(a, b, c); }
    HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID a, LPCDIEFFECT b, LPDIRECTINPUTEFFECT* c, LPUNKNOWN d) override { return real->CreateEffect(a, b, c, d); }
    HRESULT STDMETHODCALLTYPE EnumEffects(LPDIENUMEFFECTSCALLBACKA a, LPVOID b, DWORD c) override { return real->EnumEffects(a, b, c); }
    HRESULT STDMETHODCALLTYPE GetEffectInfo(LPDIEFFECTINFOA a, REFGUID b) override { return real->GetEffectInfo(a, b); }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD a) override { return real->GetForceFeedbackState(a); }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD a) override { return real->SendForceFeedbackCommand(a); }
    HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK a, LPVOID b, DWORD c) override { return real->EnumCreatedEffectObjects(a, b, c); }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE a) override { return real->Escape(a); }
    HRESULT STDMETHODCALLTYPE Poll() override { return real->Poll(); }
    HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD a, LPCDIDEVICEOBJECTDATA b, LPDWORD c, DWORD d) override { return real->SendDeviceData(a, b, c, d); }
    HRESULT STDMETHODCALLTYPE EnumEffectsInFile(LPCSTR a, LPDIENUMEFFECTSINFILECALLBACK b, LPVOID c, DWORD d) override { return real->EnumEffectsInFile(a, b, c, d); }
    HRESULT STDMETHODCALLTYPE WriteEffectToFile(LPCSTR a, DWORD b, LPDIFILEEFFECT c, DWORD d) override { return real->WriteEffectToFile(a, b, c, d); }
};

std::vector<Event> readEvents(const std::uint8_t* buf, DWORD n, DWORD stride) {
    std::vector<Event> v(n);
    for (DWORD i = 0; i < n; ++i) std::memcpy(&v[i], buf + i * stride, 16);
    return v;
}

struct MouseDevice : DeviceForward<IDirectInputDevice7A> {
    MouseScaler scaler;
    Edges<3> buttons;
    std::vector<Event> carry;   // injected events that did not fit the caller's buffer
    using DeviceForward::DeviceForward;
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD cb, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags) override {
        if (!data || !count || cb < 16 || (flags & DIGDD_PEEK)) return real->GetDeviceData(cb, data, count, flags);
        const DWORD capacity = *count;
        std::vector<std::uint8_t> tmp(std::size_t(capacity ? capacity : 1) * cb);
        DWORD n = capacity;
        const HRESULT hr = real->GetDeviceData(cb, reinterpret_cast<LPDIDEVICEOBJECTDATA>(tmp.data()), &n, flags);
        if (FAILED(hr)) return hr;
        std::lock_guard<std::mutex> lock(mtx);
        poll();
        auto real_ = readEvents(tmp.data(), n, cb);
        if (n) lastSeq = real_.back().seq;
        const DWORD t = GetTickCount();
        auto events = rewriteMouse(real_, pendingX, pendingY, scaler, settings, t, lastSeq);
        pendingX = pendingY = 0;
        for (auto [i, down] : buttons.update(out.mouse)) events.push_back({ofsButton0 + std::uint32_t(i), down ? 0x80u : 0u, t, ++lastSeq});
        {   // v4 path logging: which DirectInput data the game actually receives (rate limited inside noteDi)
            int rx = 0, ry = 0, ox = 0, oy = 0;
            for (const auto& e : real_) { if (e.ofs == 0) rx += int(e.data); else if (e.ofs == 4) ry += int(e.data); }
            for (const auto& e : events) {
                if (e.ofs == 0) ox += int(e.data); else if (e.ofs == 4) oy += int(e.data);
                else if (e.ofs >= ofsButton0 && e.ofs < ofsButton0 + 3) pp::mousefix::noteDi(0, 0, 0, 0, 0, int(e.ofs - ofsButton0), (e.data & 0x80) != 0);
            }
            pp::mousefix::noteDi(rx, ry, ox, oy, int(real_.size()), -1, 0);
        }
        events.insert(events.begin(), carry.begin(), carry.end());
        carry.clear();
        DWORD w = 0;
        for (const auto& e : events) {
            if (w == capacity) { carry.push_back(e); continue; }
            auto dst = reinterpret_cast<std::uint8_t*>(data) + w * cb;
            std::memset(dst, 0, cb);
            std::memcpy(dst, &e, 16);
            ++w;
        }
        *count = w;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD cb, LPVOID state) override {
        const HRESULT hr = real->GetDeviceState(cb, state);
        if (FAILED(hr) || cb < sizeof(DIMOUSESTATE)) return hr;
        std::lock_guard<std::mutex> lock(mtx);
        poll();
        auto m = static_cast<DIMOUSESTATE*>(state);
        const int rawStateX = int(m->lX), rawStateY = int(m->lY);
        m->lX = scaler.scaleX(m->lX, settings) + pendingX;
        m->lY = scaler.scaleY(m->lY, settings) + pendingY;
        pendingX = pendingY = 0;
        pp::mousefix::noteDi(rawStateX, rawStateY, int(m->lX), int(m->lY), 0, -1, 0);
        for (int i = 0; i < 3; ++i) if (out.mouse[i]) m->rgbButtons[i] |= 0x80;
        return hr;
    }
};

struct KeyboardDevice : DeviceForward<IDirectInputDevice7A> {
    Edges<256> keys;
    std::array<bool, 256> physical{};
    using DeviceForward::DeviceForward;
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD cb, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags) override {
        if (!data || !count || cb < 16 || (flags & DIGDD_PEEK)) return real->GetDeviceData(cb, data, count, flags);
        const DWORD capacity = *count;
        HRESULT hr = real->GetDeviceData(cb, data, count, flags);
        if (FAILED(hr)) return hr;
        std::lock_guard<std::mutex> lock(mtx);
        poll();
        auto bytes = reinterpret_cast<std::uint8_t*>(data);
        for (DWORD i = 0; i < *count; ++i) {
            Event e; std::memcpy(&e, bytes + i * cb, 16);
            if (e.ofs < 256) physical[e.ofs] = (e.data & 0x80) != 0;
            lastSeq = e.seq;
        }
        std::array<bool, 256> want = out.keys;
        for (auto [k, down] : keys.update(want)) {
            if (!down && physical[k]) continue;   // the real key is still held
            if (*count >= capacity) { keys.held[k] = !down; continue; } // retry next poll
            auto dst = bytes + (*count) * cb;
            std::memset(dst, 0, cb);
            Event e{std::uint32_t(k), down ? 0x80u : 0u, GetTickCount(), ++lastSeq};
            std::memcpy(dst, &e, 16);
            ++*count;
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD cb, LPVOID state) override {
        const HRESULT hr = real->GetDeviceState(cb, state);
        if (FAILED(hr) || cb < 256) return hr;
        std::lock_guard<std::mutex> lock(mtx);
        poll();
        auto k = static_cast<std::uint8_t*>(state);
        for (int i = 0; i < 256; ++i) if (out.keys[i]) k[i] |= 0x80;
        return hr;
    }
};

// ---------------------------------------------------------------- virtual pad
struct PadEffect : IDirectInputEffect {
    std::atomic<ULONG> refs{1};
    int id;
    float strength = 1;
    DWORD durationUs = INFINITE;
    GUID guid;
    PadEffect(int i, REFGUID g) : id(i), guid(g) {}
    void params(LPCDIEFFECT e) {
        if (!e) return;
        if (e->dwDuration) durationUs = e->dwDuration;
        float mag = 1;
        if (e->lpvTypeSpecificParams && e->cbTypeSpecificParams >= sizeof(DICONSTANTFORCE)) {
            if (guid == GUID_ConstantForce) mag = std::abs(static_cast<const DICONSTANTFORCE*>(e->lpvTypeSpecificParams)->lMagnitude) / 10000.f;
            else if (e->cbTypeSpecificParams >= sizeof(DIPERIODIC) && (guid == GUID_Sine || guid == GUID_Square || guid == GUID_Triangle ||
                     guid == GUID_SawtoothUp || guid == GUID_SawtoothDown))
                mag = static_cast<const DIPERIODIC*>(e->lpvTypeSpecificParams)->dwMagnitude / 10000.f;
            else if (e->cbTypeSpecificParams >= sizeof(DIRAMPFORCE) && guid == GUID_RampForce) {
                auto r = static_cast<const DIRAMPFORCE*>(e->lpvTypeSpecificParams);
                mag = std::max(std::abs(r->lStart), std::abs(r->lEnd)) / 10000.f;
            }
        }
        strength = std::min(1.f, mag * (e->dwGain ? e->dwGain / 10000.f : 1.f));
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == IID_IDirectInputEffect) { *o = this; AddRef(); return S_OK; }
        *o = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --refs;
        if (!r) { std::lock_guard<std::mutex> l(mtx); rumble.effect(id, 0, 0); delete this; }
        return r;
    }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetEffectGuid(LPGUID g) override { *g = guid; return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetParameters(LPDIEFFECT, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SetParameters(LPCDIEFFECT e, DWORD f) override {
        params(e);
        if (f & DIEP_START) return Start(1, 0);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Start(DWORD iterations, DWORD) override {
        std::lock_guard<std::mutex> l(mtx);
        const std::uint64_t now = nowMs();
        const std::uint64_t until = (durationUs == INFINITE || iterations == INFINITE)
            ? ~0ull : now + std::max<std::uint64_t>(1, std::uint64_t(durationUs) / 1000 * std::max<DWORD>(1, iterations));
        rumble.effect(id, strength, until);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Stop() override { std::lock_guard<std::mutex> l(mtx); rumble.effect(id, 0, 0); return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetEffectStatus(LPDWORD s) override { if (s) *s = 0; return DI_OK; }
    HRESULT STDMETHODCALLTYPE Download() override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Unload() override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
};

void fillInstance(LPDIDEVICEINSTANCEA d) {
    const DWORD size = d->dwSize;
    std::memset(d, 0, size);
    d->dwSize = size;
    d->guidInstance = GUID_PPVirtualPad;
    d->guidProduct = GUID_PPProduct;
    d->dwDevType = DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_GAMEPAD << 8) | DIDEVTYPE_HID;
    lstrcpynA(d->tszInstanceName, "Controller (Primal Prey bridge)", MAX_PATH);
    lstrcpynA(d->tszProductName, "Xbox Controller (Primal Prey bridge)", MAX_PATH);
    if (size >= sizeof(DIDEVICEINSTANCEA)) d->guidFFDriver = GUID_PPVirtualPad;
}

struct VirtualPad : IDirectInputDevice7A {
    std::atomic<ULONG> refs{1};
    std::array<JoyRange, 8> ranges{};
    int nextEffect = 1;
    bool acquired = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** o) override {
        if (id == IID_IUnknown || id == IID_IDirectInputDeviceA || id == IID_IDirectInputDevice2A || id == IID_IDirectInputDevice7A) {
            *o = this; AddRef(); return S_OK;
        }
        *o = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --refs; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS c) override {
        if (!c || c->dwSize < sizeof(DIDEVCAPS_DX3)) return DIERR_INVALIDPARAM;
        const DWORD size = c->dwSize;
        std::memset(c, 0, size); c->dwSize = size;
        c->dwFlags = DIDC_ATTACHED | DIDC_FORCEFEEDBACK;
        c->dwDevType = DIDEVTYPE_JOYSTICK | (DIDEVTYPEJOYSTICK_GAMEPAD << 8) | DIDEVTYPE_HID;
        c->dwAxes = 2; c->dwButtons = 16; c->dwPOVs = 0;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD) override {
        if (!cb) return DIERR_INVALIDPARAM;
        DIDEVICEOBJECTINSTANCEA o{}; o.dwSize = sizeof o;
        const GUID* axes[2] = {&GUID_XAxis, &GUID_YAxis};
        for (int i = 0; i < 2; ++i) {
            o.guidType = *axes[i]; o.dwOfs = DWORD(i * 4); o.dwType = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(i) | DIDFT_FFACTUATOR;
            o.dwFlags = DIDOI_FFACTUATOR;
            std::snprintf(o.tszName, sizeof o.tszName, i ? "Y Axis" : "X Axis");
            if (cb(&o, ref) == DIENUM_STOP) return DI_OK;
        }
        for (int i = 0; i < 16; ++i) {
            o.guidType = GUID_Button; o.dwOfs = DWORD(48 + i); o.dwType = DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(i); o.dwFlags = 0;
            std::snprintf(o.tszName, sizeof o.tszName, "Button %d", i + 1);
            if (cb(&o, ref) == DIENUM_STOP) return DI_OK;
        }
        return DI_OK;
    }
    int axisIndex(LPCDIPROPHEADER h) {
        if (h->dwHow == DIPH_BYOFFSET && h->dwObj % 4 == 0 && h->dwObj < 32) return int(h->dwObj / 4);
        return -1;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID g, LPDIPROPHEADER h) override {
        if (&g == &DIPROP_RANGE && h && h->dwSize >= sizeof(DIPROPRANGE)) {
            const int i = axisIndex(h);
            if (i < 0) return DIERR_OBJECTNOTFOUND;
            auto r = reinterpret_cast<LPDIPROPRANGE>(h);
            r->lMin = ranges[i].min; r->lMax = ranges[i].max;
            return DI_OK;
        }
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetProperty(REFGUID g, LPCDIPROPHEADER h) override {
        if (&g == &DIPROP_RANGE && h && h->dwSize >= sizeof(DIPROPRANGE)) {
            auto r = reinterpret_cast<LPCDIPROPRANGE>(h);
            if (h->dwHow == DIPH_DEVICE) { for (auto& x : ranges) x = {r->lMin, r->lMax}; return DI_OK; }
            const int i = axisIndex(h);
            if (i < 0) return DIERR_OBJECTNOTFOUND;
            ranges[i] = {r->lMin, r->lMax};
            return DI_OK;
        }
        return DI_OK;  // deadzone, saturation, autocenter, buffer size: the bridge handles these itself
    }
    HRESULT STDMETHODCALLTYPE Acquire() override { acquired = true; return DI_OK; }
    HRESULT STDMETHODCALLTYPE Unacquire() override { acquired = false; return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD cb, LPVOID state) override {
        if (!acquired) return DIERR_NOTACQUIRED;
        if (!state || (cb != sizeof(DIJOYSTATE) && cb != sizeof(DIJOYSTATE2))) return DIERR_INVALIDPARAM;
        std::lock_guard<std::mutex> lock(mtx);
        poll();
        const JoyState j = joyState(out, settings, ranges);
        std::memset(state, 0, cb);
        std::memcpy(state, &j, sizeof j);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD, LPDIDEVICEOBJECTDATA, LPDWORD n, DWORD) override {
        if (!acquired) return DIERR_NOTACQUIRED;
        if (n) *n = 0;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT f) override { return f && f->dwDataSize <= sizeof(DIJOYSTATE2) ? DI_OK : DIERR_INVALIDPARAM; }
    HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA, DWORD, DWORD) override { return DIERR_OBJECTNOTFOUND; }
    HRESULT STDMETHODCALLTYPE GetDeviceInfo(LPDIDEVICEINSTANCEA d) override {
        if (!d || d->dwSize < sizeof(DIDEVICEINSTANCE_DX3A)) return DIERR_INVALIDPARAM;
        fillInstance(d); return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT* fx, LPUNKNOWN) override {
        if (!fx) return DIERR_INVALIDPARAM;
        auto p = new PadEffect(nextEffect++, g);
        p->params(e);
        *fx = p;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumEffects(LPDIENUMEFFECTSCALLBACKA cb, LPVOID ref, DWORD) override {
        if (!cb) return DIERR_INVALIDPARAM;
        const GUID* g[] = {&GUID_ConstantForce, &GUID_RampForce, &GUID_Square, &GUID_Sine, &GUID_Triangle, &GUID_SawtoothUp, &GUID_SawtoothDown};
        for (auto x : g) {
            DIEFFECTINFOA i{}; i.dwSize = sizeof i; i.guid = *x;
            i.dwEffType = x == &GUID_ConstantForce ? DIEFT_CONSTANTFORCE : x == &GUID_RampForce ? DIEFT_RAMPFORCE : DIEFT_PERIODIC;
            lstrcpynA(i.tszName, "Rumble", MAX_PATH);
            if (cb(&i, ref) == DIENUM_STOP) break;
        }
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEffectInfo(LPDIEFFECTINFOA i, REFGUID g) override {
        if (!i) return DIERR_INVALIDPARAM;
        i->guid = g; i->dwEffType = DIEFT_PERIODIC; lstrcpynA(i->tszName, "Rumble", MAX_PATH);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD s) override { if (s) *s = DIGFFS_POWERON | DIGFFS_ACTUATORSON; return DI_OK; }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD c) override {
        if (c & (DISFFC_RESET | DISFFC_STOPALL)) { std::lock_guard<std::mutex> l(mtx); rumble.stopAll(); }
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD) override { return DI_OK; }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE Poll() override { return acquired ? DI_OK : DIERR_NOTACQUIRED; }
    HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD, DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumEffectsInFile(LPCSTR, LPDIENUMEFFECTSINFILECALLBACK, LPVOID, DWORD) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE WriteEffectToFile(LPCSTR, DWORD, LPDIFILEEFFECT, DWORD) override { return DIERR_UNSUPPORTED; }
};

// XInput controllers also appear as HID joysticks with a merged trigger axis.
// They are hidden so the game sees only the bridge pad.
bool isXInputProduct(const GUID& product) {
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || !n) return false;
    std::vector<RAWINPUTDEVICELIST> list(n);
    if (GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) == UINT(-1)) return false;
    for (const auto& d : list) {
        RID_DEVICE_INFO info{}; info.cbSize = sizeof info; UINT size = sizeof info;
        if (GetRawInputDeviceInfoA(d.hDevice, RIDI_DEVICEINFO, &info, &size) == UINT(-1) || info.dwType != RIM_TYPEHID) continue;
        if (MAKELONG(info.hid.dwVendorId, info.hid.dwProductId) != LONG(product.Data1)) continue;
        char name[512]; UINT len = sizeof name;
        if (GetRawInputDeviceInfoA(d.hDevice, RIDI_DEVICENAME, name, &len) == UINT(-1)) continue;
        if (std::strstr(name, "IG_") || std::strstr(name, "ig_")) return true;
    }
    return false;
}

bool joystickClass(DWORD type, DWORD flags) {
    const DWORD t = GET_DIDEVICE_TYPE(type);
    (void)flags;
    return type == DIDEVTYPE_JOYSTICK || t == DIDEVTYPE_JOYSTICK || type == 4;
}

struct EnumCtx { LPDIENUMDEVICESCALLBACKA cb; LPVOID ref; bool stopped = false; };
BOOL CALLBACK filterEnum(LPCDIDEVICEINSTANCEA d, LPVOID p) {
    auto c = static_cast<EnumCtx*>(p);
    if (GET_DIDEVICE_TYPE(d->dwDevType) == DIDEVTYPE_JOYSTICK && isXInputProduct(d->guidProduct)) return DIENUM_CONTINUE;
    const BOOL r = c->cb(d, c->ref);
    if (r == DIENUM_STOP) c->stopped = true;
    return r;
}

struct Input : IDirectInput7A {
    IDirectInput7A* real;
    std::atomic<ULONG> refs{1};
    explicit Input(IDirectInput7A* r) : real(r) {}
    virtual ~Input() { real->Release(); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** o) override {
        if (id == IID_IUnknown || id == IID_IDirectInputA || id == IID_IDirectInput2A || id == IID_IDirectInput7A) { *o = this; AddRef(); return S_OK; }
        return real->QueryInterface(id, o);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --refs; if (!r) delete this; return r; }
    HRESULT wrap(REFGUID g, IDirectInputDeviceA* dev, void** out) {
        IDirectInputDevice7A* d7 = nullptr;
        if (FAILED(dev->QueryInterface(IID_IDirectInputDevice7A, reinterpret_cast<void**>(&d7)))) { *out = dev; return DI_OK; }
        dev->Release();
        if (g == GUID_SysMouse) *out = new MouseDevice(d7);
        else if (g == GUID_SysKeyboard) *out = new KeyboardDevice(d7);
        else *out = d7;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateDevice(REFGUID g, LPDIRECTINPUTDEVICEA* out, LPUNKNOWN outer) override {
        if (!out) return DIERR_INVALIDPARAM;
        { std::lock_guard<std::mutex> l(mtx); init(); }
        if (g == GUID_PPVirtualPad) {
            if (!settings.enabled) return DIERR_DEVICENOTREG;
            *out = new VirtualPad; log("game created the bridge pad"); return DI_OK;
        }
        IDirectInputDeviceA* dev = nullptr;
        const HRESULT hr = real->CreateDevice(g, &dev, outer);
        if (FAILED(hr) || !settings.enabled || outer) { *out = dev; return hr; }
        return wrap(g, dev, reinterpret_cast<void**>(out));
    }
    HRESULT STDMETHODCALLTYPE EnumDevices(DWORD type, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD flags) override {
        { std::lock_guard<std::mutex> l(mtx); init(); }
        if (!settings.enabled || !cb) return real->EnumDevices(type, cb, ref, flags);
        EnumCtx ctx{cb, ref};
        const bool wantsJoy = type == 0 || joystickClass(type, flags);
        if (wantsJoy) {
            DIDEVICEINSTANCEA d{}; d.dwSize = sizeof d; fillInstance(&d);
            if (cb(&d, ref) == DIENUM_STOP) return DI_OK;
        }
        return real->EnumDevices(type, filterEnum, &ctx, flags);
    }
    HRESULT STDMETHODCALLTYPE GetDeviceStatus(REFGUID g) override { return g == GUID_PPVirtualPad ? DI_OK : real->GetDeviceStatus(g); }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND a, DWORD b) override { return real->RunControlPanel(a, b); }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE a, DWORD b) override { return real->Initialize(a, b); }
    HRESULT STDMETHODCALLTYPE FindDevice(REFGUID a, LPCSTR b, LPGUID c) override { return real->FindDevice(a, b, c); }
    HRESULT STDMETHODCALLTYPE CreateDeviceEx(REFGUID g, REFIID iid, LPVOID* out, LPUNKNOWN outer) override {
        IDirectInputDeviceA* d = nullptr;
        HRESULT hr = CreateDevice(g, &d, outer);
        if (FAILED(hr)) return hr;
        hr = d->QueryInterface(iid, out);
        d->Release();
        return hr;
    }
};

template<class T> T realProc(const char* name) {
    if (!realDll) {
        char sys[MAX_PATH]; GetSystemDirectoryA(sys, MAX_PATH);
        realDll = LoadLibraryA((std::string(sys) + "\\dinput.dll").c_str());
    }
    return realDll ? reinterpret_cast<T>(GetProcAddress(realDll, name)) : nullptr;
}
} // namespace

extern "C" {
HRESULT WINAPI DirectInputCreateA(HINSTANCE inst, DWORD version, LPDIRECTINPUTA* out, LPUNKNOWN outer) {
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, LPDIRECTINPUTA*, LPUNKNOWN);
    auto fn = realProc<Fn>("DirectInputCreateA");
    if (!fn) return DIERR_GENERIC;
    LPDIRECTINPUTA di = nullptr;
    HRESULT hr = fn(inst, version, &di, outer);
    if (FAILED(hr) || outer) { *out = di; return hr; }
    IDirectInput7A* d7 = nullptr;
    if (FAILED(di->QueryInterface(IID_IDirectInput7A, reinterpret_cast<void**>(&d7)))) { *out = di; return hr; }
    di->Release();
    *out = reinterpret_cast<LPDIRECTINPUTA>(static_cast<IDirectInput7A*>(new Input(d7)));
    log("DirectInputCreateA version " + std::to_string(version) + " wrapped");
    return hr;
}
HRESULT WINAPI DirectInputCreateW(HINSTANCE a, DWORD b, LPDIRECTINPUTW* c, LPUNKNOWN d) {
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, LPDIRECTINPUTW*, LPUNKNOWN);
    auto fn = realProc<Fn>("DirectInputCreateW");
    return fn ? fn(a, b, c, d) : DIERR_GENERIC;
}
HRESULT WINAPI DirectInputCreateEx(HINSTANCE a, DWORD b, REFIID c, LPVOID* d, LPUNKNOWN e) {
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    if (c == IID_IDirectInputA || c == IID_IDirectInput2A || c == IID_IDirectInput7A) {
        LPDIRECTINPUTA di = nullptr;
        HRESULT hr = DirectInputCreateA(a, b, &di, e);
        if (FAILED(hr)) return hr;
        hr = di->QueryInterface(c, d);
        di->Release();
        return hr;
    }
    auto fn = realProc<Fn>("DirectInputCreateEx");
    return fn ? fn(a, b, c, d, e) : DIERR_GENERIC;
}
HRESULT WINAPI DllCanUnloadNow() { return S_FALSE; }
HRESULT WINAPI DllGetClassObject(REFCLSID a, REFIID b, LPVOID* c) {
    using Fn = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
    auto fn = realProc<Fn>("DllGetClassObject");
    return fn ? fn(a, b, c) : CLASS_E_CLASSNOTAVAILABLE;
}
// Test hooks: a scripted pad source and the last rumble level.
void __cdecl PPBridge_SetPadSource(PadSource fn) { std::lock_guard<std::mutex> l(mtx); testPad = fn; lastPollQpc.QuadPart = 0; }
float __cdecl PPBridge_Rumble() { std::lock_guard<std::mutex> l(mtx); return lastRumble; }
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        self = h;
        DisableThreadLibraryCalls(h);
        char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
        dir = path;
        dir = dir.substr(0, dir.find_last_of("\\/") + 1);
    } else if (reason == DLL_PROCESS_DETACH) {
        pp::mousefix::releaseOnExit();   // trivial: only releases a clip we set; no locks, no threads
    }
    return TRUE;
}
