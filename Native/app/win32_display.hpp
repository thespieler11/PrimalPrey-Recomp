#pragma once

#include "app/display_timing.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pp::app {

// Portable display-mode & window-geometry helpers paired with Win32
// enumeration and borderless-window placement helpers guarded by _WIN32.

struct DisplayModeDesc {
    int width = 0;
    int height = 0;
    int refreshHz = 60;
    int bitsPerPixel = 32;

    bool operator==(const DisplayModeDesc& other) const noexcept {
        return width == other.width &&
               height == other.height &&
               refreshHz == other.refreshHz &&
               bitsPerPixel == other.bitsPerPixel;
    }
};

struct RectPx {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const noexcept {
        const std::int64_t d = static_cast<std::int64_t>(right) - static_cast<std::int64_t>(left);
        if (d <= std::numeric_limits<int>::min()) return std::numeric_limits<int>::min();
        if (d >= std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
        return static_cast<int>(d);
    }
    int height() const noexcept {
        const std::int64_t d = static_cast<std::int64_t>(bottom) - static_cast<std::int64_t>(top);
        if (d <= std::numeric_limits<int>::min()) return std::numeric_limits<int>::min();
        if (d >= std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
        return static_cast<int>(d);
    }
    bool valid() const noexcept { return right > left && bottom > top; }
};

constexpr int kWin32DefaultDpi = 96;

// Returns the DPI scale factor relative to 96 DPI (clamped to [0.5, 4.0]).
// Invalid (<= 0) DPI values fall back to 1.0f.
inline float dpiScaleFactor(int dpi) noexcept {
    if (dpi <= 0) {
        return 1.0f;
    }
    const float raw = static_cast<float>(dpi) / static_cast<float>(kWin32DefaultDpi);
    return std::clamp(raw, 0.5f, 4.0f);
}

inline int scalePxForDpi(int px, int dpi) noexcept {
    const double scaled = std::round(static_cast<double>(px) * static_cast<double>(dpiScaleFactor(dpi)));
    const double lo = static_cast<double>(std::numeric_limits<int>::min());
    const double hi = static_cast<double>(std::numeric_limits<int>::max());
    if (scaled <= lo) return std::numeric_limits<int>::min();
    if (scaled >= hi) return std::numeric_limits<int>::max();
    return static_cast<int>(scaled);
}

inline RectPx computeWindowRect(const DisplayConfig& config,
                                const RectPx& monitorWorkArea,
                                const RectPx& monitorBounds) noexcept {
    const DisplayConfig clean = sanitizeDisplayConfig(config);
    if (clean.mode == DisplayMode::BorderlessFullscreen ||
        clean.mode == DisplayMode::ExclusiveFullscreen) {
        if (monitorBounds.valid()) {
            return monitorBounds;
        }
        if (monitorWorkArea.valid()) {
            return monitorWorkArea;
        }
        return RectPx{0, 0, clean.width, clean.height};
    }

    const RectPx work = monitorWorkArea.valid()
        ? monitorWorkArea
        : (monitorBounds.valid() ? monitorBounds : RectPx{0, 0, clean.width, clean.height});
    const std::int64_t availW = static_cast<std::int64_t>(work.right) - static_cast<std::int64_t>(work.left);
    const std::int64_t availH = static_cast<std::int64_t>(work.bottom) - static_cast<std::int64_t>(work.top);
    const std::int64_t w = static_cast<std::int64_t>(clean.width) < availW ? static_cast<std::int64_t>(clean.width) : availW;
    const std::int64_t h = static_cast<std::int64_t>(clean.height) < availH ? static_cast<std::int64_t>(clean.height) : availH;
    const std::int64_t left64 = static_cast<std::int64_t>(work.left) + (availW - w) / 2;
    const std::int64_t top64 = static_cast<std::int64_t>(work.top) + (availH - h) / 2;
    const auto clampInt = [](std::int64_t v) noexcept -> int {
        return static_cast<int>(std::clamp(
            v,
            static_cast<std::int64_t>(std::numeric_limits<int>::min()),
            static_cast<std::int64_t>(std::numeric_limits<int>::max())));
    };
    return RectPx{clampInt(left64), clampInt(top64), clampInt(left64 + w), clampInt(top64 + h)};
}

inline std::vector<DisplayModeDesc> dedupeDisplayModes(std::vector<DisplayModeDesc> modes) {
    modes.erase(
        std::remove_if(modes.begin(), modes.end(), [](const DisplayModeDesc& m) {
            return m.width <= 0 || m.height <= 0 || m.refreshHz <= 0 || m.bitsPerPixel < 16;
        }),
        modes.end());

    std::sort(modes.begin(), modes.end(), [](const DisplayModeDesc& a, const DisplayModeDesc& b) {
        if (a.width != b.width) return a.width < b.width;
        if (a.height != b.height) return a.height < b.height;
        if (a.refreshHz != b.refreshHz) return a.refreshHz < b.refreshHz;
        return a.bitsPerPixel > b.bitsPerPixel;
    });

    std::vector<DisplayModeDesc> out;
    out.reserve(modes.size());
    for (const auto& m : modes) {
        if (out.empty() ||
            out.back().width != m.width ||
            out.back().height != m.height ||
            out.back().refreshHz != m.refreshHz) {
            out.push_back(m);
        }
    }
    return out;
}

inline bool chooseClosestDisplayMode(const std::vector<DisplayModeDesc>& modes,
                                     int targetWidth,
                                     int targetHeight,
                                     int targetRefreshHz,
                                     DisplayModeDesc& outBest) noexcept {
    bool found = false;
    double bestResDist = 0.0;
    double bestRefreshDist = 0.0;

    for (const auto& m : modes) {
        if (m.width <= 0 || m.height <= 0 || m.refreshHz <= 0 || m.bitsPerPixel < 16) {
            continue;
        }
        const double dw = static_cast<double>(m.width) - static_cast<double>(targetWidth);
        const double dh = static_cast<double>(m.height) - static_cast<double>(targetHeight);
        const double dr = static_cast<double>(m.refreshHz) - static_cast<double>(targetRefreshHz);
        const double resDist = dw * dw + dh * dh;
        const double refreshDist = dr * dr;
        const bool isBetter =
            !found ||
            resDist < bestResDist ||
            (resDist == bestResDist && refreshDist < bestRefreshDist) ||
            (resDist == bestResDist && refreshDist == bestRefreshDist && m.refreshHz > outBest.refreshHz) ||
            (resDist == bestResDist && refreshDist == bestRefreshDist &&
             m.refreshHz == outBest.refreshHz && m.bitsPerPixel > outBest.bitsPerPixel);
        if (isBetter) {
            found = true;
            bestResDist = resDist;
            bestRefreshDist = refreshDist;
            outBest = m;
        }
    }
    return found;
}

#ifdef _WIN32

inline std::vector<DisplayModeDesc> enumerateDisplayModes(const wchar_t* deviceName = nullptr) {
    std::vector<DisplayModeDesc> raw;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(deviceName, i, &dm) != FALSE; ++i) {
        if (dm.dmPelsWidth == 0 || dm.dmPelsHeight == 0) {
            continue;
        }
        DisplayModeDesc desc{};
        desc.width = static_cast<int>(dm.dmPelsWidth);
        desc.height = static_cast<int>(dm.dmPelsHeight);
        desc.refreshHz = dm.dmDisplayFrequency > 0 ? static_cast<int>(dm.dmDisplayFrequency) : 60;
        desc.bitsPerPixel = dm.dmBitsPerPel > 0 ? static_cast<int>(dm.dmBitsPerPel) : 32;
        raw.push_back(desc);
    }
    return dedupeDisplayModes(std::move(raw));
}

inline int queryWindowDpi(HWND hwnd) noexcept {
    if (!hwnd) {
        return kWin32DefaultDpi;
    }
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        const auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn) {
            const UINT dpi = fn(hwnd);
            if (dpi > 0) {
                return static_cast<int>(dpi);
            }
        }
    }
    if (HDC hdc = GetDC(hwnd)) {
        const int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(hwnd, hdc);
        if (dpi > 0) {
            return dpi;
        }
    }
    return kWin32DefaultDpi;
}

