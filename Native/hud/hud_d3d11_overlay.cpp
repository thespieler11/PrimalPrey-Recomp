#include "hud/hud_d3d11_overlay.hpp"

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "core/texture_upload.hpp"
#include "renderer/texture_upload.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pp::hud {

namespace {

inline float clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

inline HudOverlayColor defaultColorForCategory(HudOverlayCategory cat,
                                                std::string_view stem) noexcept {
    switch (cat) {
        case HudOverlayCategory::Reticle:
            if (stem.find("red") != std::string_view::npos) {
                return {1.0f, 0.25f, 0.25f, 0.92f};
            }
            if (stem.find("green") != std::string_view::npos) {
                return {0.25f, 1.0f, 0.35f, 0.92f};
            }
            return {0.95f, 0.95f, 0.95f, 0.90f};
        case HudOverlayCategory::AmmoCounter:
            return {0.92f, 0.88f, 0.70f, 0.95f};
        case HudOverlayCategory::Compass:
            return {0.82f, 0.90f, 0.80f, 0.85f};
        case HudOverlayCategory::Radar:
            if (stem.find("blip") != std::string_view::npos) {
                return {1.0f, 0.40f, 0.15f, 0.95f};
            }
            if (stem.find("beam") != std::string_view::npos) {
                return {0.25f, 0.95f, 0.45f, 0.40f};
            }
            return {0.15f, 0.45f, 0.22f, 0.72f};
        case HudOverlayCategory::Optics:
            return {0.06f, 0.08f, 0.06f, 0.78f};
        case HudOverlayCategory::CallBox:
            return {0.10f, 0.16f, 0.12f, 0.80f};
        case HudOverlayCategory::HurtFlash:
            return {1.0f, 0.05f, 0.05f, 0.80f};
        case HudOverlayCategory::NightVision:
            return {0.18f, 0.95f, 0.28f, 0.22f};
        case HudOverlayCategory::HudText:
            return {0.94f, 0.96f, 0.90f, 0.95f};
        case HudOverlayCategory::Other:
            return {0.85f, 0.85f, 0.85f, 0.75f};
    }
    return {1.0f, 1.0f, 1.0f, 1.0f};
}

inline HudOverlayCategory classifySpriteStem(std::string_view stem) noexcept {
    if (stem.find("scope") != std::string_view::npos ||
        stem.find("binoc") != std::string_view::npos ||
        stem.find("optics") != std::string_view::npos) {
        return HudOverlayCategory::Optics;
    }
    if (stem.find("reticle") != std::string_view::npos ||
        stem.find("crosshair") != std::string_view::npos) {
        return HudOverlayCategory::Reticle;
    }
    if (stem.find("tsu") != std::string_view::npos ||
        stem.find("radar") != std::string_view::npos ||
        stem.find("blip") != std::string_view::npos) {
        return HudOverlayCategory::Radar;
    }
    if (stem.find("compass") != std::string_view::npos) {
        return HudOverlayCategory::Compass;
    }
    if (stem.find("callbox") != std::string_view::npos) {
        return HudOverlayCategory::CallBox;
    }
    if (stem.find("hurt") != std::string_view::npos ||
        stem.find("blood") != std::string_view::npos) {
        return HudOverlayCategory::HurtFlash;
    }
    if (stem.find("night") != std::string_view::npos ||
        stem.find("nvg") != std::string_view::npos) {
        return HudOverlayCategory::NightVision;
    }
    if (stem.find("ammo") != std::string_view::npos ||
        stem.find("hud_icon_") != std::string_view::npos ||
        stem.find("bar_") != std::string_view::npos) {
        return HudOverlayCategory::AmmoCounter;
    }
    return HudOverlayCategory::Other;
}

inline void fillQuadNdc(HudOverlayQuad& q, float vw, float vh) noexcept {
    const float invW = (vw > 0.0f) ? (2.0f / vw) : 0.0f;
    const float invH = (vh > 0.0f) ? (2.0f / vh) : 0.0f;
    q.ndcMinX = q.x * invW - 1.0f;
    q.ndcMaxX = (q.x + q.width) * invW - 1.0f;
    // Pixel Y grows downward; NDC Y grows upward.
    q.ndcMaxY = 1.0f - q.y * invH;
    q.ndcMinY = 1.0f - (q.y + q.height) * invH;
}

inline void incrementCategoryCount(HudOverlayDrawList& out, HudOverlayCategory cat) noexcept {
    switch (cat) {
        case HudOverlayCategory::Reticle:
            ++out.reticleQuadCount;
            out.reticleVisible = true;
            break;
        case HudOverlayCategory::AmmoCounter:
            ++out.ammoQuadCount;
            break;
        case HudOverlayCategory::Compass:
            ++out.compassQuadCount;
            break;
        case HudOverlayCategory::Radar:
            ++out.radarQuadCount;
            out.radarVisible = true;
            break;
        case HudOverlayCategory::Optics:
            ++out.opticsQuadCount;
            out.opticsActive = true;
            break;
        case HudOverlayCategory::CallBox:
            ++out.callBoxQuadCount;
            out.callBoxActive = true;
            break;
        case HudOverlayCategory::HurtFlash:
            ++out.hurtFlashQuadCount;
            out.hurtFlashActive = true;
            break;
        case HudOverlayCategory::NightVision:
            ++out.nightVisionQuadCount;
            out.nightVisionActive = true;
            break;
        case HudOverlayCategory::HudText:
            ++out.textQuadCount;
            break;
        case HudOverlayCategory::Other:
            break;
    }
}

} // namespace

const char* hudOverlayCategoryLabel(HudOverlayCategory category) noexcept {
    switch (category) {
        case HudOverlayCategory::Reticle: return "reticle";
        case HudOverlayCategory::AmmoCounter: return "ammo";
        case HudOverlayCategory::Compass: return "compass";
        case HudOverlayCategory::Radar: return "radar";
        case HudOverlayCategory::Optics: return "optics";
        case HudOverlayCategory::CallBox: return "callbox";
        case HudOverlayCategory::HurtFlash: return "hurt_flash";
        case HudOverlayCategory::NightVision: return "night_vision";
        case HudOverlayCategory::HudText: return "text";
        case HudOverlayCategory::Other: return "other";
    }
    return "other";
}

