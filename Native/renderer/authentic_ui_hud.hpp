#pragma once

// Authentic original Primal Prey 2D UI, bitmap font, HUD sprite loader, and
// full-resolution embedded-STX uprez PNG resolver.
//
// Strictly follows the original layout script screens.scr (640x480 centered
// group, uniform scale with pillarbox/letterbox, never stretched) and renders
// original art from <Home>\2d art\Interface\, <Home>\models\weapons\crosshair\,
// <Home>\models\equipment\, and Clint's Topaz embedded uprez PNGs.
//
// Safe to include in headless/Win32 builds (D3D11/WIC paths guarded by
// defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)).

#include "core/field_session.hpp"
#include "core/stex.hpp"
#include "core/texture_upload.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "hud/hud_layout.hpp"
#include "ui/live_menu_integration.hpp"
#include "app/authentic_ui_layout.hpp"
#include "input/key_bindings.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "renderer/d3d11.hpp"
#include "renderer/external_images.hpp"
#include "renderer/texture_upload.hpp"
#endif

namespace pp::authentic {

namespace detail {

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
    }
    return out;
}

inline std::string normalizeRelStem(std::string_view raw) {
    std::string s = toLowerAscii(raw);
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    while (!s.empty() && (s.front() == '/' || s.front() == ' ')) {
        s.erase(s.begin());
    }
    while (!s.empty() && s.back() == ' ') {
        s.pop_back();
    }
    static constexpr std::array<std::string_view, 7> kExts = {
        ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".stx", ".dds",
    };
    for (std::string_view ext : kExts) {
        if (s.size() > ext.size() && s.compare(s.size() - ext.size(), ext.size(), ext) == 0) {
            s.resize(s.size() - ext.size());
            break;
        }
    }
    return s;
}

inline std::string leafStem(std::string_view raw) {
    const std::string norm = normalizeRelStem(raw);
    const std::size_t slash = norm.find_last_of('/');
    std::string leaf = (slash == std::string::npos) ? norm : norm.substr(slash + 1u);
    if (leaf.size() > 5u && leaf[4] == '-' &&
        std::isdigit(static_cast<unsigned char>(leaf[0])) &&
        std::isdigit(static_cast<unsigned char>(leaf[1])) &&
        std::isdigit(static_cast<unsigned char>(leaf[2])) &&
        std::isdigit(static_cast<unsigned char>(leaf[3]))) {
        leaf.erase(0u, 5u);
    }
    return leaf;
}

// Compute uniform-scale 640x480 screen rectangle (centered, pillarbox/letterbox).
struct VirtualScreenTransform {
    float viewportW = 1280.0f;
    float viewportH = 720.0f;
    float scale = 1.5f;
    float offsetX = 160.0f;
    float offsetY = 0.0f;

    static VirtualScreenTransform compute(float vw, float vh) noexcept {
        VirtualScreenTransform t{};
        t.viewportW = (std::isfinite(vw) && vw > 0.0f) ? vw : 640.0f;
        t.viewportH = (std::isfinite(vh) && vh > 0.0f) ? vh : 480.0f;
        t.scale = std::min(t.viewportW / 640.0f, t.viewportH / 480.0f);
        if (!(t.scale > 0.0f) || !std::isfinite(t.scale)) {
            t.scale = 1.0f;
        }
        t.offsetX = (t.viewportW - 640.0f * t.scale) * 0.5f;
        t.offsetY = (t.viewportH - 480.0f * t.scale) * 0.5f;
        return t;
    }

    float toPxX(float vx) const noexcept { return offsetX + vx * scale; }
    float toPxY(float vy) const noexcept { return offsetY + vy * scale; }
    float toPxW(float vw) const noexcept { return vw * scale; }
    float toPxH(float vh) const noexcept { return vh * scale; }

    float toVirtualX(float px) const noexcept { return (px - offsetX) / scale; }
    float toVirtualY(float py) const noexcept { return (py - offsetY) / scale; }
};

struct MenuMouseMapping {
    float viewportX = 0.0f;
    float viewportY = 0.0f;
    float virtualX = 0.0f;
    float virtualY = 0.0f;
};

inline MenuMouseMapping mapClientToVirtualMenu(float clientX,
                                               float clientY,
                                               float clientW,
                                               float clientH,
                                               float viewportW,
                                               float viewportH) noexcept {
    MenuMouseMapping out{};
    const float vw = (std::isfinite(viewportW) && viewportW > 0.0f) ? viewportW : 640.0f;
    const float vh = (std::isfinite(viewportH) && viewportH > 0.0f) ? viewportH : 480.0f;
    if (std::isfinite(clientW) && clientW > 0.0f &&
        std::isfinite(clientH) && clientH > 0.0f) {
        out.viewportX = clientX * (vw / clientW);
        out.viewportY = clientY * (vh / clientH);
    } else {
        out.viewportX = clientX;
        out.viewportY = clientY;
    }
    const VirtualScreenTransform vt = VirtualScreenTransform::compute(vw, vh);
    out.virtualX = vt.toVirtualX(out.viewportX);
    out.virtualY = vt.toVirtualY(out.viewportY);
    return out;
}

// Minimal clean 8/24/32bpp uncompressed & RLE TGA decoder returning top-down RGBA8.
inline bool decodeTgaFile(const std::filesystem::path& path,
                          std::uint32_t& outW,
                          std::uint32_t& outH,
                          std::vector<std::uint8_t>& outRgba) {
    outW = 0u;
    outH = 0u;
    outRgba.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 18u) return false;

    const std::uint8_t idLen = bytes[0];
    const std::uint8_t colorMapType = bytes[1];
    const std::uint8_t imageType = bytes[2];
    const std::uint16_t cmLen = static_cast<std::uint16_t>(bytes[5] | (bytes[6] << 8));
    const std::uint8_t cmDepth = bytes[7];
    const std::uint16_t w = static_cast<std::uint16_t>(bytes[12] | (bytes[13] << 8));
    const std::uint16_t h = static_cast<std::uint16_t>(bytes[14] | (bytes[15] << 8));
    const std::uint8_t bpp = bytes[16];
    const std::uint8_t desc = bytes[17];

    if (w == 0u || h == 0u || w > 4096u || h > 4096u) return false;
    if (bpp != 24u && bpp != 32u && bpp != 8u) return false;
    const bool isUncompressed = (imageType == 2u || imageType == 3u);
    const bool isRle = (imageType == 10u || imageType == 11u);
    if (!isUncompressed && !isRle) return false;

    std::size_t pos = 18u + idLen;
    if (colorMapType == 1u) {
        pos += static_cast<std::size_t>(cmLen) * ((cmDepth + 7u) / 8u);
    }
    if (pos >= bytes.size()) return false;

    const std::size_t pxCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    const std::size_t srcBpp = bpp / 8u;
    std::vector<std::uint8_t> raw(pxCount * srcBpp, 0u);

    if (isUncompressed) {
        if (pos + raw.size() > bytes.size()) return false;
        std::memcpy(raw.data(), bytes.data() + pos, raw.size());
    } else {
        std::size_t dstPx = 0u;
        while (dstPx < pxCount && pos < bytes.size()) {
            const std::uint8_t hdr = bytes[pos++];
            const std::size_t run = static_cast<std::size_t>(hdr & 0x7Fu) + 1u;
            if (dstPx + run > pxCount) return false;
            if (hdr & 0x80u) {
                if (pos + srcBpp > bytes.size()) return false;
                for (std::size_t i = 0u; i < run; ++i) {
                    std::memcpy(raw.data() + (dstPx + i) * srcBpp, bytes.data() + pos, srcBpp);
                }
                pos += srcBpp;
            } else {
                const std::size_t nBytes = run * srcBpp;
                if (pos + nBytes > bytes.size()) return false;
                std::memcpy(raw.data() + dstPx * srcBpp, bytes.data() + pos, nBytes);
                pos += nBytes;
            }
            dstPx += run;
        }
        if (dstPx != pxCount) return false;
    }

    const bool topOrigin = (desc & 0x20u) != 0u;
    outW = w;
    outH = h;
    outRgba.resize(pxCount * 4u);
    for (std::uint32_t y = 0u; y < h; ++y) {
        const std::uint32_t srcY = topOrigin ? y : (h - 1u - y);
        for (std::uint32_t x = 0u; x < w; ++x) {
            const std::size_t srcIdx = (static_cast<std::size_t>(srcY) * w + x) * srcBpp;
            const std::size_t dstIdx = (static_cast<std::size_t>(y) * w + x) * 4u;
            if (bpp == 32u) {
                outRgba[dstIdx + 0u] = raw[srcIdx + 2u];
                outRgba[dstIdx + 1u] = raw[srcIdx + 1u];
                outRgba[dstIdx + 2u] = raw[srcIdx + 0u];
                outRgba[dstIdx + 3u] = raw[srcIdx + 3u];
            } else if (bpp == 24u) {
                outRgba[dstIdx + 0u] = raw[srcIdx + 2u];
                outRgba[dstIdx + 1u] = raw[srcIdx + 1u];
                outRgba[dstIdx + 2u] = raw[srcIdx + 0u];
                outRgba[dstIdx + 3u] = 255u;
            } else {
                const std::uint8_t v = raw[srcIdx];
                outRgba[dstIdx + 0u] = v;
                outRgba[dstIdx + 1u] = v;
                outRgba[dstIdx + 2u] = v;
                outRgba[dstIdx + 3u] = v;
            }
        }
    }
    return true;
}

// Color-key pure magenta (255,0,255) or near-magenta commonly used in legacy BMP UI art.
inline void applyMagentaColorKey(std::vector<std::uint8_t>& rgba) noexcept {
    const std::size_t n = rgba.size() / 4u;
    for (std::size_t i = 0u; i < n; ++i) {
        const std::uint8_t r = rgba[i * 4u + 0u];
        const std::uint8_t g = rgba[i * 4u + 1u];
        const std::uint8_t b = rgba[i * 4u + 2u];
        if (r >= 245u && g <= 16u && b >= 245u) {
            rgba[i * 4u + 3u] = 0u;
        }
    }
}

// Color-key pure black (0,0,0) and magenta (255,0,255) for legacy cursor BMPs (e.g. c_menu.bmp).
inline void applyCursorColorKey(std::vector<std::uint8_t>& rgba) noexcept {
    const std::size_t n = rgba.size() / 4u;
    for (std::size_t i = 0u; i < n; ++i) {
        const std::uint8_t r = rgba[i * 4u + 0u];
        const std::uint8_t g = rgba[i * 4u + 1u];
        const std::uint8_t b = rgba[i * 4u + 2u];
        if ((r <= 8u && g <= 8u && b <= 8u) || (r >= 245u && g <= 16u && b >= 245u)) {
            rgba[i * 4u + 3u] = 0u;
        }
    }
}

// Convert black-backed radial HUD overlay art (e.g. tsu_compass.jpg) to transparent alpha.
// Near-black pixels (including minor JPEG ringing) become fully transparent; lit ticks and
// letters smoothly ramp to opaque so rotating the compass never shows a black square.
inline void applyBlackLuminanceAlpha(std::vector<std::uint8_t>& rgba) noexcept {
    const std::size_t n = rgba.size() / 4u;
    for (std::size_t i = 0u; i < n; ++i) {
        const std::uint8_t r = rgba[i * 4u + 0u];
        const std::uint8_t g = rgba[i * 4u + 1u];
        const std::uint8_t b = rgba[i * 4u + 2u];
        const std::uint8_t maxC = std::max(r, std::max(g, b));
        if (maxC <= 12u) {
            rgba[i * 4u + 3u] = 0u;
        } else if (maxC < 48u) {
            rgba[i * 4u + 3u] = static_cast<std::uint8_t>((static_cast<unsigned>(maxC - 12u) * 255u) / 36u);
        } else {
            rgba[i * 4u + 3u] = 255u;
        }
    }
}

// Combine an RGB image with a grayscale/RGB alpha-mask image (e.g. compass.jpg + compass_a.jpg).
inline void applyAlphaMask(std::vector<std::uint8_t>& rgbRgba,
                           std::uint32_t w,
                           std::uint32_t h,
                           const std::vector<std::uint8_t>& maskRgba,
                           std::uint32_t mw,
                           std::uint32_t mh) noexcept {
    if (w == 0u || h == 0u || mw == 0u || mh == 0u ||
        rgbRgba.size() < static_cast<std::size_t>(w) * h * 4u ||
        maskRgba.size() < static_cast<std::size_t>(mw) * mh * 4u) {
        return;
    }
    if (mw == w && mh == h) {
        for (std::uint32_t y = 0u; y < h; ++y) {
            for (std::uint32_t x = 0u; x < w; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 4u;
                rgbRgba[idx + 3u] = maskRgba[idx]; // R channel of grayscale mask
            }
        }
        return;
    }
    // Bilinearly resample mismatched-resolution alpha masks (e.g. 256x256 *_a.jpg
    // onto 1024x1024 uprez PNGs) to avoid blocky stairstepped alpha edges.
    for (std::uint32_t y = 0u; y < h; ++y) {
        const float fy = ((static_cast<float>(y) + 0.5f) * static_cast<float>(mh) /
                          static_cast<float>(h)) -
                         0.5f;
        const float cy = std::clamp(fy, 0.0f, static_cast<float>(mh - 1u));
        const std::uint32_t y0 = static_cast<std::uint32_t>(cy);
        const std::uint32_t y1 = std::min(mh - 1u, y0 + 1u);
        const float wy = cy - static_cast<float>(y0);
        for (std::uint32_t x = 0u; x < w; ++x) {
            const float fx = ((static_cast<float>(x) + 0.5f) * static_cast<float>(mw) /
                              static_cast<float>(w)) -
                             0.5f;
            const float cx = std::clamp(fx, 0.0f, static_cast<float>(mw - 1u));
            const std::uint32_t x0 = static_cast<std::uint32_t>(cx);
            const std::uint32_t x1 = std::min(mw - 1u, x0 + 1u);
            const float wx = cx - static_cast<float>(x0);
            const float a00 = static_cast<float>(
                maskRgba[(static_cast<std::size_t>(y0) * mw + x0) * 4u]);
            const float a10 = static_cast<float>(
                maskRgba[(static_cast<std::size_t>(y0) * mw + x1) * 4u]);
            const float a01 = static_cast<float>(
                maskRgba[(static_cast<std::size_t>(y1) * mw + x0) * 4u]);
            const float a11 = static_cast<float>(
                maskRgba[(static_cast<std::size_t>(y1) * mw + x1) * 4u]);
            const float top = a00 + (a10 - a00) * wx;
            const float bot = a01 + (a11 - a01) * wx;
            const float a = std::clamp(top + (bot - top) * wy, 0.0f, 255.0f);
            const std::size_t rIdx = (static_cast<std::size_t>(y) * w + x) * 4u;
            rgbRgba[rIdx + 3u] = static_cast<std::uint8_t>(a + 0.5f);
        }
    }
}

// Build a full box-filtered RGBA8 mipmap chain (for crisp full-res 3D uprez textures).
inline pp::TextureUploadPlan buildFullMipPlanFromRgba(std::uint32_t w,
                                                      std::uint32_t h,
                                                      std::vector<std::uint8_t> baseRgba,
                                                      bool hasAlpha,
                                                      bool generateMips) {
    pp::TextureUploadPlan plan{};
    plan.width = w;
    plan.height = h;
    plan.sourceFormat = hasAlpha ? pp::StexFormat::Rgba8888 : pp::StexFormat::Rgb888;
    plan.alphaSemantics = hasAlpha ? pp::StexAlphaSemantics::MaskByte8888
                                   : pp::StexAlphaSemantics::Opaque;
    plan.mipPolicy = generateMips ? pp::TextureMipPolicy::DeclaredLevels
                                  : pp::TextureMipPolicy::BaseOnly;

    pp::TextureUploadLevel lvl0{};
    lvl0.level = 0u;
    lvl0.width = w;
    lvl0.height = h;
    lvl0.rowPitch = w * 4u;
    lvl0.slicePitch = lvl0.rowPitch * h;
    lvl0.rgba = std::move(baseRgba);
    plan.levels.push_back(std::move(lvl0));

    if (!generateMips) {
        return plan;
    }

    std::uint32_t cw = w;
    std::uint32_t ch = h;
    std::uint32_t level = 1u;
    while ((cw > 1u || ch > 1u) && level < pp::kMaxTextureUploadLevels) {
        const auto& prev = plan.levels.back();
        const std::uint32_t nw = std::max(1u, cw >> 1u);
        const std::uint32_t nh = std::max(1u, ch >> 1u);
        pp::TextureUploadLevel next{};
        next.level = level;
        next.width = nw;
        next.height = nh;
        next.rowPitch = nw * 4u;
        next.slicePitch = next.rowPitch * nh;
        next.rgba.resize(next.slicePitch);
        for (std::uint32_t y = 0u; y < nh; ++y) {
            const std::uint32_t y0 = std::min(ch - 1u, y * 2u);
            const std::uint32_t y1 = std::min(ch - 1u, y0 + 1u);
            for (std::uint32_t x = 0u; x < nw; ++x) {
                const std::uint32_t x0 = std::min(cw - 1u, x * 2u);
                const std::uint32_t x1 = std::min(cw - 1u, x0 + 1u);
                const std::size_t p00 = (static_cast<std::size_t>(y0) * cw + x0) * 4u;
                const std::size_t p10 = (static_cast<std::size_t>(y0) * cw + x1) * 4u;
                const std::size_t p01 = (static_cast<std::size_t>(y1) * cw + x0) * 4u;
                const std::size_t p11 = (static_cast<std::size_t>(y1) * cw + x1) * 4u;
                const std::size_t dst = (static_cast<std::size_t>(y) * nw + x) * 4u;
                for (std::size_t c = 0u; c < 4u; ++c) {
                    const std::uint32_t sum =
                        static_cast<std::uint32_t>(prev.rgba[p00 + c]) +
                        static_cast<std::uint32_t>(prev.rgba[p10 + c]) +
                        static_cast<std::uint32_t>(prev.rgba[p01 + c]) +
                        static_cast<std::uint32_t>(prev.rgba[p11 + c]);
                    next.rgba[dst + c] = static_cast<std::uint8_t>((sum + 2u) >> 2u);
                }
            }
        }
        plan.levels.push_back(std::move(next));
        cw = nw;
        ch = nh;
        ++level;
    }
    return plan;
}

} // namespace detail

// ============================================================================
// Index of Clint's full-resolution embedded-STX Topaz uprez PNGs
// (e.g. H:\PP-lanes\textures\topaz-out-clint\embedded)
// ============================================================================
struct UprezEmbeddedIndex {
    std::filesystem::path rootDir;
    std::unordered_map<std::string, std::filesystem::path> byRelStem;
    std::unordered_map<std::string, std::vector<std::filesystem::path>> byLeafStem;

    static std::filesystem::path autoDiscover(const std::filesystem::path& homePath,
                                              const std::filesystem::path& explicitDir = {}) {
        auto isGood = [](const std::filesystem::path& p) {
            std::error_code ec;
            return !p.empty() && std::filesystem::is_directory(p, ec) && !ec;
        };
        if (isGood(explicitDir)) return explicitDir;
        if (!homePath.empty()) {
            const std::filesystem::path parent1 = homePath.parent_path();
            const std::filesystem::path parent2 = parent1.parent_path();
            for (const std::filesystem::path& cand : {
                     parent1 / "topaz-out-clint" / "embedded",
                     parent2 / "PP-lanes" / "textures" / "topaz-out-clint" / "embedded",
                 }) {
                if (isGood(cand)) return cand;
            }
        }
        const std::filesystem::path defaultDir(R"(H:\PP-lanes\textures\topaz-out-clint\embedded)");
        if (isGood(defaultDir)) return defaultDir;
        return {};
    }

    std::size_t scan(const std::filesystem::path& dir) {
        rootDir.clear();
        byRelStem.clear();
        byLeafStem.clear();
        std::error_code ec;
        if (dir.empty() || !std::filesystem::is_directory(dir, ec) || ec) {
            return 0u;
        }
        rootDir = dir;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            std::error_code stEc;
            if (!entry.is_regular_file(stEc) || stEc) continue;
            if (entry.is_symlink(stEc) || stEc) continue;
            const std::filesystem::path& p = entry.path();
            const std::string ext = detail::toLowerAscii(p.extension().string());
            if (ext != ".png") continue;
            std::error_code relEc;
            const std::filesystem::path rel = std::filesystem::relative(p, dir, relEc);
            if (relEc) continue;
            const std::string relStem = detail::normalizeRelStem(rel.generic_string());
            const std::string leaf = detail::leafStem(relStem);
            if (!relStem.empty()) {
                byRelStem[relStem] = p;
            }
            if (!leaf.empty()) {
                byLeafStem[leaf].push_back(p);
            }
        }
        return byRelStem.size();
    }

    std::filesystem::path findByRelStem(std::string_view relPath) const {
        if (byRelStem.empty()) return {};
        const std::string norm = detail::normalizeRelStem(relPath);
        const auto it = byRelStem.find(norm);
        if (it != byRelStem.end()) return it->second;
        return {};
    }

    std::filesystem::path findByLeafOrRel(std::string_view key,
                                          std::string_view preferredSubdir = {}) const {
        if (byRelStem.empty()) return {};
        if (!preferredSubdir.empty()) {
            const std::string full = std::string(preferredSubdir) + "/" + detail::leafStem(key);
            if (auto hit = findByRelStem(full); !hit.empty()) return hit;
        }
        if (auto hit = findByRelStem(key); !hit.empty()) return hit;
        const std::string leaf = detail::leafStem(key);
        if (leaf.empty()) return {};
        const auto it = byLeafStem.find(leaf);
        if (it != byLeafStem.end() && it->second.size() == 1u) {
            return it->second.front();
        }
        return {};
    }

    bool empty() const noexcept { return byRelStem.empty(); }
};

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)

// Decode any WIC-supported image (PNG, JPG, BMP) into top-down RGBA8.
inline bool decodeImageAnyWic(const std::filesystem::path& path,
                              std::uint32_t& outW,
                              std::uint32_t& outH,
                              std::vector<std::uint8_t>& outRgba,
                              bool& outHasAlpha,
                              IWICImagingFactory* sharedFactory = nullptr) {
    outW = 0u;
    outH = 0u;
    outRgba.clear();
    outHasAlpha = false;
    if (path.empty()) return false;

    const std::string ext = detail::toLowerAscii(path.extension().string());
    if (ext == ".tga") {
        if (!detail::decodeTgaFile(path, outW, outH, outRgba)) return false;
        outHasAlpha = true;
        return true;
    }

    std::optional<pp::WicImageDecoderSession> localSession;
    IWICImagingFactory* factory = sharedFactory;
    if (!factory) {
        localSession.emplace();
        if (!localSession->ok()) return false;
        factory = localSession->factory();
    }

    pp::detail::external_images::ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromFilename(
        path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put());
    if (FAILED(hr) || !decoder) return false;

    pp::detail::external_images::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0u, frame.put());
    if (FAILED(hr) || !frame) return false;

    UINT w = 0u;
    UINT h = 0u;
    hr = frame->GetSize(&w, &h);
    if (FAILED(hr) || w == 0u || h == 0u || w > 4096u || h > 4096u) return false;

    WICPixelFormatGUID srcFmt{};
    if (SUCCEEDED(frame->GetPixelFormat(&srcFmt))) {
        outHasAlpha =
            IsEqualGUID(srcFmt, GUID_WICPixelFormat32bppBGRA) ||
            IsEqualGUID(srcFmt, GUID_WICPixelFormat32bppRGBA) ||
            IsEqualGUID(srcFmt, GUID_WICPixelFormat32bppPBGRA) ||
            IsEqualGUID(srcFmt, GUID_WICPixelFormat32bppPRGBA);
    }

    pp::detail::external_images::ComPtr<IWICFormatConverter> conv;
    hr = factory->CreateFormatConverter(conv.put());
    if (FAILED(hr) || !conv) return false;

    hr = conv->Initialize(frame.get(), GUID_WICPixelFormat32bppRGBA,
                          WICBitmapDitherTypeNone, nullptr, 0.0,
                          WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return false;

    const std::size_t stride = static_cast<std::size_t>(w) * 4u;
    const std::size_t total = stride * static_cast<std::size_t>(h);
    outRgba.resize(total);
    hr = conv->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(total),
                          outRgba.data());
    if (FAILED(hr)) {
        outRgba.clear();
        return false;
    }
    outW = static_cast<std::uint32_t>(w);
    outH = static_cast<std::uint32_t>(h);
    return true;
}

