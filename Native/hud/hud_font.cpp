#include "hud/hud_font.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace pp::hud {

namespace {

float clampToFloat(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::clamp(v, -maxF, maxF));
}

float clampToNonNegFloat(double v) noexcept {
    if (!std::isfinite(v) || v <= 0.0) return 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::min(v, maxF));
}

float safeScale(float scale) noexcept {
    if (!std::isfinite(scale) || scale < 0.0f) return 0.0f;
    return scale;
}

float safeNonNegative(float v) noexcept {
    if (!std::isfinite(v) || v < 0.0f) return 0.0f;
    return v;
}

bool isFiniteRect(const HudRect& r) noexcept {
    return std::isfinite(r.x) && std::isfinite(r.y) &&
           std::isfinite(r.w) && std::isfinite(r.h);
}

bool isWhitespace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r';
}

std::string trimRightSpaces(std::string s) {
    while (!s.empty() && isWhitespace(s.back())) {
        s.pop_back();
    }
    return s;
}

} // namespace

BitmapFontAtlas::BitmapFontAtlas(std::string name, BitmapFontMetrics fallbackMetrics)
    : name_(std::move(name)), fallback_(fallbackMetrics) {}

void BitmapFontAtlas::setGlyph(GlyphMetrics glyph) {
    glyphs_[glyph.ch] = std::move(glyph);
}

const GlyphMetrics* BitmapFontAtlas::findGlyph(char ch) const noexcept {
    auto it = glyphs_.find(ch);
    if (it == glyphs_.end()) return nullptr;
    return &it->second;
}

GlyphMetrics BitmapFontAtlas::resolveGlyph(char ch) const noexcept {
    if (const auto* g = findGlyph(ch)) {
        GlyphMetrics out = *g;
        out.width = safeNonNegative(out.width);
        out.height = safeNonNegative(out.height);
        out.advanceX = safeNonNegative(out.advanceX);
        out.bearingY = std::isfinite(out.bearingY) ? out.bearingY : 0.0f;
        return out;
    }
    GlyphMetrics out{};
    out.ch = ch;
    out.width = safeNonNegative(fallback_.glyphWidth);
    out.height = safeNonNegative(fallback_.glyphHeight);
    out.advanceX = safeNonNegative(fallback_.advanceX);
    return out;
}

float BitmapFontAtlas::lineHeight(float scale) const noexcept {
    return clampToNonNegFloat(static_cast<double>(safeNonNegative(fallback_.lineSpacing)) *
                              static_cast<double>(safeScale(scale)));
}

float BitmapFontAtlas::measureTextWidth(std::string_view text, float scale) const noexcept {
    const double s = static_cast<double>(safeScale(scale));
    if (text.empty() || s <= 0.0) return 0.0f;

    double maxLine = 0.0;
    double cur = 0.0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '\r') {
            maxLine = std::max(maxLine, cur);
            cur = 0.0;
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            continue;
        }
        if (ch == '\n') {
            maxLine = std::max(maxLine, cur);
            cur = 0.0;
            continue;
        }
        cur += static_cast<double>(resolveGlyph(ch).advanceX) * s;
    }
    return clampToNonNegFloat(std::max(maxLine, cur));
}

