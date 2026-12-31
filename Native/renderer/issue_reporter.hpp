#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#endif

namespace pp {

inline constexpr const char* kIssueReporterBuildVersion = "v1.0.19";

struct IssuePoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct IssueStroke {
    std::vector<IssuePoint> points;
};

struct IssueStrokeBounds {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    float normMinX = 0.0f;
    float normMinY = 0.0f;
    float normMaxX = 0.0f;
    float normMaxY = 0.0f;
};

struct IssueNearbyDino {
    std::string species;
    std::string state;
    float distanceMeters = 0.0f;
};

struct IssueReportContext {
    std::string buildVersion = kIssueReporterBuildVersion;
    std::string screenMode = "unknown";
    int episode = 1;
    std::string missionId;
    std::string missionName;
    float playerX = 0.0f;
    float playerY = 0.0f;
    float playerZ = 0.0f;
    float playerYawDeg = 0.0f;
    float playerPitchDeg = 0.0f;
    std::string equippedWeapon;
    float fogStart = 0.0f;
    float fogEnd = 0.0f;
    std::vector<IssueNearbyDino> nearbyDinos;
};

struct IssueSaveResult {
    bool ok = false;
    std::filesystem::path folder;
    std::filesystem::path cleanImagePath;
    std::filesystem::path annotatedImagePath;
    std::filesystem::path jsonPath;
    std::filesystem::path txtPath;
    std::string error;
};

namespace detail {
namespace issue_rep {

inline std::tm localTimeNow() noexcept {
    const std::time_t now = std::time(nullptr);
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &now);
#else
    localtime_r(&now, &out);
#endif
    return out;
}

inline std::string formatTimestampCompact(const std::tm& tmVal) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tmVal.tm_year + 1900, tmVal.tm_mon + 1, tmVal.tm_mday,
                  tmVal.tm_hour, tmVal.tm_min, tmVal.tm_sec);
    return std::string(buf);
}

inline std::string formatTimestampIso(const std::tm& tmVal) {
    char buf[40]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                  tmVal.tm_year + 1900, tmVal.tm_mon + 1, tmVal.tm_mday,
                  tmVal.tm_hour, tmVal.tm_min, tmVal.tm_sec);
    return std::string(buf);
}

inline std::string escapeJson(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8u);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20u) {
                    char hex[8]{};
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned>(c));
                    out += hex;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

inline bool writeBgraBmpFallback(const std::filesystem::path& path,
                                 const std::vector<std::uint8_t>& bgra,
                                 std::uint32_t width,
                                 std::uint32_t height) {
    if (width == 0u || height == 0u ||
        bgra.size() < static_cast<std::size_t>(width) * height * 4u) {
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::uint32_t rowBytes = width * 3u;
    const std::uint32_t paddedRow = (rowBytes + 3u) & ~3u;
    const std::uint32_t imageSize = paddedRow * height;
    const std::uint32_t fileSize = 54u + imageSize;
    std::uint8_t hdr[54]{};
    hdr[0] = 'B'; hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileSize, 4u);
    const std::uint32_t offBits = 54u;
    std::memcpy(hdr + 10, &offBits, 4u);
    const std::uint32_t dibSize = 40u;
    std::memcpy(hdr + 14, &dibSize, 4u);
    std::memcpy(hdr + 18, &width, 4u);
    std::memcpy(hdr + 22, &height, 4u);
    const std::uint16_t planes = 1u;
    const std::uint16_t bpp = 24u;
    std::memcpy(hdr + 26, &planes, 2u);
    std::memcpy(hdr + 28, &bpp, 2u);
    std::memcpy(hdr + 34, &imageSize, 4u);
    out.write(reinterpret_cast<const char*>(hdr), 54);
    std::vector<std::uint8_t> row(paddedRow, 0u);
    for (std::uint32_t y = 0u; y < height; ++y) {
        const std::uint32_t srcY = height - 1u - y;
        const std::uint8_t* src = bgra.data() + static_cast<std::size_t>(srcY) * width * 4u;
        for (std::uint32_t x = 0u; x < width; ++x) {
            row[x * 3u + 0u] = src[x * 4u + 0u];
            row[x * 3u + 1u] = src[x * 4u + 1u];
            row[x * 3u + 2u] = src[x * 4u + 2u];
        }
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(paddedRow));
    }
    return out.good();
}

