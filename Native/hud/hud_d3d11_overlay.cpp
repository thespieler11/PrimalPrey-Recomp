#include "hud/hud_d3d11_overlay.hpp"

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "core/texture_upload.hpp"
#include "renderer/texture_upload.hpp"
#include <objbase.h>
#include <wincodec.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>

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
        // Use AlphaBlend (SRC_ALPHA / INV_SRC_ALPHA) instead of Additive (ONE / ONE)
        // because D3D11Renderer's Additive state ignores source alpha, which blew out
        // every pixel with full +0.90 green instead of applying nightVisionTintAlpha.
        nvg.blendMode = CrosshairBlendMode::AlphaBlend;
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
        if (sp.id == "hud_cover_scent" && sp.textureStem == "cover_scent") {
            // cover_scent.jpg is an unwrapped 3D spray-can UV atlas, not a 2D HUD icon.
            // Render a readable authentic-font text badge instead of plastering the UV atlas.
            HudOverlayQuad q{};
            q.x = sp.rect.x;
            q.y = sp.rect.y;
            q.width = std::max(sp.rect.w, 60.0f);
            q.height = std::max(sp.rect.h, 16.0f);
            q.layer = sp.layer;
            q.blendMode = CrosshairBlendMode::AlphaBlend;
            q.category = HudOverlayCategory::HudText;
            q.label = "SCENT";
            q.color = HudOverlayColor{0.55f, 0.92f, 0.55f, 1.0f};
            q.stem = "hud_cover_scent_text";
            fillQuadNdc(q, out.viewportWidth, out.viewportHeight);
            incrementCategoryCount(out, q.category);
            out.quads.push_back(std::move(q));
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
        if (std::isfinite(sp.uvOffsetU) && std::isfinite(sp.uvWidth) && sp.uvWidth != 0.0f) {
            q.uvMinX = sp.uvOffsetU;
            q.uvMaxX = sp.uvOffsetU + sp.uvWidth;
        }
        if (sp.flipX) {
            std::swap(q.uvMinX, q.uvMaxX);
        }
        q.rotationRad = std::isfinite(sp.rotationRad) ? sp.rotationRad : 0.0f;
        // Right-side ammo strip uses authentic bright green bars_full for unspent
        // magazine rounds over authentic yellow/gold bars_empty for spent shots.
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
            const float txtScale = (std::isfinite(txt.scale) && txt.scale > 0.0f)
                                       ? txt.scale
                                       : 1.0f;
            q.width = static_cast<float>(maxCols) * charW * txtScale;
            q.height = static_cast<float>(lineCount) * lineH * txtScale;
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
        // Full-screen translucent bright red damage wash matching OBS 09_raptor_red_tint.png
        // (peaks around ~0.52 alpha on full hit and decays smoothly over hurtFlash duration).
        const float visualRedAlpha = std::min(clampedHurtAlpha, 0.55f);
        hf.layer = 1000;
        hf.blendMode = CrosshairBlendMode::AlphaBlend;
        hf.category = HudOverlayCategory::HurtFlash;
        hf.color = {1.0f, 0.05f, 0.05f, visualRedAlpha};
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

    device_ = device;
    proceduralOpticsRegistered_ = false;
    return S_OK;
}

void HudD3D11Overlay::registerProceduralOpticsTextures() {
    if (!device_) return;
    auto upload = [&](const char* stem, std::uint32_t w, std::uint32_t h, std::vector<std::uint8_t>&& rgba) {
        pp::TextureUploadPlan plan{};
        plan.width = w;
        plan.height = h;
        plan.sourceFormat = pp::StexFormat::Rgba8888;
        plan.alphaSemantics = pp::StexAlphaSemantics::MaskByte8888;
        plan.mipPolicy = pp::TextureMipPolicy::BaseOnly;
        pp::TextureUploadLevel lvl{};
        lvl.level = 0u;
        lvl.width = w;
        lvl.height = h;
        lvl.rowPitch = w * 4u;
        lvl.slicePitch = lvl.rowPitch * h;
        lvl.rgba = std::move(rgba);
        plan.levels.push_back(std::move(lvl));
        d3d11::ComRef<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(d3d11::createTexture2DSrv(device_, plan, srv))) {
            (void)storeTextureEntry(HudSpriteCatalog::normalizeStxStem(stem), w, h, std::move(srv), true);
        }
    };
    auto put = [](std::vector<std::uint8_t>& px, std::uint32_t w, int x, int y,
                  std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        const std::size_t i = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
        px[i + 0] = r; px[i + 1] = g; px[i + 2] = b; px[i + 3] = a;
    };
    auto smooth = [](float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    constexpr std::uint32_t kMask = 1024u;
    {
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kMask) * kMask * 4u, 0u);
        const float c = kMask * 0.5f;
        const float R = kMask * 0.47f;
        for (std::uint32_t y = 0; y < kMask; ++y) {
            for (std::uint32_t x = 0; x < kMask; ++x) {
                const float dx = x + 0.5f - c, dy = y + 0.5f - c;
                const float d = std::sqrt(dx * dx + dy * dy);
                const float a = 0.42f * smooth(R - 3.0f, R + 3.0f, d);
                const float rim = 1.0f - smooth(2.0f, 5.0f, std::fabs(d - R));
                const float inner = 1.0f - smooth(1.5f, 3.5f, std::fabs(d - R * 0.80f));
                const float line = std::clamp(std::max(rim, inner * 0.75f), 0.0f, 1.0f);
                const float alpha = std::max(a, line * 0.9f);
                const std::uint8_t col = static_cast<std::uint8_t>(line > 0.05f ? 6 : 0);
                put(px, kMask, static_cast<int>(x), static_cast<int>(y), col, col, col,
                    static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
            }
        }
        upload("pp_scope_mask", kMask, kMask, std::move(px));
    }
    {
        // Authentic binocular aperture traced from the original crosshair_binoculars.SSM
        // (models/weapons/crosshair): outline vertices 24..73 plus the top bridge vertex 74,
        // in model units (x right, z up). The original overlay quad spans x +/-0.5424 and
        // z -0.4061..0.4074, i.e. a 4:3 frame. The mask texture is square and covers exactly
        // the frame height, so the twin-lens shape keeps the original proportions.
        static constexpr float kOutline[][2] = {
        {0.1791f, 0.1588f}, {0.2202f, 0.1541f}, {0.2579f, 0.1406f}, {0.2911f, 0.1194f},
        {0.3189f, 0.0917f}, {0.3400f, 0.0584f}, {0.3535f, 0.0207f}, {0.3582f, -0.0203f},
        {0.3535f, -0.0614f}, {0.3400f, -0.0990f}, {0.3189f, -0.1323f}, {0.2911f, -0.1601f},
        {0.2579f, -0.1812f}, {0.2202f, -0.1947f}, {0.1791f, -0.1994f}, {0.1583f, -0.1982f},
        {0.1381f, -0.1947f}, {0.1187f, -0.1890f}, {0.1004f, -0.1812f}, {0.0831f, -0.1715f},
        {0.0671f, -0.1601f}, {0.0525f, -0.1469f}, {0.0382f, -0.1350f}, {0.0232f, -0.1271f},
        {0.0078f, -0.1231f}, {-0.0078f, -0.1231f}, {-0.0232f, -0.1271f}, {-0.0382f, -0.1350f},
        {-0.0525f, -0.1469f}, {-0.0671f, -0.1601f}, {-0.0831f, -0.1715f}, {-0.1004f, -0.1812f},
        {-0.1187f, -0.1890f}, {-0.1381f, -0.1947f}, {-0.1583f, -0.1982f}, {-0.1791f, -0.1994f},
        {-0.2202f, -0.1947f}, {-0.2579f, -0.1812f}, {-0.2911f, -0.1601f}, {-0.3189f, -0.1323f},
        {-0.3400f, -0.0990f}, {-0.3535f, -0.0614f}, {-0.3582f, -0.0203f}, {-0.3535f, 0.0207f},
        {-0.3400f, 0.0584f}, {-0.3189f, 0.0917f}, {-0.2911f, 0.1194f}, {-0.2579f, 0.1406f},
        {-0.2202f, 0.1541f}, {-0.1791f, 0.1588f}, {-0.0116f, 0.1530f},
        };
        constexpr int kOutlineCount = static_cast<int>(sizeof(kOutline) / sizeof(kOutline[0]));
        constexpr float kFrameHeight = 0.8135f;
        constexpr float kFrameCenterZ = (0.4074f - 0.4061f) * 0.5f;
        const float texPerUnit = static_cast<float>(kMask) / kFrameHeight;
        const float c = kMask * 0.5f;
        auto insideOutline = [&](float mx, float mz) {
            bool inside = false;
            for (int i = 0, j = kOutlineCount - 1; i < kOutlineCount; j = i++) {
                const float xi = kOutline[i][0], zi = kOutline[i][1];
                const float xj = kOutline[j][0], zj = kOutline[j][1];
                if (((zi > mz) != (zj > mz)) &&
                    (mx < (xj - xi) * (mz - zi) / (zj - zi) + xi)) {
                    inside = !inside;
                }
            }
            return inside;
        };
        auto edgeDistance = [&](float mx, float mz) {
            float best = 1e9f;
            for (int i = 0, j = kOutlineCount - 1; i < kOutlineCount; j = i++) {
                const float ax = kOutline[j][0], az = kOutline[j][1];
                const float bx = kOutline[i][0], bz = kOutline[i][1];
                const float dx = bx - ax, dz = bz - az;
                const float len2 = dx * dx + dz * dz;
                float t = len2 > 0.0f ? ((mx - ax) * dx + (mz - az) * dz) / len2 : 0.0f;
                t = std::clamp(t, 0.0f, 1.0f);
                const float px = ax + t * dx - mx, pz = az + t * dz - mz;
                best = std::min(best, std::sqrt(px * px + pz * pz));
            }
            return best;
        };
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kMask) * kMask * 4u, 0u);
        constexpr int kSS = 4;
        for (std::uint32_t y = 0; y < kMask; ++y) {
            for (std::uint32_t x = 0; x < kMask; ++x) {
                int insideCount = 0;
                for (int sy = 0; sy < kSS; ++sy) {
                    for (int sx = 0; sx < kSS; ++sx) {
                        const float fx = static_cast<float>(x) + (sx + 0.5f) / kSS;
                        const float fy = static_cast<float>(y) + (sy + 0.5f) / kSS;
                        const float mx = (fx - c) / texPerUnit;
                        const float mz = kFrameCenterZ - (fy - c) / texPerUnit;
                        if (insideOutline(mx, mz)) ++insideCount;
                    }
                }
                const float insideFrac = static_cast<float>(insideCount) / (kSS * kSS);
                const float fx = x + 0.5f, fy = y + 0.5f;
                const float mx = (fx - c) / texPerUnit;
                const float mz = kFrameCenterZ - (fy - c) / texPerUnit;
                const float edgePx = edgeDistance(mx, mz) * texPerUnit;
                const float rim = (1.0f - smooth(1.5f, 3.5f, edgePx)) * 0.9f;
                const float outside = 0.55f * (1.0f - insideFrac);
                const float alpha = std::max(outside, rim * (1.0f - insideFrac * 0.5f));
                put(px, kMask, static_cast<int>(x), static_cast<int>(y), 0, 0, 0,
                    static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
            }
        }
        upload("pp_binoc_mask", kMask, kMask, std::move(px));
    }
    constexpr std::uint32_t kRet = 512u;
    {
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kRet) * kRet * 4u, 0u);
        const float c = kRet * 0.5f;
        for (std::uint32_t y = 0; y < kRet; ++y) {
            for (std::uint32_t x = 0; x < kRet; ++x) {
                const float fx = x + 0.5f - c, fy = y + 0.5f - c;
                float a = 0.0f;
                auto bar = [&](float along, float across) {
                    const float d = std::fabs(along);
                    const float thick = d > kRet * 0.22f ? 7.0f : (d > kRet * 0.08f ? 3.0f : 1.2f);
                    if (d < kRet * 0.47f && d > kRet * 0.025f) {
                        a = std::max(a, 1.0f - smooth(thick, thick + 1.2f, std::fabs(across)));
                    }
                };
                bar(fx, fy);
                bar(fy, fx);
                if (std::fabs(fx) < 1.3f && std::fabs(fy) < 1.3f) a = 1.0f;
                put(px, kRet, static_cast<int>(x), static_cast<int>(y), 5, 5, 5,
                    static_cast<std::uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f));
            }
        }
        upload("pp_scope_duplex", kRet, kRet, std::move(px));
    }
    {
        std::vector<std::uint8_t> px(static_cast<std::size_t>(kRet) * kRet * 4u, 0u);
        const float c = kRet * 0.5f;
        const float half = kRet * 0.30f;
        const float arm = kRet * 0.13f;
        const float th = 5.0f;
        for (std::uint32_t y = 0; y < kRet; ++y) {
            for (std::uint32_t x = 0; x < kRet; ++x) {
                const float fx = x + 0.5f - c, fy = y + 0.5f - c;
                const float ax = std::fabs(fx), ay = std::fabs(fy);
                float a = 0.0f;
                const bool inX = ax >= half - arm && ax <= half + th;
                const bool inY = ay >= half - arm && ay <= half + th;
                const bool onHx = std::fabs(ay - half) <= th && inX;
                const bool onVy = std::fabs(ax - half) <= th && inY;
                if ((onHx || onVy) && ax <= half + th && ay <= half + th) a = 1.0f;
                put(px, kRet, static_cast<int>(x), static_cast<int>(y), 40, 240, 60,
                    static_cast<std::uint8_t>(a * 235.0f));
            }
        }
        upload("pp_binoc_brackets", kRet, kRet, std::move(px));
    }
}

