#include "ui/authentic_menu_assets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#endif

namespace pp::ui {

namespace {

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string trimAscii(std::string_view sv) {
    std::size_t start = 0u;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1u]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::uint16_t readU16Le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           (static_cast<std::uint16_t>(p[1]) << 8u);
}

std::uint32_t readU32Le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

std::int32_t readI32Le(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(readU32Le(p));
}

bool readFileBytes(const std::filesystem::path& path, std::vector<std::uint8_t>& out) {
    out.clear();
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) {
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

std::filesystem::path findChildCaseInsensitive(const std::filesystem::path& dir,
                                               std::string_view name) {
    std::error_code ec;
    const std::filesystem::path direct = dir / name;
    if (std::filesystem::exists(direct, ec) && !ec) {
        return direct;
    }
    const std::string target = toLowerAscii(name);
    ec.clear();
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            break;
        }
        const std::string candidate = toLowerAscii(entry.path().filename().string());
        if (candidate == target) {
            return entry.path();
        }
    }
    return {};
}

std::filesystem::path findFileWithStemCaseInsensitive(const std::filesystem::path& dir,
                                                      std::string_view stem) {
    static constexpr std::array<std::string_view, 4> kExts = {
        ".tga", ".bmp", ".jpg", ".png"
    };
    const std::string stemLower = toLowerAscii(stem);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) {
        return {};
    }
    // Fast exact check first.
    for (std::string_view ext : kExts) {
        const std::filesystem::path exact = dir / (std::string(stem) + std::string(ext));
        if (std::filesystem::is_regular_file(exact, ec) && !ec) {
            return exact;
        }
        ec.clear();
    }
    // Case-insensitive directory scan preferring .tga > .bmp > .jpg > .png.
    std::array<std::filesystem::path, 4> matches{};
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec) || ec) {
            ec.clear();
            continue;
        }
        const std::string entryStem = toLowerAscii(entry.path().stem().string());
        if (entryStem != stemLower) {
            continue;
        }
        const std::string entryExt = toLowerAscii(entry.path().extension().string());
        for (std::size_t i = 0u; i < kExts.size(); ++i) {
            if (entryExt == kExts[i]) {
                matches[i] = entry.path();
                break;
            }
        }
    }
    for (const auto& m : matches) {
        if (!m.empty()) {
            return m;
        }
    }
    return {};
}

#if defined(_WIN32)
bool decodeImageWicRgba8(const std::filesystem::path& filePath,
                         DecodedImageRgba8& out) {
    out = {};
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool didInitCo = SUCCEEDED(hrCo);
    // RPC_E_CHANGED_MODE means COM is already initialized on this thread (STA); safe to proceed.
    if (FAILED(hrCo) && hrCo != RPC_E_CHANGED_MODE) {
        return false;
    }

    bool ok = false;
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;

    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        const std::wstring widePath = filePath.wstring();
        hr = factory->CreateDecoderFromFilename(
            widePath.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder);
    }
    if (SUCCEEDED(hr) && decoder) {
        hr = decoder->GetFrame(0, &frame);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = factory->CreateFormatConverter(&converter);
    }
    if (SUCCEEDED(hr) && converter) {
        hr = converter->Initialize(
            frame, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom);
    }
    if (SUCCEEDED(hr) && converter) {
        UINT w = 0u, h = 0u;
        hr = converter->GetSize(&w, &h);
        if (SUCCEEDED(hr) && w > 0u && h > 0u && w <= 8192u && h <= 8192u) {
            const UINT stride = w * 4u;
            const UINT bufSize = stride * h;
            out.width = w;
            out.height = h;
            out.rgba.resize(bufSize);
            hr = converter->CopyPixels(nullptr, stride, bufSize, out.rgba.data());
            if (SUCCEEDED(hr)) {
                ok = true;
            } else {
                out = {};
            }
        }
    }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (didInitCo) CoUninitialize();
    return ok;
}
#endif

} // namespace

float AuthenticBitmapFont::measureText(std::string_view text, float scale) const noexcept {
    if (!valid() || text.empty() || scale <= 0.0f) {
        return 0.0f;
    }
    float width = 0.0f;
    for (unsigned char ch : text) {
        if (ch < 32u || ch > 127u) {
            width += spaceAdvance * scale;
            continue;
        }
        const AuthenticGlyphMetrics& g = glyphs[ch - 32u];
        width += (g.valid ? g.advance : spaceAdvance) * scale;
    }
    return width;
}