HudOverlayDrawList buildHudOverlayDrawList(const HudFrameOutput& frame,
                                           float viewportWidth,
                                           float viewportHeight,
                                           bool nightVisionActive,
                                           float hurtFlashAlpha,
                                           const HudSpriteCommand* hurtFlashOverlay,
                                           const HudOverlayBuildOptions& options) {
    HudOverlayDrawList out{};
    out.viewportWidth = (std::isfinite(viewportWidth) && viewportWidth > 0.0f)
                            ? viewportWidth
                            : 1024.0f;
    out.viewportHeight = (std::isfinite(viewportHeight) && viewportHeight > 0.0f)
                             ? viewportHeight
                             : 768.0f;

    out.quads.reserve(frame.mergedSprites.size() + frame.mergedTexts.size() + 2u);

    if (nightVisionActive && options.includeNightVisionTint) {
        HudOverlayQuad nvg{};
        nvg.x = 0.0f;
        nvg.y = 0.0f;
        nvg.width = out.viewportWidth;
        nvg.height = out.viewportHeight;
        nvg.layer = -100;
        nvg.blendMode = CrosshairBlendMode::Additive;
        nvg.category = HudOverlayCategory::NightVision;
        nvg.color = {0.15f, 0.90f, 0.25f, clamp01(options.nightVisionTintAlpha)};
        nvg.spriteTint = nvg.color;
        nvg.stem = "night_vision_overlay";
        fillQuadNdc(nvg, out.viewportWidth, out.viewportHeight);
        incrementCategoryCount(out, nvg.category);
        out.quads.push_back(std::move(nvg));
    } else if (nightVisionActive) {
        out.nightVisionActive = true;
    }

    for (const HudSpriteCommand& sp : frame.mergedSprites) {
        if (!std::isfinite(sp.rect.x) || !std::isfinite(sp.rect.y) ||
            !std::isfinite(sp.rect.w) || !std::isfinite(sp.rect.h) ||
            sp.rect.w <= 0.0f || sp.rect.h <= 0.0f) {
            continue;
        }
        HudOverlayQuad q{};
        q.x = sp.rect.x;
        q.y = sp.rect.y;
        q.width = sp.rect.w;
        q.height = sp.rect.h;
        q.layer = sp.layer;
        q.blendMode = sp.blend;
        q.category = classifySpriteStem(sp.textureStem);
        if (sp.id == "reticle_primary" &&
            (frame.baseLayout.reticle.mode == ReticleMode::Scope ||
             frame.baseLayout.reticle.mode == ReticleMode::Binoculars)) {
            q.category = HudOverlayCategory::Optics;
        }
        q.color = defaultColorForCategory(q.category, sp.textureStem);
        q.spriteTint.r = clamp01(static_cast<float>(sp.tint.r) / 255.0f);
        q.spriteTint.g = clamp01(static_cast<float>(sp.tint.g) / 255.0f);
        q.spriteTint.b = clamp01(static_cast<float>(sp.tint.b) / 255.0f);
        q.spriteTint.a = clamp01(static_cast<float>(sp.tint.a) / 255.0f);
        q.color.r = clamp01(q.color.r * q.spriteTint.r);
        q.color.g = clamp01(q.color.g * q.spriteTint.g);
        q.color.b = clamp01(q.color.b * q.spriteTint.b);
        q.color.a = clamp01(q.color.a * q.spriteTint.a);
        if (std::isfinite(sp.uvOffsetU) && std::isfinite(sp.uvWidth) && sp.uvWidth > 0.0f) {
            q.uvMinX = sp.uvOffsetU;
            q.uvMaxX = sp.uvOffsetU + sp.uvWidth;
        }
        q.stem = sp.textureStem;
        fillQuadNdc(q, out.viewportWidth, out.viewportHeight);
        incrementCategoryCount(out, q.category);
        out.quads.push_back(std::move(q));
    }

    if (options.includeTextBoxes) {
        for (const HudTextCommand& txt : frame.mergedTexts) {
            if (txt.text.empty() || !std::isfinite(txt.x) || !std::isfinite(txt.y)) {
                continue;
            }
            const float charW = (options.fallbackTextCharWidth > 0.0f)
                                    ? options.fallbackTextCharWidth
                                    : 8.0f;
            const float lineH = (options.fallbackTextHeight > 0.0f)
                                    ? options.fallbackTextHeight
                                    : 14.0f;
            // Measure max line length and line count (splitting on '\n', stripping '\r')
            // so multi-line labels match HudD3D11Overlay glyph wrapping without distortion.
            std::size_t maxCols = 0u;
            std::size_t lineCount = 0u;
            std::size_t lineStart = 0u;
            const std::size_t totalLen = txt.text.size();
            for (std::size_t i = 0u; i <= totalLen; ++i) {
                if (i == totalLen || txt.text[i] == '\n') {
                    std::size_t lineEnd = i;
                    if (lineEnd > lineStart && txt.text[lineEnd - 1u] == '\r') {
                        --lineEnd;
                    }
                    maxCols = std::max(maxCols, lineEnd - lineStart);
                    ++lineCount;
                    lineStart = i + 1u;
                }
            }
            if (maxCols == 0u || lineCount == 0u) {
                continue;
            }
            HudOverlayQuad q{};
            q.x = txt.x;
            q.y = txt.y;
            q.width = static_cast<float>(maxCols) * charW;
            q.height = static_cast<float>(lineCount) * lineH;
            q.layer = txt.layer;
            q.blendMode = CrosshairBlendMode::AlphaBlend;
            q.category = (txt.id.find("ammo") != std::string::npos)
                             ? HudOverlayCategory::AmmoCounter
                             : ((txt.id.find("callbox") != std::string::npos)
                                    ? HudOverlayCategory::CallBox
                                    : HudOverlayCategory::HudText);
            q.color.r = clamp01(static_cast<float>(txt.color.r) / 255.0f);
            q.color.g = clamp01(static_cast<float>(txt.color.g) / 255.0f);
            q.color.b = clamp01(static_cast<float>(txt.color.b) / 255.0f);
            q.color.a = clamp01(static_cast<float>(txt.color.a) / 255.0f);
            q.spriteTint = q.color;
            q.stem = txt.id;
            q.label = txt.text;
            fillQuadNdc(q, out.viewportWidth, out.viewportHeight);
            incrementCategoryCount(out, q.category);
            out.quads.push_back(std::move(q));
        }
    }

    const float clampedHurtAlpha = clamp01(hurtFlashAlpha);
    if (options.includeHurtFlash && clampedHurtAlpha > 0.0f) {
        HudOverlayQuad hf{};
        if (hurtFlashOverlay != nullptr &&
            hurtFlashOverlay->rect.w > 0.0f &&
            hurtFlashOverlay->rect.h > 0.0f) {
            hf.x = hurtFlashOverlay->rect.x;
            hf.y = hurtFlashOverlay->rect.y;
            hf.width = hurtFlashOverlay->rect.w;
            hf.height = hurtFlashOverlay->rect.h;
            hf.layer = hurtFlashOverlay->layer;
            hf.stem = hurtFlashOverlay->textureStem;
        } else {
            hf.x = 0.0f;
            hf.y = 0.0f;
            hf.width = out.viewportWidth;
            hf.height = out.viewportHeight;
            hf.layer = 1000;
            hf.stem = "hud_hurt_flash";
        }
        hf.blendMode = CrosshairBlendMode::AlphaBlend;
        hf.category = HudOverlayCategory::HurtFlash;
        hf.color = {1.0f, 0.05f, 0.05f, clampedHurtAlpha};
        hf.spriteTint = hf.color;
        fillQuadNdc(hf, out.viewportWidth, out.viewportHeight);
        incrementCategoryCount(out, hf.category);
        out.quads.push_back(std::move(hf));
    }

    std::stable_sort(out.quads.begin(), out.quads.end(),
                     [](const HudOverlayQuad& a, const HudOverlayQuad& b) {
                         return a.layer < b.layer;
                     });
    return out;
}

HudOverlayDrawList buildHudOverlayDrawList(const pp::audio::AudioHudStepResult& step,
                                           float viewportWidth,
                                           float viewportHeight,
                                           bool nightVisionActive,
                                           const HudOverlayBuildOptions& options) {
    return buildHudOverlayDrawList(
        step.hudFrame,
        viewportWidth,
        viewportHeight,
        nightVisionActive,
        step.hasHurtFlashOverlay ? step.hurtFlashAlpha : 0.0f,
        step.hasHurtFlashOverlay ? &step.hurtFlashOverlay : nullptr,
        options);
}

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)

HudD3D11Overlay::~HudD3D11Overlay() {
    shutdown();
}