namespace {

inline std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

inline std::uint32_t packRgbaU32(std::uint8_t r,
                                 std::uint8_t g,
                                 std::uint8_t b,
                                 std::uint8_t a) noexcept {
    return static_cast<std::uint32_t>(r) |
           (static_cast<std::uint32_t>(g) << 8u) |
           (static_cast<std::uint32_t>(b) << 16u) |
           (static_cast<std::uint32_t>(a) << 24u);
}

struct DecodedRgbaImage {
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::vector<std::uint32_t> pixels; // R8G8B8A8 top-to-bottom
    bool hasVariableAlpha = false;
};

// Minimal uncompressed 24/32bpp TGA reader for authentic Interface\fonts\*.tga bitmaps.
bool decodeTgaRgba(const std::filesystem::path& path,
                   DecodedRgbaImage& out,
                   std::string* error) {
    out = {};
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "Cannot open TGA file: " + path.string();
        return false;
    }
    std::uint8_t header[18]{};
    in.read(reinterpret_cast<char*>(header), sizeof(header));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(header))) {
        if (error) *error = "Truncated TGA header: " + path.string();
        return false;
    }
    const std::uint8_t idLen = header[0];
    const std::uint8_t colorMapType = header[1];
    const std::uint8_t imageType = header[2];
    const std::uint32_t width =
        static_cast<std::uint32_t>(header[12]) | (static_cast<std::uint32_t>(header[13]) << 8u);
    const std::uint32_t height =
        static_cast<std::uint32_t>(header[14]) | (static_cast<std::uint32_t>(header[15]) << 8u);
    const std::uint8_t bpp = header[16];
    const std::uint8_t descriptor = header[17];

    if (colorMapType != 0u || imageType != 2u || (bpp != 24u && bpp != 32u) ||
        width == 0u || height == 0u || width > 4096u || height > 4096u) {
        if (error) *error = "Unsupported TGA format: " + path.string();
        return false;
    }

    if (idLen > 0u) {
        in.seekg(static_cast<std::streamoff>(idLen), std::ios::cur);
    }

    const std::size_t bytesPerPixel = bpp / 8u;
    const std::size_t srcSize =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * bytesPerPixel;
    std::vector<std::uint8_t> raw(srcSize);
    in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(srcSize));
    if (in.gcount() != static_cast<std::streamsize>(srcSize)) {
        if (error) *error = "Truncated TGA pixel data: " + path.string();
        return false;
    }

    const bool topToBottom = (descriptor & 0x20u) != 0u;
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    bool seenNonOpaque = false;
    for (std::uint32_t y = 0u; y < height; ++y) {
        const std::uint32_t srcY = topToBottom ? y : (height - 1u - y);
        for (std::uint32_t x = 0u; x < width; ++x) {
            const std::size_t si =
                (static_cast<std::size_t>(srcY) * width + x) * bytesPerPixel;
            const std::uint8_t b = raw[si + 0u];
            const std::uint8_t g = raw[si + 1u];
            const std::uint8_t r = raw[si + 2u];
            const std::uint8_t a = (bytesPerPixel == 4u) ? raw[si + 3u] : 255u;
            if (a < 255u) {
                seenNonOpaque = true;
            }
            out.pixels[static_cast<std::size_t>(y) * width + x] = packRgbaU32(r, g, b, a);
        }
    }
    out.hasVariableAlpha = seenNonOpaque;
    return true;
}

// WIC decoder for PNG/JPG/BMP at full native resolution (no downscaling).
bool decodeImageFileWic(const std::filesystem::path& path,
                        DecodedRgbaImage& out,
                        std::string* error) {
    out = {};
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needCoUninit = SUCCEEDED(coHr);
    struct CoGuard {
        bool active = false;
        ~CoGuard() {
            if (active) CoUninitialize();
        }
    } coGuard{needCoUninit};

    if (FAILED(coHr) && coHr != RPC_E_CHANGED_MODE) {
        if (error) *error = "CoInitializeEx failed for WIC loader";
        return false;
    }

    d3d11::ComRef<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.put()));
    if (FAILED(hr) || !factory) {
        if (error) *error = "Failed to create IWICImagingFactory";
        return false;
    }

    d3d11::ComRef<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(
        path.c_str(),
        nullptr,
        GENERIC_READ,
        WICDecodeMetadataCacheOnLoad,
        decoder.put());
    if (FAILED(hr) || !decoder) {
        if (error) *error = "WIC failed to open image: " + path.string();
        return false;
    }

    d3d11::ComRef<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0u, frame.put());
    if (FAILED(hr) || !frame) {
        if (error) *error = "WIC failed to decode frame 0: " + path.string();
        return false;
    }

    UINT w = 0u;
    UINT h = 0u;
    hr = frame->GetSize(&w, &h);
    if (FAILED(hr) || w == 0u || h == 0u || w > 8192u || h > 8192u) {
        if (error) *error = "WIC returned invalid image size: " + path.string();
        return false;
    }

    d3d11::ComRef<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(converter.put());
    if (FAILED(hr) || !converter) {
        if (error) *error = "WIC failed to create format converter";
        return false;
    }

    hr = converter->Initialize(
        frame.get(),
        GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        if (error) *error = "WIC failed to convert image to RGBA32: " + path.string();
        return false;
    }

    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    const UINT stride = w * 4u;
    const UINT byteSize = stride * h;
    hr = converter->CopyPixels(
        nullptr,
        stride,
        byteSize,
        reinterpret_cast<BYTE*>(out.pixels.data()));
    if (FAILED(hr)) {
        out = {};
        if (error) *error = "WIC CopyPixels failed: " + path.string();
        return false;
    }

    bool seenNonOpaque = false;
    for (std::uint32_t px : out.pixels) {
        if (((px >> 24u) & 0xFFu) < 255u) {
            seenNonOpaque = true;
            break;
        }
    }
    out.hasVariableAlpha = seenNonOpaque;
    return true;
}