std::string mapScreenAssetAliasToRelativeStem(std::string_view aliasKey) {
    const std::string trimmed = trimAscii(aliasKey);
    if (trimmed.empty()) {
        return {};
    }
    const std::size_t colon = trimmed.find(':');
    if (colon == std::string::npos) {
        return trimmed;
    }
    const std::string prefix = toLowerAscii(trimmed.substr(0u, colon));
    std::string rest = trimAscii(trimmed.substr(colon + 1u));
    if (rest.empty()) {
        return {};
    }
    std::replace(rest.begin(), rest.end(), '\\', '/');

    if (prefix == "main_menu") {
        return "main_menu/" + rest;
    }
    if (prefix == "choose_mission") {
        return "choose_mission/" + rest;
    }
    if (prefix == "mission_previews") {
        return "choose_mission/mission_previews/" + rest;
    }
    if (prefix == "choose_equipment") {
        return "choose_equipment/" + rest;
    }
    if (prefix == "create_hunter" || prefix == "new_hunter") {
        // screens.scr references "create_hunter:deletebutton_up" in buttonclasses;
        // actual file on disk is new_hunter/delete_hunter_up.bmp.
        const std::string restLower = toLowerAscii(rest);
        if (restLower == "deletebutton_up") {
            rest = "delete_hunter_up";
        }
        return "new_hunter/" + rest;
    }
    if (prefix == "options_screen" || prefix == "options") {
        return "options/" + rest;
    }
    if (prefix == "dialogs") {
        return "dialogs/" + rest;
    }
    if (prefix == "dinopedia_screen" || prefix == "dinopedia") {
        return "dinopedia/" + rest;
    }
    if (prefix == "dino_pedia_previews" || prefix == "dino_pics") {
        return "dinopedia/dino_pics/" + rest;
    }
    if (prefix == "credits") {
        return "credits/" + rest;
    }
    if (prefix == "loading_screen" || prefix == "loading") {
        return "loading/" + rest;
    }
    if (prefix == "in_game") {
        return "in_game/" + rest;
    }
    if (prefix == "font" || prefix == "fonts") {
        return "fonts/" + rest;
    }
    if (prefix == "cursors") {
        return "cursors/" + rest;
    }
    return {};
}

std::filesystem::path resolveInterfaceAssetPath(
    const std::filesystem::path& interfaceRoot,
    std::string_view aliasKey) {
    if (interfaceRoot.empty()) {
        return {};
    }
    const std::string rel = mapScreenAssetAliasToRelativeStem(aliasKey);
    if (rel.empty()) {
        return {};
    }
    std::filesystem::path relPath(rel);
    const std::filesystem::path parent = relPath.parent_path();
    const std::string stem = relPath.stem().string();
    if (stem.empty()) {
        return {};
    }

    std::filesystem::path cur = interfaceRoot;
    for (const auto& part : parent) {
        const std::string partStr = part.string();
        if (partStr.empty() || partStr == ".") {
            continue;
        }
        cur = findChildCaseInsensitive(cur, partStr);
        if (cur.empty()) {
            return {};
        }
    }
    return findFileWithStemCaseInsensitive(cur, stem);
}

std::filesystem::path discoverInterfaceRoot() {
    auto isValidRoot = [](const std::filesystem::path& p) -> bool {
        std::error_code ec;
        return !p.empty() &&
               std::filesystem::is_directory(p, ec) && !ec &&
               std::filesystem::is_directory(p / "main_menu", ec) && !ec;
    };

    if (const char* envRoot = std::getenv("PREY_INTERFACE_ROOT"); envRoot && envRoot[0] != '\0') {
        const std::filesystem::path p(envRoot);
        if (isValidRoot(p)) {
            return p;
        }
    }
    if (const char* envHome = std::getenv("PREY_VERIFY_HOME"); envHome && envHome[0] != '\0') {
        const std::filesystem::path p = std::filesystem::path(envHome) / "2d art" / "Interface";
        if (isValidRoot(p)) {
            return p;
        }
    }
    const std::filesystem::path defaultPlaytest(R"(H:\PP-playtest-unified\Home\2d art\Interface)");
    if (isValidRoot(defaultPlaytest)) {
        return defaultPlaytest;
    }
    return {};
}

