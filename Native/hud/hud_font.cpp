#include "hud/hud_font.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pp::hud {

namespace {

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
    return safeNonNegative(fallback_.lineSpacing) * safeScale(scale);
}

float BitmapFontAtlas::measureTextWidth(std::string_view text, float scale) const noexcept {
    const float s = safeScale(scale);
    if (text.empty() || s <= 0.0f) return 0.0f;

    float maxLine = 0.0f;
    float cur = 0.0f;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '\r') {
            maxLine = std::max(maxLine, cur);
            cur = 0.0f;
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            continue;
        }
        if (ch == '\n') {
            maxLine = std::max(maxLine, cur);
            cur = 0.0f;
            continue;
        }
        cur += resolveGlyph(ch).advanceX * s;
    }
    return std::max(maxLine, cur);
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
            float currentWidth = 0.0f;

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

                const float wsW = currentLine.empty() ? 0.0f : measureTextWidth(ws, s);
                const float wordW = measureTextWidth(word, s);

                if (currentLine.empty()) {
                    if (wordW <= maxWidth) {
                        currentLine.assign(word);
                        currentWidth = wordW;
                    } else {
                        // Force-break an overlong single word by glyph.
                        for (char ch : word) {
                            const float gw = resolveGlyph(ch).advanceX * s;
                            if (!currentLine.empty() && currentWidth + gw > maxWidth) {
                                result.push_back(std::move(currentLine));
                                currentLine.clear();
                                currentWidth = 0.0f;
                            }
                            currentLine.push_back(ch);
                            currentWidth += gw;
                        }
                    }
                } else if (currentWidth + wsW + wordW <= maxWidth) {
                    currentLine.append(ws);
                    currentLine.append(word);
                    currentWidth += wsW + wordW;
                } else {
                    result.push_back(trimRightSpaces(std::move(currentLine)));
                    currentLine.clear();
                    currentWidth = 0.0f;

                    if (wordW <= maxWidth) {
                        currentLine.assign(word);
                        currentWidth = wordW;
                    } else {
                        for (char ch : word) {
                            const float gw = resolveGlyph(ch).advanceX * s;
                            if (!currentLine.empty() && currentWidth + gw > maxWidth) {
                                result.push_back(std::move(currentLine));
                                currentLine.clear();
                                currentWidth = 0.0f;
                            }
                            currentLine.push_back(ch);
                            currentWidth += gw;
                        }
                    }
                }

                i = wordEnd;
            }

            if (!currentLine.empty() || result.empty()) {
                result.push_back(trimRightSpaces(std::move(currentLine)));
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
    const float lh = lineHeight(s);
    const auto wrapped = wrapLines(text, bounds.w, s, style.wordWrap);
    const float totalHeight = static_cast<float>(wrapped.size()) * lh;

    float startY = bounds.y;
    if (style.alignV == TextAlignV::Middle) {
        startY = bounds.y + (bounds.h - totalHeight) * 0.5f;
    } else if (style.alignV == TextAlignV::Bottom) {
        startY = bounds.bottom() - totalHeight;
    }

    for (std::size_t idx = 0; idx < wrapped.size(); ++idx) {
        const float y = startY + static_cast<float>(idx) * lh;
        const float w = measureTextWidth(wrapped[idx], s);

        float x = bounds.x;
        if (style.alignH == TextAlignH::Center) {
            x = bounds.x + (bounds.w - w) * 0.5f;
        } else if (style.alignH == TextAlignH::Right) {
            x = bounds.right() - w;
        }

        const bool outOfBounds =
            style.clipToRect && (y < bounds.y - 0.001f || (y + lh) > bounds.bottom() + 0.001f);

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
    const float s = safeScale(style.scale);
    if (s <= 0.0f) return out;

    for (std::size_t lineIdx = 0; lineIdx < out.lines.size(); ++lineIdx) {
        const auto& line = out.lines[lineIdx];
        if (line.clipped) continue;

        float cursorX = line.x;
        for (std::size_t col = 0; col < line.text.size(); ++col) {
            const GlyphMetrics g = resolveGlyph(line.text[col]);
            if (!g.textureStem.empty()) {
                HudSpriteCommand sp{};
                sp.id = style.idPrefix + "_" + std::to_string(lineIdx) + "_" + std::to_string(col);
                sp.textureStem = g.textureStem;
                sp.rect = {cursorX, line.y + g.bearingY * s, g.width * s, g.height * s};
                sp.tint = style.color;
                sp.blend = CrosshairBlendMode::AlphaBlend;
                sp.uvOffsetU = g.uvU;
                sp.uvWidth = g.uvWidth;
                sp.layer = style.layer;
                out.spriteCommands.push_back(std::move(sp));
            }
            cursorX += g.advanceX * s;
        }
    }

    return out;
}

std::size_t BitmapFontAtlas::populateDigitsFromCatalog(const HudSpriteCatalog& catalog,
                                                       float displayScale) {
    const float s = safeScale(displayScale);
    if (s <= 0.0f) return 0;
    std::size_t loaded = 0;
    float maxW = 0.0f;
    float maxH = 0.0f;

    for (int d = 0; d <= 9; ++d) {
        const std::string stem = "hud_icon_" + std::to_string(d);
        const HudSpriteMeta* meta = catalog.find(stem);
        if (!meta || meta->width == 0 || meta->height == 0) continue;

        GlyphMetrics g{};
        g.ch = static_cast<char>('0' + d);
        g.textureStem = stem;
        g.width = static_cast<float>(meta->width) * s;
        g.height = static_cast<float>(meta->height) * s;
        g.advanceX = g.width;
        setGlyph(std::move(g));

        maxW = std::max(maxW, static_cast<float>(meta->width) * s);
        maxH = std::max(maxH, static_cast<float>(meta->height) * s);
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