std::uint8_t sampleBilinearChannel(const std::vector<std::uint32_t>& src,
                                   std::uint32_t srcW,
                                   std::uint32_t srcH,
                                   float u,
                                   float v,
                                   std::uint32_t shiftBits) noexcept {
    const float fx = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(srcW - 1u);
    const float fy = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(srcH - 1u);
    const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(fx));
    const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(fy));
    const std::uint32_t x1 = std::min(x0 + 1u, srcW - 1u);
    const std::uint32_t y1 = std::min(y0 + 1u, srcH - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    auto ch = [&](std::uint32_t x, std::uint32_t y) noexcept -> float {
        return static_cast<float>((src[static_cast<std::size_t>(y) * srcW + x] >> shiftBits) & 0xFFu);
    };
    const float top = ch(x0, y0) * (1.0f - tx) + ch(x1, y0) * tx;
    const float bot = ch(x0, y1) * (1.0f - tx) + ch(x1, y1) * tx;
    const float val = top * (1.0f - ty) + bot * ty;
    return static_cast<std::uint8_t>(std::clamp(std::lround(val), 0L, 255L));
}

void applyAlphaFromMask(DecodedRgbaImage& dst,
                        const DecodedRgbaImage& mask,
                        bool useAlphaChannel) noexcept {
    if (dst.width == 0u || dst.height == 0u || mask.width == 0u || mask.height == 0u) {
        return;
    }
    const std::uint32_t shift = useAlphaChannel ? 24u : 8u; // alpha or green (grayscale luma)
    const float invW = (dst.width > 1u) ? (1.0f / static_cast<float>(dst.width - 1u)) : 0.0f;
    const float invH = (dst.height > 1u) ? (1.0f / static_cast<float>(dst.height - 1u)) : 0.0f;
    for (std::uint32_t y = 0u; y < dst.height; ++y) {
        const float v = static_cast<float>(y) * invH;
        for (std::uint32_t x = 0u; x < dst.width; ++x) {
            const float u = static_cast<float>(x) * invW;
            const std::uint8_t a = sampleBilinearChannel(mask.pixels, mask.width, mask.height, u, v, shift);
            std::uint32_t& px = dst.pixels[static_cast<std::size_t>(y) * dst.width + x];
            px = (px & 0x00FFFFFFu) | (static_cast<std::uint32_t>(a) << 24u);
        }
    }
    dst.hasVariableAlpha = true;
}

bool extractStexRgbaImage(const pp::StexTexture& stex, DecodedRgbaImage& out) {
    out = {};
    pp::TextureUploadPlan plan{};
    const pp::TextureUploadValidation val =
        pp::tryBuildTextureUploadPlan(stex, pp::TextureMipPolicy::BaseOnly, plan);
    if (!val.ok() || plan.levels.empty() || plan.width == 0u || plan.height == 0u) {
        return false;
    }
    const auto& mip = plan.levels[0];
    if (mip.rgba.size() < static_cast<std::size_t>(plan.width) * plan.height * 4u) {
        return false;
    }
    out.width = plan.width;
    out.height = plan.height;
    out.pixels.resize(static_cast<std::size_t>(plan.width) * plan.height);
    bool seenNonOpaque = false;
    for (std::size_t i = 0u; i < out.pixels.size(); ++i) {
        const std::uint8_t r = mip.rgba[i * 4u + 0u];
        const std::uint8_t g = mip.rgba[i * 4u + 1u];
        const std::uint8_t b = mip.rgba[i * 4u + 2u];
        const std::uint8_t a = mip.rgba[i * 4u + 3u];
        if (a < 255u) seenNonOpaque = true;
        out.pixels[i] = packRgbaU32(r, g, b, a);
    }
    out.hasVariableAlpha = seenNonOpaque;
    return true;
}

std::string lookupAlphaMaskFilename(std::string_view stem) {
    // Companion grayscale alpha masks in Home\models\weapons\crosshair\ for
    // Topaz 24bpp RGB uprez PNGs whose alpha is stored separately.
    if (stem == "hud_compass") return "compass_a.jpg";
    if (stem == "hud_bar_full" || stem == "hud_bar_empty" || stem == "hud_bar_unavailable") {
        return "bars_a.jpg";
    }
    if (stem == "hud_bar_solid_full" || stem == "hud_bar_solid_empty" ||
        stem == "hud_bar_solid_unavailable") {
        return "bars_solid_a.jpg";
    }
    if (stem == "crosshair_green" || stem == "crosshair_red") {
        return "crosshair_a.jpg";
    }
    if (stem == "crosshair_cross") {
        return "crosshair_cross_a.jpg";
    }
    if (stem.size() == 10u && stem.substr(0u, 9u) == "hud_icon_" &&
        stem[9u] >= '0' && stem[9u] <= '9') {
        return std::string("icon_") + stem[9u] + "_a.jpg";
    }
    if (stem == "hud_icon_back") return "icon_back_a.jpg";
    if (stem == "hud_icon_battery") return "icon_battery_a.jpg";
    if (stem == "hud_icon_bullet") return "icon_bullet_a.jpg";
    if (stem == "hud_icon_health") return "icon_health_a.jpg";
    if (stem == "hud_icon_shell") return "icon_shell_a.jpg";
    if (stem == "hud_icon_tranq") return "icon_tranq_a.jpg";
    return {};
}

std::string canonicalizeHudUprezStem(std::string_view stem) {
    // Map ISO JPEG filenames to canonical STX HUD stems when Topaz PNG drops
    // preserve the original JPEG naming (e.g. compass.png -> hud_compass).
    if (stem == "compass") return "hud_compass";
    if (stem == "bars_full") return "hud_bar_full";
    if (stem == "bars_empty") return "hud_bar_empty";
    if (stem == "bars_unavailable") return "hud_bar_unavailable";
    if (stem == "bars_solid_full") return "hud_bar_solid_full";
    if (stem == "bar_solid_empty" || stem == "bars_solid_empty") return "hud_bar_solid_empty";
    if (stem == "bars_solid_unavailable") return "hud_bar_solid_unavailable";
    if (stem == "icon_back") return "hud_icon_back";
    if (stem == "icon_battery") return "hud_icon_battery";
    if (stem == "icon_bullet") return "hud_icon_bullet";
    if (stem == "icon_health") return "hud_icon_health";
    if (stem == "icon_shell") return "hud_icon_shell";
    if (stem == "icon_tranq") return "hud_icon_tranq";
    if (stem.size() == 6u && stem.substr(0u, 5u) == "icon_" &&
        stem[5u] >= '0' && stem[5u] <= '9') {
        return std::string("hud_") + std::string(stem);
    }
    return std::string(stem);
}

std::filesystem::path resolveCompanionAlphaMask(
    std::string_view stem,
    std::initializer_list<std::filesystem::path> candidateDirs) {
    std::error_code ec;
    const std::string mapped = lookupAlphaMaskFilename(stem);
    auto tryName = [&](const std::string& name) -> std::filesystem::path {
        if (name.empty()) {
            return {};
        }
        for (const auto& candidateDir : candidateDirs) {
            if (candidateDir.empty()) continue;
            const std::filesystem::path candidate = candidateDir / name;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }
        return {};
    };
    auto toPngName = [](const std::string& jpgName) -> std::string {
        if (jpgName.size() > 4u && jpgName.substr(jpgName.size() - 4u) == ".jpg") {
            return jpgName.substr(0u, jpgName.size() - 4u) + ".png";
        }
        return {};
    };
    const std::string stemJpg = stem.empty() ? std::string{} : (std::string(stem) + "_a.jpg");
    // Prefer any uprez .png companion mask (mapped ISO name or canonical STX stem)
    // before falling back to low-res .jpg masks.
    if (std::filesystem::path found = tryName(toPngName(mapped)); !found.empty()) {
        return found;
    }
    if (std::filesystem::path found = tryName(toPngName(stemJpg)); !found.empty()) {
        return found;
    }
    if (std::filesystem::path found = tryName(mapped); !found.empty()) {
        return found;
    }
    if (std::filesystem::path found = tryName(stemJpg); !found.empty()) {
        return found;
    }
    return {};
}