inline bool queryMonitorRects(HWND hwnd, RectPx& outBounds, RectPx& outWorkArea) noexcept {
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    if (!mon) {
        return false;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return false;
    }
    outBounds = RectPx{mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
    outWorkArea = RectPx{mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom};
    return outBounds.valid() && outWorkArea.valid();
}

inline DWORD windowStyleForDisplayMode(DisplayMode mode) noexcept {
    if (mode == DisplayMode::BorderlessFullscreen ||
        mode == DisplayMode::ExclusiveFullscreen) {
        return WS_POPUP | WS_VISIBLE;
    }
    return WS_OVERLAPPEDWINDOW | WS_VISIBLE;
}

inline bool applyWindowDisplayMode(HWND hwnd,
                                   const DisplayConfig& config,
                                   bool showWindow = false) noexcept {
    if (!hwnd) {
        return false;
    }
    RectPx bounds{};
    RectPx work{};
    if (!queryMonitorRects(hwnd, bounds, work)) {
        return false;
    }

    const DisplayConfig clean = sanitizeDisplayConfig(config);
    DWORD style = windowStyleForDisplayMode(clean.mode);
    if (!showWindow) {
        style &= ~static_cast<DWORD>(WS_VISIBLE);
    }

    RectPx rect = computeWindowRect(clean, work, bounds);
    if (clean.mode == DisplayMode::Windowed) {
        RECT adjusted{rect.left, rect.top, rect.right, rect.bottom};
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        bool ok = false;
        using AdjustWindowRectExForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
            const auto fn = reinterpret_cast<AdjustWindowRectExForDpiFn>(
                reinterpret_cast<void*>(GetProcAddress(user32, "AdjustWindowRectExForDpi")));
            if (fn) {
                const UINT dpi = static_cast<UINT>(queryWindowDpi(hwnd));
                ok = fn(&adjusted, style, FALSE, exStyle, dpi) != FALSE;
            }
        }
        if (!ok) {
            ok = AdjustWindowRectEx(&adjusted, style, FALSE, exStyle) != FALSE;
        }
        if (ok) {
            const int availW = work.width();
            const int availH = work.height();
            int outerW = adjusted.right - adjusted.left;
            int outerH = adjusted.bottom - adjusted.top;
            if (availW > 0 && outerW > availW) {
                outerW = availW;
            }
            if (availH > 0 && outerH > availH) {
                outerH = availH;
            }
            const int left = work.left + (availW > outerW ? (availW - outerW) / 2 : 0);
            const int top = work.top + (availH > outerH ? (availH - outerH) / 2 : 0);
            rect = RectPx{left, top, left + outerW, top + outerH};
        }
    }
    if (IsWindowVisible(hwnd) != FALSE && IsZoomed(hwnd) != FALSE) {
        // Restore maximized windows before changing style/bounds so
        // BorderlessFullscreen and resized Windowed modes do not inherit stale borders.
        ShowWindow(hwnd, SW_RESTORE);
    }
    SetLastError(0);
    SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(style));
    const UINT flags = SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED |
                       (showWindow ? SWP_SHOWWINDOW : SWP_NOACTIVATE);
    return SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.width(), rect.height(), flags) != FALSE;
}

#endif // _WIN32

} // namespace pp::app
