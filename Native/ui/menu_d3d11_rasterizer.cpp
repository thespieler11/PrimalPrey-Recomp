#include "ui/menu_d3d11_rasterizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_WIN32) && defined(_WIN64)
#include <d3dcompiler.h>
#endif

namespace pp::ui {

namespace {

// Self-contained 5x7 monochrome ASCII (32..126) bitmap font packed into a
// 16x6 grid of 6x8 cells inside a 128x64 RGBA8 atlas.
// Texel block (120..127, 56..63) is solid white for untextured UI quads.
static constexpr std::uint8_t kGlyphs5x7[95][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, // '!'
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A}, // '#'
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, // '$'
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, // '%'
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, // '&'
    {0x04,0x04,0x08,0x00,0x00,0x00,0x00}, // '''
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, // '('
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, // ')'
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}, // '*'
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x0C,0x04,0x08}, // ','
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, // '.'
    {0x01,0x01,0x02,0x04,0x08,0x10,0x10}, // '/'
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // '0'
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // '1'
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // '2'
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // '3'
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // '4'
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // '5'
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // '6'
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // '7'
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // '8'
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // '9'
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, // ':'
    {0x00,0x0C,0x0C,0x00,0x0C,0x04,0x08}, // ';'
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, // '<'
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, // '='
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, // '>'
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, // '?'
    {0x0E,0x11,0x01,0x0D,0x15,0x15,0x0E}, // '@'
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // 'A'
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // 'B'
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // 'C'
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // 'D'
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // 'E'
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // 'F'
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // 'G'
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // 'H'
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // 'I'
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // 'J'
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // 'K'
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // 'L'
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // 'M'
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, // 'N'
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // 'O'
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // 'P'
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // 'Q'
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // 'R'
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // 'S'
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // 'T'
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // 'U'
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // 'V'
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, // 'W'
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // 'X'
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // 'Y'
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // 'Z'
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, // '['
    {0x10,0x10,0x08,0x04,0x02,0x01,0x01}, // '\\'
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, // ']'
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, // '_'
    {0x08,0x04,0x02,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}, // 'a'
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x1E}, // 'b'
    {0x00,0x00,0x0E,0x11,0x10,0x11,0x0E}, // 'c'
    {0x01,0x01,0x0F,0x11,0x11,0x11,0x0F}, // 'd'
    {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}, // 'e'
    {0x06,0x08,0x1E,0x08,0x08,0x08,0x08}, // 'f'
    {0x00,0x00,0x0F,0x11,0x0F,0x01,0x0E}, // 'g'
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x11}, // 'h'
    {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, // 'i'
    {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, // 'j'
    {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, // 'k'
    {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, // 'l'
    {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}, // 'm'
    {0x00,0x00,0x1E,0x11,0x11,0x11,0x11}, // 'n'
    {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, // 'o'
    {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}, // 'p'
    {0x00,0x00,0x0F,0x11,0x0F,0x01,0x01}, // 'q'
    {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, // 'r'
    {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}, // 's'
    {0x08,0x08,0x1E,0x08,0x08,0x09,0x06}, // 't'
    {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, // 'u'
    {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, // 'v'
    {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, // 'w'
    {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, // 'x'
    {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E}, // 'y'
    {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, // 'z'
    {0x02,0x04,0x04,0x08,0x04,0x04,0x02}, // '{'
    {0x04,0x04,0x04,0x04,0x04,0x04,0x04}, // '|'
    {0x08,0x04,0x04,0x02,0x04,0x04,0x08}, // '}'
    {0x00,0x00,0x08,0x15,0x02,0x00,0x00}, // '~'
};

constexpr float kSolidU = 123.5f / static_cast<float>(kMenuAtlasWidth);
constexpr float kSolidV = 59.5f / static_cast<float>(kMenuAtlasHeight);

void pushQuadPx(MenuRasterBatch& batch,
                float x, float y, float w, float h,
                float u0, float v0, float u1, float v1,
                const UiColor& color,
                bool isGlyph = false) {
    if (w <= 0.0f || h <= 0.0f || color.a == 0u ||
        batch.viewportW <= 0.0f || batch.viewportH <= 0.0f) {
        return;
    }

    const float invW = 2.0f / batch.viewportW;
    const float invH = 2.0f / batch.viewportH;
    const float x0 = x * invW - 1.0f;
    const float x1 = (x + w) * invW - 1.0f;
    const float y0 = 1.0f - y * invH;       // top (+Y)
    const float y1 = 1.0f - (y + h) * invH; // bottom (-Y)

    const float r = static_cast<float>(color.r) * (1.0f / 255.0f);
    const float g = static_cast<float>(color.g) * (1.0f / 255.0f);
    const float b = static_cast<float>(color.b) * (1.0f / 255.0f);
    const float a = static_cast<float>(color.a) * (1.0f / 255.0f);

    const MenuRasterVertex tl{x0, y0, u0, v0, r, g, b, a};
    const MenuRasterVertex tr{x1, y0, u1, v0, r, g, b, a};
    const MenuRasterVertex bl{x0, y1, u0, v1, r, g, b, a};
    const MenuRasterVertex br{x1, y1, u1, v1, r, g, b, a};

    batch.vertices.push_back(tl);
    batch.vertices.push_back(tr);
    batch.vertices.push_back(br);
    batch.vertices.push_back(tl);
    batch.vertices.push_back(br);
    batch.vertices.push_back(bl);
    ++batch.quadCount;
    if (isGlyph) {
        ++batch.textGlyphCount;
    }
}

void pushSolidRect(MenuRasterBatch& batch, float x, float y, float w, float h, const UiColor& c) {
    pushQuadPx(batch, x, y, w, h, kSolidU, kSolidV, kSolidU, kSolidV, c, false);
}

void pushBorderRect(MenuRasterBatch& batch,
                    const UiRect& r,
                    const UiColor& c,
                    float thickness) {
    if (c.a == 0u || r.w <= 0.0f || r.h <= 0.0f || thickness <= 0.0f) {
        return;
    }
    const float t = std::min({thickness, r.w * 0.5f, r.h * 0.5f});
    pushSolidRect(batch, r.x, r.y, r.w, t, c);                        // top
    pushSolidRect(batch, r.x, r.y + r.h - t, r.w, t, c);              // bottom
    pushSolidRect(batch, r.x, r.y + t, t, r.h - 2.0f * t, c);         // left
    pushSolidRect(batch, r.x + r.w - t, r.y + t, t, r.h - 2.0f * t, c); // right
}

void pushTextRun(MenuRasterBatch& batch,
                 const UiRect& rect,
                 std::string_view text,
                 const UiColor& color,
                 float fontSize,
                 bool centerHoriz = false,
                 bool centerVert = false) {
    if (text.empty() || color.a == 0u || rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }

    const float clampedFont = std::max(8.0f, std::min(64.0f, fontSize));
    const float scale = clampedFont / 7.0f;
    const float glyphW = std::max(1.0f, 5.0f * scale);
    const float glyphH = std::max(1.0f, 7.0f * scale);
    const float advanceX = std::max(1.0f, 6.0f * scale);
    const float lineStepY = glyphH + std::max(2.0f, scale * 2.0f);

    // Split on explicit newlines and word-wrap lines wider than rect.w.
    const std::size_t maxCharsPerLine = (advanceX > 0.0f && rect.w >= glyphW)
        ? std::max<std::size_t>(1u, static_cast<std::size_t>((rect.w - glyphW) / advanceX) + 1u)
        : 1u;

    std::vector<std::string_view> lines;
    auto pushWrappedParagraph = [&](std::string_view para) {
        if (para.empty()) {
            lines.emplace_back();
            return;
        }
        std::size_t pos = 0u;
        while (pos < para.size()) {
            while (pos < para.size() && (para[pos] == ' ' || para[pos] == '\t')) {
                ++pos;
            }
            if (pos >= para.size()) {
                break;
            }
            const std::size_t remaining = para.size() - pos;
            if (remaining <= maxCharsPerLine) {
                lines.push_back(para.substr(pos));
                break;
            }
            // Find last whitespace within maxCharsPerLine for clean word boundary wrap.
            std::size_t breakOffset = maxCharsPerLine;
            bool foundSpace = false;
            for (std::size_t k = maxCharsPerLine; k > 0u; --k) {
                const char c = para[pos + k];
                if (c == ' ' || c == '\t') {
                    breakOffset = k;
                    foundSpace = true;
                    break;
                }
            }
            if (!foundSpace) {
                breakOffset = maxCharsPerLine;
            }
            lines.push_back(para.substr(pos, breakOffset));
            pos += breakOffset;
        }
    };

    std::size_t lineStart = 0u;
    for (std::size_t i = 0u; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            std::size_t lineEnd = i;
            if (lineEnd > lineStart && text[lineEnd - 1u] == '\r') {
                --lineEnd;
            }
            pushWrappedParagraph(std::string_view(text.data() + lineStart, lineEnd - lineStart));
            lineStart = i + 1u;
        }
    }
    if (lines.empty()) {
        return;
    }

    float startY = rect.y;
    const float totalH = static_cast<float>(lines.size() - 1u) * lineStepY + glyphH;
    if (centerVert && rect.h > totalH) {
        startY = rect.y + (rect.h - totalH) * 0.5f;
    }

    const float invAtlasW = 1.0f / static_cast<float>(kMenuAtlasWidth);
    const float invAtlasH = 1.0f / static_cast<float>(kMenuAtlasHeight);
    const float maxX = rect.x + rect.w;
    const float maxY = rect.y + rect.h;

    for (std::size_t row = 0u; row < lines.size(); ++row) {
        const float y = startY + static_cast<float>(row) * lineStepY;
        if (y >= maxY) {
            break;
        }
        const std::string_view line = lines[row];
        const float lineW = line.empty() ? 0.0f
            : (static_cast<float>(line.size() - 1u) * advanceX + glyphW);
        float x = rect.x;
        if (centerHoriz && rect.w > lineW) {
            x = rect.x + (rect.w - lineW) * 0.5f;
        }

        for (char rawCh : line) {
            if (x + glyphW > maxX && x > rect.x) {
                break;
            }
            const unsigned char ch = static_cast<unsigned char>(rawCh);
            if (ch > 32u && ch <= 126u) {
                const std::uint32_t glyphIdx = static_cast<std::uint32_t>(ch - 32u);
                const float gx = static_cast<float>((glyphIdx % 16u) * 6u);
                const float gy = static_cast<float>((glyphIdx / 16u) * 8u);
                const float u0 = gx * invAtlasW;
                const float v0 = gy * invAtlasH;
                const float u1 = (gx + 5.0f) * invAtlasW;
                const float v1 = (gy + 7.0f) * invAtlasH;
                pushQuadPx(batch, x, y, glyphW, glyphH, u0, v0, u1, v1, color, true);
            }
            x += advanceX;
        }
    }
}

#if defined(_WIN32) && defined(_WIN64)
template <typename T>
inline void safeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

static constexpr const char* kMenuVsSource = R"(
struct VSIn {
    float2 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
VSOut main(VSIn i) {
    VSOut o;
    o.pos = float4(i.pos, 0.0, 1.0);
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
)";

static constexpr const char* kMenuPsSource = R"(
Texture2D gAtlas : register(t0);
SamplerState gSamp : register(s0);
struct PSIn {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
float4 main(PSIn i) : SV_TARGET {
    return gAtlas.Sample(gSamp, i.uv) * i.col;
}
)";
#endif

} // namespace

std::vector<std::uint8_t> buildMenuAtlasRgba8() {
    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(kMenuAtlasWidth) * kMenuAtlasHeight * 4u, 0u);

    for (std::uint32_t glyphIdx = 0u; glyphIdx < 95u; ++glyphIdx) {
        const std::uint32_t cellX = (glyphIdx % 16u) * 6u;
        const std::uint32_t cellY = (glyphIdx / 16u) * 8u;
        for (std::uint32_t r = 0u; r < 7u; ++r) {
            const std::uint8_t bits = kGlyphs5x7[glyphIdx][r];
            for (std::uint32_t c = 0u; c < 5u; ++c) {
                if ((bits & (1u << (4u - c))) != 0u) {
                    const std::size_t px =
                        (static_cast<std::size_t>(cellY + r) * kMenuAtlasWidth + (cellX + c)) * 4u;
                    pixels[px + 0u] = 255u;
                    pixels[px + 1u] = 255u;
                    pixels[px + 2u] = 255u;
                    pixels[px + 3u] = 255u;
                }
            }
        }
    }

    // Solid white block at (120..127, 56..63) for untextured rects/borders/bars.
    for (std::uint32_t y = 56u; y < 64u; ++y) {
        for (std::uint32_t x = 120u; x < 128u; ++x) {
            const std::size_t px =
                (static_cast<std::size_t>(y) * kMenuAtlasWidth + x) * 4u;
            pixels[px + 0u] = 255u;
            pixels[px + 1u] = 255u;
            pixels[px + 2u] = 255u;
            pixels[px + 3u] = 255u;
        }
    }
    return pixels;
}

MenuRasterBatch buildMenuRasterBatch(const UiDrawList& drawList,
                                     float viewportW,
                                     float viewportH) {
    MenuRasterBatch batch;
    batch.viewportW = (std::isfinite(viewportW) && viewportW > 0.0f) ? viewportW : 1280.0f;
    batch.viewportH = (std::isfinite(viewportH) && viewportH > 0.0f) ? viewportH : 720.0f;
    batch.vertices.reserve(drawList.primitives.size() * 12u);

    for (const UiDrawPrimitive& p : drawList.primitives) {
        switch (p.kind) {
            case UiPrimitiveKind::FilledRect: {
                const bool isFullScreenBackdrop =
                    p.rect.w >= batch.viewportW * 0.98f &&
                    p.rect.h >= batch.viewportH * 0.98f;
                UiColor fill = p.color;
                if (isFullScreenBackdrop) {
                    // Keep full-screen menu backdrop translucent so the live 3D world
                    // stays visible behind the menu chrome (matching host parity).
                    fill.a = std::min<std::uint8_t>(fill.a, 148u);
                }
                pushSolidRect(batch, p.rect.x, p.rect.y, p.rect.w, p.rect.h, fill);
                if (!isFullScreenBackdrop && p.borderColor.a > 0u) {
                    const float borderT = (p.focused || p.hovered || p.selected) ? 2.0f : 1.0f;
                    pushBorderRect(batch, p.rect, p.borderColor, borderT);
                }
                break;
            }
            case UiPrimitiveKind::StrokedRect: {
                const UiColor border = (p.borderColor.a > 0u) ? p.borderColor : p.color;
                const float borderT = (p.focused || p.hovered) ? 2.0f : 1.0f;
                pushBorderRect(batch, p.rect, border, borderT);
                break;
            }
            case UiPrimitiveKind::Text: {
                pushTextRun(batch, p.rect, p.text, p.color, p.fontSize, false, true);
                break;
            }
            case UiPrimitiveKind::SliderBar: {
                const float prog = std::isfinite(p.progress)
                    ? std::max(0.0f, std::min(1.0f, p.progress))
                    : 0.0f;
                const UiColor trackBg{18, 24, 28, 230};
                pushSolidRect(batch, p.rect.x, p.rect.y, p.rect.w, p.rect.h, trackBg);
                const float fillW = p.rect.w * prog;
                if (fillW > 0.0f) {
                    pushSolidRect(batch, p.rect.x, p.rect.y, fillW, p.rect.h, p.color);
                }
                // Thumb indicator.
                const float thumbW = std::min(6.0f, std::max(3.0f, p.rect.h * 0.4f));
                const float thumbX = std::max(
                    p.rect.x,
                    std::min(p.rect.x + p.rect.w - thumbW, p.rect.x + fillW - thumbW * 0.5f));
                pushSolidRect(batch, thumbX, p.rect.y - 2.0f, thumbW, p.rect.h + 4.0f,
                              p.focused ? UiColor{255, 224, 130, 255} : UiColor{235, 240, 242, 255});
                pushBorderRect(batch, p.rect, p.borderColor, p.focused ? 2.0f : 1.0f);
                if (!p.text.empty()) {
                    pushTextRun(batch, p.rect, p.text, UiColor{240, 244, 246, 255},
                                std::max(10.0f, p.fontSize - 2.0f), true, true);
                }
                break;
            }
            case UiPrimitiveKind::Badge: {
                pushSolidRect(batch, p.rect.x, p.rect.y, p.rect.w, p.rect.h, p.color);
                const UiColor fg = (p.borderColor.a > 0u) ? p.borderColor : UiColor{240, 244, 246, 255};
                pushBorderRect(batch, p.rect, fg, 1.0f);
                if (!p.text.empty()) {
                    pushTextRun(batch, p.rect, p.text, fg, p.fontSize, true, true);
                }
                break;
            }
            case UiPrimitiveKind::ImageQuad: {
                const bool isBackdrop = (p.itemId == "backdrop");
                const UiColor cardBg = isBackdrop ? UiColor{18, 24, 28, 72} : UiColor{24, 34, 38, 225};
                pushSolidRect(batch, p.rect.x, p.rect.y, p.rect.w, p.rect.h, cardBg);
                if (!isBackdrop) {
                    const UiColor border = (p.borderColor.a > 0u) ? p.borderColor : UiColor{120, 140, 130, 255};
                    pushBorderRect(batch, p.rect, border, (p.focused || p.hovered) ? 2.0f : 1.0f);
                    if (!p.text.empty() && p.rect.w >= 28.0f && p.rect.h >= 16.0f) {
                        pushTextRun(batch, p.rect, p.text, border, 11.0f, true, true);
                    }
                }
                break;
            }
        }
    }

    return batch;
}

#if defined(_WIN32) && defined(_WIN64)

MenuD3D11Rasterizer::~MenuD3D11Rasterizer() noexcept {
    shutdown();
}

void MenuD3D11Rasterizer::setError(const char* message) noexcept {
    try {
        lastError_ = message ? message : "";
    } catch (...) {
    }
}

void MenuD3D11Rasterizer::setInterfaceRoot(std::filesystem::path root) {
    releaseTextureCache();
    assetCache_.setInterfaceRoot(std::move(root));
}

void MenuD3D11Rasterizer::releaseTextureCache() noexcept {
    for (auto& kv : srvCache_) {
        safeRelease(kv.second.srv);
        safeRelease(kv.second.tex);
    }
    srvCache_.clear();
}

ID3D11ShaderResourceView* MenuD3D11Rasterizer::getOrUploadTexture(
    const std::string& cacheKey,
    const DecodedImageRgba8& image) noexcept {
    if (!device_ || image.empty()) {
        return nullptr;
    }
    if (auto it = srvCache_.find(cacheKey); it != srvCache_.end()) {
        return it->second.srv;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = image.width;
    td.Height = image.height;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = image.rgba.data();
    init.SysMemPitch = image.width * 4u;

    CachedTexture entry{};
    entry.width = image.width;
    entry.height = image.height;
    if (FAILED(device_->CreateTexture2D(&td, &init, &entry.tex))) {
        return nullptr;
    }
    if (FAILED(device_->CreateShaderResourceView(entry.tex, nullptr, &entry.srv))) {
        safeRelease(entry.tex);
        return nullptr;
    }
    auto [it, ok] = srvCache_.emplace(cacheKey, entry);
    (void)ok;
    return it->second.srv;
}

ID3D11ShaderResourceView* MenuD3D11Rasterizer::getOrLoadImageSrv(
    std::string_view assetKey) noexcept {
    if (assetKey.empty() || !assetCache_.hasInterfaceRoot()) {
        return nullptr;
    }
    std::string key("img:");
    key.append(assetKey);
    if (auto it = srvCache_.find(key); it != srvCache_.end()) {
        return it->second.srv;
    }
    const DecodedImageRgba8* img = assetCache_.getImage(assetKey);
    if (!img) {
        return nullptr;
    }
    return getOrUploadTexture(key, *img);
}

ID3D11ShaderResourceView* MenuD3D11Rasterizer::getOrLoadFontSrv(
    const AuthenticBitmapFont& font) noexcept {
    if (!font.valid()) {
        return nullptr;
    }
    std::string key("font:");
    key.append(font.aliasKey);
    return getOrUploadTexture(key, font.atlas);
}

void MenuD3D11Rasterizer::shutdown() noexcept {
    releaseTextureCache();
    safeRelease(linearSamplerState_);
    safeRelease(vertexBuffer_);
    safeRelease(atlasSrv_);
    safeRelease(atlasTex_);
    safeRelease(samplerState_);
    safeRelease(rasterState_);
    safeRelease(depthState_);
    safeRelease(blendState_);
    safeRelease(inputLayout_);
    safeRelease(ps_);
    safeRelease(vs_);
    safeRelease(device_);
    vertexBufferCapacity_ = 0u;
    initialized_ = false;
    lastVertexCount_ = 0u;
    lastQuadCount_ = 0u;
    lastTextGlyphCount_ = 0u;
    lastDrawCallCount_ = 0u;
}

HRESULT MenuD3D11Rasterizer::initialize(ID3D11Device* device) noexcept {
    shutdown();
    if (!device) {
        setError("MenuD3D11Rasterizer::initialize: null device");
        return E_INVALIDARG;
    }

    device_ = device;
    device_->AddRef();

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    HRESULT hr = D3DCompile(kMenuVsSource, std::strlen(kMenuVsSource), "MenuVS",
                            nullptr, nullptr, "main", "vs_4_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob);
    if (FAILED(hr)) {
        setError(errBlob ? static_cast<const char*>(errBlob->GetBufferPointer()) : "Menu VS compile failed");
        safeRelease(errBlob);
        shutdown();
        return hr;
    }
    safeRelease(errBlob);

    hr = D3DCompile(kMenuPsSource, std::strlen(kMenuPsSource), "MenuPS",
                    nullptr, nullptr, "main", "ps_4_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob);
    if (FAILED(hr)) {
        setError(errBlob ? static_cast<const char*>(errBlob->GetBufferPointer()) : "Menu PS compile failed");
        safeRelease(errBlob);
        safeRelease(vsBlob);
        shutdown();
        return hr;
    }
    safeRelease(errBlob);

    hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_);
    if (SUCCEEDED(hr)) {
        hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_);
    }
    if (SUCCEEDED(hr)) {
        const D3D11_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(MenuRasterVertex, x), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(MenuRasterVertex, u), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(MenuRasterVertex, r), D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        hr = device_->CreateInputLayout(layout, 3u, vsBlob->GetBufferPointer(),
                                        vsBlob->GetBufferSize(), &inputLayout_);
    }
    safeRelease(vsBlob);
    safeRelease(psBlob);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create shaders/input layout");
        shutdown();
        return hr;
    }

    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device_->CreateBlendState(&blendDesc, &blendState_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create blend state");
        shutdown();
        return hr;
    }

    D3D11_DEPTH_STENCIL_DESC depthDesc{};
    depthDesc.DepthEnable = FALSE;
    depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depthDesc.StencilEnable = FALSE;
    hr = device_->CreateDepthStencilState(&depthDesc, &depthState_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create depth state");
        shutdown();
        return hr;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode = D3D11_FILL_SOLID;
    rsDesc.CullMode = D3D11_CULL_NONE;
    rsDesc.DepthClipEnable = TRUE;
    rsDesc.ScissorEnable = FALSE;
    hr = device_->CreateRasterizerState(&rsDesc, &rasterState_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create rasterizer state");
        shutdown();
        return hr;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device_->CreateSamplerState(&sampDesc, &samplerState_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create sampler state");
        shutdown();
        return hr;
    }

    D3D11_SAMPLER_DESC linDesc = sampDesc;
    linDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    hr = device_->CreateSamplerState(&linDesc, &linearSamplerState_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create linear sampler state");
        shutdown();
        return hr;
    }

    try {
        if (!assetCache_.hasInterfaceRoot()) {
            std::filesystem::path discovered = discoverInterfaceRoot();
            if (!discovered.empty()) {
                assetCache_.setInterfaceRoot(std::move(discovered));
            }
        }
    } catch (...) {
    }

    const std::vector<std::uint8_t> atlasPixels = buildMenuAtlasRgba8();
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = kMenuAtlasWidth;
    texDesc.Height = kMenuAtlasHeight;
    texDesc.MipLevels = 1u;
    texDesc.ArraySize = 1u;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1u;
    texDesc.Usage = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = atlasPixels.data();
    initData.SysMemPitch = kMenuAtlasWidth * 4u;
    hr = device_->CreateTexture2D(&texDesc, &initData, &atlasTex_);
    if (SUCCEEDED(hr)) {
        hr = device_->CreateShaderResourceView(atlasTex_, nullptr, &atlasSrv_);
    }
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create font/solid atlas");
        shutdown();
        return hr;
    }

    hr = ensureVertexBuffer(device_, 4096u);
    if (FAILED(hr)) {
        shutdown();
        return hr;
    }

    lastError_.clear();
    initialized_ = true;
    return S_OK;
}

HRESULT MenuD3D11Rasterizer::ensureVertexBuffer(ID3D11Device* device,
                                                std::size_t vertexCount) noexcept {
    if (vertexBuffer_ != nullptr && vertexCount <= vertexBufferCapacity_) {
        return S_OK;
    }
    const std::size_t newCap = std::max(vertexCount, std::max<std::size_t>(4096u, vertexBufferCapacity_ * 2u));
    safeRelease(vertexBuffer_);
    vertexBufferCapacity_ = 0u;

    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(newCap * sizeof(MenuRasterVertex));
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    const HRESULT hr = device->CreateBuffer(&desc, nullptr, &vertexBuffer_);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer: failed to create dynamic vertex buffer");
        return hr;
    }
    vertexBufferCapacity_ = newCap;
    return S_OK;
}

HRESULT MenuD3D11Rasterizer::render(ID3D11DeviceContext* context,
                                    ID3D11RenderTargetView* rtv,
                                    float viewportWidth,
                                    float viewportHeight,
                                    const UiDrawList& drawList) noexcept {
    if (!initialized_ || !device_ || !context || !rtv) {
        setError("MenuD3D11Rasterizer::render: not initialized or null argument");
        return E_INVALIDARG;
    }

    lastVertexCount_ = 0u;
    lastQuadCount_ = 0u;
    lastTextGlyphCount_ = 0u;
    lastDrawCallCount_ = 0u;

    if (!std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
        viewportWidth <= 0.0f || viewportHeight <= 0.0f) {
        setError("MenuD3D11Rasterizer::render: invalid viewport dimensions");
        return E_INVALIDARG;
    }

    struct DrawSpan {
        ID3D11ShaderResourceView* srv = nullptr;
        ID3D11SamplerState* sampler = nullptr;
        std::size_t startVertex = 0u;
        std::size_t vertexCount = 0u;
    };

    std::vector<MenuRasterVertex> authVertices;
    std::vector<DrawSpan> spans;
    std::size_t quadCount = 0u;
    std::size_t glyphCount = 0u;

    auto appendSpanQuad = [&](ID3D11ShaderResourceView* srv,
                              ID3D11SamplerState* samp,
                              float x, float y, float w, float h,
                              float u0, float v0, float u1, float v1,
                              const UiColor& color,
                              bool isGlyph) {
        if (!srv || w <= 0.0f || h <= 0.0f || color.a == 0u) {
            return;
        }
        const float invW = 2.0f / viewportWidth;
        const float invH = 2.0f / viewportHeight;
        const float sx0 = isGlyph ? x : std::floor(x + 0.5f);
        const float sy0 = isGlyph ? y : std::floor(y + 0.5f);
        const float sx1 = isGlyph ? (x + w) : std::floor(x + w + 0.5f);
        const float sy1 = isGlyph ? (y + h) : std::floor(y + h + 0.5f);
        const float x0 = sx0 * invW - 1.0f;
        const float x1 = sx1 * invW - 1.0f;
        const float y0 = 1.0f - sy0 * invH;
        const float y1 = 1.0f - sy1 * invH;
        const float r = static_cast<float>(color.r) * (1.0f / 255.0f);
        const float g = static_cast<float>(color.g) * (1.0f / 255.0f);
        const float b = static_cast<float>(color.b) * (1.0f / 255.0f);
        const float a = static_cast<float>(color.a) * (1.0f / 255.0f);

        if (spans.empty() || spans.back().srv != srv || spans.back().sampler != samp) {
            spans.push_back(DrawSpan{srv, samp, authVertices.size(), 0u});
        }
        const MenuRasterVertex tl{x0, y0, u0, v0, r, g, b, a};
        const MenuRasterVertex tr{x1, y0, u1, v0, r, g, b, a};
        const MenuRasterVertex bl{x0, y1, u0, v1, r, g, b, a};
        const MenuRasterVertex br{x1, y1, u1, v1, r, g, b, a};
        authVertices.push_back(tl);
        authVertices.push_back(tr);
        authVertices.push_back(br);
        authVertices.push_back(tl);
        authVertices.push_back(br);
        authVertices.push_back(bl);
        spans.back().vertexCount += 6u;
        ++quadCount;
        if (isGlyph) {
            ++glyphCount;
        }
    };

    if (assetCache_.hasInterfaceRoot()) {
        const ScreenTransform640 t = computeScreenTransform640(viewportWidth, viewportHeight);
        auto appendFallbackPrimitive = [&](const UiDrawPrimitive& prim) {
            if (!atlasSrv_) {
                return;
            }
            UiDrawList singleDl;
            singleDl.viewportW = viewportWidth;
            singleDl.viewportH = viewportHeight;
            singleDl.primitives.push_back(prim);
            const MenuRasterBatch fb = buildMenuRasterBatch(singleDl, viewportWidth, viewportHeight);
            if (fb.vertices.empty()) {
                return;
            }
            if (spans.empty() || spans.back().srv != atlasSrv_ || spans.back().sampler != samplerState_) {
                spans.push_back(DrawSpan{atlasSrv_, samplerState_, authVertices.size(), 0u});
            }
            authVertices.insert(authVertices.end(), fb.vertices.begin(), fb.vertices.end());
            spans.back().vertexCount += fb.vertices.size();
            quadCount += fb.quadCount;
            glyphCount += fb.textGlyphCount;
        };
        authVertices.reserve(drawList.primitives.size() * 24u);
        for (const UiDrawPrimitive& p : drawList.primitives) {
            if (p.kind == UiPrimitiveKind::ImageQuad && !p.assetKey.empty()) {
                ID3D11ShaderResourceView* srv = getOrLoadImageSrv(p.assetKey);
                if (srv) {
                    appendSpanQuad(srv, linearSamplerState_,
                                   p.rect.x, p.rect.y, p.rect.w, p.rect.h,
                                   p.u0, p.v0, p.u1, p.v1,
                                   p.color.a > 0u ? p.color : UiColor{255, 255, 255, 255},
                                   false);
                    continue;
                }
                if (p.itemId == "equip_detail_image") {
                    continue;
                }
                appendFallbackPrimitive(p);
                continue;
            } else if (p.kind == UiPrimitiveKind::Text && !p.text.empty()) {
                const AuthenticBitmapFont* font = assetCache_.getFont(
                    p.fontAlias.empty() ? std::string_view("font:f_info_14") : std::string_view(p.fontAlias));
                if (font && font->valid()) {
                    ID3D11ShaderResourceView* fontSrv = getOrLoadFontSrv(*font);
                    if (fontSrv) {
                        // Scale font cell natively to match the uniform 640x480 screen scale.
                        const float drawScale = std::max(0.25f, t.scale);
                        const float lineH = font->lineHeight * drawScale;
                        const bool hasNewline = p.text.find('\n') != std::string::npos;
                        const bool allowWrap = hasNewline || (p.rect.h >= lineH * 1.8f);

                        std::vector<std::string_view> lines;
                        if (allowWrap) {
                            auto pushWrapped = [&](std::string_view para) {
                                if (para.empty()) {
                                    lines.emplace_back();
                                    return;
                                }
                                std::size_t pos = 0u;
                                while (pos < para.size()) {
                                    while (pos < para.size() && (para[pos] == ' ' || para[pos] == '\t')) {
                                        ++pos;
                                    }
                                    if (pos >= para.size()) {
                                        break;
                                    }
                                    const std::string_view rest = para.substr(pos);
                                    if (p.rect.w <= 8.0f || font->measureText(rest, drawScale) <= p.rect.w) {
                                        lines.push_back(rest);
                                        break;
                                    }
                                    std::size_t fitCount = 0u;
                                    std::size_t lastSpace = std::string_view::npos;
                                    float accW = 0.0f;
                                    while (fitCount < rest.size()) {
                                        const unsigned char ch = static_cast<unsigned char>(rest[fitCount]);
                                        const float adv = (ch >= 32u && ch <= 127u && font->glyphs[ch - 32u].valid)
                                            ? font->glyphs[ch - 32u].advance * drawScale
                                            : font->spaceAdvance * drawScale;
                                        if (fitCount > 0u && accW + adv > p.rect.w) {
                                            break;
                                        }
                                        if (ch == ' ' || ch == '\t') {
                                            lastSpace = fitCount;
                                        }
                                        accW += adv;
                                        ++fitCount;
                                    }
                                    if (fitCount == 0u) {
                                        fitCount = 1u;
                                    } else if (fitCount < rest.size() && lastSpace != std::string_view::npos && lastSpace > 0u) {
                                        fitCount = lastSpace;
                                    }
                                    lines.push_back(rest.substr(0u, fitCount));
                                    pos += fitCount;
                                }
                            };
                            std::size_t lineStart = 0u;
                            for (std::size_t i = 0u; i <= p.text.size(); ++i) {
                                if (i == p.text.size() || p.text[i] == '\n') {
                                    std::size_t lineEnd = i;
                                    if (lineEnd > lineStart && p.text[lineEnd - 1u] == '\r') {
                                        --lineEnd;
                                    }
                                    pushWrapped(std::string_view(p.text.data() + lineStart, lineEnd - lineStart));
                                    lineStart = i + 1u;
                                }
                            }
                        } else {
                            lines.emplace_back(p.text);
                        }

                        if (!lines.empty()) {
                            float maxLineW = 0.0f;
                            for (std::string_view ln : lines) {
                                maxLineW = std::max(maxLineW, font->measureText(ln, drawScale));
                            }
                            const float fitScale = (!allowWrap && p.rect.w > 8.0f && maxLineW > p.rect.w)
                                ? drawScale * (p.rect.w / maxLineW)
                                : drawScale;
                            const float fittedH = font->lineHeight * fitScale;
                            const float lineStep = allowWrap ? (fittedH + std::max(1.0f, 2.0f * fitScale)) : fittedH;
                            const float totalH = static_cast<float>(lines.size() - 1u) * lineStep + fittedH;
                            float cy = p.rect.y;
                            if (p.centerVert && p.rect.h > totalH) {
                                cy = p.rect.y + (p.rect.h - totalH) * 0.5f;
                            }
                            const float maxY = p.rect.y + p.rect.h;
                            for (std::string_view ln : lines) {
                                if (allowWrap && cy >= maxY) {
                                    break;
                                }
                                const float fittedW = font->measureText(ln, fitScale);
                                float cx = p.rect.x;
                                if (p.centerHoriz && p.rect.w > fittedW) {
                                    cx = p.rect.x + (p.rect.w - fittedW) * 0.5f;
                                }
                                for (unsigned char rawCh : ln) {
                                    if (rawCh < 32u || rawCh > 127u) {
                                        cx += font->spaceAdvance * fitScale;
                                        continue;
                                    }
                                    const AuthenticGlyphMetrics& g = font->glyphs[rawCh - 32u];
                                    if (rawCh == ' ' || !g.valid) {
                                        cx += (g.valid ? g.advance : font->spaceAdvance) * fitScale;
                                        continue;
                                    }
                                    const float gw = g.width * fitScale;
                                    appendSpanQuad(fontSrv, linearSamplerState_,
                                                   cx, cy, gw, fittedH,
                                                   g.u0, g.v0, g.u1, g.v1,
                                                   p.color, true);
                                    cx += g.advance * fitScale;
                                }
                                cy += lineStep;
                            }
                        }
                        continue;
                    }
                }
                appendFallbackPrimitive(p);
            } else if (p.kind == UiPrimitiveKind::StrokedRect) {
                const UiColor border = (p.borderColor.a > 0u) ? p.borderColor : p.color;
                const float bt = std::min({(p.focused || p.hovered) ? 2.0f : 1.0f,
                                           p.rect.w * 0.5f, p.rect.h * 0.5f});
                if (border.a > 0u && bt > 0.0f && p.rect.w > 0.0f && p.rect.h > 0.0f) {
                    const auto appendSolid = [&](float sx, float sy, float sw, float sh) {
                        appendSpanQuad(atlasSrv_, samplerState_, sx, sy, sw, sh,
                                       kSolidU, kSolidV, kSolidU, kSolidV, border, false);
                    };
                    appendSolid(p.rect.x, p.rect.y, p.rect.w, bt);
                    appendSolid(p.rect.x, p.rect.y + p.rect.h - bt, p.rect.w, bt);
                    appendSolid(p.rect.x, p.rect.y + bt, bt, p.rect.h - 2.0f * bt);
                    appendSolid(p.rect.x + p.rect.w - bt, p.rect.y + bt, bt, p.rect.h - 2.0f * bt);
                }
            } else if (p.kind == UiPrimitiveKind::FilledRect) {
                // Only draw explicit matte backdrops (letterbox / pause dim) and the active
                // Loadout tab underline — never invented dark boxes.
                if (p.itemId == "letterbox_bg" || p.itemId == "pause_dim" ||
                    p.itemId == "loadout_tab_underline") {
                    appendSpanQuad(atlasSrv_, samplerState_,
                                   p.rect.x, p.rect.y, p.rect.w, p.rect.h,
                                   kSolidU, kSolidV, kSolidU, kSolidV,
                                   p.color, false);
                }
            } else if (p.kind == UiPrimitiveKind::SliderBar) {
                const float prog = std::isfinite(p.progress)
                    ? std::max(0.0f, std::min(1.0f, p.progress))
                    : 0.0f;
                const auto appendSolid = [&](float sx, float sy, float sw, float sh, const UiColor& sc) {
                    appendSpanQuad(atlasSrv_, samplerState_, sx, sy, sw, sh,
                                   kSolidU, kSolidV, kSolidU, kSolidV, sc, false);
                };
                const auto appendBorder = [&](const UiRect& r, const UiColor& bc, float thickness) {
                    if (bc.a == 0u || r.w <= 0.0f || r.h <= 0.0f || thickness <= 0.0f) {
                        return;
                    }
                    const float bt = std::min({thickness, r.w * 0.5f, r.h * 0.5f});
                    appendSolid(r.x, r.y, r.w, bt, bc);
                    appendSolid(r.x, r.y + r.h - bt, r.w, bt, bc);
                    appendSolid(r.x, r.y + bt, bt, r.h - 2.0f * bt, bc);
                    appendSolid(r.x + r.w - bt, r.y + bt, bt, r.h - 2.0f * bt, bc);
                };
                const UiColor trackBg{18, 24, 28, 230};
                appendSolid(p.rect.x, p.rect.y, p.rect.w, p.rect.h, trackBg);
                const float fillW = p.rect.w * prog;
                if (fillW > 0.0f) {
                    appendSolid(p.rect.x, p.rect.y, fillW, p.rect.h, p.color);
                }
                const float thumbW = std::min(6.0f, std::max(3.0f, p.rect.h * 0.4f));
                const float thumbX = std::max(
                    p.rect.x,
                    std::min(p.rect.x + p.rect.w - thumbW, p.rect.x + fillW - thumbW * 0.5f));
                appendSolid(thumbX, p.rect.y - 2.0f, thumbW, p.rect.h + 4.0f,
                            p.focused ? UiColor{255, 224, 130, 255} : UiColor{235, 240, 242, 255});
                appendBorder(p.rect, p.borderColor, p.focused ? 2.0f : 1.0f);
                if (!p.text.empty()) {
                    bool renderedAuthText = false;
                    const AuthenticBitmapFont* font = assetCache_.getFont(
                        p.fontAlias.empty() ? std::string_view("font:f_11") : std::string_view(p.fontAlias));
                    if (font && font->valid()) {
                        ID3D11ShaderResourceView* fontSrv = getOrLoadFontSrv(*font);
                        if (fontSrv) {
                            const float drawScale = std::max(0.25f, t.scale);
                            const float textW = font->measureText(p.text, drawScale);
                            const float fitScale = (p.rect.w > 4.0f && textW > p.rect.w - 4.0f)
                                ? drawScale * ((p.rect.w - 4.0f) / textW)
                                : drawScale;
                            const float fittedW = font->measureText(p.text, fitScale);
                            const float fittedH = font->lineHeight * fitScale;
                            float cx = p.rect.x + std::max(0.0f, (p.rect.w - fittedW) * 0.5f);
                            const float cy = p.rect.y + std::max(0.0f, (p.rect.h - fittedH) * 0.5f);
                            const UiColor textColor{240, 244, 246, 255};
                            for (unsigned char rawCh : p.text) {
                                if (rawCh < 32u || rawCh > 127u) {
                                    cx += font->spaceAdvance * fitScale;
                                    continue;
                                }
                                const AuthenticGlyphMetrics& g = font->glyphs[rawCh - 32u];
                                if (rawCh == ' ' || !g.valid) {
                                    cx += (g.valid ? g.advance : font->spaceAdvance) * fitScale;
                                    continue;
                                }
                                appendSpanQuad(fontSrv, linearSamplerState_,
                                               cx, cy, g.width * fitScale, fittedH,
                                               g.u0, g.v0, g.u1, g.v1,
                                               textColor, true);
                                cx += g.advance * fitScale;
                            }
                            renderedAuthText = true;
                        }
                    }
                    if (!renderedAuthText) {
                        UiDrawPrimitive txt = p;
                        txt.kind = UiPrimitiveKind::Text;
                        txt.color = UiColor{240, 244, 246, 255};
                        txt.fontSize = std::max(10.0f, p.fontSize - 2.0f);
                        txt.centerHoriz = true;
                        txt.centerVert = true;
                        appendFallbackPrimitive(txt);
                    }
                }
            } else if (p.kind == UiPrimitiveKind::Badge) {
                const auto appendSolid = [&](float sx, float sy, float sw, float sh, const UiColor& sc) {
                    appendSpanQuad(atlasSrv_, samplerState_, sx, sy, sw, sh,
                                   kSolidU, kSolidV, kSolidU, kSolidV, sc, false);
                };
                appendSolid(p.rect.x, p.rect.y, p.rect.w, p.rect.h, p.color);
                const UiColor fg = (p.borderColor.a > 0u) ? p.borderColor : UiColor{240, 244, 246, 255};
                const float bt = std::min({1.0f, p.rect.w * 0.5f, p.rect.h * 0.5f});
                if (bt > 0.0f) {
                    appendSolid(p.rect.x, p.rect.y, p.rect.w, bt, fg);
                    appendSolid(p.rect.x, p.rect.y + p.rect.h - bt, p.rect.w, bt, fg);
                    appendSolid(p.rect.x, p.rect.y + bt, bt, p.rect.h - 2.0f * bt, fg);
                    appendSolid(p.rect.x + p.rect.w - bt, p.rect.y + bt, bt, p.rect.h - 2.0f * bt, fg);
                }
                if (!p.text.empty()) {
                    bool renderedAuthText = false;
                    const AuthenticBitmapFont* font = assetCache_.getFont(
                        p.fontAlias.empty() ? std::string_view("font:f_11") : std::string_view(p.fontAlias));
                    if (font && font->valid()) {
                        ID3D11ShaderResourceView* fontSrv = getOrLoadFontSrv(*font);
                        if (fontSrv) {
                            const float drawScale = std::max(0.25f, t.scale);
                            const float textW = font->measureText(p.text, drawScale);
                            const float fitScale = (p.rect.w > 4.0f && textW > p.rect.w - 2.0f)
                                ? drawScale * ((p.rect.w - 2.0f) / textW)
                                : drawScale;
                            const float fittedW = font->measureText(p.text, fitScale);
                            const float fittedH = font->lineHeight * fitScale;
                            float cx = p.rect.x + std::max(0.0f, (p.rect.w - fittedW) * 0.5f);
                            const float cy = p.rect.y + std::max(0.0f, (p.rect.h - fittedH) * 0.5f);
                            for (unsigned char rawCh : p.text) {
                                if (rawCh < 32u || rawCh > 127u) {
                                    cx += font->spaceAdvance * fitScale;
                                    continue;
                                }
                                const AuthenticGlyphMetrics& g = font->glyphs[rawCh - 32u];
                                if (rawCh == ' ' || !g.valid) {
                                    cx += (g.valid ? g.advance : font->spaceAdvance) * fitScale;
                                    continue;
                                }
                                appendSpanQuad(fontSrv, linearSamplerState_,
                                               cx, cy, g.width * fitScale, fittedH,
                                               g.u0, g.v0, g.u1, g.v1,
                                               fg, true);
                                cx += g.advance * fitScale;
                            }
                            renderedAuthText = true;
                        }
                    }
                    if (!renderedAuthText) {
                        UiDrawPrimitive txt = p;
                        txt.kind = UiPrimitiveKind::Text;
                        txt.color = fg;
                        txt.centerHoriz = true;
                        txt.centerVert = true;
                        appendFallbackPrimitive(txt);
                    }
                }
            }
        }
    }

    MenuRasterBatch fallbackBatch;
    const MenuRasterVertex* uploadPtr = nullptr;
    std::size_t uploadCount = 0u;
    if (!spans.empty()) {
        uploadPtr = authVertices.data();
        uploadCount = authVertices.size();
    } else {
        fallbackBatch = buildMenuRasterBatch(drawList, viewportWidth, viewportHeight);
        if (fallbackBatch.vertices.empty()) {
            return S_OK;
        }
        uploadPtr = fallbackBatch.vertices.data();
        uploadCount = fallbackBatch.vertices.size();
        quadCount = fallbackBatch.quadCount;
        glyphCount = fallbackBatch.textGlyphCount;
        spans.push_back(DrawSpan{atlasSrv_, samplerState_, 0u, uploadCount});
    }

    HRESULT hr = ensureVertexBuffer(device_, uploadCount);
    if (FAILED(hr)) {
        return hr;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(vertexBuffer_, 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr)) {
        setError("MenuD3D11Rasterizer::render: Map failed");
        return hr;
    }
    std::memcpy(mapped.pData, uploadPtr, uploadCount * sizeof(MenuRasterVertex));
    context->Unmap(vertexBuffer_, 0u);

    // Save pipeline state so the 3D scene pass is never disturbed.
    ID3D11RenderTargetView* prevRtv = nullptr;
    ID3D11DepthStencilView* prevDsv = nullptr;
    context->OMGetRenderTargets(1u, &prevRtv, &prevDsv);

    UINT prevNumVp = 1u;
    D3D11_VIEWPORT prevVp{};
    context->RSGetViewports(&prevNumVp, &prevVp);

    ID3D11VertexShader* prevVs = nullptr;
    ID3D11PixelShader* prevPs = nullptr;
    context->VSGetShader(&prevVs, nullptr, nullptr);
    context->PSGetShader(&prevPs, nullptr, nullptr);

    ID3D11InputLayout* prevIl = nullptr;
    context->IAGetInputLayout(&prevIl);

    D3D11_PRIMITIVE_TOPOLOGY prevTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    context->IAGetPrimitiveTopology(&prevTopo);

    ID3D11Buffer* prevVb = nullptr;
    UINT prevStride = 0u;
    UINT prevOffset = 0u;
    context->IAGetVertexBuffers(0u, 1u, &prevVb, &prevStride, &prevOffset);

    ID3D11BlendState* prevBs = nullptr;
    FLOAT prevBlendFactor[4] = {};
    UINT prevSampleMask = 0xFFFFFFFFu;
    context->OMGetBlendState(&prevBs, prevBlendFactor, &prevSampleMask);

    ID3D11DepthStencilState* prevDss = nullptr;
    UINT prevStencilRef = 0u;
    context->OMGetDepthStencilState(&prevDss, &prevStencilRef);

    ID3D11RasterizerState* prevRs = nullptr;
    context->RSGetState(&prevRs);

    ID3D11ShaderResourceView* prevSrv = nullptr;
    context->PSGetShaderResources(0u, 1u, &prevSrv);

    ID3D11SamplerState* prevSamp = nullptr;
    context->PSGetSamplers(0u, 1u, &prevSamp);

    // Bind overlay state and issue single draw call.
    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width = viewportWidth;
    vp.Height = viewportHeight;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    const UINT stride = static_cast<UINT>(sizeof(MenuRasterVertex));
    const UINT offset = 0u;
    const FLOAT blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    context->OMSetRenderTargets(1u, &rtv, nullptr);
    context->RSSetViewports(1u, &vp);
    context->RSSetScissorRects(0u, nullptr);
    context->GSSetShader(nullptr, nullptr, 0u);
    context->HSSetShader(nullptr, nullptr, 0u);
    context->DSSetShader(nullptr, nullptr, 0u);
    context->RSSetState(rasterState_);
    context->OMSetBlendState(blendState_, blendFactor, 0xFFFFFFFFu);
    context->OMSetDepthStencilState(depthState_, 0u);
    context->IASetInputLayout(inputLayout_);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetVertexBuffers(0u, 1u, &vertexBuffer_, &stride, &offset);
    context->VSSetShader(vs_, nullptr, 0u);
    context->PSSetShader(ps_, nullptr, 0u);

    for (const DrawSpan& span : spans) {
        context->PSSetShaderResources(0u, 1u, &span.srv);
        context->PSSetSamplers(0u, 1u, &span.sampler);
        context->Draw(static_cast<UINT>(span.vertexCount), static_cast<UINT>(span.startVertex));
    }

    // Restore prior pipeline state.
    context->PSSetSamplers(0u, 1u, &prevSamp);
    context->PSSetShaderResources(0u, 1u, &prevSrv);
    context->RSSetState(prevRs);
    context->OMSetDepthStencilState(prevDss, prevStencilRef);
    context->OMSetBlendState(prevBs, prevBlendFactor, prevSampleMask);
    context->IASetVertexBuffers(0u, 1u, &prevVb, &prevStride, &prevOffset);
    context->IASetPrimitiveTopology(prevTopo);
    context->IASetInputLayout(prevIl);
    context->PSSetShader(prevPs, nullptr, 0u);
    context->VSSetShader(prevVs, nullptr, 0u);
    if (prevNumVp > 0u) {
        context->RSSetViewports(1u, &prevVp);
    }
    context->OMSetRenderTargets(1u, &prevRtv, prevDsv);

    safeRelease(prevSamp);
    safeRelease(prevSrv);
    safeRelease(prevRs);
    safeRelease(prevDss);
    safeRelease(prevBs);
    safeRelease(prevVb);
    safeRelease(prevIl);
    safeRelease(prevPs);
    safeRelease(prevVs);
    safeRelease(prevDsv);
    safeRelease(prevRtv);

    lastVertexCount_ = uploadCount;
    lastQuadCount_ = quadCount;
    lastTextGlyphCount_ = glyphCount;
    lastDrawCallCount_ = spans.size();
    lastError_.clear();
    return S_OK;
}

#endif // _WIN32 && _WIN64

} // namespace pp::ui