std::filesystem::path resolveCompanionAlphaMask(std::string_view stem,
                                                const std::filesystem::path& primaryDir,
                                                const std::filesystem::path& fallbackDir = {},
                                                const std::filesystem::path& tertiaryDir = {}) {
    return resolveCompanionAlphaMask(stem, {primaryDir, fallbackDir, tertiaryDir});
}

// Original bars_a.jpg / bars_solid_a.jpg (256x128) carry a 1px JPEG edge artifact at x=0 and
// x=width-1 with non-zero alpha (~55..111) across all rows, including the transparent top/bottom
// bands and the compass cutout. Copy the clean interior neighbor columns onto the outer edge
// columns so HUD bars render with zero vertical green edge lines at both original and uprez scales.
void sanitizeHudBarEdgeColumns(DecodedRgbaImage& img) noexcept {
    if (img.width < 6u || img.height < 4u ||
        img.pixels.size() < static_cast<std::size_t>(img.width) * img.height) {
        return;
    }
    const std::uint32_t border = std::max<std::uint32_t>(1u, (img.width + 127u) / 128u);
    if (border * 2u >= img.width) {
        return;
    }
    for (std::uint32_t y = 0u; y < img.height; ++y) {
        std::uint32_t* row = img.pixels.data() + static_cast<std::size_t>(y) * img.width;
        const std::uint32_t leftSample = row[border];
        const std::uint32_t rightSample = row[img.width - 1u - border];
        for (std::uint32_t x = 0u; x < border; ++x) {
            row[x] = leftSample;
            row[img.width - 1u - x] = rightSample;
        }
    }
}

void sanitizeHudBarEdgeColumnsRgba(std::vector<std::uint8_t>& rgba,
                                   std::uint32_t width,
                                   std::uint32_t height) noexcept {
    if (width < 6u || height < 4u ||
        rgba.size() < static_cast<std::size_t>(width) * height * 4u) {
        return;
    }
    const std::uint32_t border = std::max<std::uint32_t>(1u, (width + 127u) / 128u);
    if (border * 2u >= width) {
        return;
    }
    for (std::uint32_t y = 0u; y < height; ++y) {
        std::uint8_t* row = rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        const std::size_t leftSrc = static_cast<std::size_t>(border) * 4u;
        const std::size_t rightSrc = static_cast<std::size_t>(width - 1u - border) * 4u;
        for (std::uint32_t x = 0u; x < border; ++x) {
            const std::size_t ldst = static_cast<std::size_t>(x) * 4u;
            const std::size_t rdst = static_cast<std::size_t>(width - 1u - x) * 4u;
            for (std::size_t c = 0u; c < 4u; ++c) {
                row[ldst + c] = row[leftSrc + c];
                row[rdst + c] = row[rightSrc + c];
            }
        }
    }
}

DecodedRgbaImage buildRightStaminaBarRygImage(const DecodedRgbaImage& src) {
    DecodedRgbaImage out = src;
    if (out.width == 0u || out.height == 0u || out.pixels.empty()) {
        return out;
    }
    const auto isBrightGreenBarPixel = [](std::uint32_t px) noexcept -> bool {
        const std::uint8_t r = static_cast<std::uint8_t>(px & 0xFFu);
        const std::uint8_t g = static_cast<std::uint8_t>((px >> 8u) & 0xFFu);
        const std::uint8_t b = static_cast<std::uint8_t>((px >> 16u) & 0xFFu);
        return g > 155u && r <= 100u && b <= 100u &&
               static_cast<std::uint32_t>(g) >= static_cast<std::uint32_t>(r) + 55u;
    };

    // Detect vertical segment runs in the upper band (y in [0.25h, 0.40h]) where
    // every bar segment is unclipped by the curved compass cutout. Snap the
    // red/yellow/green color boundaries to the midpoints of the dark gaps so a
    // color change never slices through the middle of a segment at any resolution.
    float redStartU = 0.70f;
    float yellowStartU = 0.30f;
    const std::uint32_t sampleY0 = out.height / 4u;
    const std::uint32_t sampleY1 = std::max(sampleY0 + 1u, (out.height * 2u) / 5u);
    struct SegSpan {
        std::uint32_t x0 = 0u;
        std::uint32_t x1 = 0u;
    };
    std::vector<SegSpan> segs;
    bool inSeg = false;
    std::uint32_t segStart = 0u;
    for (std::uint32_t x = 0u; x < out.width; ++x) {
        std::uint32_t hits = 0u;
        for (std::uint32_t y = sampleY0; y < sampleY1; ++y) {
            if (isBrightGreenBarPixel(out.pixels[static_cast<std::size_t>(y) * out.width + x])) {
                ++hits;
            }
        }
        const bool isBarCol = (hits * 2u >= (sampleY1 - sampleY0));
        if (isBarCol && !inSeg) {
            segStart = x;
            inSeg = true;
        } else if (!isBarCol && inSeg) {
            if (x - segStart >= 2u) {
                segs.push_back({segStart, x - 1u});
            }
            inSeg = false;
        }
    }
    if (inSeg && out.width - segStart >= 2u) {
        segs.push_back({segStart, out.width - 1u});
    }
    const float invW = (out.width > 1u) ? (1.0f / static_cast<float>(out.width - 1u)) : 0.0f;
    if (segs.size() >= 6u) {
        // With flipX=true: last 3 segments (rightmost in src) sit on the left
        // hugging the compass (RED); first 3 (leftmost in src) sit on the right
        // beside the bullet icon (GREEN); middle segments are YELLOW.
        const std::size_t redFirstIdx = segs.size() - 3u;
        const std::size_t yellowFirstIdx = 3u;
        const float redBoundaryX = 0.5f * static_cast<float>(segs[redFirstIdx - 1u].x1 + segs[redFirstIdx].x0);
        const float yellowBoundaryX = 0.5f * static_cast<float>(segs[yellowFirstIdx - 1u].x1 + segs[yellowFirstIdx].x0);
        redStartU = redBoundaryX * invW;
        yellowStartU = yellowBoundaryX * invW;
    }

    for (std::uint32_t y = 0u; y < out.height; ++y) {
        const std::size_t rowOff = static_cast<std::size_t>(y) * out.width;
        for (std::uint32_t x = 0u; x < out.width; ++x) {
            const std::uint32_t px = out.pixels[rowOff + x];
            if (!isBrightGreenBarPixel(px)) {
                continue;
            }
            const std::uint8_t g = static_cast<std::uint8_t>((px >> 8u) & 0xFFu);
            const std::uint8_t a = static_cast<std::uint8_t>((px >> 24u) & 0xFFu);
            const float u = static_cast<float>(x) * invW;
            // Right-side stamina bar renders with flipX=true (10 segments):
            //   u >= redStartU    -> left 3 segments on screen (hugging compass) -> RED
            //   yellow..redStartU -> middle 4 segments on screen -> YELLOW
            //   u < yellowStartU  -> right 3 segments on screen (near bullet) -> GREEN
            if (u >= redStartU) {
                const std::uint8_t nr = g;
                const std::uint8_t ng = static_cast<std::uint8_t>(g / 6u);
                const std::uint8_t nb = static_cast<std::uint8_t>(g / 10u);
                out.pixels[rowOff + x] = packRgbaU32(nr, ng, nb, a);
            } else if (u >= yellowStartU) {
                // bars_a.jpg segment alpha is ~0.75 over the dark green empty
                // backing; boost yellow slightly so filled middle segments stay
                // crisp bright yellow after alpha compositing.
                const std::uint8_t nr = static_cast<std::uint8_t>(std::min(255u, (static_cast<std::uint32_t>(g) * 120u) / 100u));
                const std::uint8_t ng = static_cast<std::uint8_t>(std::min(255u, (static_cast<std::uint32_t>(g) * 102u) / 100u));
                const std::uint8_t nb = static_cast<std::uint8_t>(g / 10u);
                out.pixels[rowOff + x] = packRgbaU32(nr, ng, nb, a);
            }
        }
    }
    return out;
}

} // namespace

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

HRESULT HudD3D11Overlay::storeTextureEntry(std::string_view stemOrFilename,
                                           std::uint32_t width,
                                           std::uint32_t height,
                                           d3d11::ComRef<ID3D11ShaderResourceView> srv,
                                           bool preserveHigherRes) {
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    if (key.empty() || !srv) {
        return E_INVALIDARG;
    }
    if (preserveHigherRes) {
        const auto it = textureCache_.find(key);
        if (it != textureCache_.end()) {
            const std::uint64_t existingArea =
                static_cast<std::uint64_t>(it->second.width) * it->second.height;
            const std::uint64_t newArea =
                static_cast<std::uint64_t>(width) * height;
            if (existingArea >= newArea && existingArea > 0u) {
                return S_FALSE;
            }
        }
    }
    textureCache_[key] = TextureEntry{std::move(srv), width, height};
    return S_OK;
}

