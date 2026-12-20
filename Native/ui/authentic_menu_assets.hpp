#pragma once

// Authentic original Primal Prey 2D menu art & bitmap font loader.
// Resolves screens.scr asset aliases (e.g. "main_menu:pp_background",
// "font:f_25", "choose_mission:mission_bg") directly against the runtime
// Home\2d art\Interface\ folder without copying any copyrighted assets
// into the repository.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pp::ui {

struct DecodedImageRgba8 {
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::vector<std::uint8_t> rgba; // width * height * 4, top-down, straight alpha

    bool empty() const noexcept {
        return width == 0u || height == 0u ||
               rgba.size() != static_cast<std::size_t>(width) * height * 4u;
    }
};

struct AuthenticGlyphMetrics {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
    float drawX = 0.0f;    // Left trim offset inside cell (pixels)
    float width = 0.0f;    // Visible glyph width (pixels)
    float advance = 0.0f;  // Horizontal cursor advance (pixels)
    bool valid = false;
};

struct AuthenticBitmapFont {
    std::string aliasKey;  // e.g. "font:f_16"
    DecodedImageRgba8 atlas;
    float cellWidth = 0.0f;
    float cellHeight = 0.0f;
    float spaceAdvance = 0.0f;
    float lineHeight = 0.0f;
    AuthenticGlyphMetrics glyphs[96]{}; // ASCII 32..127 (8 cols x 12 rows)

    bool valid() const noexcept { return !atlas.empty() && cellWidth > 0.0f && cellHeight > 0.0f; }

    float measureText(std::string_view text, float scale = 1.0f) const noexcept;
};

// Maps a screens.scr alias like "main_menu:pp_background" or "font:f_25"
// to a relative path stem under Interface\ (without file extension).
// Returns empty string if the alias is unrecognized.
std::string mapScreenAssetAliasToRelativeStem(std::string_view aliasKey);

// Resolves a screens.scr alias or relative path against interfaceRoot,
// performing case-insensitive lookup and trying .tga, .bmp, .jpg, .png.
std::filesystem::path resolveInterfaceAssetPath(
    const std::filesystem::path& interfaceRoot,
    std::string_view aliasKey);

// Discovers the runtime Interface\ root from env vars or known playtest path.
// Returns empty path if none exists on disk.
std::filesystem::path discoverInterfaceRoot();

// Portable image decoders (top-down straight RGBA8).
bool decodeBmpRgba8(const std::vector<std::uint8_t>& bytes,
                    DecodedImageRgba8& out,
                    bool luminanceToAlpha = false);
bool decodeTgaRgba8(const std::vector<std::uint8_t>& bytes,
                    DecodedImageRgba8& out);
bool decodeImageFileRgba8(const std::filesystem::path& filePath,
                          DecodedImageRgba8& out,
                          bool luminanceToAlpha = false);

// Builds an AuthenticBitmapFont from an 8x12 ASCII 32..127 sheet image.
bool buildBitmapFontFromImage(std::string_view aliasKey,
                              DecodedImageRgba8 image,
                              AuthenticBitmapFont& out);

// Runtime cache of decoded original menu textures & bitmap fonts.
class AuthenticMenuAssetCache {
public:
    AuthenticMenuAssetCache() = default;

    void setInterfaceRoot(std::filesystem::path root);
    const std::filesystem::path& interfaceRoot() const noexcept { return interfaceRoot_; }
    bool hasInterfaceRoot() const noexcept { return !interfaceRoot_.empty(); }

    void clear();

    // Returns nullptr if root is missing or asset cannot be decoded.
    const DecodedImageRgba8* getImage(std::string_view aliasKey);

    // Returns nullptr if font sheet cannot be decoded.
    // Falls back to "font:f_info_14" / "font:f_12" if the exact key is missing.
    const AuthenticBitmapFont* getFont(std::string_view fontAlias);

    std::size_t loadedImageCount() const noexcept { return images_.size(); }
    std::size_t loadedFontCount() const noexcept { return fonts_.size(); }

private:
    std::filesystem::path interfaceRoot_;
    std::unordered_map<std::string, DecodedImageRgba8> images_;
    std::unordered_map<std::string, bool> imageMisses_;
    std::unordered_map<std::string, AuthenticBitmapFont> fonts_;
    std::unordered_map<std::string, bool> fontMisses_;
};

// Uniform 640x480 screens.scr viewport transform:
//   group(xc - 320, yc - 240, xc + 320, yc + 240)
// Scales uniformly (same factor for X and Y), centered, pillarbox/letterbox.
struct ScreenTransform640 {
    float scale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float screenW = 640.0f;
    float screenH = 480.0f;

    float toScreenX(float x640) const noexcept { return offsetX + x640 * scale; }
    float toScreenY(float y480) const noexcept { return offsetY + y480 * scale; }
    float toScreenW(float w640) const noexcept { return w640 * scale; }
    float toScreenH(float h480) const noexcept { return h480 * scale; }
    float toVirtualX(float sx) const noexcept { return (scale > 0.0f) ? (sx - offsetX) / scale : 0.0f; }
    float toVirtualY(float sy) const noexcept { return (scale > 0.0f) ? (sy - offsetY) / scale : 0.0f; }
};

inline ScreenTransform640 computeScreenTransform640(float viewportW, float viewportH) noexcept {
    ScreenTransform640 t{};
    if (viewportW <= 0.0f || viewportH <= 0.0f) {
        return t;
    }
    const float sx = viewportW / 640.0f;
    const float sy = viewportH / 480.0f;
    t.scale = (sx < sy) ? sx : sy;
    if (t.scale <= 0.0f) {
        t.scale = 1.0f;
    }
    t.screenW = 640.0f * t.scale;
    t.screenH = 480.0f * t.scale;
    t.offsetX = (viewportW - t.screenW) * 0.5f;
    t.offsetY = (viewportH - t.screenH) * 0.5f;
    return t;
}

} // namespace pp::ui