inline bool loadFullResImageSrv(ID3D11Device* device,
                                const std::filesystem::path& path,
                                pp::d3d11::ComRef<ID3D11ShaderResourceView>& outSrv,
                                bool generateMips = false,
                                bool magentaKey = false,
                                const std::filesystem::path* alphaMaskPath = nullptr,
                                IWICImagingFactory* sharedFactory = nullptr,
                                std::uint32_t* outW = nullptr,
                                std::uint32_t* outH = nullptr) {
    if (!device || path.empty()) return false;
    std::uint32_t w = 0u, h = 0u;
    std::vector<std::uint8_t> rgba;
    bool hasAlpha = false;
    if (!decodeImageAnyWic(path, w, h, rgba, hasAlpha, sharedFactory)) return false;

    if (alphaMaskPath && !alphaMaskPath->empty()) {
        std::uint32_t mw = 0u, mh = 0u;
        std::vector<std::uint8_t> mRgba;
        bool mAlpha = false;
        if (decodeImageAnyWic(*alphaMaskPath, mw, mh, mRgba, mAlpha, sharedFactory)) {
            detail::applyAlphaMask(rgba, w, h, mRgba, mw, mh);
            hasAlpha = true;
        }
    } else if (magentaKey) {
        detail::applyMagentaColorKey(rgba);
        hasAlpha = true;
    }

    const pp::TextureUploadPlan plan =
        detail::buildFullMipPlanFromRgba(w, h, std::move(rgba), hasAlpha, generateMips);
    pp::d3d11::ComRef<ID3D11ShaderResourceView> srv;
    if (FAILED(pp::d3d11::createTexture2DSrv(device, plan, srv)) || !srv) {
        return false;
    }
    outSrv = std::move(srv);
    if (outW) *outW = w;
    if (outH) *outH = h;
    return true;
}

// ============================================================================
// Original Primal Prey Bitmap Font (8x12 cell grid, ASCII 32..127)
// Verified dimensions from Home\2d art\Interface\fonts\:
//   f_8.tga (80x144 -> 10x12), f_11.tga (104x204 -> 13x17),
//   f_12.tga (112x204 -> 14x17), f_info_14.tga (136x240 -> 17x20),
//   f_16.tga (144x276 -> 18x23), f_25.tga (232x420 -> 29x35).
// ============================================================================
struct AuthenticBitmapFont {
    static constexpr std::uint32_t kCols = 8u;
    static constexpr std::uint32_t kRows = 12u;

    pp::d3d11::ComRef<ID3D11ShaderResourceView> srv;
    std::uint32_t texW = 0u;
    std::uint32_t texH = 0u;
    float cellW = 0.0f;
    float cellH = 0.0f;
    std::array<float, 96> glyphMinU{};
    std::array<float, 96> glyphMaxU{};
    std::array<float, 96> glyphAdvancePx{};

    bool isLoaded() const noexcept { return static_cast<bool>(srv); }

    bool load(ID3D11Device* device,
              const std::filesystem::path& path,
              bool treatBlackAsAlpha,
              IWICImagingFactory* factory = nullptr,
              bool treatMagentaAsAlpha = false) {
        srv.reset();
        std::uint32_t w = 0u, h = 0u;
        std::vector<std::uint8_t> rgba;
        bool hasAlpha = false;
        if (!decodeImageAnyWic(path, w, h, rgba, hasAlpha, factory)) return false;
        if (w < kCols || h < kRows) return false;

        if (treatMagentaAsAlpha) {
            detail::applyMagentaColorKey(rgba);
            const std::size_t n = static_cast<std::size_t>(w) * h;
            for (std::size_t i = 0u; i < n; ++i) {
                if (rgba[i * 4u + 3u] == 0u) {
                    rgba[i * 4u + 0u] = 0u;
                    rgba[i * 4u + 1u] = 0u;
                    rgba[i * 4u + 2u] = 0u;
                }
            }
        } else if (treatBlackAsAlpha) {
            const std::size_t n = static_cast<std::size_t>(w) * h;
            for (std::size_t i = 0u; i < n; ++i) {
                const std::uint8_t lum = std::max({rgba[i * 4u], rgba[i * 4u + 1u], rgba[i * 4u + 2u]});
                rgba[i * 4u + 3u] = (lum < 12u) ? 0u : lum;
            }
        }

        texW = w;
        texH = h;
        cellW = static_cast<float>(w) / static_cast<float>(kCols);
        cellH = static_cast<float>(h) / static_cast<float>(kRows);
        const std::uint32_t cw = w / kCols;
        const std::uint32_t ch = h / kRows;

        for (std::uint32_t idx = 0u; idx < 96u; ++idx) {
            const std::uint32_t gx = (idx % kCols) * cw;
            const std::uint32_t gy = (idx / kCols) * ch;
            // Scan tight horizontal bounds inside each cell for proportional kerning.
            std::uint32_t minX = cw;
            std::uint32_t maxX = 0u;
            for (std::uint32_t py = 0u; py < ch; ++py) {
                for (std::uint32_t px = 0u; px < cw; ++px) {
                    const std::size_t pIdx = (static_cast<std::size_t>(gy + py) * w + (gx + px)) * 4u;
                    if (rgba[pIdx + 3u] > 24u) {
                        if (px < minX) minX = px;
                        if (px > maxX) maxX = px;
                    }
                }
            }
            if (idx == 0u || minX > maxX) {
                glyphMinU[idx] = static_cast<float>(gx) / static_cast<float>(w);
                glyphMaxU[idx] = static_cast<float>(gx + cw) / static_cast<float>(w);
                glyphAdvancePx[idx] = std::max(3.0f, static_cast<float>(cw) * 0.42f);
            } else {
                const std::uint32_t padL = (minX > 0u) ? (minX - 1u) : 0u;
                const std::uint32_t padR = std::min(cw, maxX + 2u);
                glyphMinU[idx] = static_cast<float>(gx + padL) / static_cast<float>(w);
                glyphMaxU[idx] = static_cast<float>(gx + padR) / static_cast<float>(w);
                glyphAdvancePx[idx] = static_cast<float>(padR - padL);
            }
        }

        const pp::TextureUploadPlan plan =
            detail::buildFullMipPlanFromRgba(w, h, std::move(rgba), true, false);
        return SUCCEEDED(pp::d3d11::createTexture2DSrv(device, plan, srv)) && static_cast<bool>(srv);
    }

    float measureWidth(std::string_view text) const noexcept {
        float w = 0.0f;
        for (unsigned char ch : text) {
            if (ch < 32u || ch > 127u) continue;
            w += glyphAdvancePx[ch - 32u];
        }
        return w;
    }
};

// ============================================================================
// Authentic HUD Sprite Loader
// Loads real sprites from Home/models/weapons/crosshair/ & Home/models/equipment/
// preferring Clint's uprez embedded PNGs at full resolution!
// ============================================================================
inline std::size_t loadAuthenticHudSprites(pp::hud::HudD3D11Overlay& overlay,
                                           ID3D11Device* device,
                                           const std::filesystem::path& homePath,
                                           const UprezEmbeddedIndex& embedded,
                                           std::vector<std::string>* outBoundUprez = nullptr) {
    if (!device || homePath.empty() || !overlay.isInitialized()) return 0u;
    std::size_t loaded = 0u;
    pp::WicImageDecoderSession wic;
    IWICImagingFactory* factory = wic.ok() ? wic.factory() : nullptr;

    auto uploadFromFile = [&](std::string_view stem,
                              const std::filesystem::path& rgbPath,
                              const std::filesystem::path* alphaPath,
                              bool magentaKey = false,
                              bool isUprez = false,
                              bool blackAsAlpha = false) -> bool {
        if (rgbPath.empty()) return false;
        std::uint32_t w = 0u, h = 0u;
        std::vector<std::uint8_t> rgba;
        bool hasAlpha = false;
        if (!decodeImageAnyWic(rgbPath, w, h, rgba, hasAlpha, factory)) return false;
        if (alphaPath && !alphaPath->empty()) {
            std::uint32_t mw = 0u, mh = 0u;
            std::vector<std::uint8_t> mRgba;
            bool mHasAlpha = false;
            if (decodeImageAnyWic(*alphaPath, mw, mh, mRgba, mHasAlpha, factory)) {
                detail::applyAlphaMask(rgba, w, h, mRgba, mw, mh);
                hasAlpha = true;
            }
        } else if (magentaKey) {
            detail::applyMagentaColorKey(rgba);
            hasAlpha = true;
        } else if (blackAsAlpha) {
            detail::applyBlackLuminanceAlpha(rgba);
            hasAlpha = true;
        }
        std::vector<std::uint8_t> lumRgba;
        if (stem == "hud_bar_full") {
            lumRgba.resize(rgba.size());
            for (std::size_t i = 0u; i + 3u < rgba.size(); i += 4u) {
                const std::uint8_t lum = std::max(rgba[i + 0u], std::max(rgba[i + 1u], rgba[i + 2u]));
                lumRgba[i + 0u] = lum;
                lumRgba[i + 1u] = lum;
                lumRgba[i + 2u] = lum;
                lumRgba[i + 3u] = rgba[i + 3u];
            }
        }
        const pp::TextureUploadPlan plan =
            detail::buildFullMipPlanFromRgba(w, h, std::move(rgba), hasAlpha, false);
        if (SUCCEEDED(overlay.registerTexturePlan(stem, plan))) {
            ++loaded;
            if (!lumRgba.empty()) {
                const pp::TextureUploadPlan lumPlan =
                    detail::buildFullMipPlanFromRgba(w, h, std::move(lumRgba), hasAlpha, false);
                (void)overlay.registerTexturePlan("hud_bar_full_tint", lumPlan);
            }
            if (isUprez && outBoundUprez) {
                const std::string entry = rgbPath.string() + "(" + std::to_string(w) + "x" + std::to_string(h) + ")";
                if (std::find(outBoundUprez->begin(), outBoundUprez->end(), entry) == outBoundUprez->end()) {
                    outBoundUprez->push_back(entry);
                }
            }
            return true;
        }
        return false;
    };

    const std::filesystem::path xhairDir = homePath / "models" / "weapons" / "crosshair";
    const std::filesystem::path equipDir = homePath / "models" / "equipment";

    auto tryLoadUprezOrFallback = [&](std::string_view stem,
                                      std::string_view embeddedRel,
                                      const std::filesystem::path& fallbackRgb,
                                      const std::filesystem::path& fallbackAlpha = {},
                                      bool blackAsAlpha = false) {
        const std::filesystem::path alphaCheck =
            (!fallbackAlpha.empty() && std::filesystem::is_regular_file(fallbackAlpha))
                ? fallbackAlpha
                : std::filesystem::path{};
        const std::filesystem::path* alphaPtr = alphaCheck.empty() ? nullptr : &alphaCheck;

        if (!embedded.empty()) {
            const std::filesystem::path uprez = embedded.findByRelStem(embeddedRel);
            if (!uprez.empty() && uploadFromFile(stem, uprez, alphaPtr, false, true, blackAsAlpha)) {
                return;
            }
        }
        if (std::filesystem::is_regular_file(fallbackRgb)) {
            (void)uploadFromFile(stem, fallbackRgb, alphaPtr, false, false, blackAsAlpha);
        }
    };

    // Compass (1024 embedded PNG preferred over 256 jpg)
    tryLoadUprezOrFallback("hud_compass", "models/weapons/crosshair/hud_compass",
                           xhairDir / "compass.jpg", xhairDir / "compass_a.jpg");

    // HUD bars (1024x256 embedded PNGs preferred over 256x128 jpgs)
    tryLoadUprezOrFallback("hud_bar_full", "models/weapons/crosshair/hud_bar_full",
                           xhairDir / "bars_full.jpg", xhairDir / "bars_a.jpg");
    tryLoadUprezOrFallback("hud_bar_empty", "models/weapons/crosshair/hud_bar_empty",
                           xhairDir / "bars_empty.jpg", xhairDir / "bars_a.jpg");
    tryLoadUprezOrFallback("hud_bar_unavailable", "models/weapons/crosshair/hud_bar_unavailable",
                           xhairDir / "bars_unavailable.jpg", xhairDir / "bars_a.jpg");
    tryLoadUprezOrFallback("hud_bar_solid_full", "models/weapons/crosshair/hud_bar_solid_full",
                           xhairDir / "bars_solid_full.jpg", xhairDir / "bars_solid_a.jpg");
    tryLoadUprezOrFallback("hud_bar_solid_empty", "models/weapons/crosshair/hud_bar_solid_empty",
                           xhairDir / "bar_solid_empty.jpg", xhairDir / "bars_solid_a.jpg");
    tryLoadUprezOrFallback("hud_bar_solid_unavailable", "models/weapons/crosshair/hud_bar_solid_unavailable",
                           xhairDir / "bars_solid_unavailable.jpg", xhairDir / "bars_solid_a.jpg");

    // Crosshairs (512 embedded PNGs preferred over 128 jpgs)
    tryLoadUprezOrFallback("crosshair_green", "models/weapons/crosshair/crosshair_green",
                           xhairDir / "crosshair_green.jpg", xhairDir / "crosshair_a.jpg");
    tryLoadUprezOrFallback("crosshair_red", "models/weapons/crosshair/crosshair_red",
                           xhairDir / "crosshair_red.jpg", xhairDir / "crosshair_a.jpg");
    tryLoadUprezOrFallback("crosshair_reticle_green", "models/weapons/crosshair/crosshair_green",
                           xhairDir / "crosshair_green.jpg", xhairDir / "crosshair_a.jpg");
    tryLoadUprezOrFallback("crosshair_reticle_red", "models/weapons/crosshair/crosshair_red",
                           xhairDir / "crosshair_red.jpg", xhairDir / "crosshair_a.jpg");
    tryLoadUprezOrFallback("crosshair_reticle_cross", "models/weapons/crosshair/crosshair_green",
                           xhairDir / "crosshair_green.jpg", xhairDir / "crosshair_cross_a.jpg");

    // TSU Radar (1024 embedded PNGs preferred over 256 jpgs)
    tryLoadUprezOrFallback("tsu", "models/equipment/tsu", equipDir / "tsu.jpg");
    tryLoadUprezOrFallback("tsu_map", "models/equipment/tsu_map", equipDir / "tsu_map.jpg");
    tryLoadUprezOrFallback("tsu_beam", "models/equipment/tsu_beam", equipDir / "tsu_beam.jpg");
    tryLoadUprezOrFallback("tsu_compass", "models/equipment/tsu_compass", equipDir / "tsu_compass.jpg", {}, true);
    tryLoadUprezOrFallback("tsu_key", "models/equipment/tsu_key", equipDir / "tsu_key.jpg");
    tryLoadUprezOrFallback("tsu_blip_player", "models/equipment/tsu_blip_player", equipDir / "tsu_blip_player.jpg");
    tryLoadUprezOrFallback("tsu_blip_dino", "models/equipment/tsu_blip_dino", equipDir / "tsu_blip_dino.jpg");
    tryLoadUprezOrFallback("tsu_blip_goal", "models/equipment/tsu_blip_goal", equipDir / "tsu_blip_goal.jpg");
    tryLoadUprezOrFallback("tsu_blip_item", "models/equipment/tsu_blip_item", equipDir / "tsu_blip_item.jpg");

    // Authentic HUD digit & weapon/health icon STX files from models/weapons/crosshair/
    if (std::filesystem::is_directory(xhairDir)) {
        static constexpr std::array<const char*, 16> kIconStems = {
            "hud_icon_0", "hud_icon_1", "hud_icon_2", "hud_icon_3", "hud_icon_4",
            "hud_icon_5", "hud_icon_6", "hud_icon_7", "hud_icon_8", "hud_icon_9",
            "hud_icon_health", "hud_icon_bullet", "hud_icon_shell",
            "hud_icon_tranq", "hud_icon_battery", "hud_icon_back",
        };
        for (const char* stem : kIconStems) {
            const std::filesystem::path stxPath = xhairDir / (std::string(stem) + ".stx");
            if (!std::filesystem::is_regular_file(stxPath)) continue;
            try {
                pp::Reader reader(stxPath);
                const pp::StexTexture stex(reader);
                if (SUCCEEDED(overlay.registerStexTexture(stem, stex))) {
                    ++loaded;
                }
            } catch (...) {
            }
        }
    }

    return loaded;
}

// ============================================================================
// Authentic screens.scr 640x480 Uniform-Scaled UI Renderer
// Renders original Home\2d art\Interface\ bitmaps and fonts at exact
// screens.scr coordinates with uniform scaling (pillarbox/letterbox).
// ============================================================================
enum class MissionOverDialogKind : std::uint8_t {
    None = 0,
    Win = 1,            // screens.scr:windialog (PrimalPrey.exe 0x00436888)
    LoseIncomplete = 2, // screens.scr:losedialog (PrimalPrey.exe 0x004CD53B)
    Death = 3,          // screens.scr:deathdialog (0x00472049) / deathnoweapdialog (0x00472016)
};

class AuthenticUiRenderer {
public:
    AuthenticUiRenderer() = default;
    ~AuthenticUiRenderer() { shutdown(); }

    AuthenticUiRenderer(const AuthenticUiRenderer&) = delete;
    AuthenticUiRenderer& operator=(const AuthenticUiRenderer&) = delete;

    struct ButtonRect {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
        std::string itemId;
        int itemIndex = -1;
    };

    bool initialize(ID3D11Device* device, const std::filesystem::path& homePath) {
        shutdown();
        if (!device || homePath.empty()) return false;
        const std::filesystem::path iface = homePath / "2d art" / "Interface";
        std::error_code ec;
        if (!std::filesystem::is_directory(iface, ec) || ec) return false;

        device_ = device;
        interfaceDir_ = iface;
        pp::WicImageDecoderSession wic;
        IWICImagingFactory* factory = wic.ok() ? wic.factory() : nullptr;

        // Load solid 1x1 white & black SRVs for letterbox/pillarbox matte.
        {
            const std::vector<std::uint8_t> whitePx{255u, 255u, 255u, 255u};
            const auto plan = detail::buildFullMipPlanFromRgba(1u, 1u, whitePx, true, false);
            (void)pp::d3d11::createTexture2DSrv(device_, plan, whiteSrv_);
        }

        // Load original fonts from Interface\fonts\.
        const std::filesystem::path fontsDir = iface / "fonts";
        (void)font25_.load(device_, fontsDir / "f_25.tga", false, factory);
        (void)font16_.load(device_, fontsDir / "f_16.tga", false, factory);
        (void)fontInfo14_.load(device_, fontsDir / "f_info_14.tga", false, factory);
        (void)font12_.load(device_, fontsDir / "f_12.tga", false, factory);
        (void)fontDark12_.load(device_, fontsDir / "f_dark_12.tga", false, factory);
        (void)font11_.load(device_, fontsDir / "f_11.tga", false, factory);
        // f_aliased_12.bmp uses a pure magenta (255,0,255) color-key background with green glyphs.
        (void)fontAliased12_.load(device_, fontsDir / "f_aliased_12.bmp", false, factory, true);

        // Preload core chrome & main_menu art from screens.scr aliases.
        loadKey("main_menu:pp_background", iface / "main_menu" / "pp_background.bmp", false, factory);
        loadKey("main_menu:pp_screen_01", iface / "main_menu" / "pp_screen_01.bmp", false, factory);
        loadKey("main_menu:pp_screen_02", iface / "main_menu" / "pp_screen_02.bmp", false, factory);
        loadKey("main_menu:pp_screen_03", iface / "main_menu" / "pp_screen_03.bmp", false, factory);
        loadKey("main_menu:main_menu_top", iface / "main_menu" / "main_menu_top.bmp", false, factory);

        static constexpr std::array<const char*, 5> kMenuBtns = {
            "hunt", "newhunter", "trophy_room", "options", "quit",
        };
        for (const char* b : kMenuBtns) {
            for (const char* st : {"up", "over", "down"}) {
                const std::string key = std::string("main_menu:") + b + "_" + st;
                const std::string file = std::string(b) + "_" + st + ".bmp";
                loadKey(key, iface / "main_menu" / file, true, factory);
            }
        }

        // choose_mission:
        loadKey("choose_mission:mission_bg", iface / "choose_mission" / "mission_bg.bmp", false, factory);
        loadKey("choose_mission:mission_select", iface / "choose_mission" / "mission_select.bmp", true, factory);
        loadKey("choose_mission:episode_hi", iface / "choose_mission" / "episode_hi.bmp", true, factory);
        for (int e = 1; e <= 4; ++e) {
            const std::string n = "e" + std::to_string(e);
            loadKey("choose_mission:" + n, iface / "choose_mission" / (n + ".bmp"), false, factory);
        }
        loadKey("choose_mission:big_star_hi", iface / "choose_mission" / "big_star_hi.tga", false, factory);
        loadKey("choose_mission:big_star_lo", iface / "choose_mission" / "big_star_lo.tga", false, factory);
        loadKey("choose_mission:small_star_hi", iface / "choose_mission" / "small_star_hi.tga", false, factory);
        loadKey("choose_mission:small_star_lo", iface / "choose_mission" / "small_star_lo.tga", false, factory);

        // choose_equipment:
        loadKey("choose_equipment:pp_02_choose_bg", iface / "choose_equipment" / "pp_02_choose_bg.bmp", false, factory);
        loadKey("choose_equipment:equip_bars_bg", iface / "choose_equipment" / "equip_bars_bg.bmp", false, factory);
        loadKey("choose_equipment:equip_focused", iface / "choose_equipment" / "equip_focused.bmp", false, factory);
        loadKey("choose_equipment:equip_select", iface / "choose_equipment" / "equip_select.bmp", false, factory);
        loadKey("choose_equipment:wep_weap_hi", iface / "choose_equipment" / "wep_weap_hi.bmp", false, factory);
        loadKey("choose_equipment:wep_equip_hi", iface / "choose_equipment" / "wep_equip_hi.bmp", false, factory);
        loadKey("choose_equipment:green_bar", iface / "choose_equipment" / "green_bar.bmp", false, factory);
        loadKey("choose_equipment:green_bar_bg", iface / "choose_equipment" / "green_bar_bg.bmp", false, factory);

        // create_hunter:
        loadKey("create_hunter:pp_02_newhunter", iface / "new_hunter" / "pp_02_newhunter.bmp", false, factory);
        loadKey("create_hunter:selected_hunter", iface / "new_hunter" / "selected_hunter.bmp", true, factory);
        loadKey("create_hunter:delete_hunter_up", iface / "new_hunter" / "delete_hunter_up.bmp", false, factory);
        loadKey("create_hunter:delete_hunter_over", iface / "new_hunter" / "delete_hunter_over.bmp", false, factory);
        loadKey("create_hunter:delete_hunter_down", iface / "new_hunter" / "delete_hunter_down.bmp", false, factory);

        // options_screen:
        loadKey("options_screen:options_bg", iface / "options" / "Options_bg.bmp", false, factory);
        loadKey("options_screen:keys_focused", iface / "options" / "Keys_focused.bmp", false, factory);
        loadKey("options_screen:keys_select", iface / "options" / "Keys_select.bmp", false, factory);

        // dialogs:
        loadKey("dialogs:generic_dialog_bg", iface / "dialogs" / "generic_dialog_bg.bmp", false, factory);
        loadKey("dialogs:button_bg_lo", iface / "dialogs" / "button_bg_lo.bmp", false, factory);
        loadKey("dialogs:button_bg_over", iface / "dialogs" / "button_bg_over.bmp", false, factory);
        loadKey("dialogs:button_bg_down", iface / "dialogs" / "button_bg_down.bmp", false, factory);

        // loading_screen:
        loadKey("loading_screen:pp_loading_bg", iface / "loading" / "pp_loading_bg.bmp", false, factory);
        loadKey("loading_screen:bar", iface / "loading" / "bar.bmp", false, factory);
        loadKey("loading_screen:trophy_bg", iface / "loading" / "trophy_bg.bmp", false, factory);

        // dinopedia_screen: / credits:
        loadKey("dinopedia_screen:info_bg", iface / "dinopedia" / "info_bg.bmp", false, factory);
        loadKey("credits:credits_bg", iface / "credits" / "credits_bg.bmp", false, factory);

        // in_game:
        loadKey("in_game:dialog_bg", iface / "in_game" / "dialog_bg.bmp", false, factory);
        loadKey("in_game:button_up", iface / "in_game" / "button_up.bmp", false, factory);
        loadKey("in_game:button_down", iface / "in_game" / "button_down.bmp", false, factory);

        // Authentic cursor: Interface\cursors\c_menu.bmp (11x19)
        {
            const std::filesystem::path curPath = iface / "cursors" / "c_menu.bmp";
            if (std::filesystem::is_regular_file(curPath)) {
                std::uint32_t cw = 0u, ch = 0u;
                std::vector<std::uint8_t> cRgba;
                bool cAlpha = false;
                if (decodeImageAnyWic(curPath, cw, ch, cRgba, cAlpha, factory)) {
                    detail::applyCursorColorKey(cRgba);
                    const pp::TextureUploadPlan cPlan =
                        detail::buildFullMipPlanFromRgba(cw, ch, std::move(cRgba), true, false);
                    if (SUCCEEDED(pp::d3d11::createTexture2DSrv(device_, cPlan, cursorSrv_)) && cursorSrv_) {
                        cursorW_ = static_cast<float>(cw);
                        cursorH_ = static_cast<float>(ch);
                    }
                }
            }
        }

        // Preload authentic Dinopedia species portraits (Interface\dinopedia\dino_pics\*.jpg).
        const std::filesystem::path dinoPicsDir = iface / "dinopedia" / "dino_pics";
        if (std::filesystem::is_directory(dinoPicsDir)) {
            static constexpr std::array<const char*, 10> kDinoPicStems = {
                "gastonia", "iguanadon", "lambeosaurus", "quetzalcoatlus", "styrachosaurus",
                "trex", "triceratops", "troodon", "utah", "utahraptor",
            };
            for (const char* stem : kDinoPicStems) {
                loadKey(std::string("dino:") + stem, dinoPicsDir / (std::string(stem) + ".jpg"), false, factory);
            }
        }

        // Preload all choose_mission preview thumbnails (e1_m1..e4_m6, random, trophy).
        const std::filesystem::path previewDir = iface / "choose_mission" / "mission_previews";
        if (std::filesystem::is_directory(previewDir)) {
            for (int e = 1; e <= 4; ++e) {
                for (int m = 1; m <= 6; ++m) {
                    const std::string stem = "e" + std::to_string(e) + "_m" + std::to_string(m);
                    loadKey("preview:" + stem, previewDir / (stem + ".JPG"), false, factory);
                }
            }
            loadKey("preview:random", previewDir / "random.JPG", false, factory);
            loadKey("preview:trophy", previewDir / "trophy.JPG", false, factory);
        }

        // Authentic TSU Map Key legend (prefer uprez PNG over models\equipment\tsu_key.jpg).
        std::filesystem::path tsuKeyPath = homePath / "models" / "equipment" / "tsu_key.jpg";
        const std::filesystem::path uprezDir = UprezEmbeddedIndex::autoDiscover(homePath);
        if (!uprezDir.empty()) {
            UprezEmbeddedIndex embedded{};
            if (embedded.scan(uprezDir) > 0u) {
                const std::filesystem::path uprezTsuKey =
                    embedded.findByRelStem("models/equipment/tsu_key");
                if (!uprezTsuKey.empty()) {
                    tsuKeyPath = uprezTsuKey;
                }
            }
        }
        loadKey("tsu_key", tsuKeyPath, false, factory);

        ready_ = hasKey("main_menu:pp_background");
        return ready_;
    }