bool decodeBmpRgba8(const std::vector<std::uint8_t>& bytes,
                    DecodedImageRgba8& out,
                    bool luminanceToAlpha) {
    out = {};
    if (bytes.size() < 54u || bytes[0] != 'B' || bytes[1] != 'M') {
        return false;
    }
    const std::uint32_t dataOffset = readU32Le(bytes.data() + 10u);
    const std::uint32_t headerSize = readU32Le(bytes.data() + 14u);
    if (headerSize < 40u || bytes.size() < 14u + headerSize) {
        return false;
    }
    const std::int32_t width = readI32Le(bytes.data() + 18u);
    const std::int32_t rawHeight = readI32Le(bytes.data() + 22u);
    const std::uint16_t planes = readU16Le(bytes.data() + 26u);
    const std::uint16_t bpp = readU16Le(bytes.data() + 28u);
    const std::uint32_t compression = readU32Le(bytes.data() + 30u);

    if (planes != 1u || compression != 0u || width <= 0 || rawHeight == 0) {
        return false;
    }
    if (bpp != 24u && bpp != 32u) {
        return false;
    }
    const bool topDown = (rawHeight < 0);
    const std::uint32_t height = static_cast<std::uint32_t>(topDown ? -rawHeight : rawHeight);
    if (static_cast<std::uint32_t>(width) > 8192u || height > 8192u) {
        return false;
    }

    const std::size_t bytesPerPx = bpp / 8u;
    const std::size_t rowStride = ((static_cast<std::size_t>(width) * bytesPerPx) + 3u) & ~std::size_t{3u};
    const std::size_t requiredSize = static_cast<std::size_t>(dataOffset) + rowStride * height;
    if (bytes.size() < requiredSize) {
        return false;
    }

    out.width = static_cast<std::uint32_t>(width);
    out.height = height;
    out.rgba.resize(static_cast<std::size_t>(width) * height * 4u);

    for (std::uint32_t y = 0u; y < height; ++y) {
        const std::uint32_t srcY = topDown ? y : (height - 1u - y);
        const std::uint8_t* srcRow = bytes.data() + dataOffset + srcY * rowStride;
        std::uint8_t* dstRow = out.rgba.data() + static_cast<std::size_t>(y) * out.width * 4u;
        for (std::uint32_t x = 0u; x < out.width; ++x) {
            const std::uint8_t b = srcRow[x * bytesPerPx + 0u];
            const std::uint8_t g = srcRow[x * bytesPerPx + 1u];
            const std::uint8_t r = srcRow[x * bytesPerPx + 2u];
            std::uint8_t a = (bytesPerPx == 4u) ? srcRow[x * bytesPerPx + 3u] : 255u;
            if (luminanceToAlpha) {
                a = std::max({r, g, b});
            }
            dstRow[x * 4u + 0u] = r;
            dstRow[x * 4u + 1u] = g;
            dstRow[x * 4u + 2u] = b;
            dstRow[x * 4u + 3u] = a;
        }
    }
    return true;
}