HRESULT HudD3D11Overlay::loadFontTga(const std::filesystem::path& tgaPath,
                                     std::string* error) {
    if (!device_ || !whiteSrv_) {
        if (error) *error = "HudD3D11Overlay not initialized";
        return E_UNEXPECTED;
    }
    DecodedRgbaImage img{};
    if (!decodeTgaRgba(tgaPath, img, error)) {
        return E_FAIL;
    }
    // Original Primal Prey Interface\fonts\*.tga sheets are 8x12 grids (96 glyphs, ASCII 32..127).
    static constexpr std::uint32_t kCols = 8u;
    static constexpr std::uint32_t kRows = 12u;
    if (img.width < kCols || img.height < kRows) {
        if (error) *error = "Font TGA dimensions too small: " + tgaPath.string();
        return E_INVALIDARG;
    }

    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    const HRESULT hr = createRgbaTextureSrv(device_, img.width, img.height, img.pixels, srv);
    if (FAILED(hr)) {
        if (error) *error = "Failed to create D3D11 SRV for font TGA: " + tgaPath.string();
        return hr;
    }

    const std::uint32_t cellW = img.width / kCols;
    const std::uint32_t cellH = img.height / kRows;
    fontTexWidth_ = img.width;
    fontTexHeight_ = img.height;
    fontCellW_ = static_cast<float>(cellW);
    fontCellH_ = static_cast<float>(cellH);

    for (std::uint32_t idx = 0u; idx < 96u; ++idx) {
        const std::uint32_t col = idx % kCols;
        const std::uint32_t row = idx / kCols;
        const std::uint32_t x0 = col * cellW;
        const std::uint32_t y0 = row * cellH;
        const std::uint32_t x1 = x0 + cellW;
        const std::uint32_t y1 = y0 + cellH;

        std::uint32_t minInkX = cellW;
        std::uint32_t maxInkX = 0u;
        bool hasInk = false;
        for (std::uint32_t y = y0; y < y1; ++y) {
            for (std::uint32_t x = x0; x < x1; ++x) {
                const std::uint8_t a =
                    static_cast<std::uint8_t>((img.pixels[static_cast<std::size_t>(y) * img.width + x] >> 24u) & 0xFFu);
                if (a > 16u) {
                    const std::uint32_t lx = x - x0;
                    if (lx < minInkX) minInkX = lx;
                    if (lx > maxInkX) maxInkX = lx;
                    hasInk = true;
                }
            }
        }

        AuthenticGlyphInfo info{};
        info.u0 = static_cast<float>(x0) / static_cast<float>(img.width);
        info.v0 = static_cast<float>(y0) / static_cast<float>(img.height);
        info.u1 = static_cast<float>(x1) / static_cast<float>(img.width);
        info.v1 = static_cast<float>(y1) / static_cast<float>(img.height);
        info.hasInk = hasInk;
        if (hasInk) {
            // Trim empty right margin inside the cell so text reads naturally.
            const std::uint32_t usedW = std::min(cellW, maxInkX + 2u);
            info.u1 = static_cast<float>(x0 + usedW) / static_cast<float>(img.width);
            info.advanceRatio = std::clamp(
                static_cast<float>(usedW) / static_cast<float>(cellW), 0.25f, 1.0f);
        } else {
            info.advanceRatio = 0.35f; // space
        }
        fontGlyphs_[idx] = info;
    }

    fontSrv_ = std::move(srv);
    loadedFontName_ = tgaPath.filename().string();
    return S_OK;
}

std::size_t HudD3D11Overlay::loadInterfaceFontsDirectory(const std::filesystem::path& fontsDir,
                                                         std::vector<std::string>* errors) {
    if (!device_ || !whiteSrv_) {
        if (errors) errors->push_back("HudD3D11Overlay not initialized");
        return 0u;
    }
    std::error_code ec;
    if (!std::filesystem::exists(fontsDir, ec) || !std::filesystem::is_directory(fontsDir, ec)) {
        return 0u;
    }

    static constexpr const char* kPreferredFonts[] = {
        "f_16.tga",
        "f_12.tga",
        "f_11.tga",
        "f_8.tga",
        "f_info_14.tga", // loaded last so it becomes the active default HUD font
    };

    std::size_t count = 0u;
    for (const char* name : kPreferredFonts) {
        const std::filesystem::path p = fontsDir / name;
        if (!std::filesystem::is_regular_file(p, ec)) {
            continue;
        }
        std::string err;
        if (SUCCEEDED(loadFontTga(p, &err))) {
            ++count;
        } else if (errors && !err.empty()) {
            errors->push_back(std::move(err));
        }
    }
    loadedFontCount_ = count;
    return count;
}

HRESULT HudD3D11Overlay::registerImageFile(std::string_view stemOrFilename,
                                           const std::filesystem::path& imagePath,
                                           const std::filesystem::path& alphaMaskPath,
                                           const pp::StexTexture* alphaStex,
                                           bool preserveHigherRes) {
    if (!device_ || !whiteSrv_) {
        return E_UNEXPECTED;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(imagePath, ec)) {
        return E_INVALIDARG;
    }

    const std::string ext = toLowerAscii(imagePath.extension().string());
    DecodedRgbaImage img{};
    std::string err;
    const bool decoded = (ext == ".tga")
                             ? decodeTgaRgba(imagePath, img, &err)
                             : decodeImageFileWic(imagePath, img, &err);
    if (!decoded || img.width == 0u || img.height == 0u) {
        return E_FAIL;
    }

    // Clint's Topaz PNGs are 24bpp RGB without embedded alpha; pair with the
    // authentic alpha mask (*_a.jpg or embedded .stx alpha) at full resolution.
    if (!img.hasVariableAlpha) {
        bool appliedAlpha = false;
        if (!alphaMaskPath.empty() && std::filesystem::is_regular_file(alphaMaskPath, ec)) {
            DecodedRgbaImage mask{};
            std::string maskErr;
            const std::string mext = toLowerAscii(alphaMaskPath.extension().string());
            const bool maskOk = (mext == ".tga")
                                    ? decodeTgaRgba(alphaMaskPath, mask, &maskErr)
                                    : decodeImageFileWic(alphaMaskPath, mask, &maskErr);
            if (maskOk) {
                applyAlphaFromMask(img, mask, false);
                appliedAlpha = true;
            }
        }
        if (!appliedAlpha && alphaStex != nullptr) {
            DecodedRgbaImage stexMask{};
            if (extractStexRgbaImage(*alphaStex, stexMask) && stexMask.hasVariableAlpha) {
                applyAlphaFromMask(img, stexMask, true);
            }
        }
    }

    const std::string normalizedStem = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    if (normalizedStem.rfind("hud_bar_", 0u) == 0u) {
        sanitizeHudBarEdgeColumns(img);
    }

    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    const HRESULT hr = createRgbaTextureSrv(device_, img.width, img.height, img.pixels, srv);
    if (FAILED(hr)) {
        return hr;
    }
    const HRESULT storeHr =
        storeTextureEntry(stemOrFilename, img.width, img.height, std::move(srv), preserveHigherRes);
    // Clint's hud_bar_full Topaz PNG is pure green (0,255,0), so ModulateRgba
    // tinting for red/yellow status segments only dims green. Build a luminance
    // sibling ("hud_bar_full_tint") at full resolution with identical alpha.
    if (SUCCEEDED(storeHr) && HudSpriteCatalog::normalizeStxStem(stemOrFilename) == "hud_bar_full") {
        std::vector<std::uint32_t> lumPixels(img.pixels.size());
        for (std::size_t i = 0u; i < img.pixels.size(); ++i) {
            const std::uint32_t px = img.pixels[i];
            const std::uint8_t r = static_cast<std::uint8_t>(px & 0xFFu);
            const std::uint8_t g = static_cast<std::uint8_t>((px >> 8u) & 0xFFu);
            const std::uint8_t b = static_cast<std::uint8_t>((px >> 16u) & 0xFFu);
            const std::uint8_t a = static_cast<std::uint8_t>((px >> 24u) & 0xFFu);
            const std::uint8_t lum = std::max(r, std::max(g, b));
            lumPixels[i] = packRgbaU32(lum, lum, lum, a);
        }
        d3d11::ComRef<ID3D11ShaderResourceView> tintSrv;
        if (SUCCEEDED(createRgbaTextureSrv(device_, img.width, img.height, lumPixels, tintSrv))) {
            (void)storeTextureEntry("hud_bar_full_tint", img.width, img.height, std::move(tintSrv), preserveHigherRes);
        }
    }
    if (SUCCEEDED(storeHr) &&
        HudSpriteCatalog::normalizeStxStem(stemOrFilename) == "hud_bar_full") {
        const DecodedRgbaImage ryg = buildRightStaminaBarRygImage(img);
        d3d11::ComRef<ID3D11ShaderResourceView> rygSrv;
        if (SUCCEEDED(createRgbaTextureSrv(device_, ryg.width, ryg.height, ryg.pixels, rygSrv))) {
            storeTextureEntry("hud_stamina_bar_ryg", ryg.width, ryg.height, std::move(rygSrv), preserveHigherRes);
        }
    }
    return storeHr;
}

