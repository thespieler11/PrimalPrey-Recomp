#pragma once

#include "audio/audio_hud_session.hpp"
#include "hud/hud_layout.hpp"
#include "hud/hud_runtime.hpp"

#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "renderer/d3d11.hpp"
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
    std::int32_t layer = 0;
    CrosshairBlendMode blendMode = CrosshairBlendMode::AlphaBlend;
    HudOverlayCategory category = HudOverlayCategory::Other;
    HudOverlayColor color{};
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
// pp::d3d11::D3D11Renderer using a single cached 1x1 white SRV and screen-space
// NDC triangles. Leaves scene depth and fog state untouched.
class HudD3D11Overlay {
public:
    HudD3D11Overlay() = default;
    ~HudD3D11Overlay();

    HudD3D11Overlay(const HudD3D11Overlay&) = delete;
    HudD3D11Overlay& operator=(const HudD3D11Overlay&) = delete;

    HRESULT initialize(ID3D11Device* device);
    void shutdown() noexcept;
    bool isInitialized() const noexcept { return whiteSrv_ != nullptr; }

    HRESULT draw(d3d11::D3D11Renderer& renderer,
                 const d3d11::OffscreenPassTarget& target,
                 const HudOverlayDrawList& drawList);

    std::size_t lastSubmittedQuadCount() const noexcept { return lastSubmittedQuadCount_; }

private:
    ID3D11Texture2D* whiteTexture_ = nullptr;
    ID3D11ShaderResourceView* whiteSrv_ = nullptr;
    std::size_t lastSubmittedQuadCount_ = 0u;
};
#endif

} // namespace pp::hud