std::vector<std::string> BitmapFontAtlas::wrapLines(std::string_view text,
                                                    float maxWidth,
                                                    float scale,
                                                    bool wordWrap) const {
    std::vector<std::string> result;
    const float s = safeScale(scale);
    const bool doWrap = wordWrap && std::isfinite(maxWidth) && maxWidth > 0.0f && s > 0.0f;

    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t eol = text.find_first_of("\r\n", pos);
        const std::string_view clean =
            (eol == std::string_view::npos) ? text.substr(pos) : text.substr(pos, eol - pos);

        if (!doWrap || clean.empty()) {
            result.emplace_back(clean);
        } else {
            std::string currentLine;
            double currentWidth = 0.0;
            bool emittedForSegment = false;
            const double maxWidthD = static_cast<double>(maxWidth);
            const double sD = static_cast<double>(s);

            std::size_t i = 0;
            while (i < clean.size()) {
                // Consume leading spaces between words.
                std::size_t wsEnd = i;
                while (wsEnd < clean.size() && isWhitespace(clean[wsEnd])) ++wsEnd;
                const std::string_view ws = clean.substr(i, wsEnd - i);

                std::size_t wordEnd = wsEnd;
                while (wordEnd < clean.size() && !isWhitespace(clean[wordEnd])) ++wordEnd;
                const std::string_view word = clean.substr(wsEnd, wordEnd - wsEnd);

                if (word.empty()) {
                    break;
                }

                const double wsW = currentLine.empty() ? 0.0 : static_cast<double>(measureTextWidth(ws, s));
                const double wordW = static_cast<double>(measureTextWidth(word, s));

                if (currentLine.empty()) {
                    if (wordW <= maxWidthD) {
                        currentLine.assign(word);
                        currentWidth = wordW;
                    } else {
                        // Force-break an overlong single word by glyph.
                        for (char ch : word) {
                            const double gw = static_cast<double>(resolveGlyph(ch).advanceX) * sD;
                            if (!currentLine.empty() && currentWidth + gw > maxWidthD) {
                                result.push_back(std::move(currentLine));
                                emittedForSegment = true;
                                currentLine.clear();
                                currentWidth = 0.0;
                            }
                            currentLine.push_back(ch);
                            currentWidth += gw;
                        }
                    }
                } else if (currentWidth + wsW + wordW <= maxWidthD) {
                    currentLine.append(ws);
                    currentLine.append(word);
                    currentWidth += wsW + wordW;
                } else {
                    result.push_back(trimRightSpaces(std::move(currentLine)));
                    emittedForSegment = true;
                    currentLine.clear();
                    currentWidth = 0.0;

                    if (wordW <= maxWidthD) {
                        currentLine.assign(word);
                        currentWidth = wordW;
                    } else {
                        for (char ch : word) {
                            const double gw = static_cast<double>(resolveGlyph(ch).advanceX) * sD;
                            if (!currentLine.empty() && currentWidth + gw > maxWidthD) {
                                result.push_back(std::move(currentLine));
                                emittedForSegment = true;
                                currentLine.clear();
                                currentWidth = 0.0;
                            }
                            currentLine.push_back(ch);
                            currentWidth += gw;
                        }
                    }
                }

                i = wordEnd;
            }

            if (!currentLine.empty()) {
                result.push_back(trimRightSpaces(std::move(currentLine)));
            } else if (!emittedForSegment) {
                // Preserve whitespace-only lines as blank lines to match empty-line handling.
                result.emplace_back();
            }
        }

        if (eol == std::string_view::npos) break;
        if (text[eol] == '\r' && (eol + 1) < text.size() && text[eol + 1] == '\n') {
            pos = eol + 2;
        } else {
            pos = eol + 1;
        }
    }

    return result;
}

TextBoxLayout BitmapFontAtlas::layoutTextBox(std::string_view text,
                                             const HudRect& bounds,
                                             const TextBoxStyle& style) const {
    TextBoxLayout out{};
    out.bounds = bounds;
    if (!isFiniteRect(bounds) || bounds.w < 0.0f || bounds.h < 0.0f) {
        out.truncated = !text.empty();
        return out;
    }

    const float s = safeScale(style.scale);
    const double lhD = static_cast<double>(safeNonNegative(fallback_.lineSpacing)) *
                       static_cast<double>(s);
    const auto wrapped = wrapLines(text, bounds.w, s, style.wordWrap);
    const double totalHeight = static_cast<double>(wrapped.size()) * lhD;
    const double boundsX = static_cast<double>(bounds.x);
    const double boundsY = static_cast<double>(bounds.y);
    const double boundsW = static_cast<double>(bounds.w);
    const double boundsH = static_cast<double>(bounds.h);

    double startY = boundsY;
    if (style.alignV == TextAlignV::Middle) {
        startY = boundsY + (boundsH - totalHeight) * 0.5;
    } else if (style.alignV == TextAlignV::Bottom) {
        startY = (boundsY + boundsH) - totalHeight;
    }

    for (std::size_t idx = 0; idx < wrapped.size(); ++idx) {
        const double yD = startY + static_cast<double>(idx) * lhD;
        const float w = measureTextWidth(wrapped[idx], s);
        const double wD = static_cast<double>(w);

        double xD = boundsX;
        if (style.alignH == TextAlignH::Center) {
            xD = boundsX + (boundsW - wD) * 0.5;
        } else if (style.alignH == TextAlignH::Right) {
            xD = (boundsX + boundsW) - wD;
        }

        const bool outOfBounds =
            style.clipToRect && (yD < boundsY - 0.001 || (yD + lhD) > (boundsY + boundsH) + 0.001);

        const float x = clampToFloat(xD);
        const float y = clampToFloat(yD);

        WrappedTextLine line{};
        line.text = wrapped[idx];
        line.width = w;
        line.x = x;
        line.y = y;
        line.clipped = outOfBounds;
        if (outOfBounds) {
            out.truncated = true;
        } else {
            HudTextCommand cmd{};
            cmd.id = style.idPrefix + "_line_" + std::to_string(idx);
            cmd.text = line.text;
            cmd.x = x;
            cmd.y = y;
            cmd.scale = s;
            cmd.color = style.color;
            cmd.layer = style.layer;
            out.textCommands.push_back(std::move(cmd));
        }
        out.lines.push_back(std::move(line));
    }

    return out;
}