bool decodeTgaRgba8(const std::vector<std::uint8_t>& bytes,
                    DecodedImageRgba8& out) {
    out = {};
    if (bytes.size() < 18u) {
        return false;
    }
    const std::uint8_t idLen = bytes[0];
    const std::uint8_t colorMapType = bytes[1];
    const std::uint8_t imageType = bytes[2];
    const std::uint16_t colorMapLen = readU16Le(bytes.data() + 5u);
    const std::uint8_t colorMapDepth = bytes[7];
    const std::uint16_t width = readU16Le(bytes.data() + 12u);
    const std::uint16_t height = readU16Le(bytes.data() + 14u);
    const std::uint8_t bpp = bytes[16];
    const std::uint8_t desc = bytes[17];

    if ((imageType != 2u && imageType != 10u) || width == 0u || height == 0u) {
        return false;
    }
    if (width > 8192u || height > 8192u || (bpp != 24u && bpp != 32u)) {
        return false;
    }

    const std::size_t bytesPerPx = bpp / 8u;
    const std::size_t colorMapBytes = (colorMapType == 1u)
        ? static_cast<std::size_t>(colorMapLen) * ((colorMapDepth + 7u) / 8u)
        : 0u;
    std::size_t offset = 18u + idLen + colorMapBytes;
    if (offset > bytes.size()) {
        return false;
    }

    const std::size_t pixelCount = static_cast<std::size_t>(width) * height;
    std::vector<std::uint8_t> raw(pixelCount * 4u, 255u);

    if (imageType == 2u) {
        if (offset + pixelCount * bytesPerPx > bytes.size()) {
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            const std::uint8_t* p = bytes.data() + offset + i * bytesPerPx;
            raw[i * 4u + 0u] = p[2];
            raw[i * 4u + 1u] = p[1];
            raw[i * 4u + 2u] = p[0];
            raw[i * 4u + 3u] = (bytesPerPx == 4u) ? p[3] : 255u;
        }
    } else {
        // RLE true-color (type 10).
        std::size_t dstIdx = 0u;
        while (dstIdx < pixelCount && offset < bytes.size()) {
            const std::uint8_t pkt = bytes[offset++];
            const std::size_t count = static_cast<std::size_t>(pkt & 0x7Fu) + 1u;
            if ((pkt & 0x80u) != 0u) {
                if (offset + bytesPerPx > bytes.size()) {
                    return false;
                }
                const std::uint8_t b = bytes[offset + 0u];
                const std::uint8_t g = bytes[offset + 1u];
                const std::uint8_t r = bytes[offset + 2u];
                const std::uint8_t a = (bytesPerPx == 4u) ? bytes[offset + 3u] : 255u;
                offset += bytesPerPx;
                for (std::size_t k = 0u; k < count && dstIdx < pixelCount; ++k, ++dstIdx) {
                    raw[dstIdx * 4u + 0u] = r;
                    raw[dstIdx * 4u + 1u] = g;
                    raw[dstIdx * 4u + 2u] = b;
                    raw[dstIdx * 4u + 3u] = a;
                }
            } else {
                for (std::size_t k = 0u; k < count && dstIdx < pixelCount; ++k, ++dstIdx) {
                    if (offset + bytesPerPx > bytes.size()) {
                        return false;
                    }
                    raw[dstIdx * 4u + 0u] = bytes[offset + 2u];
                    raw[dstIdx * 4u + 1u] = bytes[offset + 1u];
                    raw[dstIdx * 4u + 2u] = bytes[offset + 0u];
                    raw[dstIdx * 4u + 3u] = (bytesPerPx == 4u) ? bytes[offset + 3u] : 255u;
                    offset += bytesPerPx;
                }
            }
        }
        if (dstIdx != pixelCount) {
            return false;
        }
    }

    const bool topOrigin = (desc & 0x20u) != 0u;
    const bool rightOrigin = (desc & 0x10u) != 0u;
    out.width = width;
    out.height = height;
    out.rgba.resize(pixelCount * 4u);

    for (std::uint32_t y = 0u; y < height; ++y) {
        const std::uint32_t srcY = topOrigin ? y : (height - 1u - y);
        for (std::uint32_t x = 0u; x < width; ++x) {
            const std::uint32_t srcX = rightOrigin ? (width - 1u - x) : x;
            const std::size_t srcOff = (static_cast<std::size_t>(srcY) * width + srcX) * 4u;
            const std::size_t dstOff = (static_cast<std::size_t>(y) * width + x) * 4u;
            out.rgba[dstOff + 0u] = raw[srcOff + 0u];
            out.rgba[dstOff + 1u] = raw[srcOff + 1u];
            out.rgba[dstOff + 2u] = raw[srcOff + 2u];
            out.rgba[dstOff + 3u] = raw[srcOff + 3u];
        }
    }
    return true;
}

bool decodeImageFileRgba8(const std::filesystem::path& filePath,
                          DecodedImageRgba8& out,
                          bool luminanceToAlpha) {
    out = {};
    if (filePath.empty()) {
        return false;
    }
    const std::string ext = toLowerAscii(filePath.extension().string());
    if (ext == ".bmp") {
        std::vector<std::uint8_t> bytes;
        return readFileBytes(filePath, bytes) && decodeBmpRgba8(bytes, out, luminanceToAlpha);
    }
    if (ext == ".tga") {
        std::vector<std::uint8_t> bytes;
        return readFileBytes(filePath, bytes) && decodeTgaRgba8(bytes, out);
    }
#if defined(_WIN32)
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".png") {
        return decodeImageWicRgba8(filePath, out);
    }
#endif
    return false;
}