    void shutdown() noexcept {
        textures_.clear();
        cursorSrv_.reset();
        cursorW_ = 11.0f;
        cursorH_ = 19.0f;
        hasMousePos_ = false;
        font25_.srv.reset();
        font16_.srv.reset();
        fontInfo14_.srv.reset();
        font12_.srv.reset();
        font11_.srv.reset();
        fontAliased12_.srv.reset();
        whiteSrv_.reset();
        device_ = nullptr;
        ready_ = false;
    }

    bool isReady() const noexcept { return ready_; }
    bool hasCursorTexture() const noexcept { return static_cast<bool>(cursorSrv_); }
    std::size_t loadedTextureCount() const noexcept { return textures_.size(); }

    void setMousePos(float px, float py) noexcept {
        const bool finite = std::isfinite(px) && std::isfinite(py);
        if (finite && (!hasMousePos_ || std::fabs(px - mouseX_) > 0.25f || std::fabs(py - mouseY_) > 0.25f)) {
            mouseDrivenFocus_ = true;
        }
        mouseX_ = px;
        mouseY_ = py;
        hasMousePos_ = finite;
    }
    void notifyKeyboardNavigation() noexcept {
        mouseDrivenFocus_ = false;
    }
    bool isMouseDrivenFocus() const noexcept { return mouseDrivenFocus_; }
    void setDrawSoftwareCursor(bool enabled) noexcept {
        drawSoftwareCursor_ = enabled;
    }

    void setLoadoutTab(int tab) noexcept {
        activeLoadoutTab_ = (tab == 1) ? 1 : 0;
        loadoutCursorRow_ = 0;
        loadoutFocusHunt_ = false;
    }

    int loadoutTab() const noexcept { return activeLoadoutTab_; }

    void setLoadoutCursorRow(int row) noexcept {
        loadoutCursorRow_ = (row < 0) ? 0 : row;
    }

    int loadoutCursorRow() const noexcept { return loadoutCursorRow_; }

    void setLoadoutFocusHunt(bool focusHunt) noexcept {
        loadoutFocusHunt_ = focusHunt;
    }

    bool loadoutFocusHunt() const noexcept { return loadoutFocusHunt_; }
    const std::string& lastLoadoutInfoItemId() const noexcept { return lastLoadoutInfoItemId_; }
    int lastLoadoutInfoTab() const noexcept { return lastLoadoutInfoTab_; }

