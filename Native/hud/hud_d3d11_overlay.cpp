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
    if (stem.find("reticle") != std::string_view::npos ||
        stem.find("crosshair") != std::string_view::npos) {
        return HudOverlayCategory::Reticle;
    }
    if (stem.find("scope") != std::string_view::npos ||
        stem.find("binoc") != std::string_view::npos ||
        stem.find("optics") != std::string_view::npos) {
        return HudOverlayCategory::Optics;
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
        q.color = defaultColorForCategory(q.category, sp.textureStem);
        q.color.a = clamp01(q.color.a * sp.tint.a);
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
            HudOverlayQuad q{};
            q.x = txt.x;
            q.y = txt.y;
            q.width = static_cast<float>(txt.text.size()) * charW;
            q.height = lineH;
            q.layer = txt.layer;
            q.blendMode = CrosshairBlendMode::AlphaBlend;
            q.category = (txt.id.find("ammo") != std::string::npos)
                             ? HudOverlayCategory::AmmoCounter
                             : ((txt.id.find("callbox") != std::string::npos)
                                    ? HudOverlayCategory::CallBox
                                    : HudOverlayCategory::HudText);
            q.color = defaultColorForCategory(q.category, txt.id);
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
    return S_OK;
}

void HudD3D11Overlay::shutdown() noexcept {
    textureCache_.clear();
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
    for (const auto& entry : std::filesystem::directory_iterator(stxDir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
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

    auto flushGroup = [&](ID3D11ShaderResourceView* srv, d3d11::BlendMode mode) -> HRESULT {
        if (indices.empty()) {
            return S_OK;
        }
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

    bool hasActiveGroup = false;
    ID3D11ShaderResourceView* activeSrv = nullptr;
    d3d11::BlendMode activeMode = d3d11::BlendMode::Standard;

    for (const HudOverlayQuad& q : drawList.quads) {
        bool isTextured = false;
        ID3D11ShaderResourceView* srv = resolveSrv(q.stem, isTextured);
        if (skipUntexturedTextQuads_ &&
            !isTextured &&
            q.category == HudOverlayCategory::HudText) {
            ++lastSkippedQuadCount_;
            continue;
        }
        const d3d11::BlendMode mode = toBlendMode(q.blendMode);
        if (!hasActiveGroup) {
            activeSrv = srv;
            activeMode = mode;
            hasActiveGroup = true;
        } else if (srv != activeSrv || mode != activeMode) {
            const HRESULT hr = flushGroup(activeSrv, activeMode);
            if (FAILED(hr)) {
                return hr;
            }
            activeSrv = srv;
            activeMode = mode;
        }

        const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
        const auto toU8 = [](float c) noexcept -> std::uint8_t {
            const float cl = clamp01(c);
            return static_cast<std::uint8_t>(std::lround(cl * 255.0f));
        };
        const std::uint8_t r = toU8(q.color.r);
        const std::uint8_t g = toU8(q.color.g);
        const std::uint8_t b = toU8(q.color.b);
        const std::uint8_t a = toU8(q.color.a);

        pp::SceneVertex v0{};
        v0.position = {q.ndcMinX, q.ndcMinY, 0.0f};
        v0.u = 0.0f;
        v0.v = 1.0f;
        v0.color = {r, g, b};
        v0.alpha = a;

        pp::SceneVertex v1{};
        v1.position = {q.ndcMaxX, q.ndcMinY, 0.0f};
        v1.u = 1.0f;
        v1.v = 1.0f;
        v1.color = {r, g, b};
        v1.alpha = a;

        pp::SceneVertex v2{};
        v2.position = {q.ndcMaxX, q.ndcMaxY, 0.0f};
        v2.u = 1.0f;
        v2.v = 0.0f;
        v2.color = {r, g, b};
        v2.alpha = a;

        pp::SceneVertex v3{};
        v3.position = {q.ndcMinX, q.ndcMaxY, 0.0f};
        v3.u = 0.0f;
        v3.v = 0.0f;
        v3.color = {r, g, b};
        v3.alpha = a;

        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        vertices.push_back(v3);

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
    }

    return flushGroup(activeSrv, activeMode);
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