bool buildBitmapFontFromImage(std::string_view aliasKey,
                              DecodedImageRgba8 image,
                              AuthenticBitmapFont& out) {
    out = {};
    if (image.empty() || image.width < 8u || image.height < 12u) {
        return false;
    }
    // All original Primal Prey Interface\fonts\ sheets are 8 columns x 12 rows (ASCII 32..127).
    const std::uint32_t cellW = image.width / 8u;
    const std::uint32_t cellH = image.height / 12u;
    if (cellW == 0u || cellH == 0u) {
        return false;
    }

    out.aliasKey = std::string(aliasKey);
    out.cellWidth = static_cast<float>(cellW);
    out.cellHeight = static_cast<float>(cellH);
    out.lineHeight = out.cellHeight;
    out.spaceAdvance = std::max(3.0f, std::floor(out.cellWidth * 0.36f));

    const float invW = 1.0f / static_cast<float>(image.width);
    const float invH = 1.0f / static_cast<float>(image.height);
    const float tracking = std::max(1.0f, std::floor(out.cellWidth * 0.08f));

    for (std::uint32_t idx = 0u; idx < 96u; ++idx) {
        const std::uint32_t col = idx % 8u;
        const std::uint32_t row = idx / 8u;
        const std::uint32_t cx = col * cellW;
        const std::uint32_t cy = row * cellH;

        std::uint32_t minX = cellW;
        std::uint32_t maxX = 0u;
        bool hasOpaque = false;
        for (std::uint32_t py = 0u; py < cellH; ++py) {
            for (std::uint32_t px = 0u; px < cellW; ++px) {
                const std::size_t off =
                    (static_cast<std::size_t>(cy + py) * image.width + (cx + px)) * 4u;
                if (image.rgba[off + 3u] > 16u) {
                    minX = std::min(minX, px);
                    maxX = std::max(maxX, px);
                    hasOpaque = true;
                }
            }
        }

        AuthenticGlyphMetrics& g = out.glyphs[idx];
        if (!hasOpaque) {
            g.valid = (idx == 0u); // Space is legitimately empty.
            g.advance = out.spaceAdvance;
            continue;
        }
        const float x0 = static_cast<float>(cx + minX);
        const float x1 = static_cast<float>(cx + maxX + 1u);
        const float y0 = static_cast<float>(cy);
        const float y1 = static_cast<float>(cy + cellH);

        g.valid = true;
        g.u0 = x0 * invW;
        g.v0 = y0 * invH;
        g.u1 = x1 * invW;
        g.v1 = y1 * invH;
        g.drawX = 0.0f;
        g.width = x1 - x0;
        g.advance = g.width + tracking;
    }

    out.atlas = std::move(image);
    return true;
}

void AuthenticMenuAssetCache::setInterfaceRoot(std::filesystem::path root) {
    if (root != interfaceRoot_) {
        interfaceRoot_ = std::move(root);
        clear();
    }
}

void AuthenticMenuAssetCache::clear() {
    images_.clear();
    imageMisses_.clear();
    fonts_.clear();
    fontMisses_.clear();
}

const DecodedImageRgba8* AuthenticMenuAssetCache::getImage(std::string_view aliasKey) {
    if (interfaceRoot_.empty() || aliasKey.empty()) {
        return nullptr;
    }
    const std::string key = toLowerAscii(trimAscii(aliasKey));
    if (auto it = images_.find(key); it != images_.end()) {
        return &it->second;
    }
    if (imageMisses_.find(key) != imageMisses_.end()) {
        return nullptr;
    }
    const std::filesystem::path resolved = resolveInterfaceAssetPath(interfaceRoot_, key);
    DecodedImageRgba8 decoded;
    if (resolved.empty() || !decodeImageFileRgba8(resolved, decoded, false)) {
        imageMisses_[key] = true;
        return nullptr;
    }
    auto [it, inserted] = images_.emplace(key, std::move(decoded));
    (void)inserted;
    return &it->second;
}

const AuthenticBitmapFont* AuthenticMenuAssetCache::getFont(std::string_view fontAlias) {
    if (interfaceRoot_.empty()) {
        return nullptr;
    }
    const std::string requested = fontAlias.empty()
        ? std::string("font:f_info_14")
        : toLowerAscii(trimAscii(fontAlias));

    auto tryLoad = [&](const std::string& key) -> const AuthenticBitmapFont* {
        if (auto it = fonts_.find(key); it != fonts_.end()) {
            return &it->second;
        }
        if (fontMisses_.find(key) != fontMisses_.end()) {
            return nullptr;
        }
        const std::filesystem::path resolved = resolveInterfaceAssetPath(interfaceRoot_, key);
        if (resolved.empty()) {
            fontMisses_[key] = true;
            return nullptr;
        }
        const bool isBmpFont = (toLowerAscii(resolved.extension().string()) == ".bmp");
        DecodedImageRgba8 img;
        if (!decodeImageFileRgba8(resolved, img, isBmpFont)) {
            fontMisses_[key] = true;
            return nullptr;
        }
        AuthenticBitmapFont font;
        if (!buildBitmapFontFromImage(key, std::move(img), font)) {
            fontMisses_[key] = true;
            return nullptr;
        }
        auto [it, inserted] = fonts_.emplace(key, std::move(font));
        (void)inserted;
        return &it->second;
    };

    if (const AuthenticBitmapFont* exact = tryLoad(requested)) {
        return exact;
    }
    if (requested != "font:f_info_14") {
        if (const AuthenticBitmapFont* fb = tryLoad("font:f_info_14")) {
            return fb;
        }
    }
    if (requested != "font:f_12") {
        return tryLoad("font:f_12");
    }
    return nullptr;
}

} // namespace pp::ui