// Minimal 5x7 uppercase/ASCII bitmap glyphs for crisp self-contained overlay UI labels.
inline void getGlyph5x7(char c, std::uint8_t rows[7]) noexcept {
    const unsigned char uc = static_cast<unsigned char>(c >= 'a' && c <= 'z' ? (c - 32) : c);
    std::memset(rows, 0, 7);
    switch (uc) {
        case 'A': { const std::uint8_t g[7]={0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; std::memcpy(rows,g,7); break; }
        case 'B': { const std::uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; std::memcpy(rows,g,7); break; }
        case 'C': { const std::uint8_t g[7]={0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case 'D': { const std::uint8_t g[7]={0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}; std::memcpy(rows,g,7); break; }
        case 'E': { const std::uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; std::memcpy(rows,g,7); break; }
        case 'F': { const std::uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; std::memcpy(rows,g,7); break; }
        case 'G': { const std::uint8_t g[7]={0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}; std::memcpy(rows,g,7); break; }
        case 'H': { const std::uint8_t g[7]={0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; std::memcpy(rows,g,7); break; }
        case 'I': { const std::uint8_t g[7]={0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}; std::memcpy(rows,g,7); break; }
        case 'J': { const std::uint8_t g[7]={0x07,0x02,0x02,0x02,0x12,0x12,0x0C}; std::memcpy(rows,g,7); break; }
        case 'K': { const std::uint8_t g[7]={0x11,0x12,0x14,0x18,0x14,0x12,0x11}; std::memcpy(rows,g,7); break; }
        case 'L': { const std::uint8_t g[7]={0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; std::memcpy(rows,g,7); break; }
        case 'M': { const std::uint8_t g[7]={0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; std::memcpy(rows,g,7); break; }
        case 'N': { const std::uint8_t g[7]={0x11,0x19,0x15,0x13,0x11,0x11,0x11}; std::memcpy(rows,g,7); break; }
        case 'O': { const std::uint8_t g[7]={0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case 'P': { const std::uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; std::memcpy(rows,g,7); break; }
        case 'Q': { const std::uint8_t g[7]={0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}; std::memcpy(rows,g,7); break; }
        case 'R': { const std::uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; std::memcpy(rows,g,7); break; }
        case 'S': { const std::uint8_t g[7]={0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; std::memcpy(rows,g,7); break; }
        case 'T': { const std::uint8_t g[7]={0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; std::memcpy(rows,g,7); break; }
        case 'U': { const std::uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case 'V': { const std::uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x0A,0x04}; std::memcpy(rows,g,7); break; }
        case 'W': { const std::uint8_t g[7]={0x11,0x11,0x11,0x15,0x15,0x1B,0x11}; std::memcpy(rows,g,7); break; }
        case 'X': { const std::uint8_t g[7]={0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}; std::memcpy(rows,g,7); break; }
        case 'Y': { const std::uint8_t g[7]={0x11,0x11,0x0A,0x04,0x04,0x04,0x04}; std::memcpy(rows,g,7); break; }
        case 'Z': { const std::uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; std::memcpy(rows,g,7); break; }
        case '0': { const std::uint8_t g[7]={0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case '1': { const std::uint8_t g[7]={0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; std::memcpy(rows,g,7); break; }
        case '2': { const std::uint8_t g[7]={0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}; std::memcpy(rows,g,7); break; }
        case '3': { const std::uint8_t g[7]={0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}; std::memcpy(rows,g,7); break; }
        case '4': { const std::uint8_t g[7]={0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; std::memcpy(rows,g,7); break; }
        case '5': { const std::uint8_t g[7]={0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case '6': { const std::uint8_t g[7]={0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case '7': { const std::uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; std::memcpy(rows,g,7); break; }
        case '8': { const std::uint8_t g[7]={0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; std::memcpy(rows,g,7); break; }
        case '9': { const std::uint8_t g[7]={0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}; std::memcpy(rows,g,7); break; }
        case ':': { const std::uint8_t g[7]={0x00,0x04,0x04,0x00,0x04,0x04,0x00}; std::memcpy(rows,g,7); break; }
        case '.': { const std::uint8_t g[7]={0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}; std::memcpy(rows,g,7); break; }
        case ',': { const std::uint8_t g[7]={0x00,0x00,0x00,0x00,0x04,0x04,0x08}; std::memcpy(rows,g,7); break; }
        case '-': { const std::uint8_t g[7]={0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; std::memcpy(rows,g,7); break; }
        case '_': { const std::uint8_t g[7]={0x00,0x00,0x00,0x00,0x00,0x00,0x1F}; std::memcpy(rows,g,7); break; }
        case '/': { const std::uint8_t g[7]={0x01,0x01,0x02,0x04,0x08,0x10,0x10}; std::memcpy(rows,g,7); break; }
        case '\\':{ const std::uint8_t g[7]={0x10,0x10,0x08,0x04,0x02,0x01,0x01}; std::memcpy(rows,g,7); break; }
        case '(': { const std::uint8_t g[7]={0x02,0x04,0x08,0x08,0x08,0x04,0x02}; std::memcpy(rows,g,7); break; }
        case ')': { const std::uint8_t g[7]={0x08,0x04,0x02,0x02,0x02,0x04,0x08}; std::memcpy(rows,g,7); break; }
        case '[': { const std::uint8_t g[7]={0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}; std::memcpy(rows,g,7); break; }
        case ']': { const std::uint8_t g[7]={0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}; std::memcpy(rows,g,7); break; }
        case '!': { const std::uint8_t g[7]={0x04,0x04,0x04,0x04,0x04,0x00,0x04}; std::memcpy(rows,g,7); break; }
        case '?': { const std::uint8_t g[7]={0x0E,0x11,0x01,0x06,0x04,0x00,0x04}; std::memcpy(rows,g,7); break; }
        case '+': { const std::uint8_t g[7]={0x00,0x04,0x04,0x1F,0x04,0x04,0x00}; std::memcpy(rows,g,7); break; }
        case '|': { const std::uint8_t g[7]={0x04,0x04,0x04,0x04,0x04,0x04,0x04}; std::memcpy(rows,g,7); break; }
        default: break;
    }
}

inline void blendPixelBgra(std::vector<std::uint8_t>& bgra,
                           std::uint32_t w,
                           std::uint32_t h,
                           int x,
                           int y,
                           std::uint8_t r,
                           std::uint8_t g,
                           std::uint8_t b,
                           std::uint8_t a) noexcept {
    if (x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= w || static_cast<std::uint32_t>(y) >= h || a == 0u) {
        return;
    }
    const std::size_t idx = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
    if (a == 255u) {
        bgra[idx + 0u] = b;
        bgra[idx + 1u] = g;
        bgra[idx + 2u] = r;
        bgra[idx + 3u] = 255u;
        return;
    }
    const std::uint32_t alpha = a;
    const std::uint32_t inv = 255u - alpha;
    bgra[idx + 0u] = static_cast<std::uint8_t>((b * alpha + bgra[idx + 0u] * inv) / 255u);
    bgra[idx + 1u] = static_cast<std::uint8_t>((g * alpha + bgra[idx + 1u] * inv) / 255u);
    bgra[idx + 2u] = static_cast<std::uint8_t>((r * alpha + bgra[idx + 2u] * inv) / 255u);
    bgra[idx + 3u] = 255u;
}

inline void fillRectBgra(std::vector<std::uint8_t>& bgra,
                         std::uint32_t w,
                         std::uint32_t h,
                         int x0,
                         int y0,
                         int rw,
                         int rh,
                         std::uint8_t r,
                         std::uint8_t g,
                         std::uint8_t b,
                         std::uint8_t a) noexcept {
    const int xStart = std::max(0, x0);
    const int yStart = std::max(0, y0);
    const int xEnd = std::min(static_cast<int>(w), x0 + rw);
    const int yEnd = std::min(static_cast<int>(h), y0 + rh);
    for (int y = yStart; y < yEnd; ++y) {
        for (int x = xStart; x < xEnd; ++x) {
            blendPixelBgra(bgra, w, h, x, y, r, g, b, a);
        }
    }
}

inline void strokeRectBorderBgra(std::vector<std::uint8_t>& bgra,
                                 std::uint32_t w,
                                 std::uint32_t h,
                                 int x0,
                                 int y0,
                                 int rw,
                                 int rh,
                                 std::uint8_t r,
                                 std::uint8_t g,
                                 std::uint8_t b,
                                 std::uint8_t a) noexcept {
    fillRectBgra(bgra, w, h, x0, y0, rw, 1, r, g, b, a);
    fillRectBgra(bgra, w, h, x0, y0 + rh - 1, rw, 1, r, g, b, a);
    fillRectBgra(bgra, w, h, x0, y0, 1, rh, r, g, b, a);
    fillRectBgra(bgra, w, h, x0 + rw - 1, y0, 1, rh, r, g, b, a);
}

inline void drawTextBgra(std::vector<std::uint8_t>& bgra,
                         std::uint32_t w,
                         std::uint32_t h,
                         int x0,
                         int y0,
                         std::string_view text,
                         int scale,
                         std::uint8_t r,
                         std::uint8_t g,
                         std::uint8_t b) noexcept {
    const int s = std::max(1, scale);
    int cx = x0;
    for (char ch : text) {
        std::uint8_t rows[7]{};
        getGlyph5x7(ch, rows);
        for (int ry = 0; ry < 7; ++ry) {
            for (int rx = 0; rx < 5; ++rx) {
                if ((rows[ry] & (1u << (4 - rx))) != 0u) {
                    fillRectBgra(bgra, w, h, cx + rx * s, y0 + ry * s, s, s, r, g, b, 255u);
                }
            }
        }
        cx += 6 * s;
    }
}

inline void drawDiscBgra(std::vector<std::uint8_t>& bgra,
                         std::uint32_t w,
                         std::uint32_t h,
                         float cx,
                         float cy,
                         float radius,
                         std::uint8_t r,
                         std::uint8_t g,
                         std::uint8_t b) noexcept {
    const int rad = std::max(1, static_cast<int>(std::ceil(radius)));
    const int ix = static_cast<int>(std::lround(cx));
    const int iy = static_cast<int>(std::lround(cy));
    const float r2 = radius * radius;
    for (int dy = -rad; dy <= rad; ++dy) {
        for (int dx = -rad; dx <= rad; ++dx) {
            if (static_cast<float>(dx * dx + dy * dy) <= r2 + 0.5f) {
                blendPixelBgra(bgra, w, h, ix + dx, iy + dy, r, g, b, 255u);
            }
        }
    }
}

} // namespace issue_rep
} // namespace detail

// Encode BGRA8 pixels to a PNG file via Windows WIC (falls back to 24-bit BMP if WIC unavailable).
inline bool saveBgraPng(const std::filesystem::path& path,
                        const std::vector<std::uint8_t>& bgra,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::filesystem::path* actualWrittenPath = nullptr) {
    if (width == 0u || height == 0u ||
        bgra.size() < static_cast<std::size_t>(width) * height * 4u) {
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
#if defined(_WIN32)
    bool comInit = false;
    const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(coHr)) {
        comInit = true;
    }
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    bool ok = false;

    HRESULT hr = ::CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory, reinterpret_cast<void**>(&factory));
    if (SUCCEEDED(hr) && factory) {
        hr = factory->CreateStream(&stream);
    }
    if (SUCCEEDED(hr) && stream) {
        hr = stream->InitializeFromFilename(path.wstring().c_str(), GENERIC_WRITE);
    }
    if (SUCCEEDED(hr) && factory) {
        hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    }
    if (SUCCEEDED(hr) && encoder && stream) {
        hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    }
    if (SUCCEEDED(hr) && encoder) {
        hr = encoder->CreateNewFrame(&frame, &props);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->Initialize(props);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->SetSize(width, height);
    }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr) && frame) {
        hr = frame->SetPixelFormat(&fmt);
    }
    if (SUCCEEDED(hr) && frame) {
        const UINT stride = width * 4u;
        const UINT bufSize = stride * height;
        // Ensure alpha = 255 for clean opaque PNG output.
        std::vector<std::uint8_t> opaque = bgra;
        for (std::size_t i = 3u; i < opaque.size(); i += 4u) {
            opaque[i] = 255u;
        }
        hr = frame->WritePixels(height, stride, bufSize, opaque.data());
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->Commit();
    }
    if (SUCCEEDED(hr) && encoder) {
        hr = encoder->Commit();
    }
    ok = SUCCEEDED(hr);

    if (props) props->Release();
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (comInit) ::CoUninitialize();

    if (ok) {
        if (actualWrittenPath) *actualWrittenPath = path;
        return true;
    }
#endif
    std::filesystem::path bmpPath = path;
    bmpPath.replace_extension(".bmp");
    if (detail::issue_rep::writeBgraBmpFallback(bmpPath, bgra, width, height)) {
        if (actualWrittenPath) *actualWrittenPath = bmpPath;
        return true;
    }
    return false;
}

// Compute the next collision-free clean screenshot path for F8:
// <home>\screenshots\primal_prey_YYYYMMDD_HHMMSS.png (or _01, _02... on rapid presses).
inline std::filesystem::path nextCleanScreenshotPath(const std::filesystem::path& homeRoot,
                                                     const std::tm* customTime = nullptr) {
    const std::tm tmVal = customTime ? *customTime : detail::issue_rep::localTimeNow();
    const std::string stamp = detail::issue_rep::formatTimestampCompact(tmVal);
    const std::filesystem::path dir = homeRoot / "screenshots";
    std::filesystem::path base = dir / ("primal_prey_" + stamp + ".png");
    std::error_code ec;
    if (!std::filesystem::exists(base, ec)) {
        return base;
    }
    for (int idx = 1; idx <= 99; ++idx) {
        char suf[8]{};
        std::snprintf(suf, sizeof(suf), "_%02d", idx);
        std::filesystem::path cand = dir / ("primal_prey_" + stamp + suf + ".png");
        if (!std::filesystem::exists(cand, ec)) {
            return cand;
        }
    }
    return base;
}

// Burn bright red freehand/circle annotations onto a BGRA8 image buffer.
inline void rasterizeIssueAnnotationsBgra(std::vector<std::uint8_t>& bgra,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          const std::vector<IssueStroke>& strokes,
                                          float strokeRadiusPx = 3.0f) noexcept {
    if (width == 0u || height == 0u ||
        bgra.size() < static_cast<std::size_t>(width) * height * 4u) {
        return;
    }
    const float rad = std::clamp(strokeRadiusPx, 1.0f, 16.0f);
    for (const IssueStroke& s : strokes) {
        if (s.points.empty()) continue;
        if (s.points.size() == 1u) {
            detail::issue_rep::drawDiscBgra(bgra, width, height,
                                            s.points[0].x, s.points[0].y, rad, 255u, 32u, 32u);
            continue;
        }
        for (std::size_t i = 1u; i < s.points.size(); ++i) {
            const IssuePoint a = s.points[i - 1u];
            const IssuePoint b = s.points[i];
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            const int steps = std::max(1, static_cast<int>(std::ceil(dist / std::max(1.0f, rad * 0.45f))));
            for (int k = 0; k <= steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                detail::issue_rep::drawDiscBgra(bgra, width, height,
                                                a.x + dx * t, a.y + dy * t, rad, 255u, 32u, 32u);
            }
        }
    }
}

inline std::vector<IssueStrokeBounds> computeIssueStrokeBounds(
    const std::vector<IssueStroke>& strokes,
    std::uint32_t width,
    std::uint32_t height) {
    std::vector<IssueStrokeBounds> out;
    const float invW = (width > 0u) ? (1.0f / static_cast<float>(width)) : 0.0f;
    const float invH = (height > 0u) ? (1.0f / static_cast<float>(height)) : 0.0f;
    for (const IssueStroke& s : strokes) {
        if (s.points.empty()) continue;
        float minX = s.points[0].x, maxX = s.points[0].x;
        float minY = s.points[0].y, maxY = s.points[0].y;
        for (const IssuePoint& p : s.points) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
        IssueStrokeBounds b{};
        b.minX = std::clamp(static_cast<int>(std::floor(minX)), 0, static_cast<int>(width));
        b.minY = std::clamp(static_cast<int>(std::floor(minY)), 0, static_cast<int>(height));
        b.maxX = std::clamp(static_cast<int>(std::ceil(maxX)), 0, static_cast<int>(width));
        b.maxY = std::clamp(static_cast<int>(std::ceil(maxY)), 0, static_cast<int>(height));
        b.normMinX = static_cast<float>(b.minX) * invW;
        b.normMinY = static_cast<float>(b.minY) * invH;
        b.normMaxX = static_cast<float>(b.maxX) * invW;
        b.normMaxY = static_cast<float>(b.maxY) * invH;
        out.push_back(b);
    }
    return out;
}

class IssueReporterState {
public:
    struct ButtonRect {
        int x = 0, y = 0, w = 0, h = 0;
        bool contains(float px, float py) const noexcept {
            return px >= static_cast<float>(x) && px <= static_cast<float>(x + w) &&
                   py >= static_cast<float>(y) && py <= static_cast<float>(y + h);
        }
    };

    bool isOpen() const noexcept { return open_; }
    std::uint32_t width() const noexcept { return width_; }
    std::uint32_t height() const noexcept { return height_; }
    const std::vector<IssueStroke>& strokes() const noexcept { return strokes_; }
    const std::string& note() const noexcept { return note_; }
    const std::string& statusBanner() const noexcept { return statusBanner_; }
    bool dirty() const noexcept { return dirty_; }
    void clearDirty() noexcept { dirty_ = false; }

    void openWithFrame(std::vector<std::uint8_t> cleanBgra,
                       std::uint32_t w,
                       std::uint32_t h,
                       IssueReportContext ctx) {
        cleanBgra_ = std::move(cleanBgra);
        width_ = w;
        height_ = h;
        context_ = std::move(ctx);
        strokes_.clear();
        note_.clear();
        statusBanner_.clear();
        drawing_ = false;
        open_ = (width_ > 0u && height_ > 0u &&
                 cleanBgra_.size() >= static_cast<std::size_t>(width_) * height_ * 4u);
        dirty_ = true;
    }

    void close() noexcept {
        open_ = false;
        drawing_ = false;
        dirty_ = false;
    }

    void beginStroke(float x, float y) {
        if (!open_) return;
        IssueStroke s;
        s.points.push_back(IssuePoint{x, y});
        strokes_.push_back(std::move(s));
        drawing_ = true;
        dirty_ = true;
    }

    void extendStroke(float x, float y) {
        if (!open_ || !drawing_ || strokes_.empty()) return;
        auto& pts = strokes_.back().points;
        if (!pts.empty()) {
            const float dx = x - pts.back().x;
            const float dy = y - pts.back().y;
            if (dx * dx + dy * dy < 4.0f) return;
        }
        pts.push_back(IssuePoint{x, y});
        dirty_ = true;
    }

    void endStroke() noexcept {
        drawing_ = false;
    }

    bool undo() {
        if (strokes_.empty()) return false;
        strokes_.pop_back();
        dirty_ = true;
        return true;
    }

    void clearStrokes() {
        strokes_.clear();
        drawing_ = false;
        dirty_ = true;
    }

    void appendChar(char ch) {
        if (!open_) return;
        if (ch >= 32 && ch <= 126 && note_.size() < 240u) {
            note_.push_back(ch);
            dirty_ = true;
        }
    }

    void backspace() {
        if (!open_ || note_.empty()) return;
        note_.pop_back();
        dirty_ = true;
    }

    void setNote(std::string text) {
        note_ = std::move(text);
        dirty_ = true;
    }

    void setStatusBanner(std::string msg) {
        statusBanner_ = std::move(msg);
        dirty_ = true;
    }

    // Button layout in capture pixel coordinates.
    ButtonRect undoButtonRect() const noexcept { return ButtonRect{16, 10, 92, 32}; }
    ButtonRect clearButtonRect() const noexcept { return ButtonRect{118, 10, 96, 32}; }
    ButtonRect saveButtonRect() const noexcept { return ButtonRect{224, 10, 152, 32}; }
    ButtonRect closeButtonRect() const noexcept { return ButtonRect{386, 10, 160, 32}; }
    int topBarHeight() const noexcept { return 52; }
    int bottomBarHeight() const noexcept { return 54; }

    // Returns: 0=stroke started, 1=undo, 2=clear, 3=save, 4=close
    int handleLeftClick(float x, float y) {
        if (!open_) return 0;
        if (undoButtonRect().contains(x, y)) { undo(); return 1; }
        if (clearButtonRect().contains(x, y)) { clearStrokes(); return 2; }
        if (saveButtonRect().contains(x, y)) { return 3; }
        if (closeButtonRect().contains(x, y)) { close(); return 4; }
        if (y > static_cast<float>(topBarHeight()) &&
            y < static_cast<float>(static_cast<int>(height_) - bottomBarHeight())) {
            beginStroke(x, y);
        }
        return 0;
    }

    IssueSaveResult saveReport(const std::filesystem::path& homeRoot,
                               const std::tm* customTime = nullptr) {
        IssueSaveResult res{};
        if (width_ == 0u || height_ == 0u ||
            cleanBgra_.size() < static_cast<std::size_t>(width_) * height_ * 4u) {
            res.error = "No captured frame";
            return res;
        }
        const std::tm tmVal = customTime ? *customTime : detail::issue_rep::localTimeNow();
        const std::string stamp = detail::issue_rep::formatTimestampCompact(tmVal);
        const std::string iso = detail::issue_rep::formatTimestampIso(tmVal);
        std::filesystem::path folder = homeRoot / "bug-reports" / ("report_" + stamp);
        std::error_code ec;
        if (std::filesystem::exists(folder, ec)) {
            for (int i = 1; i <= 99; ++i) {
                char suf[8]{};
                std::snprintf(suf, sizeof(suf), "_%02d", i);
                std::filesystem::path cand = homeRoot / "bug-reports" / ("report_" + stamp + suf);
                if (!std::filesystem::exists(cand, ec)) {
                    folder = cand;
                    break;
                }
            }
        }
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            res.error = "Failed to create report directory";
            return res;
        }
        res.folder = folder;

        // 1. Clean raw frame
        if (!saveBgraPng(folder / "clean.png", cleanBgra_, width_, height_, &res.cleanImagePath)) {
            res.error = "Failed to write clean.png";
            return res;
        }

        // 2. Annotated frame (frozen frame + bright red circles/strokes, NO toolbar)
        std::vector<std::uint8_t> annotated = cleanBgra_;
        rasterizeIssueAnnotationsBgra(annotated, width_, height_, strokes_, 3.5f);
        if (!saveBgraPng(folder / "annotated.png", annotated, width_, height_, &res.annotatedImagePath)) {
            res.error = "Failed to write annotated.png";
            return res;
        }

        const auto bounds = computeIssueStrokeBounds(strokes_, width_, height_);

        // 3. report.json
        res.jsonPath = folder / "report.json";
        {
            std::ofstream jf(res.jsonPath, std::ios::binary | std::ios::trunc);
            if (!jf) {
                res.error = "Failed to write report.json";
                return res;
            }
            jf << std::fixed << std::setprecision(4);
            jf << "{\n";
            jf << "  \"timestamp\": \"" << detail::issue_rep::escapeJson(iso) << "\",\n";
            jf << "  \"buildVersion\": \"" << detail::issue_rep::escapeJson(context_.buildVersion) << "\",\n";
            jf << "  \"note\": \"" << detail::issue_rep::escapeJson(note_) << "\",\n";
            jf << "  \"screenMode\": \"" << detail::issue_rep::escapeJson(context_.screenMode) << "\",\n";
            jf << "  \"episode\": " << context_.episode << ",\n";
            jf << "  \"missionId\": \"" << detail::issue_rep::escapeJson(context_.missionId) << "\",\n";
            jf << "  \"missionName\": \"" << detail::issue_rep::escapeJson(context_.missionName) << "\",\n";
            jf << "  \"resolution\": {\"width\": " << width_ << ", \"height\": " << height_ << "},\n";
            jf << "  \"player\": {\"x\": " << context_.playerX << ", \"y\": " << context_.playerY
               << ", \"z\": " << context_.playerZ << ", \"yawDeg\": " << context_.playerYawDeg
               << ", \"pitchDeg\": " << context_.playerPitchDeg << "},\n";
            jf << "  \"equippedWeapon\": \"" << detail::issue_rep::escapeJson(context_.equippedWeapon) << "\",\n";
            jf << "  \"fog\": {\"start\": " << context_.fogStart << ", \"end\": " << context_.fogEnd << "},\n";
            jf << "  \"nearbyDinos\": [";
            for (std::size_t i = 0u; i < context_.nearbyDinos.size(); ++i) {
                const auto& d = context_.nearbyDinos[i];
                if (i > 0u) jf << ",";
                jf << "\n    {\"species\": \"" << detail::issue_rep::escapeJson(d.species)
                   << "\", \"state\": \"" << detail::issue_rep::escapeJson(d.state)
                   << "\", \"distanceMeters\": " << d.distanceMeters << "}";
            }
            jf << (context_.nearbyDinos.empty() ? "],\n" : "\n  ],\n");
            jf << "  \"annotations\": [";
            for (std::size_t i = 0u; i < bounds.size(); ++i) {
                const auto& b = bounds[i];
                if (i > 0u) jf << ",";
                jf << "\n    {\"px\": {\"minX\": " << b.minX << ", \"minY\": " << b.minY
                   << ", \"maxX\": " << b.maxX << ", \"maxY\": " << b.maxY << "},"
                   << " \"norm\": {\"minX\": " << b.normMinX << ", \"minY\": " << b.normMinY
                   << ", \"maxX\": " << b.normMaxX << ", \"maxY\": " << b.normMaxY << "}}";
            }
            jf << (bounds.empty() ? "]\n}\n" : "\n  ]\n}\n");
        }

        // 4. report.txt
        res.txtPath = folder / "report.txt";
        {
            std::ofstream tf(res.txtPath, std::ios::binary | std::ios::trunc);
            if (tf) {
                tf << "Primal Prey Recomp Issue Report (" << context_.buildVersion << ")\n";
                tf << "Timestamp: " << iso << "\n";
                tf << "Note: " << (note_.empty() ? "(none)" : note_) << "\n";
                tf << "Screen: " << context_.screenMode << " | Episode " << context_.episode
                   << " | Mission: " << context_.missionName << " (" << context_.missionId << ")\n";
                tf << "Player: (" << context_.playerX << ", " << context_.playerY << ", " << context_.playerZ
                   << ") yaw=" << context_.playerYawDeg << " pitch=" << context_.playerPitchDeg << "\n";
                tf << "Weapon: " << context_.equippedWeapon
                   << " | Fog: " << context_.fogStart << ".." << context_.fogEnd << "\n";
                tf << "Annotations: " << bounds.size() << "\n";
                for (std::size_t i = 0u; i < bounds.size(); ++i) {
                    const auto& b = bounds[i];
                    tf << "  [" << i << "] px=(" << b.minX << "," << b.minY << ")-("
                       << b.maxX << "," << b.maxY << ")\n";
                }
            }
        }

        statusBanner_ = "SAVED TO bug-reports/" + folder.filename().string();
        dirty_ = true;
        res.ok = true;
        return res;
    }

    // Build live preview BGRA buffer (frozen frame + red strokes + high-contrast top/bottom UI bars).
    void composeOverlayBgra(std::vector<std::uint8_t>& outBgra) const {
        outBgra = cleanBgra_;
        if (width_ == 0u || height_ == 0u) return;
        rasterizeIssueAnnotationsBgra(outBgra, width_, height_, strokes_, 3.5f);

        // Top toolbar
        const int tbH = topBarHeight();
        detail::issue_rep::fillRectBgra(outBgra, width_, height_, 0, 0, static_cast<int>(width_), tbH, 16u, 20u, 26u, 225u);
        detail::issue_rep::fillRectBgra(outBgra, width_, height_, 0, tbH - 2, static_cast<int>(width_), 2, 220u, 48u, 48u, 255u);

        auto drawBtn = [&](const ButtonRect& r, std::string_view label,
                           std::uint8_t br, std::uint8_t bg, std::uint8_t bb) {
            detail::issue_rep::fillRectBgra(outBgra, width_, height_, r.x, r.y, r.w, r.h, br, bg, bb, 240u);
            detail::issue_rep::strokeRectBorderBgra(outBgra, width_, height_, r.x, r.y, r.w, r.h, 235u, 240u, 245u, 255u);
            detail::issue_rep::drawTextBgra(outBgra, width_, height_, r.x + 10, r.y + 9, label, 2, 255u, 255u, 255u);
        };
        drawBtn(undoButtonRect(), "UNDO", 60u, 66u, 76u);
        drawBtn(clearButtonRect(), "CLEAR", 86u, 52u, 52u);
        drawBtn(saveButtonRect(), "SAVE REPORT", 36u, 128u, 64u);
        drawBtn(closeButtonRect(), "CLOSE F7/ESC", 70u, 70u, 78u);

        detail::issue_rep::drawTextBgra(outBgra, width_, height_, 564, 18,
                                        "DRAG TO CIRCLE ISSUE | CTRL+S SAVE", 2, 230u, 235u, 240u);

        // Bottom note bar
        const int bbH = bottomBarHeight();
        const int bbY = std::max(tbH, static_cast<int>(height_) - bbH);
        detail::issue_rep::fillRectBgra(outBgra, width_, height_, 0, bbY, static_cast<int>(width_), bbH, 16u, 20u, 26u, 230u);
        detail::issue_rep::fillRectBgra(outBgra, width_, height_, 0, bbY, static_cast<int>(width_), 2, 180u, 190u, 200u, 255u);
        detail::issue_rep::drawTextBgra(outBgra, width_, height_, 16, bbY + 18, "NOTE:", 2, 255u, 220u, 110u);
        const int boxX = 92;
        const int boxW = std::max(200, static_cast<int>(width_) - boxX - 20);
        detail::issue_rep::fillRectBgra(outBgra, width_, height_, boxX, bbY + 10, boxW, 34, 8u, 10u, 14u, 245u);
        detail::issue_rep::strokeRectBorderBgra(outBgra, width_, height_, boxX, bbY + 10, boxW, 34, 210u, 220u, 230u, 255u);
        const std::string displayNote = note_.empty() ? "TYPE ISSUE DESCRIPTION..." : (note_ + "_");
        const std::uint8_t nr = note_.empty() ? 140u : 255u;
        const std::uint8_t ng = note_.empty() ? 145u : 255u;
        const std::uint8_t nb = note_.empty() ? 155u : 255u;
        detail::issue_rep::drawTextBgra(outBgra, width_, height_, boxX + 10, bbY + 20, displayNote, 2, nr, ng, nb);

        if (!statusBanner_.empty()) {
            const int banW = std::min(static_cast<int>(width_) - 32,
                                      static_cast<int>(statusBanner_.size()) * 12 + 32);
            const int banX = (static_cast<int>(width_) - banW) / 2;
            const int banY = tbH + 14;
            detail::issue_rep::fillRectBgra(outBgra, width_, height_, banX, banY, banW, 36, 22u, 120u, 52u, 240u);
            detail::issue_rep::strokeRectBorderBgra(outBgra, width_, height_, banX, banY, banW, 36, 180u, 255u, 190u, 255u);
            detail::issue_rep::drawTextBgra(outBgra, width_, height_, banX + 14, banY + 11, statusBanner_, 2, 255u, 255u, 255u);
        }
    }

private:
    bool open_ = false;
    bool drawing_ = false;
    bool dirty_ = false;
    std::uint32_t width_ = 0u;
    std::uint32_t height_ = 0u;
    std::vector<std::uint8_t> cleanBgra_;
    IssueReportContext context_{};
    std::vector<IssueStroke> strokes_;
    std::string note_;
    std::string statusBanner_;
};

#if defined(_WIN32)
// Self-contained D3D11 fullscreen-quad blitter for F7 Issue Reporter & F8 Screenshot toast.
class IssueReporterD3D11Blitter {
public:
    ~IssueReporterD3D11Blitter() { shutdown(); }

    void shutdown() noexcept {
        if (srv_) { srv_->Release(); srv_ = nullptr; }
        if (tex_) { tex_->Release(); tex_ = nullptr; }
        if (sampler_) { sampler_->Release(); sampler_ = nullptr; }
        if (blend_) { blend_->Release(); blend_ = nullptr; }
        if (ps_) { ps_->Release(); ps_ = nullptr; }
        if (vs_) { vs_->Release(); vs_ = nullptr; }
        texW_ = 0u;
        texH_ = 0u;
        initialized_ = false;
    }

    bool ensureInitialized(ID3D11Device* device) noexcept {
        if (initialized_) return true;
        if (!device) return false;
        static constexpr const char* kVsSrc = R"(
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut main(uint id : SV_VertexID) {
    VSOut o;
    float2 p = float2((id == 1) ? 3.0 : -1.0, (id == 2) ? -3.0 : 1.0);
    o.pos = float4(p, 0.0, 1.0);
    o.uv = float2((p.x + 1.0) * 0.5, (1.0 - p.y) * 0.5);
    return o;
})";
        static constexpr const char* kPsSrc = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    return tex0.Sample(samp0, uv);
})";
        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        if (FAILED(D3DCompile(kVsSrc, std::strlen(kVsSrc), "IssueVS", nullptr, nullptr, "main", "vs_4_0", 0, 0, &vsBlob, nullptr))) {
            return false;
        }
        if (FAILED(D3DCompile(kPsSrc, std::strlen(kPsSrc), "IssuePS", nullptr, nullptr, "main", "ps_4_0", 0, 0, &psBlob, nullptr))) {
            vsBlob->Release();
            return false;
        }
        HRESULT hr = device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_);
        if (SUCCEEDED(hr)) {
            hr = device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_);
        }
        vsBlob->Release();
        psBlob->Release();
        if (FAILED(hr)) { shutdown(); return false; }

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(device->CreateSamplerState(&sd, &sampler_))) { shutdown(); return false; }

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&bd, &blend_))) { shutdown(); return false; }

        initialized_ = true;
        return true;
    }

    bool uploadBgra(ID3D11Device* device,
                    ID3D11DeviceContext* context,
                    const std::vector<std::uint8_t>& bgra,
                    std::uint32_t w,
                    std::uint32_t h) noexcept {
        if (!ensureInitialized(device) || !context || w == 0u || h == 0u ||
            bgra.size() < static_cast<std::size_t>(w) * h * 4u) {
            return false;
        }
        if (!tex_ || texW_ != w || texH_ != h) {
            if (srv_) { srv_->Release(); srv_ = nullptr; }
            if (tex_) { tex_->Release(); tex_ = nullptr; }
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1u;
            td.ArraySize = 1u;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1u;
            td.Usage = D3D11_USAGE_DYNAMIC;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (FAILED(device->CreateTexture2D(&td, nullptr, &tex_))) return false;
            if (FAILED(device->CreateShaderResourceView(tex_, nullptr, &srv_))) {
                tex_->Release(); tex_ = nullptr;
                return false;
            }
            texW_ = w;
            texH_ = h;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(tex_, 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)) || !mapped.pData) {
            return false;
        }
        for (std::uint32_t y = 0u; y < h; ++y) {
            std::memcpy(static_cast<std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
                        bgra.data() + static_cast<std::size_t>(y) * w * 4u,
                        static_cast<std::size_t>(w) * 4u);
        }
        context->Unmap(tex_, 0u);
        return true;
    }

    void drawToTarget(ID3D11DeviceContext* context,
                      ID3D11RenderTargetView* rtv,
                      std::uint32_t vpW,
                      std::uint32_t vpH) noexcept {
        if (!initialized_ || !srv_ || !context || !rtv || vpW == 0u || vpH == 0u) return;
        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(vpW);
        vp.Height = static_cast<float>(vpH);
        vp.MaxDepth = 1.0f;
        const float bf[4] = {0.f, 0.f, 0.f, 0.f};
        context->OMSetRenderTargets(1u, &rtv, nullptr);
        context->RSSetViewports(1u, &vp);
        context->RSSetScissorRects(0u, nullptr);
        context->RSSetState(nullptr);
        context->OMSetDepthStencilState(nullptr, 0u);
        context->OMSetBlendState(blend_, bf, 0xFFFFFFFFu);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs_, nullptr, 0u);
        context->GSSetShader(nullptr, nullptr, 0u);
        context->HSSetShader(nullptr, nullptr, 0u);
        context->DSSetShader(nullptr, nullptr, 0u);
        context->PSSetShader(ps_, nullptr, 0u);
        context->PSSetShaderResources(0u, 1u, &srv_);
        context->PSSetSamplers(0u, 1u, &sampler_);
        context->Draw(3u, 0u);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        context->PSSetShaderResources(0u, 1u, &nullSrv);
    }

private:
    bool initialized_ = false;
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11BlendState* blend_ = nullptr;
    ID3D11Texture2D* tex_ = nullptr;
    ID3D11ShaderResourceView* srv_ = nullptr;
    std::uint32_t texW_ = 0u;
    std::uint32_t texH_ = 0u;
};
#endif

} // namespace pp