    std::vector<std::string> loadedTextureEntries() const {
        std::vector<std::string> out;
        out.reserve(textures_.size());
        for (const auto& kv : textures_) {
            out.push_back(kv.first + "(" + std::to_string(kv.second.w) + "x" +
                          std::to_string(kv.second.h) + ")");
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    static bool isNavButtonItemId(std::string_view itemId) {
        if (itemId.empty()) return false;
        const std::string low = detail::toLowerAscii(itemId);
        return low == "back" || low == "next" || low == "hunt" || low == "hunt_now" ||
               low == "ok" || low == "cancel" || low == "apply" || low == "main_menu" ||
               low == "contracts" || low == "loadout" || low == "trophy_room" ||
               low == "briefing" || low == "select_contract" || low == "launch" ||
               low == "launch_hunt" || low == "start_hunt" || low == "continue" ||
               low == "choose_mission" || low == "delete_hunter" || low == "delete";
    }

    static std::string formatSpeciesDisplayName(std::string_view species) {
        if (species.empty()) return {};
        const std::string low = detail::toLowerAscii(species);
        if (low == "t_rex" || low == "trex") return "T-Rex";
        return std::string(species);
    }

    static bool matchesLoadoutTab(const pp::ui::CareerCatalog* catalog,
                                  std::string_view itemId,
                                  int tab) {
        if (isNavButtonItemId(itemId)) return false;
        if (!catalog || itemId.empty()) return true;
        const std::string needle = detail::toLowerAscii(itemId);
        for (const auto& w : catalog->weapons) {
            if (detail::toLowerAscii(w.id) == needle) {
                return tab == 0;
            }
        }
        for (const auto& eq : catalog->equipment) {
            if (detail::toLowerAscii(eq.id) == needle) {
                return tab == 1;
            }
        }
        return true;
    }

    void setConfirmDeleteHunterOpen(bool open) noexcept {
        if (open && !confirmDeleteHunterOpen_) {
            modalFocusYes_ = false;
        }
        confirmDeleteHunterOpen_ = open;
    }

    bool isConfirmDeleteHunterOpen() const noexcept { return confirmDeleteHunterOpen_; }

    void setQuickExitDialogOpen(bool open) noexcept {
        if (open && !quickExitDialogOpen_) {
            modalFocusYes_ = false;
        }
        quickExitDialogOpen_ = open;
    }

    bool isQuickExitDialogOpen() const noexcept { return quickExitDialogOpen_; }
    void setMappingDeviceOpen(bool open) noexcept { mappingDeviceOpen_ = open; }
    bool isMappingDeviceOpen() const noexcept { return mappingDeviceOpen_; }
    void setTsuAnimProgress(float deviceRise01, bool beamActive) noexcept {
        tsuDeviceRise01_ = std::clamp(deviceRise01, 0.0f, 1.0f);
        tsuBeamActive_ = beamActive;
    }
    bool isTsuDeviceVisible() const noexcept { return mappingDeviceOpen_ || tsuDeviceRise01_ > 0.01f; }
    void setTabMissionDialogOpen(bool open) noexcept { tabMissionDialogOpen_ = open; }
    void setTsuEditorOverlay(std::vector<std::string> lines, int highlightLine = -1) {
        tsuEditorOverlayLines_ = std::move(lines);
        tsuEditorHighlightLine_ = highlightLine;
    }
    bool isTabMissionDialogOpen() const noexcept { return tabMissionDialogOpen_; }
    struct TrophySignPromptState {
        bool active = false;
        std::string speciesName;
        std::string maleInfo;
        std::string femaleInfo;
    };
    struct TrophyKioskState {
        bool open = false;
        std::string speciesName;
        std::string description;
        bool hasMaleTrophy = false;
        int maleBestWeight = 0;
        int maleMaxWeight = 0;
        bool hasFemaleTrophy = false;
        int femaleBestWeight = 0;
        int femaleMaxWeight = 0;
    };
    void setTrophyGalleryMode(bool active) noexcept { trophyGalleryMode_ = active; }
    bool isTrophyGalleryMode() const noexcept { return trophyGalleryMode_; }
    bool isTrophyPrizeDialogActive() const noexcept {
        if (!trophyGalleryMode_) return false;
        if (!trophyPrizeDialogLatched_) return true;
        return (GetTickCount64() - trophyPrizeDialogStartTickMs_) < 5000u;
    }
    void setTrophySignPrompt(TrophySignPromptState st) { trophySignPrompt_ = std::move(st); }
    const TrophySignPromptState& trophySignPrompt() const noexcept { return trophySignPrompt_; }
    void setTrophyKioskState(TrophyKioskState st) { trophyKiosk_ = std::move(st); }
    bool isTrophyKioskOpen() const noexcept { return trophyKiosk_.open; }
    void closeTrophyKiosk() noexcept { trophyKiosk_.open = false; }
    void showFieldInfoPopup(std::string title,
                            std::string line1,
                            std::string line2,
                            double durationSec,
                            bool bannerOnly) {
        fieldInfoPopup_.active = true;
        fieldInfoPopup_.bannerOnly = bannerOnly;
        fieldInfoPopup_.title = std::move(title);
        fieldInfoPopup_.line1 = std::move(line1);
        fieldInfoPopup_.line2 = std::move(line2);
        fieldInfoPopup_.startTickMs = GetTickCount64();
        fieldInfoPopup_.durationSec = durationSec > 0.0 ? durationSec : 3.0;
    }
    void clearFieldInfoPopup() { fieldInfoPopup_.active = false; }
    void setFieldHudTelemetry(double timeRemainingSec,
                              std::string callBoxSpecies,
                              std::string binocSpottedText) {
        fieldHudTelemetry_.timeRemainingSec = timeRemainingSec;
        fieldHudTelemetry_.callBoxSpecies = std::move(callBoxSpecies);
        fieldHudTelemetry_.binocSpottedText = std::move(binocSpottedText);
    }

    void setMissionOverDialog(MissionOverDialogKind kind, std::string detail = {}) {
        missionOverDialogKind_ = kind;
        missionOverDialogOpen_ = (kind != MissionOverDialogKind::None);
        missionOverIncomplete_ = (kind == MissionOverDialogKind::LoseIncomplete);
        missionOverDetail_ = missionOverDialogOpen_ ? std::move(detail) : std::string{};
    }
    void setMissionOverDialogOpen(bool open, bool incompletePortalExit = false) noexcept {
        missionOverDialogOpen_ = open;
        missionOverIncomplete_ = open && incompletePortalExit;
        missionOverDialogKind_ = !open
            ? MissionOverDialogKind::None
            : (incompletePortalExit ? MissionOverDialogKind::LoseIncomplete : MissionOverDialogKind::Death);
        if (!open) missionOverDetail_.clear();
    }
    bool isMissionOverDialogOpen() const noexcept { return missionOverDialogOpen_; }
    static bool hitTestMissionOverOk(float px, float py, float vw, float vh) noexcept {
        const detail::VirtualScreenTransform vt = detail::VirtualScreenTransform::compute(vw, vh);
        const float vx = vt.toVirtualX(px);
        const float vy = vt.toVirtualY(py);
        // Centered OK button inside in_game:dialog_bg (320-121, 240-57):
        // button at (320 - 38, 240 + 32), size 76 x 20
        return vx >= (320.0f - 40.0f) && vx <= (320.0f + 40.0f) &&
               vy >= (240.0f + 30.0f) && vy <= (240.0f + 54.0f);
    }

    void setModalFocusYes(bool focusYes) noexcept {
        modalFocusYes_ = focusYes;
    }

    bool modalFocusYes() const noexcept { return modalFocusYes_; }

    // Single source of truth for Options/Graphics row layout (shared by drawing + hit-testing).
    static constexpr int kSettingsRowCountDefault = 17; // 15 options + Fog + Menu CRT Filter
    inline static int settingsRowCount_ = kSettingsRowCountDefault;
    static void setSettingsRowCount(int rows) noexcept {
        settingsRowCount_ = rows > 0 ? rows : kSettingsRowCountDefault;
    }
    static float settingsRowStep(int rows) noexcept {
        // Tabbed Options: fixed airy row spacing (matches LiveMenuIntegration::kSettingsTabRowStep).
        // Compact spacing when a tab lists more than 10 rows (Graphics with modern options).
        if (rows > 10) {
            const float compact = 224.0f / static_cast<float>(rows);
            return compact < 22.0f ? compact : 22.0f;
        }
        return 22.0f;
    }

    // Tab strip geometry (640x480 units), shared by drawing and hit-testing.
    static constexpr float kSettingsTabX0 = 44.0f;
    static constexpr float kSettingsTabY = 152.0f;
    static constexpr float kSettingsTabW = 138.0f;
    static constexpr float kSettingsTabH = 20.0f;
    static constexpr float kSettingsTabRowsTop = 186.0f;
    static constexpr float kSettingsTabSliderX = 330.0f;
    static constexpr float kSettingsTabSliderW = 240.0f;

    // Exact screens.scr 640x480 button rectangles mapped to uniform-scaled viewport pixels.
    static std::vector<ButtonRect> buttonRectsForScreen(pp::ui::ScreenId screen,
                                                        bool pauseOpen,
                                                        bool settingsOpen,
                                                        bool confirmDeleteHunterOpen = false,
                                                        bool quickExitDialogOpen = false) {
        std::vector<ButtonRect> out;
        if (pauseOpen && !settingsOpen) {
            // Exact screens.scr:quickquitdialog: Yes (exit) left, No (resume) right, Options below.
            out.push_back({320.0f - 100.0f, 240.0f + 36.0f, 76.0f, 24.0f, "exit_hunt", 0});
            out.push_back({320.0f + 25.0f, 240.0f + 36.0f, 76.0f, 24.0f, "resume", 1});
            out.push_back({320.0f - 38.0f, 240.0f + 68.0f, 76.0f, 24.0f, "pause_options", 2});
            return out;
        }
        if (settingsOpen) {
            out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
            out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "apply", -1});
            static constexpr const char* kTabIds[4] = {"settings_tab_graphics", "settings_tab_audio",
                                                      "settings_tab_controls", "settings_tab_keys"};
            for (int tb = 0; tb < 4; ++tb) {
                out.push_back({kSettingsTabX0 + static_cast<float>(tb) * kSettingsTabW, kSettingsTabY,
                               kSettingsTabW - 4.0f, kSettingsTabH, kTabIds[tb], -1});
            }
            const float step = settingsRowStep(settingsRowCount_);
            const int maxRows = settingsRowCount_ > 10 ? settingsRowCount_ : 10;
            for (int r = 0; r < maxRows && kSettingsTabRowsTop + static_cast<float>(r + 1) * step <= 424.0f; ++r) {
                out.push_back({48.0f, kSettingsTabRowsTop + static_cast<float>(r) * step,
                               kSettingsTabSliderX + kSettingsTabSliderW - 48.0f, step, "settings_row", r});
            }
            return out;
        }
        if (quickExitDialogOpen && screen == pp::ui::ScreenId::MainMenu) {
            // Exact screens.scr:quickexitdialog coordinates.
            out.push_back({320.0f - 100.0f, 240.0f + 32.0f, 76.0f, 24.0f, "confirm_exit_yes", 0});
            out.push_back({320.0f + 25.0f, 240.0f + 32.0f, 76.0f, 24.0f, "confirm_exit_no", 1});
            return out;
        }
        if (confirmDeleteHunterOpen && screen == pp::ui::ScreenId::ProfileSelect) {
            // Exact screens.scr:confirmdeletehunter coordinates.
            out.push_back({320.0f - 100.0f, 240.0f + 32.0f, 76.0f, 24.0f, "confirm_delete_yes", 0});
            out.push_back({320.0f + 25.0f, 240.0f + 32.0f, 76.0f, 24.0f, "confirm_delete_no", 1});
            return out;
        }
        switch (screen) {
            case pp::ui::ScreenId::MainMenu:
                out.push_back({189.0f, 190.0f, 263.0f, 32.0f, "hunt", 0});
                out.push_back({181.0f, 235.0f, 263.0f, 32.0f, "newhunter", 1});
                out.push_back({189.0f, 280.0f, 263.0f, 32.0f, "trophy_room", 2});
                out.push_back({189.0f, 325.0f, 263.0f, 32.0f, "options", 3});
                out.push_back({189.0f, 370.0f, 263.0f, 32.0f, "quit", 4});
                out.push_back({35.0f, 107.0f, 24.0f, 26.0f, "credits", -1});
                break;
            case pp::ui::ScreenId::ContractSelect:
                out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "next", -1});
                out.push_back({112.0f, 154.0f, 20.0f, 21.0f, "episode", 0});
                out.push_back({132.0f, 154.0f, 19.0f, 21.0f, "episode", 1});
                out.push_back({151.0f, 154.0f, 21.0f, 21.0f, "episode", 2});
                out.push_back({172.0f, 154.0f, 22.0f, 21.0f, "episode", 3});
                for (int r = 0; r < 8; ++r) {
                    out.push_back({39.0f, 180.0f + static_cast<float>(r) * 30.0f, 154.0f, 30.0f, "mission_row", r});
                }
                break;
            case pp::ui::ScreenId::LoadoutStore:
                out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "hunt_now", -1});
                out.push_back({508.0f, 387.0f, 79.0f, 23.0f, "buy_item", -1});
                out.push_back({38.0f, 154.0f, 66.0f, 20.0f, "tab_weapons", 0});
                out.push_back({105.0f, 154.0f, 66.0f, 20.0f, "tab_equip", 1});
                for (int r = 0; r < 10; ++r) {
                    out.push_back({33.0f, 180.0f + static_cast<float>(r) * 24.0f, 210.0f, 24.0f, "equip_row", r});
                }
                break;
            case pp::ui::ScreenId::ProfileSelect:
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "ok", -1});
                out.push_back({453.0f, 396.0f, 138.0f, 21.0f, "delete_hunter", -1});
                for (int r = 0; r < 8; ++r) {
                    out.push_back({33.0f, 180.0f + static_cast<float>(r) * 30.0f, 400.0f, 30.0f, "hunter_row", r});
                }
                break;
            case pp::ui::ScreenId::HuntBriefing:
                out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                out.push_back({119.0f, 425.0f, 79.0f, 23.0f, "loadout", -1});
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "hunt_now", -1});
                break;
            case pp::ui::ScreenId::PostHuntSummary:
                out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "ok", -1});
                break;
            case pp::ui::ScreenId::Dinopedia:
                // Authentic SLayoutDinopedia::vfunc_48 (0x004909A9): click anywhere to continue.
                out.push_back({0.0f, 0.0f, 640.0f, 480.0f, "kiosk_continue", -1});
                break;
            case pp::ui::ScreenId::Credits:
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                break;
            case pp::ui::ScreenId::TrophyRoom:
                // Authentic SLayoutDinopedia kiosk fallback: click anywhere to continue.
                out.push_back({0.0f, 0.0f, 640.0f, 480.0f, "kiosk_continue", -1});
                break;
            default:
                out.push_back({33.0f, 425.0f, 79.0f, 23.0f, "back", -1});
                out.push_back({527.0f, 425.0f, 79.0f, 23.0f, "ok", -1});
                break;
        }
        return out;
    }

    static bool hitTestButton(pp::ui::ScreenId screen,
                              bool pauseOpen,
                              bool settingsOpen,
                              float px,
                              float py,
                              float vw,
                              float vh,
                              std::string& outId,
                              int& outIndex,
                              bool confirmDeleteHunterOpen = false,
                              bool quickExitDialogOpen = false) {
        outId.clear();
        outIndex = -1;
        const detail::VirtualScreenTransform vt = detail::VirtualScreenTransform::compute(vw, vh);
        const float vx = vt.toVirtualX(px);
        const float vy = vt.toVirtualY(py);
        const auto rects = buttonRectsForScreen(
            screen, pauseOpen, settingsOpen, confirmDeleteHunterOpen, quickExitDialogOpen);
        for (const auto& br : rects) {
            if (vx >= br.x && vx <= br.x + br.w && vy >= br.y && vy < br.y + br.h) {
                outId = br.itemId;
                outIndex = br.itemIndex;
                return true;
            }
        }
        return false;
    }

    // Draw the active screen from LiveMenuIntegration using authentic screens.scr layouts.
    HRESULT render(pp::d3d11::ProductionD3D11Submitter& submitter,
                   ID3D11RenderTargetView* rtv,
                   float viewportW,
                   float viewportH,
                   const pp::ui::LiveMenuIntegration& menu,
                   const pp::ui::UiDrawList& uiFallback,
                   const pp::ui::CareerCatalog* catalog = nullptr,
                   const pp::FieldSessionStepResult* fieldDialog = nullptr) {
        if (!ready_ || !rtv || viewportW <= 0.0f || viewportH <= 0.0f) return E_UNEXPECTED;

        lastSubmittedQuads_ = 0u;
        lastRejectedQuads_ = 0u;
        firstSubmitError_ = S_OK;

        const detail::VirtualScreenTransform vt =
            detail::VirtualScreenTransform::compute(viewportW, viewportH);

        pp::d3d11::OffscreenPassTarget target{};
        target.colorTarget = rtv;
        target.viewport = {0.0f, 0.0f, viewportW, viewportH, 0.0f, 1.0f};

        const float invW = 2.0f / viewportW;
        const float invH = 2.0f / viewportH;

        auto drawQuadNdc = [&](ID3D11ShaderResourceView* srv,
                               float pxX, float pxY, float pxW, float pxH,
                               float u0, float v0, float u1, float v1,
                               float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
            if (!srv || pxW <= 0.0f || pxH <= 0.0f || a <= 0.0f) return;
            const float x0 = pxX * invW - 1.0f;
            const float x1 = (pxX + pxW) * invW - 1.0f;
            const float y1 = 1.0f - pxY * invH;
            const float y0 = 1.0f - (pxY + pxH) * invH;
            pp::DrawBatch batch{};
            batch.source = pp::BatchSourceKind::Custom;
            batch.texture.bound = true;
            batch.state.alpha = pp::AlphaMode::AlphaBlend;
            batch.state.depth = pp::DepthMode::Disabled;
            batch.state.cull = pp::CullMode::None;
            batch.state.filter = pp::FilterMode::Linear;
            batch.state.addressU = pp::AddressMode::Clamp;
            batch.state.addressV = pp::AddressMode::Clamp;
            batch.state.vertexColor = pp::VertexColorMode::ModulateRgba;
            batch.fog.enabled = false;
            batch.world = pp::identityMatrix();
            batch.viewProjection = pp::identityMatrix();
            const std::uint8_t cr = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 1.0f) * 255.0f);
            const std::uint8_t cg = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 1.0f) * 255.0f);
            const std::uint8_t cb = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 1.0f) * 255.0f);
            const std::uint8_t ca = static_cast<std::uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f);
            auto mkV = [&](float x, float y, float u, float v) {
                pp::SceneVertex sv{};
                sv.position = {x, y, 0.5f};
                sv.u = u;
                sv.v = v;
                sv.color = {cr, cg, cb};
                sv.alpha = ca;
                return sv;
            };
            batch.vertices = {
                mkV(x0, y1, u0, v0),
                mkV(x1, y1, u1, v0),
                mkV(x1, y0, u1, v1),
                mkV(x0, y0, u0, v1),
            };
            batch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
            const HRESULT hr =
                submitter.submitBatch(target, batch, srv, pp::d3d11::BlendMode::Standard);
            if (SUCCEEDED(hr)) {
                ++lastSubmittedQuads_;
            } else {
                ++lastRejectedQuads_;
                if (SUCCEEDED(firstSubmitError_)) {
                    firstSubmitError_ = hr;
                }
            }
        };

        auto drawImg = [&](std::string_view key, float vx, float vy,
                           float overrideW = 0.0f, float overrideH = 0.0f, float alpha = 1.0f) {
            const TexEntry* te = findTex(key);
            if (!te || !te->srv) return;
            const float vw = (overrideW > 0.0f) ? overrideW : static_cast<float>(te->w);
            const float vh = (overrideH > 0.0f) ? overrideH : static_cast<float>(te->h);
            // Snap 2D menu quads to integer pixels so baked 1px CRT scanlines in pp_screen_02.bmp
            // and button sprites never shimmer or produce horizontal moire streaks across frames.
            const float pxX0 = std::round(vt.toPxX(vx));
            const float pxY0 = std::round(vt.toPxY(vy));
            const float pxX1 = std::round(vt.toPxX(vx + vw));
            const float pxY1 = std::round(vt.toPxY(vy + vh));
            drawQuadNdc(te->srv.get(),
                        pxX0, pxY0, std::max(1.0f, pxX1 - pxX0), std::max(1.0f, pxY1 - pxY0),
                        0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, alpha);
        };

        auto drawText = [&](const AuthenticBitmapFont& font,
                            std::string_view text,
                            float vx, float vy,
                            bool centered,
                            float scaleMul = 1.0f,
                            float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
            if (!font.isLoaded() || text.empty()) return;
            const float drawScale = vt.scale * scaleMul;
            const float totalW = font.measureWidth(text) * scaleMul;
            float curX = centered ? (vx - totalW * 0.5f) : vx;
            const float py = vt.toPxY(vy);
            const float ph = font.cellH * drawScale;
            for (unsigned char ch : text) {
                if (ch < 32u || ch > 127u) continue;
                const std::uint32_t idx = static_cast<std::uint32_t>(ch - 32u);
                const float adv = font.glyphAdvancePx[idx] * scaleMul;
                if (ch > 32u) {
                    const float row = static_cast<float>(idx / AuthenticBitmapFont::kCols);
                    const float v0 = row / static_cast<float>(AuthenticBitmapFont::kRows);
                    const float v1 = (row + 1.0f) / static_cast<float>(AuthenticBitmapFont::kRows);
                    drawQuadNdc(font.srv.get(),
                                vt.toPxX(curX), py, adv * vt.scale, ph,
                                font.glyphMinU[idx], v0, font.glyphMaxU[idx], v1,
                                r, g, b, a);
                }
                curX += adv;
            }
        };
        auto wrapMenuText = [](const AuthenticBitmapFont& font,
                               std::string_view text,
                               float maxWidthPx,
                               float bottomMaxWidthPx,
                               std::size_t bottomLineStartIdx,
                               std::size_t maxLines,
                               float scaleMul = 1.0f) -> std::vector<std::string> {
            std::vector<std::string> out;
            if (text.empty() || maxLines == 0u || maxWidthPx <= 8.0f) return out;
            std::size_t pos = 0u;
            while (pos < text.size() && out.size() < maxLines) {
                while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n')) {
                    ++pos;
                }
                if (pos >= text.size()) break;
                const float limitPx = (out.size() >= bottomLineStartIdx && bottomMaxWidthPx > 8.0f)
                                          ? bottomMaxWidthPx
                                          : maxWidthPx;
                std::string line;
                while (pos < text.size()) {
                    if (text[pos] == '\n' || text[pos] == '\r') {
                        ++pos;
                        break;
                    }
                    std::size_t wordEnd = pos;
                    while (wordEnd < text.size() && text[wordEnd] != ' ' && text[wordEnd] != '\t' &&
                           text[wordEnd] != '\r' && text[wordEnd] != '\n') {
                        ++wordEnd;
                    }
                    const std::string_view word = text.substr(pos, wordEnd - pos);
                    std::string cand = line.empty() ? std::string(word) : (line + " " + std::string(word));
                    if (font.measureWidth(cand) * scaleMul <= limitPx || line.empty()) {
                        line = std::move(cand);
                        pos = wordEnd;
                        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
                    } else {
                        break;
                    }
                }
                if (!line.empty()) out.push_back(std::move(line));
            }
            return out;
        };

        const AuthenticBitmapFont& fTitle = font25_.isLoaded() ? font25_ : (font16_.isLoaded() ? font16_ : fontInfo14_);
        const AuthenticBitmapFont& fBody = fontInfo14_.isLoaded() ? fontInfo14_ : (font12_.isLoaded() ? font12_ : font11_);
        const AuthenticBitmapFont& fSmall = font12_.isLoaded() ? font12_ : (font11_.isLoaded() ? font11_ : fBody);
        const AuthenticBitmapFont& fDlg = fontAliased12_.isLoaded() ? fontAliased12_ : fSmall;
        const AuthenticBitmapFont& fSub = font16_.isLoaded() ? font16_ : fBody;
        const AuthenticBitmapFont& fTiny = font11_.isLoaded() ? font11_ : fSmall;
        const AuthenticBitmapFont& fDark12 = fontDark12_.isLoaded() ? fontDark12_ : fSmall;

        auto resolveDinoPicKey = [&](std::string_view speciesName) -> std::string {
            const std::string low = detail::toLowerAscii(speciesName);
            if (low.empty()) return {};
            auto tryStem = [&](std::string_view stem) -> std::string {
                const std::string key = std::string("dino:") + std::string(stem);
                return hasKey(key) ? key : std::string{};
            };
            if (low.find("gastonia") != std::string::npos) return tryStem("gastonia");
            if (low.find("iguan") != std::string::npos) return tryStem("iguanadon");
            if (low.find("lambe") != std::string::npos) return tryStem("lambeosaurus");
            if (low.find("quetz") != std::string::npos) return tryStem("quetzalcoatlus");
            if (low.find("styr") != std::string::npos) return tryStem("styrachosaurus");
            if (low.find("t-rex") != std::string::npos || low.find("t_rex") != std::string::npos ||
                low.find("trex") != std::string::npos || low.find("tyrann") != std::string::npos) return tryStem("trex");
            if (low.find("tricer") != std::string::npos) return tryStem("triceratops");
            if (low.find("trood") != std::string::npos) return tryStem("troodon");
            if (low.find("utahraptor") != std::string::npos || low.find("raptor") != std::string::npos) {
                std::string k = tryStem("utahraptor");
                return k.empty() ? tryStem("utah") : k;
            }
            if (low.find("utah") != std::string::npos) return tryStem("utah");
            return {};
        };

        // Authentic screens.scr:dinopedia / SLayoutDinopedia (0x00490AC1, 0x00490D73, 0x0049116E).
        auto drawTrophyKioskPage = [&](const TrophyKioskState& ks) {
            // Black matte outside centered 640x480 canvas.
            if (vt.offsetX > 0.5f) {
                drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, vt.offsetX, viewportH,
                            0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
                drawQuadNdc(whiteSrv_.get(), vt.offsetX + 640.0f * vt.scale, 0.0f,
                            viewportW - (vt.offsetX + 640.0f * vt.scale), viewportH,
                            0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            }
            if (vt.offsetY > 0.5f) {
                drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, viewportW, vt.offsetY,
                            0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
                drawQuadNdc(whiteSrv_.get(), 0.0f, vt.offsetY + 480.0f * vt.scale,
                            viewportW, viewportH - (vt.offsetY + 480.0f * vt.scale),
                            0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            }
            drawImg("main_menu:pp_background", 0.0f, 0.0f);
            drawImg("main_menu:pp_screen_01", 33.0f, 106.0f);
            drawImg("dinopedia_screen:info_bg", 33.0f, 153.0f);
            drawImg("main_menu:pp_screen_03", 33.0f, 448.0f);

            // Header species title: rect (0x22, 0x66, 0x244, 0x66) = (34, 102, 580, 102) in f_25.
            const std::string title = ks.speciesName.empty() ? std::string("Trophy Room") : ks.speciesName;
            drawText(fTitle, title, 307.0f, 108.0f, true, 0.88f);

            // "Current Trophies" at (0x6C, 0xB9) = (108, 185) in f_16.
            drawText(fSub, "Current Trophies", 108.0f, 185.0f, false, 0.92f);

            // MALE row (sub_00490D73): star at (62, 220), "MALE:" right-aligned to 137,
            // "%d /" right-aligned to 195, "%d lbs." right-aligned to 282 at y=225 in f_info_14.
            drawImg(ks.hasMaleTrophy ? "choose_mission:big_star_hi" : "choose_mission:big_star_lo",
                    62.0f, 220.0f);
            auto drawRightInfo14 = [&](std::string_view s, float rightX, float y) {
                const float sc = 0.88f;
                const float w = fBody.measureWidth(s) * sc;
                drawText(fBody, s, rightX - w, y, false, sc);
            };
            drawRightInfo14("MALE:", 137.0f, 225.0f);
            if (ks.maleMaxWeight > 0 || ks.maleBestWeight > 0) {
                drawRightInfo14(std::to_string(ks.maleBestWeight) + " /", 195.0f, 225.0f);
                drawRightInfo14(std::to_string(ks.maleMaxWeight) + " lbs.", 282.0f, 225.0f);
            } else {
                drawRightInfo14("0 lbs.", 282.0f, 225.0f);
            }

            // FEMALE row (sub_0049116E): star at (62, 265), "FEMALE:" right-aligned to 137,
            // "%d /" right-aligned to 195, "%d lbs." right-aligned to 282 at y=270 in f_info_14.
            drawImg(ks.hasFemaleTrophy ? "choose_mission:big_star_hi" : "choose_mission:big_star_lo",
                    62.0f, 265.0f);
            drawRightInfo14("FEMALE:", 137.0f, 270.0f);
            if (ks.femaleMaxWeight > 0 || ks.femaleBestWeight > 0) {
                drawRightInfo14(std::to_string(ks.femaleBestWeight) + " /", 195.0f, 270.0f);
                drawRightInfo14(std::to_string(ks.femaleMaxWeight) + " lbs.", 282.0f, 270.0f);
            } else {
                drawRightInfo14("0 lbs.", 282.0f, 270.0f);
            }

            // Preview image at (0x129, 0xAA) = (297, 170) inside info_bg preview window.
            const std::string picKey = resolveDinoPicKey(title);
            if (!picKey.empty()) {
                drawImg(picKey, 297.0f, 170.0f, 284.0f, 145.0f);
            }

            // Description text wrapped in (0x3C, 0x145, 0x244, 0x19A) = (60, 325, 580, 410) in f_11.
            if (!ks.description.empty()) {
                const auto lines = wrapMenuText(fTiny, ks.description, 520.0f, 520.0f, 0u, 6u, 1.0f);
                float dy = 325.0f;
                for (const auto& ln : lines) {
                    if (dy > 402.0f) break;
                    drawText(fTiny, ln, 60.0f, dy, false, 1.0f);
                    dy += 14.0f;
                }
            }

            // Bottom prompt: "Click to continue" centered in (112, 426, 522, 426) in f_dark_12.
            drawText(fDark12, "Click to continue", 317.0f, 426.0f, true, 1.0f);
        };

        // screens.scr trophydialog / missioncompletedialog. The trophy string
        // is assembled at 0x450A03..450B06, including the optional cash amount.
        const bool tsuVisibleNow = (mappingDeviceOpen_ || tsuDeviceRise01_ > 0.01f) && !missionOverDialogOpen_;
        if (trophyKiosk_.open && !menu.isPauseMenuOpen() && !menu.isSettingsOpen()) {
            drawTrophyKioskPage(trophyKiosk_);
            if (drawSoftwareCursor_ && cursorSrv_ && hasMousePos_) {
                drawQuadNdc(cursorSrv_.get(), mouseX_, mouseY_,
                            cursorW_ * vt.scale, cursorH_ * vt.scale,
                            0.0f, 0.0f, 1.0f, 1.0f);
            }
            return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
        }
        if (!trophyGalleryMode_) {
            trophyPrizeDialogLatched_ = false;
            trophyPrizeDialogElapsedSec_ = 0.0;
            trophyPrizeDialogStartTickMs_ = 0u;
        } else if (!trophyPrizeDialogLatched_) {
            trophyPrizeDialogLatched_ = true;
            trophyPrizeDialogStartTickMs_ = GetTickCount64();
            trophyPrizeDialogElapsedSec_ = 0.0;
        } else {
            trophyPrizeDialogElapsedSec_ =
                static_cast<double>(GetTickCount64() - trophyPrizeDialogStartTickMs_) / 1000.0;
        }
        const bool trophySignOverlay = (trophyGalleryMode_ && trophySignPrompt_.active &&
                                        !menu.isPauseMenuOpen() && !menu.isSettingsOpen());
        // PrimalPrey.exe TrophyRoomMapBehavior::vfunc_03 (0x00479A5D) -> screens.scr:prizedialog
        // displayed for 5000 ms (0x0046F96B: 0x1388) on entering Trophy Room.
        const bool trophyPrizeOverlay = (trophyGalleryMode_ && !trophySignOverlay &&
                                         trophyPrizeDialogLatched_ &&
                                         trophyPrizeDialogElapsedSec_ >= 0.0 &&
                                         trophyPrizeDialogElapsedSec_ < 5.0 &&
                                         !menu.isPauseMenuOpen() && !menu.isSettingsOpen());
        bool fieldInfoOverlay = false;
        if (fieldInfoPopup_.active) {
            const double elapsedSec =
                static_cast<double>(GetTickCount64() - fieldInfoPopup_.startTickMs) / 1000.0;
            if (elapsedSec >= 0.0 && elapsedSec < fieldInfoPopup_.durationSec &&
                menu.isInLiveHunt() && !menu.isPauseMenuOpen() && !menu.isSettingsOpen() && !missionOverDialogOpen_) {
                fieldInfoOverlay = true;
            } else if (elapsedSec >= fieldInfoPopup_.durationSec || !menu.isInLiveHunt()) {
                fieldInfoPopup_.active = false;
            }
        }
        const bool hudTelemetryOverlay = (menu.isInLiveHunt() && !trophyGalleryMode_ &&
                                          !menu.isPauseMenuOpen() && !menu.isSettingsOpen() && !missionOverDialogOpen_ &&
                                          (fieldHudTelemetry_.timeRemainingSec >= 0.0 ||
                                           !fieldHudTelemetry_.callBoxSpecies.empty() ||
                                           !fieldHudTelemetry_.binocSpottedText.empty()));
        const bool tsuOnlyOverlay = (fieldDialog == nullptr &&
                                     (tsuVisibleNow || missionOverDialogOpen_ || trophySignOverlay || trophyPrizeOverlay || fieldInfoOverlay || hudTelemetryOverlay) &&
                                     (menu.isInLiveHunt() || trophyGalleryMode_) && !menu.isPauseMenuOpen() && !menu.isSettingsOpen());
        if (fieldDialog || tsuOnlyOverlay || missionOverDialogOpen_) {
            if (hudTelemetryOverlay) {
                if (fieldHudTelemetry_.timeRemainingSec >= 0.0) {
                    // Authentic screens.scr:hudtime (0x00421BEA): group(0, yb - 50, 200, yb - 25)
                    const int totalSec = static_cast<int>(std::ceil(fieldHudTelemetry_.timeRemainingSec));
                    const int mins = totalSec / 60;
                    const int secs = totalSec % 60;
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), " Time left: %d:%02d", mins, secs);
                    drawText(fDlg, buf, 10.0f, 430.0f, false);
                }
                if (!fieldHudTelemetry_.callBoxSpecies.empty()) {
                    // Authentic screens.scr:hudcallbox (0x00421DC2): group(0, yb - 80, 200, yb - 60)
                    drawText(fDlg, fieldHudTelemetry_.callBoxSpecies, 10.0f, 400.0f, false);
                }
                if (!fieldHudTelemetry_.binocSpottedText.empty()) {
                    // Authentic screens.scr:hiresbinoc (0x00421D65): bstring(binoculardino, 15, 30, ...)
                    drawText(fDlg, fieldHudTelemetry_.binocSpottedText, 15.0f, 30.0f, false);
                }
                if (fieldDialog == nullptr && !tsuVisibleNow && !fieldInfoOverlay) {
                    return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
                }
            }
            if (fieldInfoOverlay && !trophyGalleryMode_ && !missionOverDialogOpen_) {
                if (fieldInfoPopup_.bannerOnly) {
                    // Authentic screens.scr:cantclaimthat: group(0, yb - 65, 500, yb - 45) -> y = 415
                    drawText(fDlg, fieldInfoPopup_.line1, 15.0f, 415.0f, false);
                } else {
                    // Authentic screens.scr:visiondialog / noitemdialog / canttakedialog:
                    //   img("in_game:dialog_bg", 15, yb - 200) -> (15, 280)
                    //   bstring(title, 25, yb - 198, ...), line1 at yb - 178, line2 at yb - 158
                    drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                    drawText(fSmall, fieldInfoPopup_.title, 25.0f, 282.0f, false);
                    if (!fieldInfoPopup_.line1.empty()) {
                        drawText(fSmall, fieldInfoPopup_.line1, 25.0f, 302.0f, false);
                    }
                    if (!fieldInfoPopup_.line2.empty()) {
                        drawText(fSmall, fieldInfoPopup_.line2, 25.0f, 322.0f, false);
                    }
                }
                if (fieldDialog == nullptr && !tsuVisibleNow) {
                    return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
                }
            }
            if (trophyPrizeOverlay) {
                // Authentic screens.scr:prizedialog (lines 502..504):
                //   img("in_game:dialog_bg", 15, yb - 200) -> (15, 280)
                //   bstring("Hall of Masters", 25, yb - 198, 143, yb - 60, "font:f_aliased_12")
                //   bstring("Welcome to the Primal Prey Trophy Room", 25, yb - 178, 250, yb - 60, "font:f_aliased_12")
                drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                drawText(fDlg, "Hall of Masters", 25.0f, 282.0f, false);
                const auto prizeLines = wrapMenuText(
                    fDlg, "Welcome to the Primal Prey Trophy Room", 225.0f, 225.0f, 99u, 4u, 1.0f);
                float py = 302.0f;
                for (const auto& pl : prizeLines) {
                    drawText(fDlg, pl, 25.0f, py, false);
                    py += 16.0f;
                }
                return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
            }
            if (trophySignOverlay) {
                // Authentic screens.scr:trophyroominfo (lines 508..516):
                //   img("in_game:dialog_bg", 15, yb - 200) -> (15, 280)
                //   string(trophydinoname, 25, yb - 197, "font:f_12") -> (25, 283)
                //   string(maledinoinfo, 25, yb - 168, "font:f_12") -> (25, 312)
                //   string(femaledinoinfo, 25, yb - 153, "font:f_12") -> (25, 327)
                //   string("Press Q to see the kiosk", 25, yb - 125, "font:f_12") -> (25, 355)
                drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                drawText(fSmall, trophySignPrompt_.speciesName, 25.0f, 283.0f, false);
                drawText(fSmall, trophySignPrompt_.maleInfo, 25.0f, 312.0f, false);
                drawText(fSmall, trophySignPrompt_.femaleInfo, 25.0f, 327.0f, false);
                drawText(fSmall, "Press Q to see the kiosk", 25.0f, 355.0f, false);
                return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
            }
            if (missionOverDialogOpen_) {
                // Modal dark veil behind centered screens.scr:windialog / losedialog / deathdialog (PrimalPrey.exe 0x00436837=0.80f).
                const float veilAlpha = (missionOverDialogKind_ == MissionOverDialogKind::Win) ? 0.80f : 0.65f;
                if (whiteSrv_) {
                    drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, viewportW, viewportH, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, veilAlpha);
                }
                drawImg("in_game:dialog_bg", 320.0f - 121.0f, 240.0f - 57.0f);
                drawText(fDlg, "Mission Over", 320.0f, 240.0f - 55.0f, true);
                if (missionOverDialogKind_ == MissionOverDialogKind::Win) {
                    // Exact screens.scr:windialog (PrimalPrey.exe 0x00436888).
                    drawText(fDlg, "Mission complete, you earned", 320.0f, 240.0f - 38.0f, true);
                    if (!missionOverDetail_.empty()) {
                        drawText(fDlg, missionOverDetail_, 320.0f, 240.0f - 22.0f, true);
                    }
                } else if (missionOverDialogKind_ == MissionOverDialogKind::LoseIncomplete || missionOverIncomplete_) {
                    // Exact screens.scr:losedialog (STimePortal::vfunc_24 @ 0x004CD53B, verified live).
                    drawText(fDlg, "Mission incomplete.", 320.0f, 240.0f - 38.0f, true);
                    drawText(fDlg, "No payment collected.", 320.0f, 240.0f - 22.0f, true);
                } else {
                    // Exact screens.scr:deathdialog (0x00472049) vs deathnoweapdialog (0x00472016).
                    drawText(fDlg, "You have been killed.", 320.0f, 240.0f - 38.0f, true);
                    if (!missionOverDetail_.empty()) {
                        drawText(fDlg, "You have lost your", 320.0f, 240.0f - 22.0f, true);
                        drawText(fDlg, missionOverDetail_, 320.0f, 240.0f - 6.0f, true);
                    }
                }
                drawText(fDlg, "Click OK to exit", 320.0f, 240.0f + 10.0f, true);
                const bool hiOk = false;
                drawImg(hiOk ? "in_game:button_down" : "in_game:button_up",
                        320.0f - 39.0f, 240.0f + 32.0f);
                drawText(fDlg, "OK", 320.0f, 240.0f + 35.0f, true);
                return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
            }
            if (fieldDialog) {
            const auto& sim = *fieldDialog;
            if (sim.inspectingDownedAnimal) {
                const char* sex = sim.inspectedSex == TargetSex::Female ? "Female " :
                                  sim.inspectedSex == TargetSex::Male ? "Male " : "";
                const auto label = sex + formatSpeciesDisplayName(sim.inspectedSpecies);
                auto weight = std::to_string(static_cast<int>(sim.inspectedWeightLbs)) + " lbs";
                if (sim.inspectedReward > 0) weight += " $" + std::to_string(sim.inspectedReward);
                // Original in-game dialogs (trophydialog stats included) sit in the authentic
                // in_game:dialog_bg green CRT monitor box (scanlines + bright side rails),
                // placed at screens.scr (15, yb - 200) like missioncompletedialog.
                drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                drawText(fDlg, label, 25.0f, 282.0f, false);
                drawText(fDlg, weight, 25.0f, 302.0f, false);
                drawText(fDlg, "Use the claim button (Q)", 25.0f, 318.0f, false);
                drawText(fDlg, "to take this dino", 25.0f, 334.0f, false);
            } else if (sim.showPortalPrompt) {
                drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                drawText(fDlg, "Exit Mission", 25.0f, 282.0f, false);
                drawText(fDlg, "Walk into the time portal", 25.0f, 302.0f, false);
                drawText(fDlg, "when you have completed", 25.0f, 318.0f, false);
                drawText(fDlg, "your mission.", 25.0f, 334.0f, false);
            } else if (sim.extractionReady) {
                if (!extractionBannerLatched_ || sim.elapsedSeconds < extractionBannerStartSec_) {
                    extractionBannerLatched_ = true;
                    extractionBannerStartSec_ = sim.elapsedSeconds;
                }
                constexpr double kExtractionBannerDurationSec = 5.0; // PrimalPrey.exe 0x0046F96B: 0x1388 ms
                if ((sim.elapsedSeconds - extractionBannerStartSec_) <= kExtractionBannerDurationSec) {
                    drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                    drawText(fDlg, "Mission ended", 25.0f, 282.0f, false);
                    drawText(fDlg, "Enter the portal to return home.", 25.0f, 302.0f, false);
                }
            } else {
                extractionBannerLatched_ = false;
                extractionBannerStartSec_ = 0.0;
            }
            }
            if (!tsuEditorOverlayLines_.empty() && !menu.isPauseMenuOpen() && !menu.isSettingsOpen() && !missionOverDialogOpen_) {
                const float boxW = 294.0f;
                const float lineH = 10.5f;
                const float boxH = 10.0f + static_cast<float>(tsuEditorOverlayLines_.size()) * lineH;
                const float px0 = std::round(vt.toPxX(6.0f));
                const float py0 = std::round(vt.toPxY(6.0f));
                const float px1 = std::round(vt.toPxX(6.0f + boxW));
                const float py1 = std::round(vt.toPxY(6.0f + boxH));
                drawQuadNdc(whiteSrv_.get(), px0, py0,
                            std::max(1.0f, px1 - px0), std::max(1.0f, py1 - py0),
                            0.0f, 0.0f, 1.0f, 1.0f, 0.02f, 0.07f, 0.04f, 0.86f);
                for (std::size_t li = 0u; li < tsuEditorOverlayLines_.size(); ++li) {
                    const bool sel = (static_cast<int>(li) == tsuEditorHighlightLine_);
                    const float r = sel ? 1.0f : (li == 0u ? 0.55f : 0.84f);
                    const float g = sel ? 0.96f : (li == 0u ? 1.0f : 0.96f);
                    const float b = sel ? 0.30f : (li == 0u ? 0.65f : 0.86f);
                    drawText(fDlg, tsuEditorOverlayLines_[li], 11.0f,
                             10.0f + static_cast<float>(li) * lineH, false, 0.62f, r, g, b, 1.0f);
                }
            }
            // PrimalPrey.exe MapBehaviors::RegularMapBehavior::vfunc_03 (0x00479D3F):
            // shows screens.scr:missionstartdialog automatically at mission start, and Tab toggles missiondialog.
            const bool showMissionStartBox =
                !trophyGalleryMode_ &&
                fieldDialog != nullptr &&
                menu.flow().selectedContract().has_value() &&
                fieldDialog->elapsedSeconds >= 0.0 &&
                fieldDialog->elapsedSeconds < 5.0 && // PrimalPrey.exe 0x0046F96B: 0x1388 = 5000 ms
                !fieldDialog->showPortalPrompt &&
                !fieldDialog->inspectingDownedAnimal &&
                !fieldDialog->extractionReady;
            if ((tabMissionDialogOpen_ || showMissionStartBox) && !missionOverDialogOpen_) {
                // Authentic screens.scr:missionstartdialog (lines 495..497) & missiondialog (349..351):
                //   img("in_game:dialog_bg", 15, yb - 200) -> (15, 280), natural dialog_bg size
                //   bstring("Mission", 25, yb - 198, 143, yb - 60, "font:f_aliased_12") -> (25, 282)
                //   bstring(missionlong, 25, yb - 178, 250, yb - 60, "font:f_aliased_12") -> (25, 302)
                // PrimalPrey.exe missionlong formatter (0x00421772..0x00421991 + 0x004A8F1E):
                //   objective line(s) + "Time: %d:%02d" (0x005EEA0C)
                //   + "Star: %d lbs" (0x005EEA1C) + " %d:%02d" (0x005EEA2C)
                drawImg("in_game:dialog_bg", 15.0f, 280.0f);
                drawText(fDlg, "Mission", 25.0f, 282.0f, false);

                std::string mObj;
                std::int32_t winWeight = 0;
                std::int32_t winTime = 0;
                if (const auto& sc = menu.flow().selectedContract(); sc.has_value()) {
                    mObj = !sc->displayName.empty() ? sc->displayName : sc->objectName;
                    winWeight = sc->winWeight;
                    winTime = sc->winTime;
                    if (catalog != nullptr) {
                        if (const auto* ce = catalog->findContract(sc->objectName)) {
                            if (winWeight <= 0) winWeight = ce->winWeight;
                            if (winTime <= 0) winTime = ce->winTime;
                        }
                    }
                }
                if (fieldDialog && !fieldDialog->missionObjectiveText.empty()) {
                    mObj = fieldDialog->missionObjectiveText;
                } else if (fieldDialog && fieldDialog->extractionReady) {
                    mObj = "Complete, take more trophies for extra earnings.";
                }

                auto fmtMissionClock = [](int totalSec) -> std::string {
                    const int s = std::max(0, totalSec);
                    const int m = s / 60;
                    const int r = s % 60;
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%d:%02d", m, r);
                    return std::string(buf);
                };
                const int elapsedSec =
                    fieldDialog ? static_cast<int>(std::max(0.0, fieldDialog->elapsedSeconds)) : 0;

                float lineY = 302.0f;
                if (!mObj.empty()) {
                    const auto objLines = wrapMenuText(fDlg, mObj, 225.0f, 225.0f, 99u, 3u, 1.0f);
                    for (const auto& ol : objLines) {
                        drawText(fDlg, ol, 25.0f, lineY, false);
                        lineY += 15.0f;
                    }
                }
                drawText(fDlg, "Time: " + fmtMissionClock(elapsedSec), 25.0f, lineY, false);
                lineY += 15.0f;
                if (winWeight > 0 || winTime > 0) {
                    std::string starLine = "Star:";
                    if (winWeight > 0) {
                        starLine += " " + std::to_string(winWeight) + " lbs";
                    }
                    if (winTime > 0) {
                        starLine += " " + fmtMissionClock(winTime);
                    }
                    drawText(fDlg, starLine, 25.0f, lineY, false);
                }
            }
            if (tsuVisibleNow) {
                // Single authentic handheld TSU sprite (tsuDeviceSrv) is rendered smoothly in main.cpp
                // across the entire rise/beam/stow lifecycle so it never duplicates or jumps.
                if (tsuBeamActive_) {
                // Clint 2026-12-23: move Map Key right (and slightly up) so it clears the bottom-HUD ammo
                // counter (bullet icon + reserve count, up to 3 digits) with a clear gap, while staying
                // inside the right screen margin at 16:9 and 21:9.
                // On narrower aspect ratios (e.g. 4:3), clamp inside the right viewport edge and lift
                // above the bottom HUD bar so the key box is never clipped.
                const float kw = 168.0f, kh = 96.0f;
                const float maxRight = vt.toVirtualX(vt.viewportW) - 8.0f;
                float kx = 546.0f;
                float ky = 348.0f;
                if (kx + kw > maxRight) {
                    kx = std::max(8.0f, maxRight - kw);
                    ky = 334.0f;
                }
                if (hasKey("tsu_key")) {
                    drawImg("tsu_key", kx, ky, kw, kh);
                } else {
                    if (whiteSrv_) {
                        drawQuadNdc(whiteSrv_.get(), vt.toPxX(kx), vt.toPxY(ky), vt.toPxW(kw), vt.toPxH(kh),
                                    0.0f, 0.0f, 1.0f, 1.0f, 0.03f, 0.14f, 0.04f, 0.86f);
                        drawQuadNdc(whiteSrv_.get(), vt.toPxX(kx), vt.toPxY(ky), vt.toPxW(kw), vt.toPxH(18.0f),
                                    0.0f, 0.0f, 1.0f, 1.0f, 0.06f, 0.34f, 0.08f, 0.94f);
                        drawQuadNdc(whiteSrv_.get(), vt.toPxX(kx), vt.toPxY(ky), vt.toPxW(2.0f), vt.toPxH(kh),
                                    0.0f, 0.0f, 1.0f, 1.0f, 0.16f, 0.72f, 0.20f, 0.92f);
                        drawQuadNdc(whiteSrv_.get(), vt.toPxX(kx + kw - 2.0f), vt.toPxY(ky), vt.toPxW(2.0f), vt.toPxH(kh),
                                    0.0f, 0.0f, 1.0f, 1.0f, 0.16f, 0.72f, 0.20f, 0.92f);
                    }
                    drawText(fDlg, "Map Key", kx + 8.0f, ky + 2.0f, false, 0.95f, 0.55f, 1.0f, 0.55f, 1.0f);
                    struct KeyRow { const char* label; float r, g, b; };
                    static constexpr KeyRow kRows[4] = {
                        {"Your Position", 0.18f, 0.98f, 0.22f},
                        {"Time Portal",   0.98f, 0.88f, 0.14f},
                        {"Placed Item",   0.22f, 0.54f, 1.00f},
                        {"Tagged Dino",   0.96f, 0.16f, 0.16f},
                    };
                    for (int i = 0; i < 4; ++i) {
                        const float ry = ky + 24.0f + static_cast<float>(i) * 17.5f;
                        if (whiteSrv_) {
                            const float dx = kx + 45.0f;
                            const float dy = ry + 3.5f;
                            drawQuadNdc(whiteSrv_.get(), vt.toPxX(dx + 1.5f), vt.toPxY(dy),
                                        vt.toPxW(5.0f), vt.toPxH(8.0f),
                                        0.0f, 0.0f, 1.0f, 1.0f, kRows[i].r * 0.78f, kRows[i].g * 0.78f, kRows[i].b * 0.78f, 0.96f);
                            drawQuadNdc(whiteSrv_.get(), vt.toPxX(dx), vt.toPxY(dy + 1.5f),
                                        vt.toPxW(8.0f), vt.toPxH(5.0f),
                                        0.0f, 0.0f, 1.0f, 1.0f, kRows[i].r, kRows[i].g, kRows[i].b, 1.0f);
                            drawQuadNdc(whiteSrv_.get(), vt.toPxX(dx + 1.5f), vt.toPxY(dy + 1.5f),
                                        vt.toPxW(5.0f), vt.toPxH(5.0f),
                                        0.0f, 0.0f, 1.0f, 1.0f, kRows[i].r, kRows[i].g, kRows[i].b, 1.0f);
                            drawQuadNdc(whiteSrv_.get(), vt.toPxX(dx + 2.0f), vt.toPxY(dy + 1.5f),
                                        vt.toPxW(2.2f), vt.toPxH(2.2f),
                                        0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.75f);
                        }
                        drawText(fSmall, kRows[i].label, kx + 58.0f, ry, false, 0.92f, 0.44f, 0.98f, 0.46f, 1.0f);
                    }
                }
                }
            }
            return lastRejectedQuads_ == 0u ? S_OK : firstSubmitError_;
        }

        // Uniform-scaled hover button id for authentic _over/_down bitmap button states.
        std::string hoveredBtnId;
        int hoveredBtnIdx = -1;
        if (hasMousePos_) {
            (void)hitTestButton(menu.currentScreen(),
                                menu.isPauseMenuOpen(),
                                menu.isSettingsOpen(),
                                mouseX_,
                                mouseY_,
                                viewportW,
                                viewportH,
                                hoveredBtnId,
                                hoveredBtnIdx,
                                confirmDeleteHunterOpen_,
                                quickExitDialogOpen_);
            if (menu.isSettingsOpen() &&
                menu.settingsTab() == pp::ui::LiveMenuIntegration::SettingsTab::Keys) {
                const detail::VirtualScreenTransform kvt =
                    detail::VirtualScreenTransform::compute(viewportW, viewportH);
                const int krow = pp::keybind::hitTestKeysRow(kvt.toVirtualX(mouseX_), kvt.toVirtualY(mouseY_));
                if (krow >= 0) {
                    hoveredBtnId = "keys_row";
                    hoveredBtnIdx = krow;
                }
            }
        }

        auto finalizeRender = [&]() -> HRESULT {
            // Optional front-end-menu-only CRT glass edge vignette (default OFF to match original 1:1).
            // Never draws on in-game Pause/Emergency Portal/Mission Over overlays, and omits 1px horizontal
            // scanline loops that trigger OLED/LCD pixel-inversion shimmer/flicker or footer banding.
            if (menu.workingSettings().menuCrtFilterEnabled && whiteSrv_ &&
                !menu.isInLiveHunt() && !menu.isPauseMenuOpen() && !missionOverDialogOpen_) {
                const float mx0 = std::round(vt.toPxX(33.0f));
                const float my0 = std::round(vt.toPxY(106.0f));
                const float mx1 = std::round(vt.toPxX(605.0f));
                const float my1 = std::round(vt.toPxY(455.0f));
                const float mw = std::max(1.0f, mx1 - mx0);
                const float mh = std::max(1.0f, my1 - my0);
                const float vigH = std::max(2.0f, mh * 0.015f);
                const float vigW = std::max(2.0f, mw * 0.015f);
                drawQuadNdc(whiteSrv_.get(), mx0, my0, mw, vigH, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.08f);
                drawQuadNdc(whiteSrv_.get(), mx0, my1 - vigH, mw, vigH, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.08f);
                drawQuadNdc(whiteSrv_.get(), mx0, my0, vigW, mh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.07f);
                drawQuadNdc(whiteSrv_.get(), mx1 - vigW, my0, vigW, mh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.07f);
            }
            if (drawSoftwareCursor_ && hasMousePos_ && cursorSrv_) {
                // c_menu.bmp (11x19) arrow tip pixel sits at (0, 1); shift Y by -1*scale so
                // the literal green arrow tip aligns 1:1 with the hit-tested (mouseX_, mouseY_).
                drawQuadNdc(cursorSrv_.get(), mouseX_, mouseY_ - 1.0f * vt.scale,
                            cursorW_ * vt.scale, cursorH_ * vt.scale,
                            0.0f, 0.0f, 1.0f, 1.0f);
            }
            if (lastRejectedQuads_ > 0u) {
                if (!loggedSubmitFailure_) {
                    std::cerr << "[authentic_ui] submitBatch rejected " << lastRejectedQuads_
                              << " quad(s) (submitted=" << lastSubmittedQuads_
                              << ", firstHr=0x" << std::hex << static_cast<unsigned long>(firstSubmitError_)
                              << std::dec << ")\n";
                    loggedSubmitFailure_ = true;
                }
                return FAILED(firstSubmitError_) ? firstSubmitError_ : E_FAIL;
            }
            return S_OK;
        };

        // Draw authentic in-game pause dialog (screens.scr:quickquitdialog) over live 3D world.
        if (menu.isPauseMenuOpen() && !menu.isSettingsOpen()) {
            drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, viewportW, viewportH, 0.0f, 0.0f, 1.0f, 1.0f,
                        0.0f, 0.0f, 0.0f, 0.45f);
            // Keep the green title bar strictly for "Activate Emergency Portal" and place the
            // body lines cleanly below the title bar with balanced vertical spacing.
            drawImg("in_game:dialog_bg", 320.0f - 132.0f, 240.0f - 66.0f, 264.0f, 166.0f);
            drawText(fDlg, "Activate Emergency Portal", 320.0f, 240.0f - 54.0f, true);
            drawText(fDlg, "Activating the Immediate", 320.0f, 240.0f - 23.0f, true);
            drawText(fDlg, "Emergency Exit System", 320.0f, 240.0f - 9.0f, true);
            if (const auto& sc = menu.flow().selectedContract(); sc.has_value()) {
                const int rescueCost = pp::computeRescueCreditCost(
                    sc->rewardCredits, std::max(1, sc->requiredBaseEpisode));
                const std::string penaltyLine = "will cost " + std::to_string(rescueCost) + " Credits.";
                drawText(fDlg, penaltyLine, 320.0f, 240.0f + 5.0f, true);
            }
            drawText(fDlg, "Are you sure?", 320.0f, 240.0f + 19.0f, true);

            const bool hoverPauseBtn =
                mouseDrivenFocus_ ||
                (hoveredBtnId == "exit_hunt" || hoveredBtnId == "resume" ||
                 hoveredBtnId == "pause_options");
            const bool focusYes =
                hoverPauseBtn ? (hoveredBtnId == "exit_hunt") : (menu.focusedIndex() == 0);
            const bool focusNo =
                hoverPauseBtn ? (hoveredBtnId == "resume") : (menu.focusedIndex() == 1);
            const bool focusOpts =
                hoverPauseBtn ? (hoveredBtnId == "pause_options") : (menu.focusedIndex() >= 2);
            drawImg(focusYes ? "in_game:button_down" : "in_game:button_up",
                    320.0f - 100.0f, 240.0f + 36.0f);
            drawText(fDlg, "Yes", 320.0f - 62.0f + 1.0f, 240.0f + 39.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
            drawText(fDlg, "Yes", 320.0f - 62.0f, 240.0f + 39.0f, true);
            drawImg(focusNo ? "in_game:button_down" : "in_game:button_up",
                    320.0f + 25.0f, 240.0f + 36.0f);
            drawText(fDlg, "No", 320.0f + 63.0f + 1.0f, 240.0f + 39.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
            drawText(fDlg, "No", 320.0f + 63.0f, 240.0f + 39.0f, true);
            drawImg(focusOpts ? "in_game:button_down" : "in_game:button_up",
                    320.0f - 38.0f, 240.0f + 68.0f);
            drawText(fDlg, "Options", 320.0f + 1.0f, 240.0f + 71.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
            drawText(fDlg, "Options", 320.0f, 240.0f + 71.0f, true);
            return finalizeRender();
        }

        // Uniform pillarbox/letterbox black matte for non-4:3 windows (never stretch 640x480 art).
        if (vt.offsetX > 0.5f) {
            drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, vt.offsetX, viewportH,
                        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            drawQuadNdc(whiteSrv_.get(), vt.offsetX + 640.0f * vt.scale, 0.0f,
                        viewportW - (vt.offsetX + 640.0f * vt.scale), viewportH,
                        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
        }
        if (vt.offsetY > 0.5f) {
            drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, viewportW, vt.offsetY,
                        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            drawQuadNdc(whiteSrv_.get(), 0.0f, vt.offsetY + 480.0f * vt.scale,
                        viewportW, viewportH - (vt.offsetY + 480.0f * vt.scale),
                        0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
        }

        const auto screen = menu.currentScreen();
        const int focused = menu.focusedIndex();
        const int hovered = menu.hoveredIndex();

        // Common screens.scr chrome shared by main/choosemission/chooseequipment/createhunter/options.
        auto drawCommonChrome = [&](std::string_view centerKey, float centerY = 152.0f) {
            drawImg("main_menu:pp_background", 0.0f, 0.0f);
            drawImg("main_menu:pp_screen_01", 33.0f, 106.0f);
            drawImg(centerKey, 33.0f, centerY);
            drawImg("main_menu:pp_screen_03", 33.0f, 448.0f);
            // Authentic top green status strip directly under screen title on all framed menu screens:
            // Left: NAME: <active hunter> (default "Dino Hunter"), Right: CREDIT: $<credits>.
            const auto& prof = menu.flow().activeProfile();
            const std::string hunterName =
                (prof.has_value() && !prof->name.empty()) ? prof->name : std::string("Dino Hunter");
            const std::int64_t credits = prof.has_value() ? prof->credits : 0;
            const std::string leftStatus = "NAME: " + hunterName;
            const std::string rightStatus = "CREDIT: $" + std::to_string(credits);
            const float statusScale = 0.90f;
            drawText(fSmall, leftStatus, 42.0f, 137.0f, false, statusScale);
            const float rw = fSmall.measureWidth(rightStatus) * statusScale;
            drawText(fSmall, rightStatus, 596.0f - rw, 137.0f, false, statusScale);
        };

        auto drawBasicTextButton = [&](std::string_view label, float vx, float vy, bool isHi) {
            drawImg(isHi ? "dialogs:button_bg_over" : "dialogs:button_bg_lo", vx, vy);
            drawText(fBody, label, vx + 39.0f, vy + 2.0f, true);
        };

        // Dedicated authentic screens.scr:options overlay (also reachable from pause quickquitdialog).
        if (menu.isSettingsOpen()) {
            drawCommonChrome("options_screen:options_bg");
            drawText(fTitle, "Options", 320.0f, 108.0f, true, 0.80f);
            // Options_bg.bmp has baked "GAME SETTINGS" / "KEYS" headers and static
            // left-column labels. Mask the whole panel interior (both columns and the
            // baked headers) with the matching dark green-black fill, then draw the
            // GRAPHICS / AUDIO / CONTROLS / KEYS tab strip in the authentic CRT style.
            // Mask down to y=425 so the bottom tips of the baked column-divider lines
            // do not peek out between the panel interior and the BACK/APPLY footer row.
            drawQuadNdc(whiteSrv_.get(),
                        vt.toPxX(38.0f), vt.toPxY(150.0f), vt.toPxW(562.0f), vt.toPxH(275.0f),
                        0.0f, 0.0f, 1.0f, 1.0f, 0.008f, 0.067f, 0.008f, 1.0f);
            {
                static constexpr const char* kTabLabels[4] = {"GRAPHICS", "AUDIO", "CONTROLS", "KEYS"};
                static constexpr const char* kTabIds[4] = {"settings_tab_graphics", "settings_tab_audio",
                                                          "settings_tab_controls", "settings_tab_keys"};
                const int activeTab = static_cast<int>(menu.settingsTab());
                for (int tb = 0; tb < 4; ++tb) {
                    const float tx = kSettingsTabX0 + static_cast<float>(tb) * kSettingsTabW;
                    const float tw = kSettingsTabW - 4.0f;
                    const bool active = (tb == activeTab);
                    const bool hoverTab = (hoveredBtnId == kTabIds[tb]);
                    // Tab plate: the authentic dialogs button_bg art (lo = idle, over = lit/active),
                    // the same bitmap plates the game's own BACK / APPLY buttons use.
                    const bool lit = active || hoverTab;
                    if (hasKey(lit ? "dialogs:button_bg_over" : "dialogs:button_bg_lo")) {
                        drawImg(lit ? "dialogs:button_bg_over" : "dialogs:button_bg_lo", tx, kSettingsTabY,
                                tw, kSettingsTabH, active ? 1.0f : 0.80f);
                    } else {
                        drawQuadNdc(whiteSrv_.get(),
                                    vt.toPxX(tx), vt.toPxY(kSettingsTabY), vt.toPxW(tw), vt.toPxH(kSettingsTabH),
                                    0.0f, 0.0f, 1.0f, 1.0f,
                                    lit ? 0.05f : 0.015f, lit ? 0.30f : 0.12f, lit ? 0.05f : 0.015f, 1.0f);
                    }
                    drawText(fSmall, kTabLabels[tb], tx + tw * 0.5f, kSettingsTabY + 4.0f, true, 1.0f,
                             active ? 0.92f : 0.50f, 1.0f, active ? 0.80f : 0.45f, 1.0f);
                }
                // Active tab highlight in the authentic CRT green: bright outline, a soft
                // green wash over the plate and a bright underline, so the selected tab
                // reads clearly against the dim idle tabs.
                if (activeTab >= 0 && activeTab < 4) {
                    const float ax = kSettingsTabX0 + static_cast<float>(activeTab) * kSettingsTabW;
                    const float aw = kSettingsTabW - 4.0f;
                    const float ay = kSettingsTabY;
                    const float ah = kSettingsTabH;
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax), vt.toPxY(ay), vt.toPxW(aw), vt.toPxH(ah),
                                0, 0, 1, 1, 0.10f, 0.55f, 0.12f, 0.35f);
                    const float bw = 1.5f;
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax), vt.toPxY(ay), vt.toPxW(aw), vt.toPxH(bw),
                                0, 0, 1, 1, 0.45f, 1.0f, 0.40f, 1.0f);
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax), vt.toPxY(ay + ah - bw), vt.toPxW(aw), vt.toPxH(bw),
                                0, 0, 1, 1, 0.45f, 1.0f, 0.40f, 1.0f);
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax), vt.toPxY(ay), vt.toPxW(bw), vt.toPxH(ah),
                                0, 0, 1, 1, 0.45f, 1.0f, 0.40f, 1.0f);
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax + aw - bw), vt.toPxY(ay), vt.toPxW(bw), vt.toPxH(ah),
                                0, 0, 1, 1, 0.45f, 1.0f, 0.40f, 1.0f);
                    drawQuadNdc(whiteSrv_.get(), vt.toPxX(ax), vt.toPxY(ay + ah + 2.0f), vt.toPxW(aw), vt.toPxH(3.0f),
                                0, 0, 1, 1, 0.40f, 1.0f, 0.35f, 1.0f);
                }
                // Underline strip beneath the tabs, tying them to the panel.
                drawQuadNdc(whiteSrv_.get(), vt.toPxX(kSettingsTabX0), vt.toPxY(kSettingsTabY + kSettingsTabH + 3.0f),
                            vt.toPxW(4.0f * kSettingsTabW - 4.0f), vt.toPxH(1.0f),
                            0, 0, 1, 1, 0.20f, 0.70f, 0.20f, 0.55f);
            }
            const bool keysTab = (menu.settingsTab() == pp::ui::LiveMenuIntegration::SettingsTab::Keys);
            int row = 0;
            std::vector<int> seenItemIndices;
            const float rowStep = settingsRowStep(settingsRowCount_);
            for (const auto& p : uiFallback.primitives) {
                if (p.kind != pp::ui::UiPrimitiveKind::Text || p.itemIndex < 0 || p.text.empty()) {
                    continue;
                }
                if (p.itemId == "apply_settings" || p.itemId == "apply" ||
                    p.itemId == "save_settings" || p.itemId == "back" || p.itemId == "cancel") {
                    continue;
                }
                if (keysTab || row >= settingsRowCount_ ||
                    std::find(seenItemIndices.begin(), seenItemIndices.end(), p.itemIndex) !=
                        seenItemIndices.end()) {
                    continue;
                }
                seenItemIndices.push_back(p.itemIndex);
                const float ry = kSettingsTabRowsTop + static_cast<float>(row) * rowStep;
                const bool isHi = mouseDrivenFocus_
                    ? (hoveredBtnId == "settings_row" && hoveredBtnIdx == row)
                    : (p.focused || focused == row);
                const bool hoverSettingsRow = mouseDrivenFocus_ &&
                    hoveredBtnId == "settings_row" && hoveredBtnIdx >= 0;
                const bool isSelectedNotHovered =
                    hoverSettingsRow && !isHi && (p.focused || focused == row);
                if (isHi && whiteSrv_) {
                    // Crisp, properly aligned CRT green row highlight without horizontally stretching
                    // keys_focused end-cap borders across the full 540px settings row.
                    const float hx = vt.toPxX(48.0f);
                    const float hy = vt.toPxY(ry);
                    const float hw = vt.toPxW(540.0f);
                    const float hh = vt.toPxH(std::max(1.0f, rowStep - 1.0f));
                    const float bw = std::max(1.0f, vt.toPxW(1.0f));
                    drawQuadNdc(whiteSrv_.get(), hx, hy, hw, hh,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.07f, 0.34f, 0.08f, 0.46f);
                    drawQuadNdc(whiteSrv_.get(), hx, hy, hw, bw,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.28f, 0.88f, 0.30f, 0.75f);
                    drawQuadNdc(whiteSrv_.get(), hx, hy + hh - bw, hw, bw,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.28f, 0.88f, 0.30f, 0.75f);
                    drawQuadNdc(whiteSrv_.get(), hx, hy, bw, hh,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.28f, 0.88f, 0.30f, 0.75f);
                    drawQuadNdc(whiteSrv_.get(), hx + hw - bw, hy, bw, hh,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.28f, 0.88f, 0.30f, 0.75f);
                }
                const pp::ui::UiDrawPrimitive* sliderPrim = nullptr;
                for (const auto& sp : uiFallback.primitives) {
                    if (sp.kind == pp::ui::UiPrimitiveKind::SliderBar &&
                        sp.itemIndex == p.itemIndex) {
                        sliderPrim = &sp;
                        break;
                    }
                }
                // Keep text strictly inside the left GAME SETTINGS column and before any slider bar.
                const float barX = kSettingsTabSliderX;
                const float barW = kSettingsTabSliderW;
                const float maxTextW = sliderPrim ? (barX - 52.0f - 10.0f) : 520.0f;
                const float boxVirtH = std::max(1.0f, rowStep - 1.0f);
                const float fontCellH = (fSmall.cellH > 1.0f) ? fSmall.cellH : 17.0f;
                const float textScale = std::min(1.0f, std::max(0.65f, (boxVirtH - 2.0f) / fontCellH));
                std::string label = p.text;
                while (!label.empty() && fSmall.measureWidth(label) * textScale > maxTextW) {
                    label.pop_back();
                }
                const float textPadY = std::max(0.5f, (boxVirtH - fontCellH * textScale) * 0.5f);
                drawText(fSmall,
                         label,
                         52.0f, ry + textPadY, false, textScale,
                         isHi ? 1.0f : 0.85f,
                         isHi ? 1.0f : 0.90f,
                         isHi ? 1.0f : 0.85f,
                         1.0f);
                if (sliderPrim) {
                    const float prog = std::clamp(sliderPrim->progress, 0.0f, 1.0f);
                    const float barY = ry + 3.0f;
                    const float barH = 10.0f;
                    if (hasKey("choose_equipment:green_bar_bg")) {
                        drawImg("choose_equipment:green_bar_bg", barX, barY, barW, barH);
                    } else {
                        drawQuadNdc(whiteSrv_.get(),
                                    vt.toPxX(barX), vt.toPxY(barY), vt.toPxW(barW), vt.toPxH(barH),
                                    0.0f, 0.0f, 1.0f, 1.0f, 0.12f, 0.16f, 0.12f, 0.90f);
                    }
                    if (prog > 0.0f) {
                        const float fillW = barW * prog;
                        if (const TexEntry* fillTe = findTex("choose_equipment:green_bar");
                            fillTe && fillTe->srv) {
                            drawQuadNdc(fillTe->srv.get(),
                                        vt.toPxX(barX), vt.toPxY(barY), vt.toPxW(fillW), vt.toPxH(barH),
                                        0.0f, 0.0f, prog, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
                        } else {
                            drawQuadNdc(whiteSrv_.get(),
                                        vt.toPxX(barX), vt.toPxY(barY), vt.toPxW(fillW), vt.toPxH(barH),
                                        0.0f, 0.0f, 1.0f, 1.0f,
                                        isHi ? 0.90f : 0.55f,
                                        isHi ? 0.77f : 0.73f,
                                        isHi ? 0.38f : 0.43f,
                                        1.0f);
                        }
                    }
                }
                ++row;
            }
            // Authentic KEYS tab grid using the original bitmap font.
            // v1.0.15: click an action, then press a key or mouse button to bind it.
            // Esc cancels. A key already used by another action swaps the two.
            if (keysTab) {
                pp::keybind::ensureLoaded();
                const auto& binds = pp::keybind::liveBindings();
                const auto& ui = pp::keybind::uiState();
                for (int kr = 0; kr < pp::keybind::kKeysRowCount; ++kr) {
                    const int col = kr / pp::keybind::kKeysRowsPerCol;
                    const int rowInCol = kr % pp::keybind::kKeysRowsPerCol;
                    const float ky = pp::keybind::kKeysTop + static_cast<float>(rowInCol) * pp::keybind::kKeysStep;
                    const float kx = pp::keybind::keysColX(col);
                    const bool listening = (ui.listeningRow == kr);
                    const bool hover = (hoveredBtnId == "keys_row" && hoveredBtnIdx == kr);
                    if ((listening || hover) && kr != pp::keybind::kKeysJumpRow) {
                        if (hasKey("options_screen:keys_focused")) {
                            drawImg("options_screen:keys_focused", kx - 8.0f, ky, 262.0f, 18.0f, listening ? 1.0f : 0.75f);
                        }
                    }
                    std::string label;
                    std::string value;
                    if (kr == pp::keybind::kKeysJumpRow) {
                        label = "Jump";
                        value = "Space";
                    } else if (kr == pp::keybind::kKeysResetRow) {
                        label = "Reset Defaults";
                    } else {
                        const auto& info = pp::keybind::actionInfos()[static_cast<std::size_t>(kr)];
                        label = info.label;
                        value = pp::keybind::displayNameForInput(binds.get(info.action));
                    }
                    if (listening) {
                        value = ui.invalidKey ? "That key is locked." : "press new key";
                    }
                    const bool hi = listening || hover;
                    drawText(fSmall, label, kx, ky + 3.0f, false, 1.0f,
                             hi ? 1.0f : 0.88f, hi ? 1.0f : 0.90f, hi ? 0.85f : 0.82f, 1.0f);
                    if (!value.empty()) {
                        drawText(fSmall, value, kx + 130.0f, ky + 3.0f, false, 1.0f,
                                 listening ? 1.0f : 0.72f, listening ? 0.92f : 0.96f, listening ? 0.45f : 0.62f, 1.0f);
                    }
                }
            }
            const bool hoverSettingsFooter = (hoveredBtnId == "back" || hoveredBtnId == "apply");
            drawBasicTextButton("BACK", 33.0f, 425.0f,
                                hoverSettingsFooter ? (hoveredBtnId == "back") : false);
            drawBasicTextButton("APPLY", 527.0f, 425.0f,
                                hoverSettingsFooter ? (hoveredBtnId == "apply") : (focused == -1));
            return finalizeRender();
        }

        switch (screen) {
            case pp::ui::ScreenId::MainMenu: {
                // Exact screens.scr:main + PrimalPrey.exe SLayoutMainScreen (0x00497020, 0x00497C0C).
                drawImg("main_menu:pp_background", 0.0f, 0.0f);
                drawImg("main_menu:pp_screen_01", 33.0f, 106.0f);
                drawImg("main_menu:pp_screen_02", 33.0f, 152.0f);
                drawImg("main_menu:pp_screen_03", 33.0f, 448.0f);
                // screens.scr:main line 72: istring("Welcome To Primal Prey", 320, 120, "font:f_25")
                drawText(fTitle, "Welcome To Primal Prey", 320.0f, 107.0f, true, 0.90f);
                // sub_00497020 (0x004970A0..0x00497195): rect (40, 132, 590, 132) in f_info_14.
                {
                    const auto& prof = menu.flow().activeProfile();
                    const std::string hunterName =
                        (prof.has_value() && !prof->name.empty()) ? prof->name : std::string("Dino Hunter");
                    const std::int64_t credits = prof.has_value() ? prof->credits : 0;
                    const std::string leftStatus = "NAME: " + hunterName;
                    const std::string rightStatus = "CREDIT: $" + std::to_string(credits);
                    const float statusScale = 0.85f;
                    drawText(fBody, leftStatus, 40.0f, 133.0f, false, statusScale);
                    const float rw = fBody.measureWidth(rightStatus) * statusScale;
                    drawText(fBody, rightStatus, 590.0f - rw, 133.0f, false, statusScale);
                }
                static constexpr std::array<std::pair<const char*, float>, 5> kBtns = {{
                    {"hunt", 189.0f},
                    {"newhunter", 181.0f},
                    {"trophy_room", 189.0f},
                    {"options", 189.0f},
                    {"quit", 189.0f},
                }};
                static constexpr std::array<float, 5> kBtnY = {190.0f, 235.0f, 280.0f, 325.0f, 370.0f};
                // Hide the main-menu buttons while quickExitDialogOpen_ is active so they do not bleed
                // through or below the modal dialog.
                if (!quickExitDialogOpen_) {
                    const bool useMouseHover = mouseDrivenFocus_ || !hoveredBtnId.empty();
                    std::string_view activeHintBtn;
                    for (std::size_t i = 0u; i < 5u; ++i) {
                        const bool hi = useMouseHover
                                            ? (hoveredBtnId == kBtns[i].first)
                                            : (focused == static_cast<int>(i));
                        if (hi) {
                            activeHintBtn = kBtns[i].first;
                        }
                        const std::string key = std::string("main_menu:") + kBtns[i].first + (hi ? "_over" : "_up");
                        drawImg(key, kBtns[i].second, kBtnY[i]);
                    }
                    // sub_00497C0C (0x00497C31..0x00497C9E): bottom hover hint line in font:f_dark_12
                    // centered in rect (112, 426, 522, 426).
                    const char* hintText = pp::app::authentic_layout_detail::mainMenuHintForAction(activeHintBtn);
                    if (hintText && hintText[0] != '\0') {
                        drawText(fDark12, hintText, 317.0f, 426.0f, true, 1.0f);
                    }
                }
                if (quickExitDialogOpen_) {
                    // Exact screens.scr:quickexitdialog modal overlay.
                    drawImg("in_game:dialog_bg", 320.0f - 121.0f, 240.0f - 57.0f);
                    drawText(fDlg, "Quit Game Confirmation", 320.0f + 2.0f, 240.0f - 55.0f, true);
                    drawText(fDlg, "Quit Primal Prey?", 320.0f, 240.0f - 12.0f, true);
                    const bool hiYes = (hoveredBtnId == "confirm_exit_yes") ||
                                       (hoveredBtnId != "confirm_exit_no" && modalFocusYes_);
                    const bool hiNo = !hiYes;
                    drawImg(hiYes ? "in_game:button_down" : "in_game:button_up",
                            320.0f - 100.0f, 240.0f + 32.0f);
                    drawText(fDlg, "Yes", 320.0f - 62.0f + 1.0f, 240.0f + 35.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
                    drawText(fDlg, "Yes", 320.0f - 62.0f, 240.0f + 35.0f, true);
                    drawImg(hiNo ? "in_game:button_down" : "in_game:button_up",
                            320.0f + 25.0f, 240.0f + 32.0f);
                    drawText(fDlg, "No", 320.0f + 63.0f + 1.0f, 240.0f + 35.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
                    drawText(fDlg, "No", 320.0f + 63.0f, 240.0f + 35.0f, true);
                }
                break;
            }
            case pp::ui::ScreenId::ContractSelect: {
                // Authentic screens.scr:choosemission layout matching original Primal Prey 1:1.
                drawCommonChrome("choose_mission:mission_bg");
                drawText(fTitle, "Choose Mission", 320.0f, 108.0f, true, 1.0f);

                // Resolve active contract: clicked/selected mission holds across frames
                // (including when moving mouse to NEXT). Compare by objectName, never pointer equality
                // to CareerFlow::selectedContract_ copy.
                const std::string selectedContractObjName =
                    menu.flow().selectedContract().has_value()
                        ? menu.flow().selectedContract()->objectName
                        : std::string{};
                const pp::ui::ContractEntry* activeContract = nullptr;
                int activeRowIdx = -1;
                bool anyRowSelected = !selectedContractObjName.empty();
                if (!selectedContractObjName.empty() && catalog) {
                    activeContract = catalog->findContract(selectedContractObjName);
                }
                if (!activeContract && menu.flow().selectedContract().has_value()) {
                    activeContract = &(*menu.flow().selectedContract());
                }
                {
                    int rowCheck = 0;
                    bool rSawRandom = false;
                    for (const auto& p : uiFallback.primitives) {
                        if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                            p.itemIndex >= 0 && rowCheck < 8 && !p.text.empty() &&
                            !isNavButtonItemId(p.itemId)) {
                            const pp::ui::ContractEntry* rc = nullptr;
                            if (catalog && !p.itemId.empty()) rc = catalog->findContract(p.itemId);
                            if (!rc && catalog && static_cast<std::size_t>(p.itemIndex) < catalog->contracts.size()) {
                                rc = &catalog->contracts[static_cast<std::size_t>(p.itemIndex)];
                            }
                            const bool isRand = (rc && rc->isRandom) ||
                                                (detail::toLowerAscii(p.text) == "random mission");
                            if (isRand) {
                                if (rSawRandom) continue;
                                rSawRandom = true;
                            }
                            const bool matchesSel =
                                (!selectedContractObjName.empty() &&
                                 ((rc && rc->objectName == selectedContractObjName) ||
                                  p.itemId == selectedContractObjName)) ||
                                p.selected;
                            if (matchesSel) {
                                anyRowSelected = true;
                                activeRowIdx = rowCheck;
                                if (rc) activeContract = rc;
                                break;
                            }
                            ++rowCheck;
                        }
                    }
                }
                if (!activeContract && hoveredBtnId == "mission_row" && hoveredBtnIdx >= 0) {
                    int hCheck = 0;
                    bool hSawRandom = false;
                    for (const auto& p : uiFallback.primitives) {
                        if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                            p.itemIndex >= 0 && hCheck < 8 && !p.text.empty() &&
                            !isNavButtonItemId(p.itemId)) {
                            const pp::ui::ContractEntry* hc = nullptr;
                            if (catalog && !p.itemId.empty()) hc = catalog->findContract(p.itemId);
                            if (!hc && catalog && static_cast<std::size_t>(p.itemIndex) < catalog->contracts.size()) {
                                hc = &catalog->contracts[static_cast<std::size_t>(p.itemIndex)];
                            }
                            const bool isRand = (hc && hc->isRandom) ||
                                                (detail::toLowerAscii(p.text) == "random mission");
                            if (isRand) {
                                if (hSawRandom) continue;
                                hSawRandom = true;
                            }
                            if (hCheck == hoveredBtnIdx) {
                                activeRowIdx = hCheck;
                                activeContract = hc;
                                break;
                            }
                            ++hCheck;
                        }
                    }
                }
                if (!activeContract) {
                    int rowIdx = 0;
                    for (const auto& p : uiFallback.primitives) {
                        if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                            p.itemIndex >= 0 && rowIdx < 8 && !p.text.empty() &&
                            !isNavButtonItemId(p.itemId)) {
                            if (p.focused || activeContract == nullptr) {
                                activeRowIdx = rowIdx;
                                if (catalog && !p.itemId.empty()) activeContract = catalog->findContract(p.itemId);
                                if (!activeContract && catalog && static_cast<std::size_t>(p.itemIndex) < catalog->contracts.size()) {
                                    activeContract = &catalog->contracts[static_cast<std::size_t>(p.itemIndex)];
                                }
                                if (p.focused) break;
                            }
                            ++rowIdx;
                        }
                    }
                }
                const int activeEp = std::clamp(menu.selectedEpisodeTab(), 1, 4);
                // Episode strip: "EPISODE: 1 2 3 4" across top of left sidebar (active bright, others dim).
                static constexpr std::array<float, 4> kEpX = {112.0f, 132.0f, 151.0f, 172.0f};
                static constexpr std::array<const char*, 4> kEpKeys = {
                    "choose_mission:e1", "choose_mission:e2", "choose_mission:e3", "choose_mission:e4"
                };
                for (int ei = 0; ei < 4; ++ei) {
                    const bool isCurEp = ((ei + 1) == activeEp);
                    const float epAlpha = isCurEp ? 1.0f : 0.35f;
                    drawImg(kEpKeys[static_cast<std::size_t>(ei)], kEpX[static_cast<std::size_t>(ei)], 154.0f,
                            0.0f, 0.0f, epAlpha);
                }

                // Dynamic mission preview thumbnail (e1_m1..e4_m6, random, trophy).
                std::string previewKey = "preview:e1_m1";
                if (activeContract) {
                    if (activeContract->isTrophyHunt && hasKey("preview:trophy")) {
                        previewKey = "preview:trophy";
                    } else if (activeContract->isRandom && hasKey("preview:random")) {
                        previewKey = "preview:random";
                    } else {
                        int missionInEp = 1;
                        int epSeen = 0;
                        if (catalog) {
                            for (std::size_t ci = 0u; ci < catalog->contracts.size(); ++ci) {
                                const pp::ui::ContractEntry& ce = catalog->contracts[ci];
                                if (ce.requiredBaseEpisode == activeEp && !ce.isRandom && !ce.isTrophyHunt) {
                                    ++epSeen;
                                    if (&ce == activeContract) {
                                        missionInEp = std::clamp(epSeen, 1, 6);
                                        break;
                                    }
                                }
                            }
                        }
                        if (activeRowIdx >= 0 && epSeen == 0) {
                            missionInEp = std::clamp(activeRowIdx + 1, 1, 6);
                        }
                        const std::string cand =
                            "preview:e" + std::to_string(activeEp) + "_m" + std::to_string(missionInEp);
                        if (hasKey(cand)) previewKey = cand;
                    }
                }

                const auto& activeProfile = menu.flow().activeProfile();
                auto isMissionCompleted = [&](std::string_view objName) -> bool {
                    if (!activeProfile.has_value() || objName.empty()) return false;
                    const std::string needle = detail::toLowerAscii(objName);
                    for (const std::string& done : activeProfile->completedMissions) {
                        if (detail::toLowerAscii(done) == needle) return true;
                    }
                    return false;
                };
                auto formatMmSs = [](std::int32_t totalSec) -> std::string {
                    const std::int32_t s = std::max<std::int32_t>(0, totalSec);
                    const std::int32_t m = s / 60;
                    const std::int32_t r = s % 60;
                    return std::to_string(m) + ":" + (r < 10 ? "0" : "") + std::to_string(r);
                };

                // Right panel (x=216..594): matches original Mission Select 1:1.
                if (activeContract) {
                    // Header row: Mission title on left, PAYS: $<amount> on right.
                    const std::string titleStr = activeContract->displayName.substr(0u, 32u);
                    drawText(fBody, titleStr, 220.0f, 159.0f, false, 0.95f);
                    // Matches original binary formatPayString() (0x004AC681..0x004AC752).
                    const std::string paysStr = "PAYS: $" +
                        pp::formatMissionPayString(
                            activeContract->rewardCredits,
                            activeContract->specialKind,
                            activeContract->perTakePayFlag);
                    const float paysW = fBody.measureWidth(paysStr) * 0.95f;
                    drawText(fBody, paysStr, 592.0f - paysW, 159.0f, false, 0.95f);

                    // Middle band left column: 3 stat rows with big star icons (COMPLETED, WEIGHT, TIME).
                    const bool activeDone = isMissionCompleted(activeContract->objectName);
                    const std::string_view starDoneKey =
                        (activeDone && hasKey("choose_mission:big_star_hi"))
                            ? "choose_mission:big_star_hi"
                            : "choose_mission:big_star_lo";
                    const std::string_view starDimKey =
                        hasKey("choose_mission:big_star_lo")
                            ? "choose_mission:big_star_lo"
                            : starDoneKey;

                    std::int32_t bestWeight = 0;
                    std::int32_t bestTime = 0;
                    if (activeProfile.has_value() && !activeContract->objectName.empty()) {
                        const std::string wantKey = detail::toLowerAscii(activeContract->objectName);
                        for (const auto& kv : activeProfile->missionRecords) {
                            if (detail::toLowerAscii(kv.first) == wantKey) {
                                bestWeight = kv.second.bestWeight;
                                bestTime = kv.second.bestTimeSeconds;
                                break;
                            }
                        }
                    }
                    const bool weightGoalMet =
                        activeDone && activeContract->winWeight > 0 && bestWeight >= activeContract->winWeight;
                    const bool timeGoalMet =
                        activeDone && activeContract->winTime > 0 && bestTime > 0 && bestTime <= activeContract->winTime;
                    const std::string_view starWeightKey =
                        (weightGoalMet && hasKey("choose_mission:big_star_hi")) ? "choose_mission:big_star_hi" : starDimKey;
                    const std::string_view starTimeKey =
                        (timeGoalMet && hasKey("choose_mission:big_star_hi")) ? "choose_mission:big_star_hi" : starDimKey;

                    const std::string compVal = activeDone ? "YES" : "NO";
                    const std::string weightVal = std::to_string(std::max<std::int32_t>(0, bestWeight)) +
                                                  " / " + std::to_string(std::max<std::int32_t>(0, activeContract->winWeight));
                    const std::string timeVal = formatMmSs(bestTime) + " / " + formatMmSs(activeContract->winTime);

                    struct StatRowSpec {
                        std::string_view starKey;
                        const char* label;
                        std::string value;
                        float y;
                    };
                    const std::array<StatRowSpec, 3> kStats = {{
                        {starDoneKey,   "COMPLETED", compVal, 198.0f},
                        {starWeightKey, "WEIGHT",    weightVal, 227.0f},
                        {starTimeKey,   "TIME",      timeVal, 256.0f},
                    }};
                    for (const auto& sr : kStats) {
                        if (hasKey(sr.starKey)) {
                            drawImg(sr.starKey, 222.0f, sr.y - 5.0f, 22.0f, 22.0f);
                        }
                        drawText(fSmall, sr.label, 252.0f, sr.y, false, 0.96f);
                        const float vw = fSmall.measureWidth(sr.value) * 0.96f;
                        drawText(fSmall, sr.value, 412.0f - vw, sr.y, false, 0.96f);
                    }

                    // Middle band right column: dinosaur preview image cleanly framed without overlapping stats.
                    if (hasKey(previewKey)) {
                        drawImg(previewKey, 424.0f, 186.0f, 162.0f, 102.0f);
                    }

                    // Bottom band (full width of right panel): full wrapped mission briefing.
                    if (!activeContract->description.empty()) {
                        const auto descLines = wrapMenuText(fSmall, activeContract->description,
                                                            366.0f, 366.0f, 99u, 8u, 0.92f);
                        float dy = 300.0f;
                        for (const auto& dl : descLines) {
                            drawText(fSmall, dl, 220.0f, dy, false, 0.92f);
                            dy += 13.0f;
                        }
                    }
                } else if (hasKey(previewKey)) {
                    drawImg(previewKey, 424.0f, 186.0f, 162.0f, 102.0f);
                }

                // Left mission sidebar (x=39..193, width 154, matching mission_select.bmp & vertical divider):
                // Rows 0..5: "Mission N" + 3 small stars on line 1, mission title on line 2.
                // Row 6: "Random Hunt" + completed count on line 1, "Random Mission" on line 2.
                // Row 7: "Trophy" + 2x5 star grid on line 1, "Trophy Hunt" on line 2.
                int row = 0;
                bool sawRandomRow = false;
                bool sawTrophyRow = false;
                const std::string_view smallHi = hasKey("choose_mission:small_star_hi")
                    ? "choose_mission:small_star_hi" : "choose_mission:small_star_lo";
                const std::string_view smallLo = hasKey("choose_mission:small_star_lo")
                    ? "choose_mission:small_star_lo" : smallHi;

                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && row < 8 && !p.text.empty() &&
                        !isNavButtonItemId(p.itemId)) {
                        const pp::ui::ContractEntry* rowContract = nullptr;
                        if (catalog && !p.itemId.empty()) {
                            rowContract = catalog->findContract(p.itemId);
                        }
                        if (!rowContract && catalog && static_cast<std::size_t>(p.itemIndex) < catalog->contracts.size()) {
                            rowContract = &catalog->contracts[static_cast<std::size_t>(p.itemIndex)];
                        }
                        const bool isTrophyRow = (rowContract && rowContract->isTrophyHunt) ||
                                                 (detail::toLowerAscii(p.text).find("trophy") != std::string::npos);
                        const bool isRandRow = !isTrophyRow &&
                                               ((rowContract && rowContract->isRandom) ||
                                                (detail::toLowerAscii(p.text) == "random mission"));
                        if (isRandRow) {
                            if (sawRandomRow) continue;
                            sawRandomRow = true;
                        }
                        if (isTrophyRow) {
                            sawTrophyRow = true;
                        }
                        const float ry = 180.0f + static_cast<float>(row) * 30.0f;
                        const bool isRowSelectedById =
                            (!selectedContractObjName.empty() &&
                             ((rowContract && rowContract->objectName == selectedContractObjName) ||
                              p.itemId == selectedContractObjName));
                        const bool isRowHighlighted =
                            isRowSelectedById ||
                            p.selected ||
                            (!anyRowSelected && (p.focused || (activeContract && rowContract && rowContract->objectName == activeContract->objectName))) ||
                            p.hovered ||
                            (hoveredBtnId == "mission_row" && hoveredBtnIdx == row);
                        if (isRowHighlighted) {
                            drawImg("choose_mission:mission_select", 39.0f, ry);
                        }
                        const bool rowDone = rowContract && isMissionCompleted(rowContract->objectName);
                        if (isRandRow) {
                            drawText(fSmall, "Random Hunt", 45.0f, ry + 3.0f, false, 0.90f);
                            const std::string randCount = "0";
                            const float cw = fSmall.measureWidth(randCount) * 0.90f;
                            drawText(fSmall, randCount, 188.0f - cw, ry + 3.0f, false, 0.90f);
                            drawText(fSmall, "Random Mission", 45.0f, ry + 16.0f, false, 0.72f);
                        } else if (isTrophyRow) {
                            drawText(fSmall, "Trophy", 45.0f, ry + 3.0f, false, 0.90f);
                            drawText(fSmall, "Trophy Hunt", 45.0f, ry + 16.0f, false, 0.72f);
                            const std::size_t trophyCount = activeProfile.has_value() ? activeProfile->trophies.size() : 0u;
                            // Original Trophy Hunt: 9 stars, 5 on the top row and 4 centered underneath.
                            for (int ti = 0; ti < 9; ++ti) {
                                const bool topRow = ti < 5;
                                const int col = topRow ? ti : (ti - 5);
                                const float rowX = topRow ? 142.0f : 147.0f;
                                const std::string_view sk = (static_cast<std::size_t>(ti) < trophyCount) ? smallHi : smallLo;
                                if (hasKey(sk)) {
                                    drawImg(sk, rowX + static_cast<float>(col) * 10.0f,
                                            ry + 3.0f + (topRow ? 0.0f : 10.0f), 16.0f, 16.0f);
                                }
                            }
                        } else {
                            const std::string topLine = "Mission " + std::to_string(row + 1);
                            drawText(fSmall, topLine, 45.0f, ry + 3.0f, false, 0.90f);
                            for (int si = 0; si < 3; ++si) {
                                const std::string_view sk = (si == 0 && rowDone) ? smallHi : smallLo;
                                if (hasKey(sk)) {
                                    drawImg(sk, 155.0f + static_cast<float>(si) * 11.0f, ry + 2.0f, 16.0f, 16.0f);
                                }
                            }
                            const std::string subLabel = p.text.substr(0u, 28u);
                            const float subW = fSmall.measureWidth(subLabel);
                            const float maxSubW = 142.0f;
                            const float subScale = (subW > 1.0f)
                                ? std::min(0.72f, std::max(0.58f, maxSubW / subW))
                                : 0.72f;
                            drawText(fSmall, subLabel, 45.0f, ry + 16.0f, false, subScale);
                        }
                        ++row;
                    }
                }
                // If catalog emitted 7 rows (6 missions + Random Hunt), render the 8th Trophy Hunt slot
                // cleanly matching the original left sidebar layout.
                if (!sawTrophyRow && row < 8) {
                    const float ry = 180.0f + static_cast<float>(row) * 30.0f;
                    drawText(fSmall, "Trophy", 45.0f, ry + 3.0f, false, 0.90f, 0.55f, 0.85f, 0.55f, 0.75f);
                    drawText(fSmall, "Trophy Hunt", 45.0f, ry + 16.0f, false, 0.72f, 0.55f, 0.85f, 0.55f, 0.75f);
                    const std::size_t trophyCount = activeProfile.has_value() ? activeProfile->trophies.size() : 0u;
                    // Original Trophy Hunt: 9 stars, 5 on the top row and 4 centered underneath.
                    for (int ti = 0; ti < 9; ++ti) {
                        const bool topRow = ti < 5;
                        const int col = topRow ? ti : (ti - 5);
                        const float rowX = topRow ? 142.0f : 147.0f;
                        const std::string_view sk = (static_cast<std::size_t>(ti) < trophyCount) ? smallHi : smallLo;
                        if (hasKey(sk)) {
                            drawImg(sk, rowX + static_cast<float>(col) * 10.0f,
                                    ry + 3.0f + (topRow ? 0.0f : 10.0f), 16.0f, 16.0f);
                        }
                    }
                }

                const bool hoverContractFooter = (hoveredBtnId == "back" || hoveredBtnId == "next");
                drawBasicTextButton("BACK", 33.0f, 425.0f,
                                    hoverContractFooter ? (hoveredBtnId == "back") : (focused == 99));
                drawBasicTextButton("NEXT", 527.0f, 425.0f,
                                    hoverContractFooter ? (hoveredBtnId == "next") : (focused != 99));
                break;
            }
            case pp::ui::ScreenId::LoadoutStore: {
                // Authentic screens.scr:chooseequipment layout matching original Primal Prey.
                drawCommonChrome("choose_equipment:pp_02_choose_bg");
                drawText(fTitle, (activeLoadoutTab_ == 0) ? "Choose Weapons" : "Choose Equipment",
                         320.0f, 108.0f, true, 0.80f);
                if (activeLoadoutTab_ == 0) {
                    drawImg("choose_equipment:wep_weap_hi", 38.0f, 154.0f);
                } else {
                    drawImg("choose_equipment:wep_equip_hi", 105.0f, 154.0f);
                }
                const auto& profRef = menu.flow().activeProfile();
                int row = 0;
                const pp::ui::UiDrawPrimitive* infoPrim = nullptr;
                int infoCount = 0;
                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty() &&
                        matchesLoadoutTab(catalog, p.itemId, activeLoadoutTab_)) {
                        ++infoCount;
                    }
                }
                const int clampedCursor = (infoCount > 0)
                    ? std::clamp(loadoutCursorRow_, 0, infoCount - 1)
                    : 0;
                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && row < 10 && !p.text.empty() &&
                        matchesLoadoutTab(catalog, p.itemId, activeLoadoutTab_)) {
                        const float ry = 180.0f + static_cast<float>(row) * 24.0f;
                        const pp::ui::StoreItem* rowItem = catalog
                            ? ((activeLoadoutTab_ == 0)
                                ? catalog->findWeapon(p.itemId)
                                : catalog->findEquipment(p.itemId))
                            : nullptr;
                        const bool rowOwned = rowItem && profRef.has_value() &&
                            ((activeLoadoutTab_ == 0)
                                ? (profRef->ownedWeapons.count(rowItem->id) > 0u)
                                : (profRef->ownedEquipment.count(rowItem->id) > 0u));
                        const bool rowEquipped = rowItem && profRef.has_value() &&
                            ((activeLoadoutTab_ == 0)
                                ? profRef->isWeaponEquipped(rowItem->id)
                                : (profRef->equippedEquipmentIds.count(rowItem->id) > 0u));
                        const bool isCursorRow = (!loadoutFocusHunt_ && row == clampedCursor);
                        const char* rowArt = "choose_equipment:equip_bars_bg";
                        if (isCursorRow) {
                            rowArt = "choose_equipment:equip_focused";
                        } else if (rowEquipped || p.selected) {
                            rowArt = "choose_equipment:equip_select";
                        }
                        if (isCursorRow || (!infoPrim && (p.selected || p.focused))) {
                            infoPrim = &p;
                        }
                        drawImg(rowArt, 33.0f, ry);
                        if (rowEquipped) {
                            // Subtle bright-green left accent bar to make equipped items unmistakable.
                            drawQuadNdc(whiteSrv_.get(),
                                        vt.toPxX(34.0f), vt.toPxY(ry + 2.0f),
                                        vt.toPxW(3.5f), vt.toPxH(20.0f),
                                        0.0f, 0.0f, 1.0f, 1.0f, 0.28f, 1.0f, 0.36f, 0.95f);
                        }
                        const bool rowEpLocked = !rowOwned && rowItem && profRef.has_value() &&
                            menu.menu().enforceEpisodeGate() &&
                            !profRef->unlockedEpisode.meets(rowItem->baseEpisode, rowItem->subEpisode);
                        drawText(fSmall, p.text.substr(0u, 19u), 40.0f, ry + 3.0f, false, 0.92f,
                                 rowEpLocked ? 0.62f : (rowEquipped ? 0.85f : 1.0f),
                                 rowEpLocked ? 0.60f : 1.0f,
                                 rowEpLocked ? 0.58f : (rowEquipped ? 0.85f : 1.0f),
                                 1.0f);
                        // Right-aligned EQUIPPED / OWNED / EPISODE %d / $price status tag on every row
                        // (matches original PrimalPrey.exe Choose Equipment strings at 0x1f82c4).
                        if (rowItem) {
                            const std::string tag = rowEquipped
                                ? std::string("EQUIPPED")
                                : (rowOwned
                                    ? std::string("OWNED")
                                    : (rowEpLocked
                                        ? ("EPISODE " + std::to_string(rowItem->baseEpisode))
                                        : ("$" + std::to_string(rowItem->price))));
                            const float tw = fSmall.measureWidth(tag) * 0.88f;
                            if (rowEquipped) {
                                drawText(fSmall, tag, 240.0f - tw, ry + 3.0f, false, 0.88f,
                                         0.35f, 1.0f, 0.42f, 1.0f);
                            } else if (rowEpLocked) {
                                drawText(fSmall, tag, 240.0f - tw, ry + 3.0f, false, 0.88f,
                                         0.72f, 0.64f, 0.52f, 1.0f);
                            } else {
                                drawText(fSmall, tag, 240.0f - tw, ry + 3.0f, false, 0.88f);
                            }
                        }
                        ++row;
                    }
                }
                // Populate the INFORMATION panel for the highlighted/selected weapon or equipment item.
                lastLoadoutInfoItemId_.clear();
                lastLoadoutInfoTab_ = activeLoadoutTab_;
                if (infoPrim) {
                    lastLoadoutInfoItemId_ = infoPrim->itemId;
                    std::string infoTitle = infoPrim->text;
                    std::vector<std::string> equipDescLines;
                    const pp::ui::StoreItem* found = nullptr;
                    if (catalog) {
                        found = (activeLoadoutTab_ == 0)
                            ? catalog->findWeapon(infoPrim->itemId)
                            : catalog->findEquipment(infoPrim->itemId);
                        if (found) {
                            if (!found->displayName.empty()) {
                                infoTitle = found->displayName;
                            }
                            if (!found->description.empty()) {
                                equipDescLines = wrapMenuText(
                                    fSmall, found->description, 314.0f, 228.0f, 4u, 6u, 0.92f);
                            }
                        }
                    }
                    // Centered weapon/item title at top of INFORMATION panel (matches original screenshots).
                    drawText(fBody, infoTitle.substr(0u, 34u), 428.0f, 184.0f, true, 0.98f);

                    // Horizontal green RANGE / POWER / AMMO stat bars on the left of the 3D weapon preview.
                    if (found && activeLoadoutTab_ == 0) {
                        struct BarSpec { const char* label; std::int64_t val; float y; };
                        const std::array<BarSpec, 3> kBars = {{
                            {"RANGE", found->uiRangeBar, 212.0f},
                            {"POWER", found->uiStunBar,  244.0f},
                            {"AMMO",  found->uiAmmoBar,  276.0f},
                        }};
                        for (const auto& b : kBars) {
                            drawText(fSmall, b.label, 270.0f, b.y, false, 0.88f);
                            const float bx = 270.0f;
                            const float by = b.y + 13.0f;
                            const float bw = 66.0f;
                            const float bh = 6.0f;
                            const float frac = std::clamp(static_cast<float>(b.val) / 100.0f, 0.05f, 1.0f);
                            // Authentic choose_equipment:green_bar_bg / green_bar stat bars (UV-clipped).
                            if (hasKey("choose_equipment:green_bar_bg")) {
                                drawImg("choose_equipment:green_bar_bg", bx, by, bw, bh);
                            } else {
                                drawQuadNdc(whiteSrv_.get(),
                                            vt.toPxX(bx), vt.toPxY(by), vt.toPxW(bw), vt.toPxH(bh),
                                            0.0f, 0.0f, 1.0f, 1.0f, 0.04f, 0.16f, 0.04f, 0.90f);
                            }
                            if (const TexEntry* fillTe = findTex("choose_equipment:green_bar");
                                fillTe && fillTe->srv) {
                                drawQuadNdc(fillTe->srv.get(),
                                            vt.toPxX(bx), vt.toPxY(by), vt.toPxW(bw * frac), vt.toPxH(bh),
                                            0.0f, 0.0f, frac, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
                            } else {
                                drawQuadNdc(whiteSrv_.get(),
                                            vt.toPxX(bx), vt.toPxY(by), vt.toPxW(bw * frac), vt.toPxH(bh),
                                            0.0f, 0.0f, 1.0f, 1.0f, 0.18f, 0.88f, 0.22f, 1.0f);
                            }
                        }
                    }

                    // Wrapped description below the 3D preview.
                    if (!equipDescLines.empty()) {
                        float dy = 314.0f;
                        for (const auto& line : equipDescLines) {
                            drawText(fSmall, line, 268.0f, dy, false, 0.92f);
                            dy += 13.0f;
                        }
                    }

                    // Authentic screens.scr:chooseequipment BasicBuyButton at (508, 387).
                    if (found) {
                        const bool owned = profRef.has_value() &&
                            ((activeLoadoutTab_ == 0)
                                ? (profRef->ownedWeapons.count(found->id) > 0u)
                                : (profRef->ownedEquipment.count(found->id) > 0u));
                        const bool equipped = profRef.has_value() &&
                            ((activeLoadoutTab_ == 0)
                                ? profRef->isWeaponEquipped(found->id)
                                : (profRef->equippedEquipmentIds.count(found->id) > 0u));
                        const bool epLocked = !owned && profRef.has_value() &&
                            menu.menu().enforceEpisodeGate() &&
                            !profRef->unlockedEpisode.meets(found->baseEpisode, found->subEpisode);
                        if (epLocked) {
                            // Original PrimalPrey.exe (0x1f81f4): locked-episode items cannot be bought.
                            drawText(fSmall, "You don't own this episode.", 268.0f, 392.0f, false, 0.90f,
                                     0.92f, 0.72f, 0.50f, 1.0f);
                        } else if (!equipped) {
                            drawBasicTextButton(owned ? "EQUIP" : "BUY", 508.0f, 387.0f,
                                                hoveredBtnId == "buy_item");
                        } else if (activeLoadoutTab_ == 1) {
                            // Equipment tab: clearly show equipped status and allow unequipping.
                            drawText(fSmall, "STATUS: EQUIPPED", 268.0f, 392.0f, false, 0.92f,
                                     0.35f, 1.0f, 0.42f, 1.0f);
                            drawBasicTextButton("UNEQUIP", 508.0f, 387.0f,
                                                hoveredBtnId == "buy_item");
                        } else {
                            drawText(fSmall, "STATUS: EQUIPPED", 268.0f, 392.0f, false, 0.92f,
                                     0.35f, 1.0f, 0.42f, 1.0f);
                            drawBasicTextButton("UNEQUIP", 508.0f, 387.0f,
                                                hoveredBtnId == "buy_item");
                        }
                    }
                }
                const bool hoverLoadoutFooter = (hoveredBtnId == "back" || hoveredBtnId == "hunt_now");
                drawBasicTextButton("BACK", 33.0f, 425.0f,
                                    hoverLoadoutFooter ? (hoveredBtnId == "back") : false);
                drawText(fSmall, (activeLoadoutTab_ == 0)
                             ? "Choose any two weapons to take on the hunt."
                             : "Choose any three equipment items to take on the hunt.",
                         320.0f, 430.0f, true, 0.86f, 0.45f, 0.85f, 0.45f, 0.88f);
                drawBasicTextButton("HUNT", 527.0f, 425.0f,
                                    hoverLoadoutFooter ? (hoveredBtnId == "hunt_now")
                                                       : (loadoutFocusHunt_ || focused == -1));
                break;
            }
            case pp::ui::ScreenId::ProfileSelect: {
                // Exact screens.scr:createhunter coordinates.
                drawCommonChrome("create_hunter:pp_02_newhunter");
                drawText(fTitle, "New Hunter", 320.0f, 108.0f, true, 0.80f);
                int row = 0;
                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && row < 8 && !p.text.empty() &&
                        !isNavButtonItemId(p.itemId)) {
                        const float ry = 180.0f + static_cast<float>(row) * 30.0f;
                        const bool isActiveProfileRow =
                            menu.flow().activeProfile().has_value() &&
                            detail::toLowerAscii(p.text) ==
                                detail::toLowerAscii(menu.flow().activeProfile()->name);
                        if (p.focused || p.selected || p.hovered || isActiveProfileRow ||
                            (!confirmDeleteHunterOpen_ && hoveredBtnId == "hunter_row" && hoveredBtnIdx == row)) {
                            drawImg("create_hunter:selected_hunter", 33.0f, ry);
                        }
                        drawText(fBody, p.text.substr(0u, 24u), 40.0f, ry + 5.0f, false);
                        ++row;
                    }
                }
                // Populate right-hand 4x6 Episode/Mission completion star grid & Trophies summary
                // aligned to pp_02_newhunter.bmp (cols 373/435/498/560, rows 202..302, Trophies y=328).
                {
                    static constexpr float kEpColX[4] = {373.0f, 435.0f, 498.0f, 560.0f};
                    static constexpr float kMissionRowY[6] = {202.0f, 222.0f, 242.0f, 262.0f, 282.0f, 302.0f};
                    const auto& profOpt = menu.flow().activeProfile();
                    auto isMissionDone = [&](int ep, int m) -> bool {
                        if (!profOpt.has_value()) return false;
                        const std::string key = "mission" + std::to_string(ep) + std::to_string(m);
                        for (const std::string& cm : profOpt->completedMissions) {
                            if (detail::toLowerAscii(cm) == key) return true;
                        }
                        return false;
                    };
                    for (int ep = 1; ep <= 4; ++ep) {
                        for (int m = 1; m <= 6; ++m) {
                            const bool done = isMissionDone(ep, m);
                            const char* starKey = done ? "choose_mission:small_star_hi" : "choose_mission:small_star_lo";
                            const float cx = kEpColX[ep - 1];
                            const float cy = kMissionRowY[m - 1];
                            for (int s = -1; s <= 1; ++s) {
                                drawImg(starKey, cx + static_cast<float>(s) * 14.0f - 7.0f, cy - 7.0f, 14.0f, 14.0f, done ? 1.0f : 0.75f);
                            }
                        }
                    }
                    if (profOpt.has_value()) {
                        const std::size_t tCount = profOpt->trophies.size();
                        drawText(fSmall, std::to_string(tCount) + (tCount == 1u ? " Claimed" : " Claimed"),
                                 342.0f, 323.0f, false, 0.95f);
                        const std::size_t maxShow = std::min<std::size_t>(tCount, 3u);
                        for (std::size_t ti = 0; ti < maxShow; ++ti) {
                            const auto& tr = profOpt->trophies[ti];
                            std::string line = tr.species;
                            if (tr.weight > 0) {
                                line += " (" + std::to_string(static_cast<int>(tr.weight)) + " lbs)";
                            }
                            drawText(fSmall, line.substr(0u, 32u), 278.0f, 342.0f + static_cast<float>(ti) * 15.0f, false, 0.85f);
                        }
                    }
                }
                const char* delArt = "create_hunter:delete_hunter_up";
                if (confirmDeleteHunterOpen_) {
                    delArt = "create_hunter:delete_hunter_down";
                } else if (hoveredBtnId == "delete_hunter") {
                    delArt = "create_hunter:delete_hunter_over";
                }
                drawImg(delArt, 453.0f, 396.0f);
                drawText(fSmall, "Delete Hunter", 453.0f + 69.0f, 396.0f + 4.0f, true);
                drawBasicTextButton("OK", 527.0f, 425.0f, hoveredBtnId == "ok" || !confirmDeleteHunterOpen_);
                if (confirmDeleteHunterOpen_) {
                    // Exact screens.scr:confirmdeletehunter modal overlay.
                    drawQuadNdc(whiteSrv_.get(), 0.0f, 0.0f, viewportW, viewportH,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.45f);
                    drawImg("in_game:dialog_bg", 320.0f - 121.0f, 240.0f - 57.0f);
                    drawText(fDlg, "Delete hunter Confirmation", 320.0f + 2.0f, 240.0f - 55.0f, true);
                    drawText(fDlg, "Delete Current Hunter?", 320.0f, 240.0f - 12.0f, true);
                    const bool hiYes = (hoveredBtnId == "confirm_delete_yes") ||
                                       (hoveredBtnId != "confirm_delete_no" && modalFocusYes_);
                    const bool hiNo = !hiYes;
                    drawImg(hiYes ? "in_game:button_down" : "in_game:button_up",
                            320.0f - 100.0f, 240.0f + 32.0f);
                    drawText(fDlg, "Yes", 320.0f - 62.0f + 1.0f, 240.0f + 35.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
                    drawText(fDlg, "Yes", 320.0f - 62.0f, 240.0f + 35.0f, true);
                    drawImg(hiNo ? "in_game:button_down" : "in_game:button_up",
                            320.0f + 25.0f, 240.0f + 32.0f);
                    drawText(fDlg, "No", 320.0f + 63.0f + 1.0f, 240.0f + 35.0f + 1.0f, true, 1.0f, 0.0f, 0.0f, 0.0f, 0.85f);
                    drawText(fDlg, "No", 320.0f + 63.0f, 240.0f + 35.0f, true);
                }
                break;
            }
            case pp::ui::ScreenId::HuntBriefing: {
                // Authentic briefing screen using screens.scr chrome + active contract preview thumbnail.
                drawCommonChrome("main_menu:pp_screen_02");
                drawText(fTitle, "Mission Briefing", 320.0f, 114.0f, true, 0.85f);
                const pp::ui::ContractEntry* activeContract =
                    menu.flow().selectedContract().has_value()
                        ? &(*menu.flow().selectedContract())
                        : (catalog && !catalog->contracts.empty() ? &catalog->contracts.front() : nullptr);
                if (activeContract) {
                    const int activeEp = std::clamp(activeContract->requiredBaseEpisode, 1, 4);
                    std::string previewKey = "preview:e1_m1";
                    if (activeContract->isTrophyHunt && hasKey("preview:trophy")) {
                        previewKey = "preview:trophy";
                    } else if (activeContract->isRandom && hasKey("preview:random")) {
                        previewKey = "preview:random";
                    } else {
                        int missionInEp = 1;
                        int epSeen = 0;
                        if (catalog) {
                            for (const auto& ce : catalog->contracts) {
                                if (ce.requiredBaseEpisode == activeEp && !ce.isRandom && !ce.isTrophyHunt) {
                                    ++epSeen;
                                    if (ce.objectName == activeContract->objectName) {
                                        missionInEp = std::clamp(epSeen, 1, 6);
                                        break;
                                    }
                                }
                            }
                        }
                        const std::string cand =
                            "preview:e" + std::to_string(activeEp) + "_m" + std::to_string(missionInEp);
                        if (hasKey(cand)) previewKey = cand;
                    }
                    if (hasKey(previewKey)) {
                        drawImg(previewKey, 376.0f, 178.0f, 224.0f, 128.0f);
                    }
                    drawText(fBody, activeContract->displayName.substr(0u, 34u), 48.0f, 178.0f, false);
                    std::string payLine = "PAY: $" +
                        pp::formatMissionPayString(
                            activeContract->rewardCredits,
                            activeContract->specialKind,
                            activeContract->perTakePayFlag);
                    if (activeContract->winWeight > 0) {
                        payLine += "  WT: " + std::to_string(activeContract->winWeight);
                    }
                    if (activeContract->winTime > 0) {
                        payLine += "  T: " + std::to_string(activeContract->winTime) + "s";
                    }
                    drawText(fSmall, payLine, 48.0f, 200.0f, false);
                }
                float lineY = 228.0f;
                bool focusBack = false;
                bool focusLoadout = false;
                bool focusHunt = false;
                auto isStructuredBriefingLine = [](std::string_view id, std::string_view text) {
                    if (id == "briefing_loadout_line") return true;
                    static constexpr std::string_view kPrefixes[] = {
                        "CREDIT:", "Hunter:", "Zone:", "Time:", "Prize money:",
                        "Primary Weapon:", "Secondary Weapon:", "Target:", "Reward:", "Map:", "Location:"
                    };
                    for (std::string_view prefix : kPrefixes) {
                        if (text.size() >= prefix.size() &&
                            text.compare(0u, prefix.size(), prefix) == 0) {
                            return true;
                        }
                    }
                    return false;
                };
                std::vector<std::string> briefingLines;
                bool prevWasDesc = false;
                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text && !p.text.empty()) {
                        if (p.itemIndex >= 0 && isNavButtonItemId(p.itemId)) {
                            const std::string lowId = detail::toLowerAscii(p.itemId);
                            if (p.focused || p.hovered) {
                                if (lowId == "back" || lowId == "contracts") focusBack = true;
                                else if (lowId == "loadout") focusLoadout = true;
                                else if (lowId == "launch" || lowId == "launch_hunt" ||
                                         lowId == "start_hunt" || lowId == "hunt" ||
                                         lowId == "hunt_now") focusHunt = true;
                            }
                            continue;
                        }
                        if (p.itemId == "active_tooltip_text") {
                            continue;
                        }
                        if (activeContract && p.text == activeContract->displayName) {
                            continue;
                        }
                        if (activeContract &&
                            p.text.size() >= 12u &&
                            p.text.compare(0u, 12u, "Prize money:") == 0) {
                            continue;
                        }
                        const bool structured = isStructuredBriefingLine(p.itemId, p.text);
                        if (!structured && prevWasDesc && !briefingLines.empty()) {
                            briefingLines.back().push_back(' ');
                            briefingLines.back() += p.text;
                        } else {
                            briefingLines.push_back(p.text);
                        }
                        prevWasDesc = !structured;
                    }
                }
                for (const auto& lineText : briefingLines) {
                    if (lineY >= 405.0f) break;
                    std::size_t pos = 0u;
                    while (pos < lineText.size() && lineY < 405.0f) {
                        while (pos < lineText.size() && lineText[pos] == ' ') {
                            ++pos;
                        }
                        if (pos >= lineText.size()) break;
                        const float maxW = (lineY < 312.0f) ? 312.0f : 540.0f;
                        std::size_t bestEnd = pos;
                        std::size_t scan = pos;
                        while (scan < lineText.size()) {
                            std::size_t wordEnd = lineText.find(' ', scan);
                            if (wordEnd == std::string::npos) wordEnd = lineText.size();
                            const std::string_view candidate(lineText.data() + pos, wordEnd - pos);
                            if (bestEnd > pos && fSmall.measureWidth(candidate) > maxW) {
                                break;
                            }
                            bestEnd = wordEnd;
                            if (wordEnd == lineText.size()) break;
                            scan = wordEnd + 1u;
                        }
                        if (bestEnd == pos) {
                            bestEnd = std::min(pos + 1u, lineText.size());
                        }
                        const std::string_view wrappedLine(lineText.data() + pos, bestEnd - pos);
                        drawText(fSmall, wrappedLine, 48.0f, lineY, false, 1.0f,
                                 0.92f, 0.90f, 0.84f, 1.0f);
                        lineY += 16.0f;
                        pos = bestEnd;
                    }
                }
                const bool hoverBriefingFooter =
                    (hoveredBtnId == "back" || hoveredBtnId == "loadout" || hoveredBtnId == "hunt_now");
                const bool hiBack = hoverBriefingFooter ? (hoveredBtnId == "back") : focusBack;
                const bool hiLoadout = hoverBriefingFooter ? (hoveredBtnId == "loadout") : focusLoadout;
                const bool hiHunt = hoverBriefingFooter
                    ? (hoveredBtnId == "hunt_now")
                    : (focusHunt || (!focusBack && !focusLoadout));
                drawBasicTextButton("BACK", 33.0f, 425.0f, hiBack);
                drawBasicTextButton("LOADOUT", 119.0f, 425.0f, hiLoadout);
                drawBasicTextButton("HUNT", 527.0f, 425.0f, hiHunt);
                break;
            }
            case pp::ui::ScreenId::PostHuntSummary: {
                // Authentic post-hunt summary framed with screens.scr:windialog / losedialog dialog_bg.
                drawCommonChrome("main_menu:pp_screen_02");
                const auto& outcome = menu.flow().lastOutcome();
                const std::string titleText = outcome.has_value()
                    ? (outcome->succeeded ? "Mission Complete" : "Mission Failed")
                    : "Mission Over";
                drawText(fTitle, titleText, 320.0f, 114.0f, true, 0.85f);
                drawImg("in_game:dialog_bg", 320.0f - 121.0f, 240.0f - 57.0f);
                drawText(fDlg, "Mission Over", 320.0f, 240.0f - 55.0f, true);
                float lineY = 240.0f - 30.0f;
                auto drawFittedDlgLine = [&](const std::string& text, float y) {
                    const std::string clipped = text.substr(0u, 38u);
                    const float w = fDlg.measureWidth(clipped);
                    const float maxW = 188.0f;
                    const float scale = (w > maxW && w > 1.0f)
                        ? std::clamp(maxW / w, 0.55f, 1.0f)
                        : 1.0f;
                    drawText(fDlg, clipped, 320.0f, y, true, scale);
                };
                if (outcome.has_value()) {
                    if (!outcome->missionObjectName.empty()) {
                        std::string missionLabel = outcome->missionObjectName;
                        bool foundDisplayName = false;
                        if (catalog) {
                            for (const auto& ce : catalog->contracts) {
                                if (ce.objectName == outcome->missionObjectName &&
                                    !ce.displayName.empty()) {
                                    missionLabel = ce.displayName;
                                    foundDisplayName = true;
                                    break;
                                }
                            }
                        }
                        if (!foundDisplayName) {
                            if (const auto& sc = menu.flow().selectedContract();
                                sc.has_value() &&
                                sc->objectName == outcome->missionObjectName &&
                                !sc->displayName.empty()) {
                                missionLabel = sc->displayName;
                            } else if (outcome->trophy.has_value() &&
                                       !outcome->trophy->missionName.empty()) {
                                missionLabel = outcome->trophy->missionName;
                            }
                        }
                        drawFittedDlgLine("Mission: " + missionLabel, lineY);
                        lineY += 14.0f;
                    }
                    drawFittedDlgLine("Prize money: $" + std::to_string(outcome->prizeMoney), lineY);
                    lineY += 14.0f;
                    drawFittedDlgLine("Elapsed: " + std::to_string(outcome->elapsedSeconds) + "s", lineY);
                    lineY += 14.0f;
                    if (!outcome->deathMessage.empty()) {
                        drawFittedDlgLine(outcome->deathMessage, lineY);
                        lineY += 14.0f;
                    }
                    if (const auto& prof = menu.flow().activeProfile(); prof.has_value()) {
                        drawFittedDlgLine("Total earned: $" + std::to_string(prof->totalEarned), lineY);
                        lineY += 14.0f;
                    }
                    if (outcome->trophy.has_value()) {
                        const auto& tr = *outcome->trophy;
                        std::string trophyLine = "Trophy: " + (tr.species.empty() ? std::string("Unknown") : formatSpeciesDisplayName(tr.species));
                        if (!tr.sex.empty() && detail::toLowerAscii(tr.sex) != "unknown") {
                            trophyLine += " (" + tr.sex + ")";
                        }
                        if (tr.weight > 0) {
                            trophyLine += " " + std::to_string(tr.weight) + " lbs";
                        }
                        drawFittedDlgLine(trophyLine, lineY);
                    }
                    if (outcome->succeeded) {
                        drawText(fSmall, pp::ui::kMissionCompleteBonusPrompt,
                                 320.0f, 326.0f, true);
                    }
                } else {
                    drawText(fDlg, "Hunt Complete", 320.0f, 240.0f - 12.0f, true);
                }
                const bool hoverPostHuntFooter = (hoveredBtnId == "back" || hoveredBtnId == "ok");
                drawBasicTextButton("BACK", 33.0f, 425.0f,
                                    hoverPostHuntFooter ? (hoveredBtnId == "back") : false);
                drawBasicTextButton("OK", 527.0f, 425.0f,
                                    hoverPostHuntFooter ? (hoveredBtnId == "ok") : (focused == -1));
                break;
            }
            case pp::ui::ScreenId::Loading: {
                drawCommonChrome("loading_screen:pp_loading_bg", 153.0f);
                drawText(fTitle, "Opening Time Portal", 320.0f, 114.0f, true, 0.85f);
                const pp::ui::ContractEntry* activeContract = nullptr;
                if (menu.flow().selectedContract().has_value()) {
                    if (catalog && !menu.flow().selectedContract()->objectName.empty()) {
                        activeContract = catalog->findContract(menu.flow().selectedContract()->objectName);
                    }
                    if (!activeContract) {
                        activeContract = &(*menu.flow().selectedContract());
                    }
                }
                const auto& activeProfile = menu.flow().activeProfile();
                auto formatMmSsLoad = [](std::int32_t totalSec) -> std::string {
                    const std::int32_t s = std::max<std::int32_t>(0, totalSec);
                    const std::int32_t m = s / 60;
                    const std::int32_t r = s % 60;
                    return std::to_string(m) + ":" + (r < 10 ? "0" : "") + std::to_string(r);
                };
                if (activeContract) {
                    const std::string titleStr = activeContract->displayName.empty()
                        ? activeContract->objectName : activeContract->displayName;
                    drawText(fBody, titleStr, 182.0f, 170.0f, false, 0.92f);
                    drawText(fBody, "$" + pp::formatMissionPayString(activeContract->rewardCredits, activeContract->specialKind, activeContract->perTakePayFlag), 490.0f, 170.0f, false, 0.92f);
                    bool done = false;
                    std::int32_t bestWeight = 0;
                    std::int32_t bestTime = 0;
                    if (activeProfile.has_value() && !activeContract->objectName.empty()) {
                        const std::string needle = detail::toLowerAscii(activeContract->objectName);
                        for (const std::string& cm : activeProfile->completedMissions) {
                            if (detail::toLowerAscii(cm) == needle) { done = true; break; }
                        }
                        for (const auto& kv : activeProfile->missionRecords) {
                            if (detail::toLowerAscii(kv.first) == needle) {
                                bestWeight = kv.second.bestWeight;
                                bestTime = kv.second.bestTimeSeconds;
                                break;
                            }
                        }
                    }
                    const bool weightMet = done && activeContract->winWeight > 0 && bestWeight >= activeContract->winWeight;
                    const bool timeMet = done && activeContract->winTime > 0 && bestTime > 0 && bestTime <= activeContract->winTime;
                    const std::string_view starHi = hasKey("choose_mission:big_star_hi") ? "choose_mission:big_star_hi" : "choose_mission:big_star_lo";
                    const std::string_view starLo = hasKey("choose_mission:big_star_lo") ? "choose_mission:big_star_lo" : starHi;
                    if (hasKey(done ? starHi : starLo)) drawImg(done ? starHi : starLo, 138.0f, 207.0f, 20.0f, 20.0f);
                    if (hasKey(weightMet ? starHi : starLo)) drawImg(weightMet ? starHi : starLo, 138.0f, 232.0f, 20.0f, 20.0f);
                    if (hasKey(timeMet ? starHi : starLo)) drawImg(timeMet ? starHi : starLo, 138.0f, 259.0f, 20.0f, 20.0f);
                    drawText(fSmall, done ? "YES" : "NO", 246.0f, 211.0f, false, 0.94f);
                    drawText(fSmall, std::to_string(std::max<std::int32_t>(0, bestWeight)) + " / " + std::to_string(std::max<std::int32_t>(0, activeContract->winWeight)), 246.0f, 236.0f, false, 0.94f);
                    drawText(fSmall, formatMmSsLoad(bestTime) + " / " + formatMmSsLoad(activeContract->winTime), 246.0f, 263.0f, false, 0.94f);
                    std::string previewKey = "preview:e1_m1";
                    if (activeContract->isTrophyHunt && hasKey("preview:trophy")) {
                        previewKey = "preview:trophy";
                    } else if (activeContract->isRandom && hasKey("preview:random")) {
                        previewKey = "preview:random";
                    } else {
                        const int epNum = std::clamp(activeContract->requiredBaseEpisode, 1, 4);
                        int missionInEp = 1;
                        int epSeen = 0;
                        if (catalog) {
                            for (const auto& ce : catalog->contracts) {
                                if (ce.requiredBaseEpisode == epNum && !ce.isRandom && !ce.isTrophyHunt) {
                                    ++epSeen;
                                    if (detail::toLowerAscii(ce.objectName) == detail::toLowerAscii(activeContract->objectName)) {
                                        missionInEp = std::clamp(epSeen, 1, 6);
                                        break;
                                    }
                                }
                            }
                        }
                        const std::string cand = "preview:e" + std::to_string(epNum) + "_m" + std::to_string(missionInEp);
                        if (hasKey(cand)) previewKey = cand;
                    }
                    if (hasKey(previewKey)) {
                        drawImg(previewKey, 418.0f, 196.0f, 162.0f, 102.0f);
                    }
                }
                if (activeProfile.has_value()) {
                    auto prettyItemName = [&](const std::string& id) -> std::string {
                        if (catalog) {
                            if (const auto* w = catalog->findWeapon(id); w && !w->displayName.empty()) {
                                return w->displayName;
                            }
                            if (const auto* e = catalog->findEquipment(id); e && !e->displayName.empty()) {
                                return e->displayName;
                            }
                        }
                        return id;
                    };
                    float wy = 334.0f;
                    int wShown = 0;
                    for (const std::string& wid : activeProfile->equippedWeaponIds) {
                        if (wShown >= 3) break;
                        drawText(fSmall, prettyItemName(wid), 120.0f, wy, false, 0.84f);
                        wy += 11.0f;
                        ++wShown;
                    }
                    float ey = 334.0f;
                    int eShown = 0;
                    for (const std::string& eid : activeProfile->equippedEquipmentIds) {
                        if (eShown >= 3) break;
                        drawText(fSmall, prettyItemName(eid), 328.0f, ey, false, 0.84f);
                        ey += 11.0f;
                        ++eShown;
                    }
                }
                drawImg("loading_screen:bar", 39.0f, 369.0f);
                break;
            }
            case pp::ui::ScreenId::Dinopedia: {
                // Authentic screens.scr:dinopedia (SLayoutDinopedia, 0x00490AC1).
                TrophyKioskState ks = trophyKiosk_;
                if (ks.speciesName.empty()) {
                    const auto& inspected = menu.inspectedSpecies();
                    if (inspected.has_value()) {
                        ks.speciesName = formatSpeciesDisplayName(inspected->speciesName);
                        ks.description = inspected->description;
                        ks.maleMaxWeight = static_cast<int>((std::max)(inspected->weightLbs.dayMaleMax, inspected->weightLbs.nightMaleMax));
                        ks.femaleMaxWeight = static_cast<int>((std::max)(inspected->weightLbs.dayFemaleMax, inspected->weightLbs.nightFemaleMax));
                    } else {
                        ks.speciesName = "T-Rex";
                    }
                    const auto& prof = menu.flow().activeProfile();
                    if (prof.has_value()) {
                        const std::string wantSp = detail::toLowerAscii(
                            pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(ks.speciesName));
                        for (const auto& tr : prof->trophies) {
                            const std::string trSp = detail::toLowerAscii(
                                pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(tr.species));
                            if (!wantSp.empty() && trSp == wantSp) {
                                const std::string sexLow = detail::toLowerAscii(tr.sex);
                                if (sexLow == "female" || sexLow == "f") {
                                    ks.hasFemaleTrophy = true;
                                    if (tr.weight > ks.femaleBestWeight) ks.femaleBestWeight = tr.weight;
                                } else {
                                    ks.hasMaleTrophy = true;
                                    if (tr.weight > ks.maleBestWeight) ks.maleBestWeight = tr.weight;
                                }
                            }
                        }
                    }
                }
                drawTrophyKioskPage(ks);
                break;
            }
            case pp::ui::ScreenId::Credits: {
                // Exact screens.scr:credits background (33, 152). The original credits_bg BMP
                // already contains the full Sunstorm/ARUSH credits text; only draw fallback
                // text lines when credits_bg is unavailable so nothing overlaps the artwork.
                drawCommonChrome("credits:credits_bg");
                drawText(fTitle, "Credits", 320.0f, 114.0f, true, 0.85f);
                if (!hasKey("credits:credits_bg")) {
                    float cy = 180.0f;
                    int shown = 0;
                    for (const auto& p : uiFallback.primitives) {
                        if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                            p.itemIndex < 0 && !p.text.empty() &&
                            p.itemId != "active_tooltip_text" &&
                            shown < 11 && cy < 406.0f) {
                            drawText(fSmall, p.text.substr(0u, 60u), 320.0f, cy, true, 1.0f,
                                     0.94f, 0.92f, 0.86f, 1.0f);
                            cy += 20.0f;
                            ++shown;
                        }
                    }
                    if (shown == 0) {
                        drawText(fBody, "Primal Prey Native Engine", 320.0f, 220.0f, true);
                        drawText(fSmall, "Clean-room C++ / Direct3D 11 Runtime", 320.0f, 248.0f, true);
                    }
                }
                drawBasicTextButton("BACK", 527.0f, 425.0f, hoveredBtnId == "back" || focused == -1);
                break;
            }
            case pp::ui::ScreenId::TrophyRoom: {
                // Fallback 2D Trophy Kiosk (authentic SLayoutDinopedia) when 3D trophy_gallery.ZON is not loaded.
                TrophyKioskState ks = trophyKiosk_;
                if (ks.speciesName.empty()) {
                    const auto& prof = menu.flow().activeProfile();
                    if (prof.has_value() && !prof->trophies.empty()) {
                        ks.speciesName = formatSpeciesDisplayName(prof->trophies.front().species);
                        const std::string wantSp = detail::toLowerAscii(
                            pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(ks.speciesName));
                        for (const auto& tr : prof->trophies) {
                            const std::string trSp = detail::toLowerAscii(
                                pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(tr.species));
                            if (!wantSp.empty() && trSp == wantSp) {
                                const std::string sexLow = detail::toLowerAscii(tr.sex);
                                if (sexLow == "female" || sexLow == "f") {
                                    ks.hasFemaleTrophy = true;
                                    if (tr.weight > ks.femaleBestWeight) ks.femaleBestWeight = tr.weight;
                                } else {
                                    ks.hasMaleTrophy = true;
                                    if (tr.weight > ks.maleBestWeight) ks.maleBestWeight = tr.weight;
                                }
                            }
                        }
                    } else {
                        ks.speciesName = "Trophy Room";
                        ks.description.clear();
                    }
                }
                drawTrophyKioskPage(ks);
                break;
            }
            default: {
                // Briefing, Options, Post-Hunt Summary rendered on authentic Primal Prey chrome + fonts.
                drawCommonChrome(menu.isSettingsOpen() ? "options_screen:options_bg"
                                                       : "main_menu:pp_screen_02");
                if (!uiFallback.title.empty()) {
                    drawText(fTitle, uiFallback.title, 320.0f, 114.0f, true, 0.85f);
                }
                float lineY = 172.0f;
                for (const auto& p : uiFallback.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text && !p.text.empty() &&
                        p.itemId != "active_tooltip_text" && lineY < 410.0f) {
                        const bool isBtn = (p.focused || p.hovered);
                        drawText(isBtn ? fBody : fSmall,
                                 p.text.substr(0u, 62u),
                                 48.0f, lineY, false, 1.0f,
                                 isBtn ? 1.0f : 0.90f,
                                 isBtn ? 0.92f : 0.88f,
                                 isBtn ? 0.45f : 0.82f,
                                 1.0f);
                        lineY += 18.0f;
                    }
                }
                const bool hoverPostHuntFooter = (hoveredBtnId == "back" || hoveredBtnId == "ok");
                drawBasicTextButton("BACK", 33.0f, 425.0f,
                                    hoverPostHuntFooter ? (hoveredBtnId == "back") : false);
                drawBasicTextButton("OK", 527.0f, 425.0f,
                                    hoverPostHuntFooter ? (hoveredBtnId == "ok") : (focused == -1));
                break;
            }
        }
        return finalizeRender();
    }

    std::uint64_t lastSubmittedQuads() const noexcept { return lastSubmittedQuads_; }
    std::uint64_t lastRejectedQuads() const noexcept { return lastRejectedQuads_; }
    HRESULT lastSubmitError() const noexcept { return firstSubmitError_; }