std::size_t HudD3D11Overlay::loadAuthenticHudAssets(const std::filesystem::path& homeDir,
                                                    const std::filesystem::path& uprezEmbeddedDir,
                                                    const std::filesystem::path& stxDir,
                                                    std::vector<std::string>* errors) {
    if (!device_ || !whiteSrv_) {
        if (errors) errors->push_back("HudD3D11Overlay not initialized");
        return 0u;
    }

    std::size_t loaded = 0u;
    std::error_code ec;

    // 1. Authentic Interface\fonts\*.tga bitmap fonts.
    if (!homeDir.empty()) {
        const std::filesystem::path fontsDir = homeDir / "2d art" / "Interface" / "fonts";
        loadInterfaceFontsDirectory(fontsDir, errors);
    }

    // 2. Index .stx files by normalized stem so Topaz RGB PNGs can borrow authentic alpha.
    std::unordered_map<std::string, std::filesystem::path> stxIndex;
    auto indexStxDir = [&](const std::filesystem::path& dir) {
        if (dir.empty() || !std::filesystem::is_directory(dir, ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec) || ec) continue;
            if (toLowerAscii(entry.path().extension().string()) == ".stx") {
                const std::string key = HudSpriteCatalog::normalizeStxStem(entry.path().filename().string());
                if (!key.empty()) {
                    stxIndex.emplace(key, entry.path());
                }
            }
        }
    };

    const std::filesystem::path crosshairDir = homeDir.empty() ? std::filesystem::path{} : (homeDir / "models" / "weapons" / "crosshair");
    const std::filesystem::path equipmentDir = homeDir.empty() ? std::filesystem::path{} : (homeDir / "models" / "equipment");
    indexStxDir(crosshairDir);
    indexStxDir(equipmentDir);
    indexStxDir(stxDir);

    // 3. Clint's Topaz uprez PNGs at FULL resolution (take precedence over .stx and .jpg).
    auto loadUprezSubdir = [&](const std::filesystem::path& uprezSubdir,
                               std::initializer_list<std::filesystem::path> maskDirs) {
        if (uprezSubdir.empty() || !std::filesystem::is_directory(uprezSubdir, ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(
                 uprezSubdir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec) || ec) continue;
            if (toLowerAscii(entry.path().extension().string()) != ".png") continue;
            const std::string rawStem = HudSpriteCatalog::normalizeStxStem(entry.path().filename().string());
            if (rawStem.empty()) continue;
            // Companion alpha masks (*_a.png) are paired inside resolveCompanionAlphaMask
            // and must not be registered as standalone HUD sprites.
            if (rawStem.size() > 2u && rawStem.substr(rawStem.size() - 2u) == "_a") continue;
            const std::string stem = canonicalizeHudUprezStem(rawStem);

            const std::filesystem::path maskPath =
                resolveCompanionAlphaMask(stem, maskDirs);

            std::unique_ptr<pp::StexTexture> stexAlpha;
            if (maskPath.empty()) {
                const auto sit = stxIndex.find(stem);
                if (sit != stxIndex.end()) {
                    try {
                        pp::Reader reader(sit->second);
                        stexAlpha = std::make_unique<pp::StexTexture>(reader);
                    } catch (...) {
                    }
                }
            }

            const HRESULT hr = registerImageFile(stem, entry.path(), maskPath, stexAlpha.get(), true);
            if (hr == S_OK) {
                ++loaded;
            }
        }
    };

    const std::filesystem::path uprezCrosshairDir =
        uprezEmbeddedDir.empty() ? std::filesystem::path{} : (uprezEmbeddedDir / "models" / "weapons" / "crosshair");
    const std::filesystem::path uprezEquipmentDir =
        uprezEmbeddedDir.empty() ? std::filesystem::path{} : (uprezEmbeddedDir / "models" / "equipment");
    if (!uprezEmbeddedDir.empty()) {
        loadUprezSubdir(uprezCrosshairDir, {uprezCrosshairDir, uprezEmbeddedDir, crosshairDir});
        loadUprezSubdir(uprezEquipmentDir, {uprezEquipmentDir, uprezEmbeddedDir, equipmentDir});
        // Also scan the root in case callers point directly at a flat Topaz PNG drop,
        // checking uprez subdirs for higher-res companion *_a.png masks before Home JPGs.
        loadUprezSubdir(uprezEmbeddedDir, {uprezEmbeddedDir, uprezCrosshairDir, uprezEquipmentDir, crosshairDir, equipmentDir});
    }
    // Also discover self-contained Topaz uprez PNGs stored directly inside Home
    // (preserveHigherRes=true keeps any equal/higher-res PNG from uprezEmbeddedDir),
    // still preferring companion *_a.png masks from uprezEmbeddedDir over Home.
    loadUprezSubdir(crosshairDir, {uprezCrosshairDir, uprezEmbeddedDir, crosshairDir});
    loadUprezSubdir(equipmentDir, {uprezEquipmentDir, uprezEmbeddedDir, equipmentDir});

    // 4. Load remaining authentic .stx HUD/equipment textures (without overwriting higher-res PNGs).
    for (const auto& kv : stxIndex) {
        if (hasTexture(kv.first)) {
            continue;
        }
        try {
            pp::Reader reader(kv.second);
            const pp::StexTexture tex(reader);
            if (registerStexTexture(kv.first, tex) == S_OK) {
                ++loaded;
            }
        } catch (const std::exception& ex) {
            if (errors) {
                errors->push_back("Failed to load STX " + kv.second.filename().string() + ": " + ex.what());
            }
        }
    }

    // 5. Authentic equipment/radar JPEGs. Rely on preserveHigherRes=true inside
    // registerImageFile rather than skipping on hasTexture(stem): several
    // equipment .stx files (scope.stx, binoculars.stx, night_vision.stx,
    // thermal_optics.stx, cover_scent.stx, call_box.stx, dino_bait.stx,
    // stasis_mine.stx, stasis_effect.stx, stasis_effect_ring.stx) are 4x4
    // placeholder stubs whose real art lives in the sibling .jpg, while
    // full-res .stx / Topaz .png assets are preserved.
    static constexpr const char* kEquipmentImages[] = {
        "tsu.jpg",
        "tsu_beam.jpg",
        "tsu_map.jpg",
        "tsu_blip_player.jpg",
        "tsu_blip_dino.jpg",
        "tsu_blip_goal.jpg",
        "tsu_blip_item.jpg",
        "tsu_compass.jpg",
        "tsu_key.jpg",
        "scope.jpg",
        "binoculars.jpg",
        "night_vision.jpg",
        "thermal_optics.jpg",
        "cover_scent.jpg",
        "call_box.jpg",
        "dino_bait.jpg",
        "stasis_mine.jpg",
        "stasis_effect.jpg",
        "stasis_effect_ring.jpg",
    };
    if (!equipmentDir.empty() && std::filesystem::is_directory(equipmentDir, ec)) {
        for (const char* name : kEquipmentImages) {
            const std::string stem = HudSpriteCatalog::normalizeStxStem(name);
            const std::filesystem::path p = equipmentDir / name;
            if (std::filesystem::is_regular_file(p, ec)) {
                const std::filesystem::path maskPath =
                    resolveCompanionAlphaMask(stem, uprezEquipmentDir, uprezEmbeddedDir, equipmentDir);
                std::unique_ptr<pp::StexTexture> stexAlpha;
                if (maskPath.empty()) {
                    const auto sit = stxIndex.find(stem);
                    if (sit != stxIndex.end()) {
                        try {
                            pp::Reader reader(sit->second);
                            stexAlpha = std::make_unique<pp::StexTexture>(reader);
                        } catch (...) {
                        }
                    }
                }
                if (registerImageFile(stem, p, maskPath, stexAlpha.get(), true) == S_OK) {
                    ++loaded;
                }
            }
        }
    }

    // 5b. Authentic crosshair/HUD JPEGs from Home\models\weapons\crosshair\ for
    // direct ISO /Setup/Home installs where .stx files or Topaz PNGs are absent
    // or 4x4 placeholder stubs. preserveHigherRes=true guarantees Topaz PNGs and
    // equal/higher-res .stx assets are never overwritten.
    struct CrosshairImageMapping {
        const char* stem;
        const char* filename;
    };
    static constexpr CrosshairImageMapping kCrosshairImages[] = {
        {"hud_compass", "compass.jpg"},
        {"hud_bar_full", "bars_full.jpg"},
        {"hud_bar_empty", "bars_empty.jpg"},
        {"hud_bar_unavailable", "bars_unavailable.jpg"},
        {"hud_bar_solid_full", "bars_solid_full.jpg"},
        {"hud_bar_solid_empty", "bar_solid_empty.jpg"},
        {"hud_bar_solid_empty", "bars_solid_empty.jpg"},
        {"hud_bar_solid_unavailable", "bars_solid_unavailable.jpg"},
        {"crosshair_green", "crosshair_green.jpg"},
        {"crosshair_red", "crosshair_red.jpg"},
        {"crosshair_black", "crosshair_black.jpg"},
        {"crosshair_black_sub", "crosshair_black_sub.jpg"},
        {"crosshair_cross", "crosshair_cross.jpg"},
        {"hud_icon_back", "icon_back.jpg"},
        {"hud_icon_health", "icon_red.jpg"},
        {"hud_icon_bullet", "icon_yellow.jpg"},
        {"hud_icon_shell", "icon_yellow.jpg"},
        {"hud_icon_tranq", "icon_yellow.jpg"},
        {"hud_icon_battery", "icon_yellow.jpg"},
        {"hud_icon_0", "icon_yellow.jpg"},
        {"hud_icon_1", "icon_yellow.jpg"},
        {"hud_icon_2", "icon_yellow.jpg"},
        {"hud_icon_3", "icon_yellow.jpg"},
        {"hud_icon_4", "icon_yellow.jpg"},
        {"hud_icon_5", "icon_yellow.jpg"},
        {"hud_icon_6", "icon_yellow.jpg"},
        {"hud_icon_7", "icon_yellow.jpg"},
        {"hud_icon_8", "icon_yellow.jpg"},
        {"hud_icon_9", "icon_yellow.jpg"},
    };
    if (!crosshairDir.empty() && std::filesystem::is_directory(crosshairDir, ec)) {
        for (const auto& entry : kCrosshairImages) {
            const std::filesystem::path imgPath = crosshairDir / entry.filename;
            if (!std::filesystem::is_regular_file(imgPath, ec)) {
                continue;
            }
            const std::filesystem::path maskPath =
                resolveCompanionAlphaMask(entry.stem, uprezCrosshairDir, uprezEmbeddedDir, crosshairDir);
            std::unique_ptr<pp::StexTexture> stexAlpha;
            if (maskPath.empty()) {
                const auto sit = stxIndex.find(entry.stem);
                if (sit != stxIndex.end()) {
                    try {
                        pp::Reader reader(sit->second);
                        stexAlpha = std::make_unique<pp::StexTexture>(reader);
                    } catch (...) {
                    }
                }
            }
            // Shared color swatches (icon_red.jpg / icon_yellow.jpg) require their
            // companion *_a.jpg or STX alpha mask; never upload a solid swatch square.
            const std::string_view fname(entry.filename);
            if (maskPath.empty() && !stexAlpha &&
                (fname == "icon_red.jpg" || fname == "icon_yellow.jpg")) {
                continue;
            }
            if (registerImageFile(entry.stem, imgPath, maskPath, stexAlpha.get(), true) == S_OK) {
                ++loaded;
            }
        }
    }

    // 6. Authentic in-game dialog background (screens.scr: img("in_game:dialog_bg", ...)).
    // Prefer full-res Topaz uprez dialog_bg.png (in uprezEmbeddedDir or Home) over .tga/.bmp.
    const std::filesystem::path relInGameDir =
        std::filesystem::path("2d art") / "Interface" / "in_game";
    if (!uprezEmbeddedDir.empty()) {
        const std::filesystem::path uprezDialogPng = uprezEmbeddedDir / relInGameDir / "dialog_bg.png";
        if (std::filesystem::is_regular_file(uprezDialogPng, ec)) {
            if (registerImageFile("dialog_bg", uprezDialogPng, {}, nullptr, true) == S_OK) {
                ++loaded;
            }
        }
    }
    if (!homeDir.empty()) {
        const std::filesystem::path inGameDir = homeDir / relInGameDir;
        const std::filesystem::path dialogPng = inGameDir / "dialog_bg.png";
        const std::filesystem::path dialogTga = inGameDir / "dialog_bg.tga";
        const std::filesystem::path dialogBmp = inGameDir / "dialog_bg.bmp";
        if (std::filesystem::is_regular_file(dialogPng, ec)) {
            if (registerImageFile("dialog_bg", dialogPng, {}, nullptr, true) == S_OK) {
                ++loaded;
            }
        }
        if (std::filesystem::is_regular_file(dialogTga, ec)) {
            if (registerImageFile("dialog_bg", dialogTga, {}, nullptr, true) == S_OK) {
                ++loaded;
            }
        } else if (std::filesystem::is_regular_file(dialogBmp, ec)) {
            if (registerImageFile("dialog_bg", dialogBmp, {}, nullptr, true) == S_OK) {
                ++loaded;
            }
        }
    }

    return loaded;
}