TextBoxLayout BitmapFontAtlas::layoutSpriteTextBox(std::string_view text,
                                                   const HudRect& bounds,
                                                   const TextBoxStyle& style) const {
    TextBoxLayout out = layoutTextBox(text, bounds, style);
    const double sD = static_cast<double>(safeScale(style.scale));
    if (sD <= 0.0) return out;

    for (std::size_t lineIdx = 0; lineIdx < out.lines.size(); ++lineIdx) {
        const auto& line = out.lines[lineIdx];
        if (line.clipped) continue;

        double cursorX = static_cast<double>(line.x);
        const double lineY = static_cast<double>(line.y);
        for (std::size_t col = 0; col < line.text.size(); ++col) {
            const GlyphMetrics g = resolveGlyph(line.text[col]);
            if (!g.textureStem.empty()) {
                HudSpriteCommand sp{};
                sp.id = style.idPrefix + "_" + std::to_string(lineIdx) + "_" + std::to_string(col);
                sp.textureStem = g.textureStem;
                sp.rect = {
                    clampToFloat(cursorX),
                    clampToFloat(lineY + static_cast<double>(g.bearingY) * sD),
                    clampToNonNegFloat(static_cast<double>(g.width) * sD),
                    clampToNonNegFloat(static_cast<double>(g.height) * sD),
                };
                sp.tint = style.color;
                sp.blend = CrosshairBlendMode::AlphaBlend;
                sp.uvOffsetU = g.uvU;
                sp.uvWidth = g.uvWidth;
                sp.layer = style.layer;
                out.spriteCommands.push_back(std::move(sp));
            }
            cursorX += static_cast<double>(g.advanceX) * sD;
        }
    }

    return out;
}

std::size_t BitmapFontAtlas::populateDigitsFromCatalog(const HudSpriteCatalog& catalog,
                                                       float displayScale) {
    const double sD = static_cast<double>(safeScale(displayScale));
    if (sD <= 0.0) return 0;
    std::size_t loaded = 0;
    float maxW = 0.0f;
    float maxH = 0.0f;

    for (int d = 0; d <= 9; ++d) {
        const std::string stem = "hud_icon_" + std::to_string(d);
        const HudSpriteMeta* meta = catalog.find(stem);
        if (!meta || meta->width == 0 || meta->height == 0) continue;

        const float gw = clampToNonNegFloat(static_cast<double>(meta->width) * sD);
        const float gh = clampToNonNegFloat(static_cast<double>(meta->height) * sD);

        GlyphMetrics g{};
        g.ch = static_cast<char>('0' + d);
        g.textureStem = stem;
        g.width = gw;
        g.height = gh;
        g.advanceX = gw;
        setGlyph(std::move(g));

        maxW = std::max(maxW, gw);
        maxH = std::max(maxH, gh);
        ++loaded;
    }

    if (loaded > 0) {
        fallback_.glyphWidth = maxW;
        fallback_.glyphHeight = maxH;
        fallback_.advanceX = maxW;
        fallback_.lineSpacing = maxH;
    }
    return loaded;
}

BitmapFontAtlas BitmapFontAtlas::makeDefaultLarge() {
    BitmapFontMetrics m{};
    m.glyphWidth = 10.0f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    m.glyphHeight = 16.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    m.advanceX = 9.0f;     // PLACEHOLDER: pending PrimalPrey.exe parity
    m.lineSpacing = 18.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    return BitmapFontAtlas(kFontLargeName, m);
}

BitmapFontAtlas BitmapFontAtlas::makeDefaultSmall() {
    BitmapFontMetrics m{};
    m.glyphWidth = 7.0f;   // PLACEHOLDER: pending PrimalPrey.exe parity
    m.glyphHeight = 11.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    m.advanceX = 6.5f;     // PLACEHOLDER: pending PrimalPrey.exe parity
    m.lineSpacing = 13.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    return BitmapFontAtlas(kFontSmallName, m);
}

} // namespace pp::hud
