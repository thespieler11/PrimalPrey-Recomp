#pragma once

#include "audio/audio_hud_session.hpp"
#include "hud/hud_layout.hpp"
#include "hud/hud_runtime.hpp"

#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "core/stex.hpp"
#include "core/texture_upload.hpp"
#include "renderer/d3d11.hpp"
#include <filesystem>
#include <unordered_map>
#endif

namespace pp::hud {

enum class HudOverlayCategory : std::uint8_t {
    Reticle = 0,
    AmmoCounter,
    Compass,
    Radar,
    Optics,
    CallBox,
    HurtFlash,
    NightVision,
    HudText,
    Other,
};

struct HudOverlayColor {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct HudOverlayQuad {
    // Screen-space pixel rect [x, x+width] x [y, y+height]
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    // Normalized device coordinates [-1, 1] x [-1, 1] (top-left -> +Y up)
    float ndcMinX = 0.0f;
    float ndcMinY = 0.0f;
    float ndcMaxX = 0.0f;
    float ndcMaxY = 0.0f;
    // Normalized UV sub-rectangle (default full texture [0, 1] x [0, 1]).
    float uvMinX = 0.0f;
    float uvMinY = 0.0f;
    float uvMaxX = 1.0f;
    float uvMaxY = 1.0f;
    std::int32_t layer = 0;
    CrosshairBlendMode blendMode = CrosshairBlendMode::AlphaBlend;
    HudOverlayCategory category = HudOverlayCategory::Other;
    HudOverlayColor color{};
    // Pure normalized sprite/overlay tint (without category fallback color) used
    // when drawing against a real cached STX SRV so authentic artwork is not
    // darkened by untextured placeholder tints.
    HudOverlayColor spriteTint{};
    std::string stem;
    std::string label;
};

struct HudOverlayDrawList {
    float viewportWidth = 1024.0f;
    float viewportHeight = 768.0f;
    bool nightVisionActive = false;
    bool hurtFlashActive = false;
    bool opticsActive = false;
    bool callBoxActive = false;
    bool radarVisible = false;
    bool reticleVisible = false;
    std::size_t reticleQuadCount = 0u;
    std::size_t ammoQuadCount = 0u;
    std::size_t compassQuadCount = 0u;
    std::size_t radarQuadCount = 0u;
    std::size_t opticsQuadCount = 0u;
    std::size_t callBoxQuadCount = 0u;
    std::size_t hurtFlashQuadCount = 0u;
    std::size_t nightVisionQuadCount = 0u;
    std::size_t textQuadCount = 0u;
    std::vector<HudOverlayQuad> quads;
};

struct HudOverlayBuildOptions {
    bool includeNightVisionTint = true;
    float nightVisionTintAlpha = 0.22f;
    bool includeHurtFlash = true;
    bool includeTextBoxes = true;
    float fallbackTextCharWidth = 8.0f;
    float fallbackTextHeight = 14.0f;
};

// Pure portable converter translating HudFrameOutput + optional hurt-flash /
// night-vision state into a deterministic, layer-sorted NDC quad draw list
// suitable for both D3D11 rendering and headless/offscreen verification.
HudOverlayDrawList buildHudOverlayDrawList(const HudFrameOutput& frame,
                                           float viewportWidth,
                                           float viewportHeight,
                                           bool nightVisionActive = false,
                                           float hurtFlashAlpha = 0.0f,
                                           const HudSpriteCommand* hurtFlashOverlay = nullptr,
                                           const HudOverlayBuildOptions& options = {});

HudOverlayDrawList buildHudOverlayDrawList(const pp::audio::AudioHudStepResult& step,
                                           float viewportWidth,
                                           float viewportHeight,
                                           bool nightVisionActive = false,
                                           const HudOverlayBuildOptions& options = {});

const char* hudOverlayCategoryLabel(HudOverlayCategory category) noexcept;

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
// Optional Win64 D3D11 adapter submitting a HudOverlayDrawList through
// pp::d3d11::D3D11Renderer. Caches real pp::StexTexture SRVs keyed by
// normalized lowercase stem (falling back to a 1x1 white SRV for untextured
// or unloaded quads). Leaves scene depth and fog state untouched.
class HudD3D11Overlay {
public:
    HudD3D11Overlay() = default;
    ~HudD3D11Overlay();

    HudD3D11Overlay(const HudD3D11Overlay&) = delete;
    HudD3D11Overlay& operator=(const HudD3D11Overlay&) = delete;

    HRESULT initialize(ID3D11Device* device);
    void shutdown() noexcept;
    bool isInitialized() const noexcept { return whiteSrv_ != nullptr; }

    // Upload a decoded pp::StexTexture into the overlay SRV cache under its
    // normalized stem (e.g. "0235-hud_icon_0.stx" -> "hud_icon_0").
    HRESULT registerStexTexture(std::string_view stemOrFilename, const pp::StexTexture& texture);

    // Upload a CPU-validated pp::TextureUploadPlan directly into the SRV cache.
    HRESULT registerTexturePlan(std::string_view stemOrFilename, const pp::TextureUploadPlan& plan);

    // Load and upload .stx textures from a flat directory into the SRV cache.
    // Returns the number of textures successfully uploaded.
    std::size_t loadStexDirectory(const std::filesystem::path& stxDir,
                                  std::vector<std::string>* errors = nullptr);