void HudD3D11Overlay::shutdown() noexcept {
    textureCache_.clear();
    fontSrv_.reset();
    loadedFontName_.clear();
    loadedFontCount_ = 0u;
    fontTexWidth_ = 0u;
    fontTexHeight_ = 0u;
    fontCellW_ = 0.0f;
    fontCellH_ = 0.0f;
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

    pp::TextureUploadPlan uploadPlan = plan;
    if (key.rfind("hud_bar_", 0u) == 0u) {
        for (auto& lvl : uploadPlan.levels) {
            sanitizeHudBarEdgeColumnsRgba(lvl.rgba, lvl.width, lvl.height);
        }
    }
    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    const HRESULT hr = d3d11::createTexture2DSrv(device_, uploadPlan, srv);
    if (FAILED(hr)) {
        return hr;
    }
    const HRESULT storeHr = storeTextureEntry(key, plan.width, plan.height, std::move(srv), true);
    if (SUCCEEDED(storeHr) && key == "hud_bar_full" && !plan.levels.empty() &&
        plan.width > 0u && plan.height > 0u &&
        plan.levels[0].rgba.size() >= static_cast<std::size_t>(plan.width) * plan.height * 4u) {
        DecodedRgbaImage img{};
        img.width = plan.width;
        img.height = plan.height;
        img.pixels.resize(static_cast<std::size_t>(plan.width) * plan.height);
        const auto& rgba = plan.levels[0].rgba;
        for (std::size_t i = 0u; i < img.pixels.size(); ++i) {
            img.pixels[i] = packRgbaU32(rgba[i * 4u + 0u], rgba[i * 4u + 1u],
                                        rgba[i * 4u + 2u], rgba[i * 4u + 3u]);
        }
        const DecodedRgbaImage ryg = buildRightStaminaBarRygImage(img);
        d3d11::ComRef<ID3D11ShaderResourceView> rygSrv;
        if (SUCCEEDED(createRgbaTextureSrv(device_, ryg.width, ryg.height, ryg.pixels, rygSrv))) {
            storeTextureEntry("hud_stamina_bar_ryg", ryg.width, ryg.height, std::move(rygSrv), true);
        }
    }
    return storeHr;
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
            if (hr == S_OK) {
                ++loaded;
            } else if (FAILED(hr) && errors) {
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

std::uint32_t HudD3D11Overlay::loadedTextureWidth(std::string_view stemOrFilename) const {
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    const auto it = textureCache_.find(key);
    return (it != textureCache_.end()) ? it->second.width : 0u;
}

std::uint32_t HudD3D11Overlay::loadedTextureHeight(std::string_view stemOrFilename) const {
    const std::string key = HudSpriteCatalog::normalizeStxStem(stemOrFilename);
    const auto it = textureCache_.find(key);
    return (it != textureCache_.end()) ? it->second.height : 0u;
}

ID3D11ShaderResourceView* HudD3D11Overlay::resolveSrv(std::string_view stem,
                                                      bool& outTextured) const noexcept {
    outTextured = false;
    if (!stem.empty() && !textureCache_.empty()) {
        const std::string key = HudSpriteCatalog::normalizeStxStem(stem);
        const auto it = textureCache_.find(key);
        if (it != textureCache_.end() && it->second.srv) {
            outTextured = true;
            return it->second.srv.get();
        }
        if (key == "hud_stamina_bar_ryg") {
            const auto fb = textureCache_.find("hud_bar_full");
            if (fb != textureCache_.end() && fb->second.srv) {
                outTextured = true;
                return fb->second.srv.get();
            }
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
                        bool isTextured,
                        float rotationRad = 0.0f) -> HRESULT {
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

        float p0x = minX, p0y = minY;
        float p1x = maxX, p1y = minY;
        float p2x = maxX, p2y = maxY;
        float p3x = minX, p3y = maxY;
        if (std::isfinite(rotationRad) && std::fabs(rotationRad) > 1e-5f) {
            const float vw = (overlayTarget.viewport.width > 0.0f) ? overlayTarget.viewport.width : 1024.0f;
            const float vh = (overlayTarget.viewport.height > 0.0f) ? overlayTarget.viewport.height : 768.0f;
            const float halfW = vw * 0.5f;
            const float halfH = vh * 0.5f;
            const float cx = (minX + maxX) * 0.5f;
            const float cy = (minY + maxY) * 0.5f;
            // Positive rotationRad = clockwise on screen (+Y down -> -Y in NDC).
            const float s = std::sin(-rotationRad);
            const float c = std::cos(-rotationRad);
            auto rotCorner = [&](float& px, float& py) noexcept {
                const float dx = (px - cx) * halfW;
                const float dy = (py - cy) * halfH;
                px = cx + (dx * c - dy * s) / halfW;
                py = cy + (dx * s + dy * c) / halfH;
            };
            rotCorner(p0x, p0y);
            rotCorner(p1x, p1y);
            rotCorner(p2x, p2y);
            rotCorner(p3x, p3y);
        }

        pp::SceneVertex v0tx{};
        v0tx.position = {p0x, p0y, 0.0f};
        v0tx.u = u0;
        v0tx.v = v1;
        v0tx.color = {r, g, b};
        v0tx.alpha = a;

        pp::SceneVertex v1tx{};
        v1tx.position = {p1x, p1y, 0.0f};
        v1tx.u = u1;
        v1tx.v = v1;
        v1tx.color = {r, g, b};
        v1tx.alpha = a;

        pp::SceneVertex v2tx{};
        v2tx.position = {p2x, p2y, 0.0f};
        v2tx.u = u1;
        v2tx.v = v0;
        v2tx.color = {r, g, b};
        v2tx.alpha = a;

        pp::SceneVertex v3tx{};
        v3tx.position = {p3x, p3y, 0.0f};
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
        // scope.jpg, binoculars.jpg, and thermal_optics.jpg are opaque 3D model
        // UV atlases for handheld equipment meshes, NOT 2D screen overlays.
        // Never plaster them full-screen over the viewport; substitute the
        // authentic centered crosshair_green reticle (with crosshair_a.jpg alpha)
        // so the player can see through optics at live targets.
        if (q.category == HudOverlayCategory::Optics &&
            (q.stem == "scope" || q.stem == "binoculars" || q.stem == "thermal_optics")) {
            if (!proceduralOpticsRegistered_) {
                registerProceduralOpticsTextures();
                proceduralOpticsRegistered_ = true;
            }
            const bool binoc = q.stem == "binoculars";
            const float vw = (overlayTarget.viewport.width > 0.0f) ? overlayTarget.viewport.width : 1024.0f;
            const float vh = (overlayTarget.viewport.height > 0.0f) ? overlayTarget.viewport.height : 768.0f;
            auto drawStem = [&](const char* stem, float halfPx) -> HRESULT {
                bool ok = false;
                ID3D11ShaderResourceView* tex = resolveSrv(stem, ok);
                if (!ok || tex == nullptr) return S_OK;
                const HudOverlayColor white{1.0f, 1.0f, 1.0f, 1.0f};
                return pushQuad(tex, d3d11::BlendMode::Standard, -halfPx / vw * 2.0f, -halfPx / vh * 2.0f,
                                halfPx / vw * 2.0f, halfPx / vh * 2.0f, 0.0f, 0.0f, 1.0f, 1.0f, white, true);
            };
            if (q.stem == "thermal_optics") {
                // Thermal vision is a scene-shader effect (dark purple world, glowing dinos),
                // not a screen mask.
                continue;
            }
            HRESULT hr = S_OK;
            // The mask textures are square and drawn as a centered square sized from the
            // viewport height. On 16:9 / 21:9 the square does not reach the left and right
            // screen edges, so extend the mask's outer shade sideways with the exact same
            // colour and opacity (no vertical seam at the square edges).
            auto fillSides = [&](float halfPx, float outerAlpha) -> HRESULT {
                const float edge = halfPx / vw * 2.0f;
                if (edge >= 1.0f || whiteSrv_ == nullptr) return S_OK;
                const float overlap = 0.0f;  // exact edge: any overlap double-blends into a dark seam line
                const HudOverlayColor outer{0.0f, 0.0f, 0.0f, outerAlpha};
                HRESULT r = pushQuad(whiteSrv_, d3d11::BlendMode::Standard, -1.0f, -1.0f,
                                     -edge, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, outer, false);
                if (SUCCEEDED(r)) {
                    r = pushQuad(whiteSrv_, d3d11::BlendMode::Standard, edge, -1.0f,
                                 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, outer, false);
                }
                return r;
            };
            if (binoc) {
                // Square side == viewport height: the texture spans the original 4:3 frame height.
                // Clint: binoculars view shape slightly larger -> draw the mask square 20% bigger so
                // the twin-lens cutout (and its rim) scale uniformly; side fill follows the new edge.
                constexpr float kBinocSizeScale = 1.20f;
                const float binocHalf = vh * 0.5f * kBinocSizeScale;
                hr = fillSides(binocHalf, 0.55f);
                if (SUCCEEDED(hr)) hr = drawStem("pp_binoc_mask", binocHalf);
                if (SUCCEEDED(hr)) hr = drawStem("pp_binoc_brackets", vh * 0.16f * kBinocSizeScale);
            } else {
                hr = fillSides(vh * 0.5f, 0.42f);
                if (SUCCEEDED(hr)) hr = drawStem("pp_scope_mask", vh * 0.5f);
                if (SUCCEEDED(hr)) hr = drawStem("pp_scope_duplex", vh * 0.47f);
            }
            if (FAILED(hr)) return hr;
            continue;
        }

        // Legacy optics readout ("Binoculars 2.0x (FOV 32)", target name, range/bearing) is not
        // part of the original HUD; binoculars use the top-left Species/Weight/Gender/Distance lines.
        if (q.stem == "optics_zoom" || q.stem == "optics_target" || q.stem == "optics_range") {
            continue;
        }
        bool isTextured = false;
        ID3D11ShaderResourceView* srv = resolveSrv(q.stem, isTextured);
        const d3d11::BlendMode mode = toBlendMode(q.blendMode);

        if (renderTextGlyphs_ && !isTextured && !q.label.empty() && fontSrv_) {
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

            const float vw = (overlayTarget.viewport.width > 0.0f) ? overlayTarget.viewport.width : 1024.0f;
            const float vh = (overlayTarget.viewport.height > 0.0f) ? overlayTarget.viewport.height : 768.0f;
            const float pxToNdcX = 2.0f / vw;
            const float pxToNdcY = 2.0f / vh;

            // Preserve the authentic TGA glyph cell aspect ratio, sized to fit q.height / lines.size().
            const float lineNdcH = (q.ndcMaxY - q.ndcMinY) / static_cast<float>(lines.size());
            const float linePxH = lineNdcH / pxToNdcY;
            const float cellPxW = (fontCellH_ > 0.0f)
                                      ? (linePxH * (fontCellW_ / fontCellH_))
                                      : (linePxH * 0.8f);
            const float cellNdcW = cellPxW * pxToNdcX;

            if (textBackdrop_ && whiteSrv_ != nullptr) {
                const float padX = 4.0f * pxToNdcX;
                const float padY = 2.0f * pxToNdcY;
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

            auto emitStringPass = [&](float offsetX, float offsetY, const HudOverlayColor& col, bool countGlyphs) -> HRESULT {
                for (std::size_t row = 0u; row < lines.size(); ++row) {
                    const std::string_view line = lines[row];
                    const float rowMaxY = q.ndcMaxY - lineNdcH * static_cast<float>(row) + offsetY;
                    const float rowMinY = rowMaxY - lineNdcH;
                    float curX = q.ndcMinX + offsetX;
                    for (std::size_t colIdx = 0u; colIdx < line.size(); ++colIdx) {
                        const unsigned char ch = static_cast<unsigned char>(line[colIdx]);
                        if (ch < 32u || ch > 127u) {
                            continue;
                        }
                        const AuthenticGlyphInfo& g = fontGlyphs_[ch - 32u];
                        const float advW = cellNdcW * g.advanceRatio;
                        if (ch > 32u && g.hasInk) {
                            const HRESULT hr = pushQuad(fontSrv_.get(), mode,
                                                        curX, rowMinY, curX + advW, rowMaxY,
                                                        g.u0, g.v0, g.u1, g.v1, col, true);
                            if (FAILED(hr)) {
                                return hr;
                            }
                            if (countGlyphs) {
                                ++lastTextGlyphQuadCount_;
                            }
                        }
                        curX += advW;
                    }
                }
                return S_OK;
            };

            if (textDropShadow_) {
                const HudOverlayColor shColor{0.02f, 0.03f, 0.02f, 0.85f * q.color.a};
                const HRESULT shHr = emitStringPass(1.5f * pxToNdcX * 0.5f, -1.5f * pxToNdcY * 0.5f, shColor, false);
                if (FAILED(shHr)) {
                    return shHr;
                }
            }

            const HRESULT fgHr = emitStringPass(0.0f, 0.0f, q.color, true);
            if (FAILED(fgHr)) {
                return fgHr;
            }
            continue;
        }

        if (skipUntexturedTextQuads_ &&
            !isTextured &&
            (q.category == HudOverlayCategory::HudText || !q.label.empty())) {
            ++lastSkippedQuadCount_;
            continue;
        }

        // Authentic UI rule: never synthesize fake circles, vector bars, or white
        // placeholder squares for missing HUD sprites. Allow untextured solid
        // color washes only for full-screen HurtFlash / NightVision tints.
        const bool isScreenTintWash =
            (q.category == HudOverlayCategory::HurtFlash ||
             q.category == HudOverlayCategory::NightVision);
        if (!isTextured && !isScreenTintWash) {
            ++lastSkippedQuadCount_;
            continue;
        }

        ID3D11ShaderResourceView* drawSrv = srv;
        if (isTextured &&
            HudSpriteCatalog::normalizeStxStem(q.stem) == "hud_bar_full" &&
            (q.spriteTint.r > q.spriteTint.g + 0.05f || q.spriteTint.b > q.spriteTint.g + 0.05f)) {
            bool tintFound = false;
            ID3D11ShaderResourceView* tintSrv = resolveSrv("hud_bar_full_tint", tintFound);
            if (tintFound && tintSrv) {
                drawSrv = tintSrv;
            }
        }
        const HudOverlayColor drawColor = isTextured ? q.spriteTint : q.color;
        const HRESULT hr = pushQuad(drawSrv, mode, q.ndcMinX, q.ndcMinY, q.ndcMaxX, q.ndcMaxY,
                                    q.uvMinX, q.uvMinY, q.uvMaxX, q.uvMaxY, drawColor, isTextured,
                                    q.rotationRad);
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
