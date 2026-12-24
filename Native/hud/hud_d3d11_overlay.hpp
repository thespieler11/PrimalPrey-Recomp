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
    float rotationRad = 0.0f; // Clockwise rotation in radians around quad center.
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
    // Existing higher-resolution textures (e.g. Clint's Topaz uprez PNGs) are preserved.
    std::size_t loadStexDirectory(const std::filesystem::path& stxDir,
                                  std::vector<std::string>* errors = nullptr);

    // Load an authentic original Primal Prey bitmap font TGA from Interface\fonts\
    // (8x12 ASCII 32..127 grid with bottom-left or top-left origin).
    HRESULT loadFontTga(const std::filesystem::path& tgaPath,
                        std::string* error = nullptr);

    // Load authentic bitmap fonts from Home\2d art\Interface\fonts\ (prefers
    // f_info_14.tga as primary HUD font; also records f_16/f_12/f_11/f_8).
    std::size_t loadInterfaceFontsDirectory(const std::filesystem::path& fontsDir,
                                            std::vector<std::string>* errors = nullptr);

    // Load an external image file (PNG/JPG/BMP via WIC) at full native resolution.
    // When the image has no embedded alpha (e.g. Topaz 24bpp RGB PNGs), alpha is
    // sourced from alphaMaskPath (grayscale image) or alphaStex when provided.
    HRESULT registerImageFile(std::string_view stemOrFilename,
                              const std::filesystem::path& imagePath,
                              const std::filesystem::path& alphaMaskPath = {},
                              const pp::StexTexture* alphaStex = nullptr,
                              bool preserveHigherRes = true);

    // Load authentic HUD fonts and sprites, preferring Clint's Topaz uprez PNGs
    // in uprezEmbeddedDir at full resolution over sibling .jpg / embedded .stx.
    std::size_t loadAuthenticHudAssets(const std::filesystem::path& homeDir,
                                       const std::filesystem::path& uprezEmbeddedDir = {},
                                       const std::filesystem::path& stxDir = {},
                                       std::vector<std::string>* errors = nullptr);

    void clearTextureCache() noexcept;
    bool hasTexture(std::string_view stemOrFilename) const;
    std::size_t loadedTextureCount() const noexcept { return textureCache_.size(); }
    std::uint32_t loadedTextureWidth(std::string_view stemOrFilename) const;
    std::uint32_t loadedTextureHeight(std::string_view stemOrFilename) const;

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

    // When true, labelled HUD quads are rendered using the loaded authentic
    // original Primal Prey bitmap font TGA from Interface\fonts\.
    void setRenderTextGlyphs(bool enable) noexcept { renderTextGlyphs_ = enable; }
    bool renderTextGlyphs() const noexcept { return renderTextGlyphs_; }
    bool hasFontAtlas() const noexcept { return fontSrv_.get() != nullptr; }
    const std::string& loadedFontName() const noexcept { return loadedFontName_; }
    std::size_t loadedFontCount() const noexcept { return loadedFontCount_; }

    // Optional subtle drop-shadow for readability over bright sky. Dark backing
    // pills are disabled by default per authentic UI rules.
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
    struct AuthenticGlyphInfo {
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 1.0f;
        float v1 = 1.0f;
        float advanceRatio = 0.6f; // fraction of glyph cell width
        bool hasInk = false;
    };

    struct TextureEntry {
        d3d11::ComRef<ID3D11ShaderResourceView> srv;
        std::uint32_t width = 0u;
        std::uint32_t height = 0u;
    };

    template <typename Submitter>
    HRESULT drawImpl(Submitter& submitter,
                     const d3d11::OffscreenPassTarget& target,
                     const HudOverlayDrawList& drawList);
    ID3D11ShaderResourceView* resolveSrv(std::string_view stem, bool& outTextured) const noexcept;
    HRESULT createRgbaTextureSrv(ID3D11Device* device,
                               std::uint32_t width,
                               std::uint32_t height,
                               const std::vector<std::uint32_t>& rgbaPixels,
                               d3d11::ComRef<ID3D11ShaderResourceView>& outSrv);
    HRESULT storeTextureEntry(std::string_view stemOrFilename,
                              std::uint32_t width,
                              std::uint32_t height,
                              d3d11::ComRef<ID3D11ShaderResourceView> srv,
                              bool preserveHigherRes);
    void registerProceduralOpticsTextures();
    bool proceduralOpticsRegistered_ = false;

    ID3D11Device* device_ = nullptr; // non-owning; valid between initialize() and shutdown()
    ID3D11Texture2D* whiteTexture_ = nullptr;
    ID3D11ShaderResourceView* whiteSrv_ = nullptr;
    d3d11::ComRef<ID3D11ShaderResourceView> fontSrv_;
    std::string loadedFontName_;
    std::size_t loadedFontCount_ = 0u;
    std::uint32_t fontTexWidth_ = 0u;
    std::uint32_t fontTexHeight_ = 0u;
    float fontCellW_ = 0.0f;
    float fontCellH_ = 0.0f;
    AuthenticGlyphInfo fontGlyphs_[96]{};
    std::unordered_map<std::string, TextureEntry> textureCache_;
    bool skipUntexturedTextQuads_ = false;
    bool renderTextGlyphs_ = false;
    bool textDropShadow_ = true;
    bool textBackdrop_ = false;
    std::size_t lastSubmittedQuadCount_ = 0u;
    std::size_t lastTexturedQuadCount_ = 0u;
    std::size_t lastSkippedQuadCount_ = 0u;
    std::size_t lastTextGlyphQuadCount_ = 0u;
    std::size_t lastDrawCallCount_ = 0u;
};
#endif

} // namespace pp::hud