HRESULT HudD3D11Overlay::initialize(ID3D11Device* device) {
    shutdown();
    if (!device) {
        return E_INVALIDARG;
    }

    const std::uint32_t whitePixel = 0xFFFFFFFFu;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 1u;
    desc.Height = 1u;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = &whitePixel;
    init.SysMemPitch = sizeof(std::uint32_t);

    HRESULT hr = device->CreateTexture2D(&desc, &init, &whiteTexture_);
    if (FAILED(hr)) {
        shutdown();
        return hr;
    }

    hr = device->CreateShaderResourceView(whiteTexture_, nullptr, &whiteSrv_);
    if (FAILED(hr)) {
        shutdown();
        return hr;
    }

    hr = createBitmapFontAtlas(device);
    if (FAILED(hr)) {
        shutdown();
        return hr;
    }

    hr = createFallbackSprites(device);
    if (FAILED(hr)) {
        shutdown();
        return hr;
    }
    device_ = device;
    return S_OK;
}

HRESULT HudD3D11Overlay::createBitmapFontAtlas(ID3D11Device* device) {
    // Self-contained 5x7 monochrome ASCII (32..126) bitmap font packed into a
    // 16x6 grid of 6x8 cells (96x48 RGBA8, white RGB + 0/255 alpha).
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
        {0x06,0x08,0x1C,0x08,0x08,0x08,0x08}, // 'f'
        {0x00,0x00,0x0F,0x11,0x0F,0x01,0x0E}, // 'g'
        {0x10,0x10,0x1E,0x11,0x11,0x11,0x11}, // 'h'
        {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, // 'i'
        {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, // 'j'
        {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, // 'k'
        {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, // 'l'
        {0x00,0x00,0x1A,0x15,0x15,0x15,0x15}, // 'm'
        {0x00,0x00,0x1E,0x11,0x11,0x11,0x11}, // 'n'
        {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, // 'o'
        {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}, // 'p'
        {0x00,0x00,0x0F,0x11,0x0F,0x01,0x01}, // 'q'
        {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, // 'r'
        {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}, // 's'
        {0x08,0x08,0x1C,0x08,0x08,0x09,0x06}, // 't'
        {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, // 'u'
        {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, // 'v'
        {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, // 'w'
        {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, // 'x'
        {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E}, // 'y'
        {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, // 'z'
        {0x02,0x04,0x04,0x08,0x04,0x04,0x02}, // '{'
        {0x04,0x04,0x04,0x04,0x04,0x04,0x04}, // '|'
        {0x08,0x04,0x04,0x02,0x04,0x04,0x08}, // '}'
        {0x00,0x08,0x15,0x02,0x00,0x00,0x00}, // '~'
    };

    static constexpr std::uint32_t kCols = 16u;
    static constexpr std::uint32_t kRows = 6u;
    static constexpr std::uint32_t kCellW = 6u;
    static constexpr std::uint32_t kCellH = 8u;
    static constexpr std::uint32_t kTexW = kCols * kCellW;
    static constexpr std::uint32_t kTexH = kRows * kCellH;

    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(kTexW) * kTexH, 0x00FFFFFFu);
    for (std::uint32_t idx = 0u; idx < 95u; ++idx) {
        const std::uint32_t gx = (idx % kCols) * kCellW;
        const std::uint32_t gy = (idx / kCols) * kCellH;
        for (std::uint32_t row = 0u; row < 7u; ++row) {
            const std::uint8_t bits = kGlyphs5x7[idx][row];
            for (std::uint32_t col = 0u; col < 5u; ++col) {
                if ((bits & (1u << (4u - col))) != 0u) {
                    const std::size_t px = static_cast<std::size_t>(gy + row) * kTexW + (gx + col);
                    pixels[px] = 0xFFFFFFFFu;
                }
            }
        }
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = kTexW;
    desc.Height = kTexH;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = kTexW * sizeof(std::uint32_t);

    HRESULT hr = device->CreateTexture2D(&desc, &init, &fontTexture_);
    if (FAILED(hr)) {
        return hr;
    }
    return device->CreateShaderResourceView(fontTexture_, nullptr, &fontSrv_);
}

HRESULT HudD3D11Overlay::createRgbaTextureSrv(ID3D11Device* device,
                                              std::uint32_t width,
                                              std::uint32_t height,
                                              const std::vector<std::uint32_t>& rgbaPixels,
                                              d3d11::ComRef<ID3D11ShaderResourceView>& outSrv) {
    outSrv.reset();
    if (!device || width == 0u || height == 0u ||
        rgbaPixels.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return E_INVALIDARG;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgbaPixels.data();
    init.SysMemPitch = width * sizeof(std::uint32_t);

    d3d11::ComRef<ID3D11Texture2D> tex;
    HRESULT hr = device->CreateTexture2D(&desc, &init, tex.put());
    if (FAILED(hr)) {
        return hr;
    }
    return device->CreateShaderResourceView(tex.get(), nullptr, outSrv.put());
}

HRESULT HudD3D11Overlay::createFallbackSprites(ID3D11Device* device) {
    auto packRgba = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(r) |
               (static_cast<std::uint32_t>(g) << 8u) |
               (static_cast<std::uint32_t>(b) << 16u) |
               (static_cast<std::uint32_t>(a) << 24u);
    };

    // 1. 1x1 fully transparent pixel for missing optional overlay layers (e.g. tsu_map).
    {
        const std::vector<std::uint32_t> px(1u, 0x00000000u);
        const HRESULT hr = createRgbaTextureSrv(device, 1u, 1u, px, transparentSrv_);
        if (FAILED(hr)) return hr;
    }

    // 2. 64x64 transparent crosshair arms with center gap (eliminates opaque white square).
    {
        constexpr std::uint32_t kSize = 64u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 31.5f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = std::fabs(static_cast<float>(x) - c);
                const float dy = std::fabs(static_cast<float>(y) - c);
                const bool onHoriz = (dy <= 1.2f && dx >= 6.0f && dx <= 24.0f);
                const bool onVert = (dx <= 1.2f && dy >= 6.0f && dy <= 24.0f);
                const bool onOutline =
                    ((dy <= 2.2f && dx >= 5.0f && dx <= 25.0f) ||
                     (dx <= 2.2f && dy >= 5.0f && dy <= 25.0f));
                if (onHoriz || onVert) {
                    px[y * kSize + x] = packRgba(255, 255, 255, 240);
                } else if (onOutline) {
                    px[y * kSize + x] = packRgba(16, 20, 16, 150);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, reticleCrossFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 3. 64x64 thin circular indicator ring on transparent background.
    {
        constexpr std::uint32_t kSize = 64u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 31.5f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy);
                const float d = std::fabs(r - 25.0f);
                if (d <= 2.0f) {
                    const float a = std::clamp(1.0f - d / 2.0f, 0.0f, 1.0f);
                    px[y * kSize + x] = packRgba(255, 255, 255, static_cast<std::uint8_t>(a * 220.0f));
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, reticleRingFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 4. 32x32 soft circular dot (reused for reticle center dot and radar blips).
    {
        constexpr std::uint32_t kSize = 32u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 15.5f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy) / 14.0f;
                if (r <= 1.0f) {
                    const float a = std::clamp((1.0f - r) * 2.4f, 0.0f, 1.0f);
                    px[y * kSize + x] = packRgba(255, 255, 255, static_cast<std::uint8_t>(a * 255.0f));
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, dotFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 5. 128x128 translucent circular radar disc with subtle bezel & range rings.
    {
        constexpr std::uint32_t kSize = 128u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 63.5f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy);
                if (r > 62.5f) {
                    continue;
                }
                if (r >= 58.5f) {
                    px[y * kSize + x] = packRgba(125, 195, 130, 195);
                } else if (std::fabs(r - 40.0f) <= 0.9f || std::fabs(r - 20.0f) <= 0.9f) {
                    px[y * kSize + x] = packRgba(110, 185, 118, 115);
                } else if (std::fabs(dx) <= 0.8f || std::fabs(dy) <= 0.8f) {
                    px[y * kSize + x] = packRgba(90, 160, 100, 85);
                } else {
                    const float edgeFade = (r > 56.0f) ? (1.0f - (r - 56.0f) / 6.5f) : 1.0f;
                    const std::uint8_t a = static_cast<std::uint8_t>(std::clamp(edgeFade, 0.0f, 1.0f) * 105.0f);
                    px[y * kSize + x] = packRgba(18, 42, 24, a);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, radarDiscFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 6. 128x128 faint radial radar sweep sector (transparent outside circle).
    {
        constexpr std::uint32_t kSize = 128u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 63.5f;
        constexpr float kPi = 3.14159265358979323846f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy);
                if (r > 58.0f || r < 4.0f) continue;
                float ang = std::atan2(dx, -dy); // 0 = up/north
                if (ang < 0.0f) ang += 2.0f * kPi;
                if (ang <= 0.70f) {
                    const float fade = 1.0f - (ang / 0.70f);
                    const std::uint8_t a = static_cast<std::uint8_t>(fade * fade * 90.0f);
                    px[y * kSize + x] = packRgba(120, 235, 140, a);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, radarSweepFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 7. 128x128 radar compass bezel tick ring (transparent interior & exterior).
    {
        constexpr std::uint32_t kSize = 128u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 63.5f;
        constexpr float kPi = 3.14159265358979323846f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy);
                if (r < 50.0f || r > 58.0f) continue;
                float ang = std::atan2(dx, -dy);
                if (ang < 0.0f) ang += 2.0f * kPi;
                const float deg = ang * (180.0f / kPi);
                const float mod30 = std::fmod(deg, 30.0f);
                const float dist30 = std::min(mod30, 30.0f - mod30);
                const float mod90 = std::fmod(deg, 90.0f);
                const float dist90 = std::min(mod90, 90.0f - mod90);
                if (dist90 <= 1.8f && r >= 50.0f) {
                    px[y * kSize + x] = packRgba(210, 240, 210, 200);
                } else if (dist30 <= 1.0f && r >= 54.0f) {
                    px[y * kSize + x] = packRgba(170, 220, 175, 145);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, radarCompassFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 8. 32x32 crisp medical cross health icon on transparent background.
    {
        constexpr std::uint32_t kSize = 32u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const bool inV = (x >= 12u && x <= 19u && y >= 5u && y <= 26u);
                const bool inH = (y >= 12u && y <= 19u && x >= 5u && x <= 26u);
                const bool outV = (x >= 11u && x <= 20u && y >= 4u && y <= 27u);
                const bool outH = (y >= 11u && y <= 20u && x >= 4u && x <= 27u);
                if (inV || inH) {
                    px[y * kSize + x] = packRgba(255, 255, 255, 235);
                } else if (outV || outH) {
                    px[y * kSize + x] = packRgba(20, 32, 22, 165);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, hudIconHealthFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 9. 32x32 crisp cartridge / ammo silhouette on transparent background.
    {
        constexpr std::uint32_t kSize = 32u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float fx = static_cast<float>(x) - 15.5f;
                const bool body = (y >= 12u && y <= 26u && std::fabs(fx) <= 4.5f);
                const bool rim = (y >= 25u && y <= 27u && std::fabs(fx) <= 5.5f);
                const float tipHalf = (y >= 5u && y < 12u) ? (static_cast<float>(y - 4u) / 8.0f) * 4.5f : -1.0f;
                const bool tip = (tipHalf >= 0.0f && std::fabs(fx) <= tipHalf);
                if (body || rim || tip) {
                    px[y * kSize + x] = packRgba(255, 245, 220, 235);
                } else {
                    const bool oBody = (y >= 11u && y <= 28u && std::fabs(fx) <= 5.8f);
                    const float oTipHalf = (y >= 4u && y < 12u) ? (static_cast<float>(y - 3u) / 8.0f) * 5.8f : -1.0f;
                    const bool oTip = (oTipHalf >= 0.0f && std::fabs(fx) <= oTipHalf);
                    if (oBody || oTip) {
                        px[y * kSize + x] = packRgba(22, 22, 18, 155);
                    }
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, hudIconAmmoFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 10. 64x16 HUD bar frame (translucent dark interior + thin crisp border).
    {
        constexpr std::uint32_t kW = 64u;
        constexpr std::uint32_t kH = 16u;
        std::vector<std::uint32_t> px(kW * kH, 0u);
        for (std::uint32_t y = 0u; y < kH; ++y) {
            for (std::uint32_t x = 0u; x < kW; ++x) {
                const bool border = (x == 0u || x == kW - 1u || y == 0u || y == kH - 1u);
                if (border) {
                    px[y * kW + x] = packRgba(210, 225, 205, 190);
                } else {
                    px[y * kW + x] = packRgba(18, 26, 20, 115);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kW, kH, px, hudBarFrameFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 11. 64x16 HUD bar fill (subtle inset so it fits cleanly inside frame).
    {
        constexpr std::uint32_t kW = 64u;
        constexpr std::uint32_t kH = 16u;
        std::vector<std::uint32_t> px(kW * kH, 0u);
        for (std::uint32_t y = 2u; y < kH - 2u; ++y) {
            for (std::uint32_t x = 2u; x < kW - 2u; ++x) {
                const float shade = (y < kH / 2u) ? 1.0f : 0.85f;
                const auto v = static_cast<std::uint8_t>(shade * 255.0f);
                px[y * kW + x] = packRgba(v, v, v, 215);
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kW, kH, px, hudBarFillFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 12. 128x32 compass strip (transparent background + heading ticks).
    {
        constexpr std::uint32_t kW = 128u;
        constexpr std::uint32_t kH = 32u;
        std::vector<std::uint32_t> px(kW * kH, 0u);
        for (std::uint32_t y = 0u; y < kH; ++y) {
            for (std::uint32_t x = 0u; x < kW; ++x) {
                if (y == 22u) {
                    px[y * kW + x] = packRgba(200, 225, 195, 120);
                } else if (x % 16u == 0u && y >= 10u && y <= 22u) {
                    px[y * kW + x] = packRgba(225, 245, 220, 205);
                } else if (x % 8u == 0u && y >= 15u && y <= 22u) {
                    px[y * kW + x] = packRgba(195, 225, 195, 150);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kW, kH, px, hudCompassStripFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 13. 256x256 circular rifle scope overlay (transparent aperture + fine mil-dot crosshair).
    {
        constexpr std::uint32_t kSize = 256u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float c = 127.5f;
        constexpr float outerR = 114.0f;
        constexpr float bezelInnerR = 109.0f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dx = static_cast<float>(x) - c;
                const float dy = static_cast<float>(y) - c;
                const float r = std::sqrt(dx * dx + dy * dy);
                if (r >= outerR) {
                    // Dark mask outside the scope ring with soft edge.
                    const float edge = std::clamp((r - outerR) / 4.0f, 0.0f, 1.0f);
                    const auto a = static_cast<std::uint8_t>(215.0f + 30.0f * edge);
                    px[y * kSize + x] = packRgba(8, 12, 10, a);
                    continue;
                }
                if (r >= bezelInnerR) {
                    px[y * kSize + x] = packRgba(20, 28, 22, 235);
                    continue;
                }
                // Crisp inner crosshair lines & mil-dot ticks.
                const float adx = std::fabs(dx);
                const float ady = std::fabs(dy);
                const bool onFineH = (ady <= 0.7f && adx <= outerR);
                const bool onFineV = (adx <= 0.7f && ady <= outerR);
                const bool onHeavyH = (ady <= 1.7f && adx >= 68.0f && adx <= outerR);
                const bool onHeavyV = (adx <= 1.7f && ady >= 68.0f && ady <= outerR);
                const bool onTickH = (ady <= 3.5f && (std::fabs(adx - 22.0f) <= 0.7f ||
                                                      std::fabs(adx - 44.0f) <= 0.7f ||
                                                      std::fabs(adx - 66.0f) <= 0.7f));
                const bool onTickV = (adx <= 3.5f && (std::fabs(dy - 22.0f) <= 0.7f ||
                                                      std::fabs(dy - 44.0f) <= 0.7f ||
                                                      std::fabs(dy - 66.0f) <= 0.7f));
                if (onHeavyH || onHeavyV) {
                    px[y * kSize + x] = packRgba(12, 16, 12, 235);
                } else if (onFineH || onFineV || onTickH || onTickV) {
                    px[y * kSize + x] = packRgba(18, 24, 18, 210);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, scopeOverlayFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    // 14. 256x256 dual-aperture binoculars mask (transparent twin lenses + subtle range ticks).
    {
        constexpr std::uint32_t kSize = 256u;
        std::vector<std::uint32_t> px(kSize * kSize, 0u);
        constexpr float cy = 127.5f;
        constexpr float lx = 88.0f;
        constexpr float rx = 167.5f;
        constexpr float lensR = 76.0f;
        for (std::uint32_t y = 0u; y < kSize; ++y) {
            for (std::uint32_t x = 0u; x < kSize; ++x) {
                const float dy = static_cast<float>(y) - cy;
                const float dL = std::sqrt((static_cast<float>(x) - lx) * (static_cast<float>(x) - lx) + dy * dy);
                const float dR = std::sqrt((static_cast<float>(x) - rx) * (static_cast<float>(x) - rx) + dy * dy);
                const float dMin = std::min(dL, dR);
                if (dMin >= lensR) {
                    const float edge = std::clamp((dMin - lensR) / 4.0f, 0.0f, 1.0f);
                    const auto a = static_cast<std::uint8_t>(210.0f + 35.0f * edge);
                    px[y * kSize + x] = packRgba(8, 12, 10, a);
                    continue;
                }
                if (dMin >= lensR - 3.5f) {
                    px[y * kSize + x] = packRgba(22, 32, 24, 225);
                    continue;
                }
                // Subtle center horizontal reticle line & vertical range ticks.
                const float cdx = std::fabs(static_cast<float>(x) - 127.5f);
                const float cdy = std::fabs(dy);
                if ((cdy <= 0.7f && cdx >= 10.0f && cdx <= 34.0f) ||
                    (cdx <= 0.7f && cdy >= 8.0f && cdy <= 22.0f) ||
                    (cdy <= 3.0f && (std::fabs(cdx - 18.0f) <= 0.7f || std::fabs(cdx - 30.0f) <= 0.7f))) {
                    px[y * kSize + x] = packRgba(210, 245, 200, 175);
                }
            }
        }
        const HRESULT hr = createRgbaTextureSrv(device, kSize, kSize, px, binocOverlayFallbackSrv_);
        if (FAILED(hr)) return hr;
    }

    return S_OK;
}

ID3D11ShaderResourceView* HudD3D11Overlay::resolveFallbackSrv(const HudOverlayQuad& q,
                                                              d3d11::BlendMode& inOutMode,
                                                              HudOverlayColor& inOutColor,
                                                              float& inOutU0,
                                                              float& inOutV0,
                                                              float& inOutU1,
                                                              float& inOutV1) const noexcept {
    // 1. Digit sprite stems ("hud_icon_0".."hud_icon_9") -> render via 5x7 font atlas.
    if (fontSrv_ != nullptr &&
        q.stem.size() == 10u &&
        q.stem.compare(0u, 9u, "hud_icon_") == 0 &&
        q.stem[9u] >= '0' && q.stem[9u] <= '9') {
        const std::uint32_t glyphIdx = static_cast<std::uint32_t>(q.stem[9u] - ' ');
        const float gx = static_cast<float>((glyphIdx % 16u) * 6u);
        const float gy = static_cast<float>((glyphIdx / 16u) * 8u);
        inOutU0 = gx / 96.0f;
        inOutV0 = gy / 48.0f;
        inOutU1 = (gx + 5.0f) / 96.0f;
        inOutV1 = (gy + 7.0f) / 48.0f;
        inOutMode = d3d11::BlendMode::Standard;
        inOutColor = {0.95f, 0.96f, 0.88f, 0.96f};
        return fontSrv_;
    }

    // 2. Reticle stems -> transparent alpha-masked crosshair / scope / ring / dot (no white square).
    if (q.category == HudOverlayCategory::Reticle) {
        inOutMode = d3d11::BlendMode::Standard;
        if (q.stem == "crosshair_indicator_ring") {
            return reticleRingFallbackSrv_ ? reticleRingFallbackSrv_.get() : whiteSrv_;
        }
        if (q.stem == "crosshair_reticle_cross" && q.width >= 120.0f && q.height >= 120.0f &&
            scopeOverlayFallbackSrv_) {
            inOutColor = {1.0f, 1.0f, 1.0f, 0.96f};
            return scopeOverlayFallbackSrv_.get();
        }
        if (q.width <= 8.0f && q.height <= 8.0f) {
            return dotFallbackSrv_ ? dotFallbackSrv_.get() : whiteSrv_;
        }
        return reticleCrossFallbackSrv_ ? reticleCrossFallbackSrv_.get() : whiteSrv_;
    }

    // 2b. Optics stems -> transparent circular scope / dual-tube binoculars mask.
    if (q.category == HudOverlayCategory::Optics) {
        inOutMode = d3d11::BlendMode::Standard;
        inOutColor = {1.0f, 1.0f, 1.0f, 0.96f};
        if (q.stem.find("binoc") != std::string::npos && binocOverlayFallbackSrv_) {
            return binocOverlayFallbackSrv_.get();
        }
        if (scopeOverlayFallbackSrv_) {
            return scopeOverlayFallbackSrv_.get();
        }
    }

    // 3. Radar stems -> translucent circular disc, ticks, faint sweep, round blips.
    if (q.category == HudOverlayCategory::Radar) {
        if (q.stem == "tsu") {
            inOutMode = d3d11::BlendMode::Standard;
            inOutColor = {1.0f, 1.0f, 1.0f, 0.92f};
            return radarDiscFallbackSrv_ ? radarDiscFallbackSrv_.get() : whiteSrv_;
        }
        if (q.stem == "tsu_map") {
            inOutMode = d3d11::BlendMode::Standard;
            inOutColor = {0.0f, 0.0f, 0.0f, 0.0f};
            return transparentSrv_ ? transparentSrv_.get() : whiteSrv_;
        }
        if (q.stem == "tsu_compass") {
            inOutMode = d3d11::BlendMode::Standard;
            inOutColor = {1.0f, 1.0f, 1.0f, 0.85f};
            return radarCompassFallbackSrv_ ? radarCompassFallbackSrv_.get() : whiteSrv_;
        }
        if (q.stem == "tsu_beam") {
            inOutMode = d3d11::BlendMode::Additive;
            inOutColor = {1.0f, 1.0f, 1.0f, 0.70f};
            return radarSweepFallbackSrv_ ? radarSweepFallbackSrv_.get() : whiteSrv_;
        }
        if (q.stem.find("blip") != std::string::npos) {
            inOutMode = d3d11::BlendMode::Standard;
            return dotFallbackSrv_ ? dotFallbackSrv_.get() : whiteSrv_;
        }
    }

    // 4. Health/stamina/ammo icons & bar gauges -> crisp silhouettes & bordered bars.
    if (q.stem == "hud_icon_health") {
        inOutMode = d3d11::BlendMode::Standard;
        inOutColor = {0.35f, 0.90f, 0.45f, 0.95f};
        return hudIconHealthFallbackSrv_ ? hudIconHealthFallbackSrv_.get() : whiteSrv_;
    }
    if (q.stem.find("hud_icon_") == 0u) {
        inOutMode = d3d11::BlendMode::Standard;
        inOutColor = {0.95f, 0.86f, 0.56f, 0.95f};
        return hudIconAmmoFallbackSrv_ ? hudIconAmmoFallbackSrv_.get() : whiteSrv_;
    }
    if (q.stem.find("hud_bar_") == 0u) {
        inOutMode = d3d11::BlendMode::Standard;
        if (q.stem.find("empty") != std::string::npos ||
            q.stem.find("unavailable") != std::string::npos) {
            inOutColor = {1.0f, 1.0f, 1.0f, 0.92f};
            return hudBarFrameFallbackSrv_ ? hudBarFrameFallbackSrv_.get() : whiteSrv_;
        }
        inOutColor = (q.stem.find("solid") != std::string::npos)
                         ? HudOverlayColor{0.32f, 0.86f, 0.42f, 0.92f}
                         : HudOverlayColor{0.92f, 0.76f, 0.28f, 0.92f};
        return hudBarFillFallbackSrv_ ? hudBarFillFallbackSrv_.get() : whiteSrv_;
    }

    // 5. Compass strip -> transparent background with crisp heading ticks.
    if (q.stem == "hud_compass") {
        inOutMode = d3d11::BlendMode::Standard;
        inOutColor = {1.0f, 1.0f, 1.0f, 0.90f};
        return hudCompassStripFallbackSrv_ ? hudCompassStripFallbackSrv_.get() : whiteSrv_;
    }

    return whiteSrv_;
}

void HudD3D11Overlay::shutdown() noexcept {
    textureCache_.clear();
    binocOverlayFallbackSrv_.reset();
    scopeOverlayFallbackSrv_.reset();
    hudCompassStripFallbackSrv_.reset();
    hudBarFillFallbackSrv_.reset();
    hudBarFrameFallbackSrv_.reset();
    hudIconAmmoFallbackSrv_.reset();
    hudIconHealthFallbackSrv_.reset();
    radarCompassFallbackSrv_.reset();
    radarSweepFallbackSrv_.reset();
    radarDiscFallbackSrv_.reset();
    dotFallbackSrv_.reset();
    reticleRingFallbackSrv_.reset();
    reticleCrossFallbackSrv_.reset();
    transparentSrv_.reset();
    if (fontSrv_) {
        fontSrv_->Release();
        fontSrv_ = nullptr;
    }
    if (fontTexture_) {
        fontTexture_->Release();
        fontTexture_ = nullptr;
    }
    if (whiteSrv_) {
        whiteSrv_->Release();
        whiteSrv_ = nullptr;
    }
    if (whiteTexture_) {
        whiteTexture_->Release();
        whiteTexture_ = nullptr;
    }
    device_ = nullptr;
    lastSubmittedQuadCount_ = 0u;
    lastTexturedQuadCount_ = 0u;
    lastSkippedQuadCount_ = 0u;
    lastTextGlyphQuadCount_ = 0u;
    lastDrawCallCount_ = 0u;
}

HRESULT HudD3D11Overlay::registerTexturePlan(std::string_view stemOrFilename,
                                             const pp::TextureUploadPlan& plan) {
    if (!device_ || !whiteSrv_) {
        return E_UNEXPECTED;
    }
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    if (key.empty()) {
        return E_INVALIDARG;
    }

    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    const HRESULT hr = d3d11::createTexture2DSrv(device_, plan, srv);
    if (FAILED(hr)) {
        return hr;
    }
    textureCache_[key] = std::move(srv);
    return S_OK;
}

HRESULT HudD3D11Overlay::registerStexTexture(std::string_view stemOrFilename,
                                             const pp::StexTexture& texture) {
    if (!device_ || !whiteSrv_) {
        return E_UNEXPECTED;
    }
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    if (key.empty()) {
        return E_INVALIDARG;
    }

    pp::TextureUploadPlan plan{};
    const pp::TextureUploadValidation val =
        pp::tryBuildTextureUploadPlan(texture, pp::TextureMipPolicy::BaseOnly, plan);
    if (!val.ok()) {
        return E_INVALIDARG;
    }

    return registerTexturePlan(key, plan);
}

std::size_t HudD3D11Overlay::loadStexDirectory(const std::filesystem::path& stxDir,
                                               std::vector<std::string>* errors) {
    if (!device_ || !whiteSrv_) {
        if (errors) {
            errors->push_back("HudD3D11Overlay not initialized");
        }
        return 0u;
    }
    std::error_code ec;
    if (!std::filesystem::exists(stxDir, ec) || !std::filesystem::is_directory(stxDir, ec)) {
        if (errors) {
            errors->push_back("STX directory not found: " + stxDir.string());
        }
        return 0u;
    }

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             stxDir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc) || entryEc) continue;
        if (entry.is_symlink(entryEc) || entryEc) continue;
        const std::filesystem::path& p = entry.path();
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".stx") {
            files.push_back(p);
        }
    }
    std::sort(files.begin(), files.end());

    std::size_t loaded = 0u;
    for (const auto& file : files) {
        try {
            pp::Reader reader(file);
            const pp::StexTexture tex(reader);
            const HRESULT hr = registerStexTexture(file.filename().string(), tex);
            if (SUCCEEDED(hr)) {
                ++loaded;
            } else if (errors) {
                errors->push_back("Failed to upload STX texture: " + file.filename().string());
            }
        } catch (const std::exception& ex) {
            if (errors) {
                errors->push_back("Failed to load STX " + file.filename().string() + ": " + ex.what());
            }
        }
    }
    return loaded;
}

void HudD3D11Overlay::clearTextureCache() noexcept {
    textureCache_.clear();
}

bool HudD3D11Overlay::hasTexture(std::string_view stemOrFilename) const {
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    if (key.empty()) {
        return false;
    }
    return textureCache_.find(key) != textureCache_.end();
}

ID3D11ShaderResourceView* HudD3D11Overlay::resolveSrv(std::string_view stem,
                                                      bool& outTextured) const noexcept {
    outTextured = false;
    if (!stem.empty() && !textureCache_.empty()) {
        const std::string key = HudSpriteCatalog::normalizeStxStem(stem);
        const auto it = textureCache_.find(key);
        if (it != textureCache_.end() && it->second) {
            outTextured = true;
            return it->second.get();
        }
    }
    return whiteSrv_;
}

template <typename Submitter>
HRESULT HudD3D11Overlay::drawImpl(Submitter& submitter,
                                  const d3d11::OffscreenPassTarget& target,
                                  const HudOverlayDrawList& drawList) {
    if (!whiteSrv_) {
        return E_UNEXPECTED;
    }
    lastSubmittedQuadCount_ = 0u;
    lastTexturedQuadCount_ = 0u;
    lastSkippedQuadCount_ = 0u;
    lastTextGlyphQuadCount_ = 0u;
    lastDrawCallCount_ = 0u;
    if (drawList.quads.empty()) {
        return S_OK;
    }

    // Sanitize target so 2D HUD overlay draws never touch scene depth or inherit
    // scene boundary fog, even when callers pass their live 3D scene pass target.
    d3d11::OffscreenPassTarget overlayTarget{};
    overlayTarget.colorTarget = target.colorTarget;
    overlayTarget.depthTarget = nullptr;
    overlayTarget.viewport = target.viewport;
    overlayTarget.boundaryFog = nullptr;
    overlayTarget.farClipGuard.enabled = false;

    pp::DrawBatch batch{};
    batch.source = pp::BatchSourceKind::Custom;
    batch.texture.bound = true;
    batch.world = pp::identityMatrix();
    batch.viewProjection = pp::identityMatrix();
    batch.fog.enabled = false;
    batch.state.addressU = pp::AddressMode::Clamp;
    batch.state.addressV = pp::AddressMode::Clamp;
    batch.state.filter = pp::FilterMode::Linear;
    batch.state.alpha = pp::AlphaMode::AlphaBlend;
    batch.state.depth = pp::DepthMode::Disabled;
    batch.state.cull = pp::CullMode::None;
    batch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    std::vector<pp::SceneVertex> vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(drawList.quads.size() * 4u);
    indices.reserve(drawList.quads.size() * 6u);

    auto flushGroup = [&](ID3D11ShaderResourceView* srv,
                          d3d11::BlendMode mode,
                          pp::AddressMode addressU) -> HRESULT {
        if (indices.empty()) {
            return S_OK;
        }
        batch.state.addressU = addressU;
        batch.vertices = vertices;
        batch.indices = indices;
        const HRESULT hr = submitter.submitBatch(overlayTarget, batch, srv, mode);
        vertices.clear();
        indices.clear();
        if (SUCCEEDED(hr)) {
            ++lastDrawCallCount_;
        }
        return hr;
    };

    auto toBlendMode = [](CrosshairBlendMode bm) noexcept -> d3d11::BlendMode {
        return (bm == CrosshairBlendMode::Additive)
                   ? d3d11::BlendMode::Additive
                   : d3d11::BlendMode::Standard;
    };

    auto chooseAddressU = [](float u0, float u1) noexcept -> pp::AddressMode {
        return (u0 < 0.0f || u1 < 0.0f || u0 > 1.0f || u1 > 1.0f)
                   ? pp::AddressMode::Wrap
                   : pp::AddressMode::Clamp;
    };

    bool hasActiveGroup = false;
    ID3D11ShaderResourceView* activeSrv = nullptr;
    d3d11::BlendMode activeMode = d3d11::BlendMode::Standard;
    pp::AddressMode activeAddressU = pp::AddressMode::Clamp;

    const auto toU8 = [](float c) noexcept -> std::uint8_t {
        const float cl = clamp01(c);
        return static_cast<std::uint8_t>(std::lround(cl * 255.0f));
    };

    auto pushQuad = [&](ID3D11ShaderResourceView* srv,
                        d3d11::BlendMode mode,
                        float minX, float minY, float maxX, float maxY,
                        float u0, float v0, float u1, float v1,
                        const HudOverlayColor& color,
                        bool isTextured) -> HRESULT {
        const pp::AddressMode addrU = chooseAddressU(u0, u1);
        if (!hasActiveGroup) {
            activeSrv = srv;
            activeMode = mode;
            activeAddressU = addrU;
            hasActiveGroup = true;
        } else if (srv != activeSrv || mode != activeMode || addrU != activeAddressU) {
            const HRESULT hr = flushGroup(activeSrv, activeMode, activeAddressU);
            if (FAILED(hr)) {
                return hr;
            }
            activeSrv = srv;
            activeMode = mode;
            activeAddressU = addrU;
        }

        const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
        const std::uint8_t r = toU8(color.r);
        const std::uint8_t g = toU8(color.g);
        const std::uint8_t b = toU8(color.b);
        const std::uint8_t a = toU8(color.a);

        pp::SceneVertex v0tx{};
        v0tx.position = {minX, minY, 0.0f};
        v0tx.u = u0;
        v0tx.v = v1;
        v0tx.color = {r, g, b};
        v0tx.alpha = a;

        pp::SceneVertex v1tx{};
        v1tx.position = {maxX, minY, 0.0f};
        v1tx.u = u1;
        v1tx.v = v1;
        v1tx.color = {r, g, b};
        v1tx.alpha = a;

        pp::SceneVertex v2tx{};
        v2tx.position = {maxX, maxY, 0.0f};
        v2tx.u = u1;
        v2tx.v = v0;
        v2tx.color = {r, g, b};
        v2tx.alpha = a;

        pp::SceneVertex v3tx{};
        v3tx.position = {minX, maxY, 0.0f};
        v3tx.u = u0;
        v3tx.v = v0;
        v3tx.color = {r, g, b};
        v3tx.alpha = a;

        vertices.push_back(v0tx);
        vertices.push_back(v1tx);
        vertices.push_back(v2tx);
        vertices.push_back(v3tx);

        indices.push_back(base + 0u);
        indices.push_back(base + 1u);
        indices.push_back(base + 2u);
        indices.push_back(base + 0u);
        indices.push_back(base + 2u);
        indices.push_back(base + 3u);
        ++lastSubmittedQuadCount_;
        if (isTextured) {
            ++lastTexturedQuadCount_;
        }
        return S_OK;
    };

    for (const HudOverlayQuad& q : drawList.quads) {
        bool isTextured = false;
        ID3D11ShaderResourceView* srv = resolveSrv(q.stem, isTextured);
        const d3d11::BlendMode mode = toBlendMode(q.blendMode);

        if (renderTextGlyphs_ && !isTextured && !q.label.empty() && fontSrv_ != nullptr) {
            static constexpr float kCols = 16.0f;
            static constexpr float kRows = 6.0f;
            static constexpr float kCellW = 6.0f;
            static constexpr float kCellH = 8.0f;
            static constexpr float kTexW = kCols * kCellW;
            static constexpr float kTexH = kRows * kCellH;

            // Split into lines on '\n' (ignoring '\r') so multi-line labels
            // such as callbox prompts wrap vertically inside the quad bounds.
            std::vector<std::string_view> lines;
            std::size_t maxCols = 0u;
            std::size_t lineStart = 0u;
            const std::size_t totalLen = q.label.size();
            for (std::size_t i = 0u; i <= totalLen; ++i) {
                if (i == totalLen || q.label[i] == '\n') {
                    std::size_t lineEnd = i;
                    if (lineEnd > lineStart && q.label[lineEnd - 1u] == '\r') {
                        --lineEnd;
                    }
                    const std::string_view line(q.label.data() + lineStart, lineEnd - lineStart);
                    maxCols = std::max(maxCols, line.size());
                    lines.push_back(line);
                    lineStart = i + 1u;
                }
            }
            if (maxCols == 0u || lines.empty()) {
                continue;
            }

            const float stepX = (q.ndcMaxX - q.ndcMinX) / static_cast<float>(maxCols);
            const float stepY = (q.ndcMaxY - q.ndcMinY) / static_cast<float>(lines.size());

            // Subtle semi-transparent dark backdrop pill behind text so white labels
            // (e.g. "WIND 0 DEG 0.0 MPH") stay readable over bright sky clouds.
            if (textBackdrop_ && whiteSrv_ != nullptr) {
                const float vw = (overlayTarget.viewport.width > 0.0f) ? overlayTarget.viewport.width : 1024.0f;
                const float vh = (overlayTarget.viewport.height > 0.0f) ? overlayTarget.viewport.height : 768.0f;
                const float padX = 4.0f * (2.0f / vw);
                const float padY = 2.0f * (2.0f / vh);
                const float bgMinX = std::max(-1.0f, q.ndcMinX - padX);
                const float bgMaxX = std::min(1.0f, q.ndcMaxX + padX);
                const float bgMinY = std::max(-1.0f, q.ndcMinY - padY);
                const float bgMaxY = std::min(1.0f, q.ndcMaxY + padY);
                const HudOverlayColor bgColor{0.03f, 0.06f, 0.04f, 0.50f * q.color.a};
                const HRESULT bgHr = pushQuad(whiteSrv_, d3d11::BlendMode::Standard,
                                              bgMinX, bgMinY, bgMaxX, bgMaxY,
                                              0.0f, 0.0f, 1.0f, 1.0f, bgColor, false);
                if (FAILED(bgHr)) {
                    return bgHr;
                }
            }

            // Optional 1px dark drop shadow pass batched on fontSrv_.
            if (textDropShadow_) {
                const float vw = (overlayTarget.viewport.width > 0.0f) ? overlayTarget.viewport.width : 1024.0f;
                const float vh = (overlayTarget.viewport.height > 0.0f) ? overlayTarget.viewport.height : 768.0f;
                const float shDx = 2.0f / vw;
                const float shDy = 2.0f / vh;
                const HudOverlayColor shColor{0.02f, 0.03f, 0.02f, 0.90f * q.color.a};
                for (std::size_t row = 0u; row < lines.size(); ++row) {
                    const std::string_view line = lines[row];
                    const float rowMaxY = q.ndcMaxY - stepY * static_cast<float>(row);
                    const float rowMinY = rowMaxY - stepY;
                    for (std::size_t col = 0u; col < line.size(); ++col) {
                        const unsigned char ch = static_cast<unsigned char>(line[col]);
                        if (ch <= 32u || ch > 126u) {
                            continue;
                        }
                        const std::uint32_t glyphIdx = static_cast<std::uint32_t>(ch - 32u);
                        const float gx = static_cast<float>((glyphIdx % 16u) * 6u);
                        const float gy = static_cast<float>((glyphIdx / 16u) * 8u);
                        const float u0 = gx / kTexW;
                        const float v0 = gy / kTexH;
                        const float u1 = (gx + 5.0f) / kTexW;
                        const float v1 = (gy + 7.0f) / kTexH;
                        const float gMinX = q.ndcMinX + stepX * static_cast<float>(col);
                        const float gMaxX = gMinX + stepX * (5.0f / 6.0f);
                        const HRESULT shHr = pushQuad(fontSrv_, mode,
                                                      gMinX + shDx, rowMinY - shDy,
                                                      gMaxX + shDx, rowMaxY - shDy,
                                                      u0, v0, u1, v1, shColor, true);
                        if (FAILED(shHr)) {
                            return shHr;
                        }
                    }
                }
            }

            for (std::size_t row = 0u; row < lines.size(); ++row) {
                const std::string_view line = lines[row];
                const float rowMaxY = q.ndcMaxY - stepY * static_cast<float>(row);
                const float rowMinY = rowMaxY - stepY;
                for (std::size_t col = 0u; col < line.size(); ++col) {
                    const unsigned char ch = static_cast<unsigned char>(line[col]);
                    if (ch <= 32u || ch > 126u) {
                        continue;
                    }
                    const std::uint32_t glyphIdx = static_cast<std::uint32_t>(ch - 32u);
                    const float gx = static_cast<float>((glyphIdx % 16u) * 6u);
                    const float gy = static_cast<float>((glyphIdx / 16u) * 8u);
                    const float u0 = gx / kTexW;
                    const float v0 = gy / kTexH;
                    const float u1 = (gx + 5.0f) / kTexW;
                    const float v1 = (gy + 7.0f) / kTexH;
                    const float gMinX = q.ndcMinX + stepX * static_cast<float>(col);
                    const float gMaxX = gMinX + stepX * (5.0f / 6.0f);
                    const HRESULT hr = pushQuad(fontSrv_, mode, gMinX, rowMinY, gMaxX, rowMaxY,
                                                u0, v0, u1, v1, q.color, true);
                    if (FAILED(hr)) {
                        return hr;
                    }
                    ++lastTextGlyphQuadCount_;
                }
            }
            continue;
        }

        if (skipUntexturedTextQuads_ &&
            !isTextured &&
            (q.category == HudOverlayCategory::HudText || !q.label.empty())) {
            ++lastSkippedQuadCount_;
            continue;
        }

        HudOverlayColor drawColor = isTextured ? q.spriteTint : q.color;
        d3d11::BlendMode drawMode = mode;
        float u0 = q.uvMinX;
        float v0 = q.uvMinY;
        float u1 = q.uvMaxX;
        float v1 = q.uvMaxY;
        ID3D11ShaderResourceView* drawSrv = srv;
        if (!isTextured) {
            drawSrv = resolveFallbackSrv(q, drawMode, drawColor, u0, v0, u1, v1);
        }
        const HRESULT hr = pushQuad(drawSrv, drawMode, q.ndcMinX, q.ndcMinY, q.ndcMaxX, q.ndcMaxY,
                                    u0, v0, u1, v1, drawColor, isTextured);
        if (FAILED(hr)) {
            return hr;
        }
    }

    return flushGroup(activeSrv, activeMode, activeAddressU);
}

HRESULT HudD3D11Overlay::draw(d3d11::D3D11Renderer& renderer,
                              const d3d11::OffscreenPassTarget& target,
                              const HudOverlayDrawList& drawList) {
    return drawImpl(renderer, target, drawList);
}

HRESULT HudD3D11Overlay::draw(d3d11::D3D11Renderer& renderer,
                              ID3D11RenderTargetView* colorTarget,
                              float viewportWidth,
                              float viewportHeight,
                              const HudOverlayDrawList& drawList) {
    if (!colorTarget || !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
        viewportWidth <= 0.0f || viewportHeight <= 0.0f) {
        return E_INVALIDARG;
    }
    d3d11::OffscreenPassTarget target{};
    target.colorTarget = colorTarget;
    target.viewport.x = 0.0f;
    target.viewport.y = 0.0f;
    target.viewport.width = viewportWidth;
    target.viewport.height = viewportHeight;
    target.viewport.minDepth = 0.0f;
    target.viewport.maxDepth = 1.0f;
    return drawImpl(renderer, target, drawList);
}

HRESULT HudD3D11Overlay::draw(d3d11::ProductionD3D11Submitter& submitter,
                              const d3d11::OffscreenPassTarget& target,
                              const HudOverlayDrawList& drawList) {
    return drawImpl(submitter, target, drawList);
}

HRESULT HudD3D11Overlay::draw(d3d11::ProductionD3D11Submitter& submitter,
                              ID3D11RenderTargetView* colorTarget,
                              float viewportWidth,
                              float viewportHeight,
                              const HudOverlayDrawList& drawList) {
    if (!colorTarget || !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
        viewportWidth <= 0.0f || viewportHeight <= 0.0f) {
        return E_INVALIDARG;
    }
    d3d11::OffscreenPassTarget target{};
    target.colorTarget = colorTarget;
    target.viewport.x = 0.0f;
    target.viewport.y = 0.0f;
    target.viewport.width = viewportWidth;
    target.viewport.height = viewportHeight;
    target.viewport.minDepth = 0.0f;
    target.viewport.maxDepth = 1.0f;
    return drawImpl(submitter, target, drawList);
}

#endif // _WIN32 && _WIN64 && PP_HUD_ENABLE_D3D11

} // namespace pp::hud