    void clearTextureCache() noexcept;
    bool hasTexture(std::string_view stemOrFilename) const;
    std::size_t loadedTextureCount() const noexcept { return textureCache_.size(); }

    HRESULT draw(d3d11::D3D11Renderer& renderer,
                 const d3d11::OffscreenPassTarget& target,
                 const HudOverlayDrawList& drawList);

    HRESULT draw(d3d11::D3D11Renderer& renderer,
                 ID3D11RenderTargetView* colorTarget,
                 float viewportWidth,
                 float viewportHeight,
                 const HudOverlayDrawList& drawList);

    HRESULT draw(d3d11::ProductionD3D11Submitter& submitter,
                 const d3d11::OffscreenPassTarget& target,
                 const HudOverlayDrawList& drawList);

    HRESULT draw(d3d11::ProductionD3D11Submitter& submitter,
                 ID3D11RenderTargetView* colorTarget,
                 float viewportWidth,
                 float viewportHeight,
                 const HudOverlayDrawList& drawList);

    // When true, untextured text quads (HudText or any labelled quad such as
    // hud_ammo_text / hud_callbox_text) without a cached texture SRV are skipped
    // rather than drawn as solid rectangles over the 3D scene.
    void setSkipUntexturedTextQuads(bool skip) noexcept { skipUntexturedTextQuads_ = skip; }
    bool skipUntexturedTextQuads() const noexcept { return skipUntexturedTextQuads_; }

    // When true, untextured quads carrying a non-empty label are rendered as
    // crisp textured ASCII glyphs from the built-in 5x7 bitmap font atlas SRV.
    // Takes precedence over setSkipUntexturedTextQuads(true) for labelled quads.
    void setRenderTextGlyphs(bool enable) noexcept { renderTextGlyphs_ = enable; }
    bool renderTextGlyphs() const noexcept { return renderTextGlyphs_; }
    bool hasFontAtlas() const noexcept { return fontSrv_ != nullptr; }

    // Draw a subtle dark drop-shadow and semi-transparent dark backdrop pill
    // behind HUD text labels so white text (e.g. wind readout) stays readable
    // against bright sky clouds. Both default to true.
    void setTextDropShadow(bool enable) noexcept { textDropShadow_ = enable; }
    bool textDropShadow() const noexcept { return textDropShadow_; }
    void setTextBackdrop(bool enable) noexcept { textBackdrop_ = enable; }
    bool textBackdrop() const noexcept { return textBackdrop_; }

    std::size_t lastSubmittedQuadCount() const noexcept { return lastSubmittedQuadCount_; }
    std::size_t lastTexturedQuadCount() const noexcept { return lastTexturedQuadCount_; }
    std::size_t lastSkippedQuadCount() const noexcept { return lastSkippedQuadCount_; }
    std::size_t lastTextGlyphQuadCount() const noexcept { return lastTextGlyphQuadCount_; }
    std::size_t lastDrawCallCount() const noexcept { return lastDrawCallCount_; }

private:
    template <typename Submitter>
    HRESULT drawImpl(Submitter& submitter,
                     const d3d11::OffscreenPassTarget& target,
                     const HudOverlayDrawList& drawList);
    ID3D11ShaderResourceView* resolveSrv(std::string_view stem, bool& outTextured) const noexcept;
    HRESULT createBitmapFontAtlas(ID3D11Device* device);
    HRESULT createFallbackSprites(ID3D11Device* device);
    HRESULT createRgbaTextureSrv(ID3D11Device* device,
                               std::uint32_t width,
                               std::uint32_t height,
                               const std::vector<std::uint32_t>& rgbaPixels,
                               d3d11::ComRef<ID3D11ShaderResourceView>& outSrv);
    ID3D11ShaderResourceView* resolveFallbackSrv(const HudOverlayQuad& q,
                                                 d3d11::BlendMode& inOutMode,
                                                 HudOverlayColor& inOutColor,
                                                 float& inOutU0,
                                                 float& inOutV0,
                                                 float& inOutU1,
                                                 float& inOutV1) const noexcept;

    ID3D11Device* device_ = nullptr; // non-owning; valid between initialize() and shutdown()
    ID3D11Texture2D* whiteTexture_ = nullptr;
    ID3D11ShaderResourceView* whiteSrv_ = nullptr;
    ID3D11Texture2D* fontTexture_ = nullptr;
    ID3D11ShaderResourceView* fontSrv_ = nullptr;
    d3d11::ComRef<ID3D11ShaderResourceView> transparentSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> reticleCrossFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> reticleRingFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> dotFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> radarDiscFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> radarSweepFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> radarCompassFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hudIconHealthFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hudIconAmmoFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hudBarFrameFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hudBarFillFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hudCompassStripFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> scopeOverlayFallbackSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> binocOverlayFallbackSrv_;
    std::unordered_map<std::string, d3d11::ComRef<ID3D11ShaderResourceView>> textureCache_;
    bool skipUntexturedTextQuads_ = false;
    bool renderTextGlyphs_ = false;
    bool textDropShadow_ = true;
    bool textBackdrop_ = true;
    std::size_t lastSubmittedQuadCount_ = 0u;
    std::size_t lastTexturedQuadCount_ = 0u;
    std::size_t lastSkippedQuadCount_ = 0u;
    std::size_t lastTextGlyphQuadCount_ = 0u;
    std::size_t lastDrawCallCount_ = 0u;
};
#endif

} // namespace pp::hud
