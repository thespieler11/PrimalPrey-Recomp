#pragma once
#include <gdiplus.h>
#include <filesystem>
#include <memory>
#include <sstream>
#include <vector>

// Render the strongest observed sample directly to PNG. No desktop capture.
inline void capture(const char* path, const std::string& source, const Reading& r,
                    int received, int edges, int pauses) {
    using namespace Gdiplus;
    const std::filesystem::path file(path);
    if (file.extension() != ".png" || std::filesystem::exists(file))
        throw std::runtime_error("Capture requires a new .png path");
    GdiplusStartupInput options;
    ULONG_PTR token{};
    if (GdiplusStartup(&token, &options, nullptr) != Ok)
        throw std::runtime_error("GDI+ startup failed");
    struct Shutdown { ULONG_PTR t; ~Shutdown() { GdiplusShutdown(t); } } shutdown{token};

    Bitmap image(1200, 690, PixelFormat32bppARGB);
    Graphics g(&image);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    const Color ink(19, 43, 63), muted(64, 88, 105), teal(0, 118, 111), blue(23, 87, 196),
                faint(215, 227, 236), white(255, 255, 255), gold(157, 78, 8);
    g.Clear(Color(242, 247, 250));
    const auto text = [&](int x, int y, int size, Color color, const std::wstring& s, bool bold = false) {
        Font font(L"Segoe UI", float(size), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush brush(color);
        g.DrawString(s.c_str(), -1, &font, PointF(float(x), float(y)), &brush);
    };
    const auto box = [&](int x, int y, int w, int h, Color color) {
        SolidBrush brush(color);
        g.FillRectangle(&brush, x, y, w, h);
    };
    const auto number = [](float value) {
        std::wostringstream out;
        out << std::fixed << std::setprecision(3) << value;
        return out.str();
    };
    const bool sim = source == "SDL_virtual";
    box(0, 0, 1200, 8, teal);
    text(42, 32, 19, teal, L"PRIMAL PREY    /    CONTROLS LAB", true);
    text(40, 62, 42, ink, L"Controller monitor", true);
    text(735, 42, 28, sim ? gold : teal, sim ? L"SDL3   /   VIRTUAL DEVICE" :
        source == "SDL_live" ? L"SDL3   /   LIVE POLL" : L"XINPUT   /   LIVE POLL", true);
    text(735, 84, 19, muted, sim ? L"Local fixture. No hardware or Steam test." :
        !received ? L"No samples from a connected controller." : L"Device origin and Steam route unconfirmed.");
    const auto stick = [&](int x, const wchar_t* title, Vec v, float dz, Color color) {
        box(x, 150, 353, 355, white);
        text(x+21, 166, 24, ink, title, true);
        const int cx = x+176, cy = 328, radius = 98;
        Pen grid(faint, 2.f), path(color, 4.f);
        SolidBrush marker(color), zone(Color(226, 237, 243));
        const int d = int(dz*radius);
        g.FillEllipse(&zone, cx-d, cy-d, 2*d, 2*d);
        g.DrawEllipse(&grid, cx-radius, cy-radius, 2*radius, 2*radius);
        g.DrawLine(&grid, cx-radius, cy, cx+radius, cy);
        g.DrawLine(&grid, cx, cy-radius, cx, cy+radius);
        const int dx = cx+int(v.x*radius), dy = cy-int(v.y*radius);
        if (received) {
            g.DrawLine(&path, cx, cy, dx, dy);
            g.FillEllipse(&marker, dx-10, dy-10, 20, 20);
        }
        text(x+23, 452, 21, color, received ? L"X  " + number(v.x) + L"      Y  " + number(v.y)
                                            : L"No reading", true);
    };
    stick(44, L"Left stick", r.pad.left, .20f, teal);
    stick(416, L"Right stick", r.pad.right, .16f, blue);
    box(788, 150, 368, 355, white);
    text(809, 166, 24, ink, L"Trigger travel", true);
    const auto trigger = [&](int y, const wchar_t* name, float value, Color color) {
        text(810, y, 20, ink, name, true);
        text(1045, y, 20, color, received ? std::to_wstring(int(value*100+.5f)) + L"%" : L"—", true);
        box(814, y+40, 312, 20, faint);
        box(814, y+40, int(312*value), 20, color);
    };
    trigger(226, L"LT", r.pad.lt, teal);
    trigger(311, L"RT", r.pad.rt, blue);
    text(810, 409, 18, muted, L"INPUT STATE AT SAMPLE", true);
    text(809, 439, 23, ink, !received ? L"Disconnected" : r.armed ? L"Armed" : L"Return to neutral", true);
    const auto metric = [&](int x, const wchar_t* name, int n) {
        text(x, 533, 18, muted, name, true);
        text(x, 557, 35, ink, std::to_wstring(n), true);
    };
    metric(44, L"DEVICES AT SAMPLE", r.devices);
    metric(324, L"CONNECTED SAMPLES", received);
    metric(628, L"ACTION EDGES", edges);
    metric(895, L"PAUSE REQUESTS", pauses);
    box(44, 619, 1112, 2, faint);
    text(44, 638, 19, muted, received ?
         L"Peak input at sample " + std::to_wstring(r.step) + L"    /    Raw axes, positive Y up    /    Totals cover the entire run"
         : L"No controller data available. Check the device and selected backend before repeating.");

    UINT count = 0, bytes = 0;
    GetImageEncodersSize(&count, &bytes);
    std::vector<BYTE> buffer(bytes);
    auto codecs = reinterpret_cast<ImageCodecInfo*>(buffer.data());
    if (GetImageEncoders(count, bytes, codecs) == Ok)
        for (UINT i = 0; i < count; ++i)
            if (!wcscmp(codecs[i].MimeType, L"image/png") && image.Save(file.c_str(), &codecs[i].Clsid, nullptr) == Ok)
                return;
    throw std::runtime_error("Could not write PNG");
}
