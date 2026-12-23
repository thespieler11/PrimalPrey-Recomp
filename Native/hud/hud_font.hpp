#pragma once

#include "hud/hud_layout.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Authentic font identifiers & constants cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278):
// - "Before the call to SetGlobalFont" (strings_gameplay.txt VA 0x005F5530)
// - "font:f_16"                        (strings_gameplay.txt VA 0x005F8B4C, 0x005F8B60)
// - "Font:f_11"                        (strings_gameplay.txt VA 0x005F94AC..0x005F99F0)
// - SFont RTTI                         (strings_gameplay.txt VA 0x005F6CC8)
// - 0x005C1A28 (f64 0.7)               xref 0x0058012A SFont::vtable[40] (vt=0x005C7530)
inline constexpr const char* kFontLargeName = "f_16";
inline constexpr const char* kFontSmallName = "f_11";
inline constexpr double kSFontScaleFactor = 0.7;

enum class TextAlignH {
    Left = 0,
    Center,
    Right,
};

enum class TextAlignV {
    Top = 0,
    Middle,
    Bottom,
};

struct GlyphMetrics {
    char ch = '\0';
    std::string textureStem; // Optional per-glyph STX stem (e.g. "hud_icon_0")
    float width = 10.0f;     // PLACEHOLDER: pending PrimalPrey.exe parity
    float height = 14.0f;    // PLACEHOLDER: pending PrimalPrey.exe parity
    float advanceX = 9.0f;   // PLACEHOLDER: pending PrimalPrey.exe parity
    float bearingY = 0.0f;
    float uvU = 0.0f;
    float uvWidth = 1.0f;
};

struct TextBoxStyle {
    TextAlignH alignH = TextAlignH::Left;
    TextAlignV alignV = TextAlignV::Top;
    float scale = 1.0f;
    HudColorRgba color{};
    int layer = 10;
    bool wordWrap = true;
    bool clipToRect = true;
    std::string idPrefix = "text";
};

struct WrappedTextLine {
    std::string text;
    float width = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    bool clipped = false;
};

struct TextBoxLayout {
    HudRect bounds{};
    std::vector<WrappedTextLine> lines;
    std::vector<HudTextCommand> textCommands;
    std::vector<HudSpriteCommand> spriteCommands; // Populated when laying out sprite glyphs
    bool truncated = false;
};

// Headless bitmap font atlas supporting:
//   - per-character glyph metrics & optional per-glyph STX stems
//   - fallback BitmapFontMetrics for characters without explicit entries
//   - word wrapping, horizontal/vertical alignment, and vertical clipping
//   - authentic digit sprite atlas construction from HudSpriteCatalog
//     (hud_icon_0..hud_icon_9)
class BitmapFontAtlas {
public:
    BitmapFontAtlas() = default;
    explicit BitmapFontAtlas(std::string name, BitmapFontMetrics fallbackMetrics = {});

    const std::string& name() const noexcept { return name_; }
    const BitmapFontMetrics& fallbackMetrics() const noexcept { return fallback_; }
    void setFallbackMetrics(BitmapFontMetrics metrics) noexcept { fallback_ = metrics; }

    void setGlyph(GlyphMetrics glyph);
    const GlyphMetrics* findGlyph(char ch) const noexcept;
    GlyphMetrics resolveGlyph(char ch) const noexcept;
    std::size_t glyphCount() const noexcept { return glyphs_.size(); }

    // Line height in pixels for the given scale.
    float lineHeight(float scale = 1.0f) const noexcept;

    // Sum per-glyph advanceX values (clamping scale >= 0).
    float measureTextWidth(std::string_view text, float scale = 1.0f) const noexcept;

    // Break text into lines honoring explicit '\n' and optional word wrapping.
    std::vector<std::string> wrapLines(std::string_view text,
                                       float maxWidth,
                                       float scale = 1.0f,
                                       bool wordWrap = true) const;

    // Lay out text inside `bounds` with alignment, wrapping, and optional clipping.
    TextBoxLayout layoutTextBox(std::string_view text,
                                const HudRect& bounds,
                                const TextBoxStyle& style = {}) const;

    // Lay out sprite-backed characters (e.g. digits from hud_icon_0..hud_icon_9)
    // inside `bounds`, returning both line metadata and HudSpriteCommand entries.
    TextBoxLayout layoutSpriteTextBox(std::string_view text,
                                      const HudRect& bounds,
                                      const TextBoxStyle& style = {}) const;

    // Construct a numeric digit atlas backed by authentic hud_icon_0..hud_icon_9
    // STX metadata from `catalog`. Returns the number of digit glyphs populated.
    std::size_t populateDigitsFromCatalog(const HudSpriteCatalog& catalog,
                                          float displayScale = 1.0f);

    // Preset builders grounded in PrimalPrey.exe font names ("f_16", "f_11").
    // Pixel metrics are provisional pending SFont binary resource extraction.
    static BitmapFontAtlas makeDefaultLarge();
    static BitmapFontAtlas makeDefaultSmall();

private:
    std::string name_ = kFontLargeName;
    BitmapFontMetrics fallback_{};
    std::map<char, GlyphMetrics> glyphs_;
};

} // namespace pp::hud