private:
    struct TexEntry {
        pp::d3d11::ComRef<ID3D11ShaderResourceView> srv;
        std::uint32_t w = 0u;
        std::uint32_t h = 0u;
    };

    void loadKey(std::string_view key,
                 const std::filesystem::path& path,
                 bool magentaKey,
                 IWICImagingFactory* factory) {
        if (!device_ || !std::filesystem::is_regular_file(path)) return;
        TexEntry te{};
        if (loadFullResImageSrv(device_, path, te.srv, false, magentaKey, nullptr, factory, &te.w, &te.h)) {
            textures_[detail::toLowerAscii(key)] = std::move(te);
        }
    }

    bool hasKey(std::string_view key) const {
        return textures_.find(detail::toLowerAscii(key)) != textures_.end();
    }

    const TexEntry* findTex(std::string_view key) const {
        const auto it = textures_.find(detail::toLowerAscii(key));
        return (it != textures_.end()) ? &it->second : nullptr;
    }

    ID3D11Device* device_ = nullptr;
    std::filesystem::path interfaceDir_;
    pp::d3d11::ComRef<ID3D11ShaderResourceView> whiteSrv_;
    pp::d3d11::ComRef<ID3D11ShaderResourceView> cursorSrv_;
    float cursorW_ = 11.0f;
    float cursorH_ = 19.0f;
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    bool hasMousePos_ = false;
    bool mouseDrivenFocus_ = false;
    bool drawSoftwareCursor_ = true;
    int activeLoadoutTab_ = 0;
    int loadoutCursorRow_ = 0;
    bool loadoutFocusHunt_ = false;
    std::string lastLoadoutInfoItemId_;
    int lastLoadoutInfoTab_ = 0;
    bool confirmDeleteHunterOpen_ = false;
    bool quickExitDialogOpen_ = false;
    bool mappingDeviceOpen_ = false;
    float tsuDeviceRise01_ = 0.0f;
    bool tsuBeamActive_ = false;
    std::vector<std::string> tsuEditorOverlayLines_;
    int tsuEditorHighlightLine_ = -1;
    bool extractionBannerLatched_ = false;
    double extractionBannerStartSec_ = 0.0;
    bool tabMissionDialogOpen_ = false;
    bool missionOverDialogOpen_ = false;
    bool missionOverIncomplete_ = false;
    MissionOverDialogKind missionOverDialogKind_ = MissionOverDialogKind::None;
    std::string missionOverDetail_;
    bool modalFocusYes_ = false;
    std::unordered_map<std::string, TexEntry> textures_;
    AuthenticBitmapFont font25_;
    AuthenticBitmapFont font16_;
    AuthenticBitmapFont fontInfo14_;
    AuthenticBitmapFont font12_;
    AuthenticBitmapFont fontDark12_;
    bool trophyGalleryMode_ = false;
    TrophySignPromptState trophySignPrompt_{};
    bool trophyPrizeDialogLatched_ = false;
    double trophyPrizeDialogElapsedSec_ = 0.0;
    std::uint64_t trophyPrizeDialogStartTickMs_ = 0u;
    struct FieldInfoPopupState {
        bool active = false;
        bool bannerOnly = false; // true = screens.scr:cantclaimthat bottom-left text only
        std::string title;
        std::string line1;
        std::string line2;
        std::uint64_t startTickMs = 0u;
        double durationSec = 5.0;
    };
    FieldInfoPopupState fieldInfoPopup_{};
    struct FieldHudTelemetryState {
        double timeRemainingSec = -1.0; // >= 0 on timed missions (screens.scr:hudtime, 0x00421BEA)
        std::string callBoxSpecies;     // non-empty when CallBox active (screens.scr:hudcallbox, 0x00421DC2)
        std::string binocSpottedText;   // non-empty when Binoculars spot a dino (screens.scr:hiresbinoc, 0x00421D65)
    };
    FieldHudTelemetryState fieldHudTelemetry_{};
    TrophyKioskState trophyKiosk_{};
    AuthenticBitmapFont font11_;
    AuthenticBitmapFont fontAliased12_;
    bool ready_ = false;
    std::uint64_t lastSubmittedQuads_ = 0u;
    std::uint64_t lastRejectedQuads_ = 0u;
    HRESULT firstSubmitError_ = S_OK;
    bool loggedSubmitFailure_ = false;
};

#endif // _WIN32 && _WIN64 && PP_HUD_ENABLE_D3D11

} // namespace pp::authentic
