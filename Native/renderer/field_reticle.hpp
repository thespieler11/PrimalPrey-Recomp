#pragma once
#if !defined(_WIN32) || !defined(_WIN64)
#error "FieldReticle requires 64-bit Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "renderer/d3d11.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

// Compact centered high-contrast aim reticle with optional recent-hit feedback for the
// D3D11 renderer (D3D11Renderer and ProductionD3D11Submitter).
//
// Design:
//   - Reuses D3D11Renderer::submitBatch with one cached immutable 1x1 white Texture2D SRV
//     and one reusable screen-space NDC DrawBatch (identity world/viewProjection, fog off,
//     DepthMode::Disabled, CullMode::None, AlphaMode::AlphaBlend, ModulateRgba).
//   - Never binds, reads, or modifies scene depth buffers, boundary fog policies, camera
//     matrices, or caller OffscreenPassTarget / DrawBatch state.
//   - Works identically for offscreen Texture2D RTVs and onscreen swapchain backbuffers.
//   - Emits dark contrast outlines before bright cores in a single indexed draw call.
//
// Invocation:
//   1) Initialize once with the active ID3D11Device (feature level >= 11.0):
//        pp::d3d11::FieldReticleOverlay reticle;
//        HRESULT hr = reticle.initialize(device.get());
//
//   2) Onscreen (--walk / --fly), after the final scene pass and before swapchain Present:
//        pp::d3d11::FieldReticleParams params{};
//        params.hit = hitTimer.feedback(); // optional recent hit feedback
//        reticle.draw(renderer, frameTarget, params);   // or reticle.draw(renderer, backbufferRtv, params);
//
//   3) Offscreen capture, after the final scene pass and before staging readback / PNG encode:
//        pp::d3d11::FieldReticleParams params{};
//        params.hit = pp::d3d11::FieldReticleHitFeedback::fromElapsedSeconds(0.05f); // optional
//        reticle.draw(renderer, passTarget, params);
//      Note: Snapshot any scene-only color readback metrics before drawing the reticle;
//      depth readback is unaffected because DepthMode::Disabled never binds a DSV.

namespace pp {
namespace d3d11 {

struct FieldReticleColor {
    std::uint8_t r = 255u;
    std::uint8_t g = 255u;
    std::uint8_t b = 255u;
    std::uint8_t a = 255u;
};

// Smooth ease-out intensity in [0, 1] for a recent hit within [0, durationSeconds).
inline float computeRecentHitFeedbackIntensity(float secondsSinceHit,
                                               float durationSeconds = 0.22f) noexcept {
    if (!std::isfinite(secondsSinceHit) || !std::isfinite(durationSeconds) ||
        !(durationSeconds > 0.f) || secondsSinceHit < 0.f ||
        secondsSinceHit >= durationSeconds) {
        return 0.f;
    }
    const float remaining = 1.f - (secondsSinceHit / durationSeconds);
    const float clamped = (remaining < 0.f) ? 0.f : ((remaining > 1.f) ? 1.f : remaining);
    return clamped * clamped;
}

struct FieldReticleHitFeedback {
    float intensity = 0.f; // [0, 1]; 0 disables hit-confirmation ticks.
    bool critical = false; // Optional stronger accent + 1.25x tick length for vital hits.

    static FieldReticleHitFeedback fromElapsedSeconds(float secondsSinceHit,
                                                      float durationSeconds = 0.22f,
                                                      bool isCritical = false) noexcept {
        FieldReticleHitFeedback out{};
        out.intensity = computeRecentHitFeedbackIntensity(secondsSinceHit, durationSeconds);
        out.critical = isCritical && (out.intensity > 0.f);
        return out;
    }
};

// Optional lightweight decay tracker for real-time interactive loops.
class FieldReticleHitTimer {
public:
    void trigger(bool critical = false, float durationSeconds = 0.22f) noexcept {
        if (!std::isfinite(durationSeconds) || !(durationSeconds > 0.f)) {
            reset();
            return;
        }
        active_ = true;
        critical_ = critical;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = durationSeconds;
    }

    void advance(float dtSeconds) noexcept {
        if (!active_ || !std::isfinite(dtSeconds) || !(dtSeconds > 0.f)) {
            return;
        }
        elapsedSeconds_ += dtSeconds;
        if (!std::isfinite(elapsedSeconds_) || elapsedSeconds_ >= durationSeconds_) {
            reset();
        }
    }

    void reset() noexcept {
        active_ = false;
        critical_ = false;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = 0.22f;
    }

    bool active() const noexcept { return active_; }

    FieldReticleHitFeedback feedback() const noexcept {
        return active_
            ? FieldReticleHitFeedback::fromElapsedSeconds(elapsedSeconds_, durationSeconds_, critical_)
            : FieldReticleHitFeedback{};
    }

private:
    bool active_ = false;
    bool critical_ = false;
    float elapsedSeconds_ = 0.f;
    float durationSeconds_ = 0.22f;
};

struct FieldReticleParams {
    bool enabled = true;
    // 0 = auto-scale from min(viewport.width, viewport.height) / 720 clamped to [0.75, 2.5];
    // > 0 = explicit pixel scale in (0, 8].
    float scale = 0.f;
    float armLengthPx = 9.f;
    float armThicknessPx = 2.f;
    float centerGapPx = 6.f;
    float centerDotSizePx = 2.f; // 0 disables center dot.
    float outlinePx = 1.f;       // 0 disables dark surround.
    float opacity = 1.f;         // Master opacity in [0, 1].

    FieldReticleColor coreColor{246u, 250u, 240u, 242u};
    FieldReticleColor outlineColor{10u, 12u, 16u, 224u};

    FieldReticleHitFeedback hit{};
    float hitArmLengthPx = 8.f;
    float hitArmThicknessPx = 2.f;
    float hitGapPx = 6.f;
    float hitKickPx = 2.5f;
    FieldReticleColor hitColor{255u, 112u, 52u, 250u};
    FieldReticleColor criticalHitColor{255u, 52u, 48u, 255u};
    FieldReticleColor hitOutlineColor{10u, 12u, 16u, 232u};
};

namespace field_reticle_detail {

inline double clampD(double v, double lo, double hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
inline double minD(double a, double b) noexcept { return (a < b) ? a : b; }
inline double maxD(double a, double b) noexcept { return (a > b) ? a : b; }

inline UINT mipDimReticle(UINT baseSize, UINT mipSlice) noexcept {
    if (baseSize == 0u) return 0u;
    if (mipSlice >= 32u) return 1u;
    const UINT shifted = baseSize >> mipSlice;
    return (shifted > 0u) ? shifted : 1u;
}

inline pp::Matrix makeIdentityMatrix() noexcept {
    pp::Matrix m{};
    m[0][0] = 1.f;
    m[1][1] = 1.f;
    m[2][2] = 1.f;
    m[3][3] = 1.f;
    return m;
}

inline bool isValidReticleViewport(const pp::Viewport& vp) noexcept {
    constexpr float kMin = static_cast<float>(D3D11_VIEWPORT_BOUNDS_MIN);
    constexpr float kMax = static_cast<float>(D3D11_VIEWPORT_BOUNDS_MAX);
    if (!std::isfinite(vp.x) || !std::isfinite(vp.y) ||
        !std::isfinite(vp.width) || !std::isfinite(vp.height) ||
        !std::isfinite(vp.minDepth) || !std::isfinite(vp.maxDepth)) {
        return false;
    }
    if (vp.x < kMin || vp.x > kMax || vp.y < kMin || vp.y > kMax ||
        !(vp.width > 0.f) || vp.width > kMax || !(vp.height > 0.f) || vp.height > kMax) {
        return false;
    }
    const float right = vp.x + vp.width;
    const float bottom = vp.y + vp.height;
    return std::isfinite(right) && std::isfinite(bottom) &&
           right <= kMax && bottom <= kMax &&
           vp.minDepth >= D3D11_MIN_DEPTH && vp.maxDepth <= D3D11_MAX_DEPTH &&
           vp.minDepth <= vp.maxDepth;
}

template <class Child>
inline bool childBelongsToDevice(Child* child, ID3D11Device* expectedDevice) noexcept {
    if (!child || !expectedDevice) return false;
    ComRef<ID3D11Device> owner;
    child->GetDevice(owner.put());
    return owner.get() == expectedDevice;
}

inline std::uint8_t scaleAlphaByte(std::uint8_t baseAlpha, double factor) noexcept {
    const long rounded = std::lround(static_cast<double>(baseAlpha) * clampD(factor, 0.0, 1.0));
    return (rounded <= 0L) ? 0u : ((rounded >= 255L) ? 255u : static_cast<std::uint8_t>(rounded));
}

inline double snapCenterForSize(double center, double intSizePx) noexcept {
    return ((static_cast<long long>(intSizePx) & 1LL) == 0LL)
        ? std::floor(center + 0.5)
        : (std::floor(center) + 0.5);
}

inline void appendQuadPx(pp::DrawBatch& batch,
                         double vpW,
                         double vpH,
                         const std::array<std::pair<double, double>, 4>& cornersPx,
                         const FieldReticleColor& color,
                         std::uint8_t alpha) {
    if (alpha == 0u) return;
    const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
    for (const auto& pt : cornersPx) {
        pp::SceneVertex v{};
        v.position = pp::Point{
            static_cast<float>((2.0 * pt.first) / vpW - 1.0),
            static_cast<float>(1.0 - (2.0 * pt.second) / vpH),
            0.f,
        };
        v.u = 0.5f;
        v.v = 0.5f;
        v.color = {color.r, color.g, color.b};
        v.alpha = alpha;
        batch.vertices.push_back(v);
    }
    batch.indices.push_back(base + 0u);
    batch.indices.push_back(base + 1u);
    batch.indices.push_back(base + 2u);
    batch.indices.push_back(base + 0u);
    batch.indices.push_back(base + 2u);
    batch.indices.push_back(base + 3u);
}

inline void appendRectPx(pp::DrawBatch& batch,
                         double vpW,
                         double vpH,
                         double x0,
                         double y0,
                         double x1,
                         double y1,
                         const FieldReticleColor& color,
                         std::uint8_t alpha) {
    if (!(x1 > x0) || !(y1 > y0) || alpha == 0u) return;
    const std::array<std::pair<double, double>, 4> corners{{
        {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1},
    }};
    appendQuadPx(batch, vpW, vpH, corners, color, alpha);
}

inline void appendOrientedBarPx(pp::DrawBatch& batch,
                                double vpW,
                                double vpH,
                                double cx,
                                double cy,
                                double dx,
                                double dy,
                                double r0,
                                double r1,
                                double halfWidth,
                                const FieldReticleColor& color,
                                std::uint8_t alpha) {
    if (!(r1 > r0) || !(halfWidth > 0.0) || alpha == 0u) return;
    const double nx = -dy;
    const double ny = dx;
    const std::array<std::pair<double, double>, 4> corners{{
        {cx + dx * r0 + nx * halfWidth, cy + dy * r0 + ny * halfWidth},
        {cx + dx * r1 + nx * halfWidth, cy + dy * r1 + ny * halfWidth},
        {cx + dx * r1 - nx * halfWidth, cy + dy * r1 - ny * halfWidth},
        {cx + dx * r0 - nx * halfWidth, cy + dy * r0 - ny * halfWidth},
    }};
    appendQuadPx(batch, vpW, vpH, corners, color, alpha);
}

} // namespace field_reticle_detail

inline bool isValidFieldReticleParams(const FieldReticleParams& p) noexcept {
    auto inClosed = [](float v, float lo, float hi) noexcept {
        return std::isfinite(v) && v >= lo && v <= hi;
    };
    auto inHalfOpen = [](float v, float lo, float hi) noexcept {
        return std::isfinite(v) && (v > lo) && v <= hi;
    };
    return inClosed(p.scale, 0.f, 8.f) &&
           inHalfOpen(p.armLengthPx, 0.f, 256.f) &&
           inHalfOpen(p.armThicknessPx, 0.f, 32.f) &&
           inClosed(p.centerGapPx, 0.f, 256.f) &&
           inClosed(p.centerDotSizePx, 0.f, 32.f) &&
           inClosed(p.outlinePx, 0.f, 16.f) &&
           inClosed(p.opacity, 0.f, 1.f) &&
           inClosed(p.hit.intensity, 0.f, 1.f) &&
           inHalfOpen(p.hitArmLengthPx, 0.f, 256.f) &&
           inHalfOpen(p.hitArmThicknessPx, 0.f, 32.f) &&
           inClosed(p.hitGapPx, 0.f, 256.f) &&
           inClosed(p.hitKickPx, 0.f, 64.f);
}

// Derives a full-surface viewport for a 2D (or 2D array / MSAA) render target view.
inline bool resolveRenderTargetViewport(ID3D11RenderTargetView* colorTarget,
                                        pp::Viewport& outViewport) noexcept {
    outViewport = pp::Viewport{};
    if (!colorTarget) return false;

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    colorTarget->GetDesc(&rtvDesc);

    UINT mipSlice = 0u;
    switch (rtvDesc.ViewDimension) {
        case D3D11_RTV_DIMENSION_TEXTURE2D:
            mipSlice = rtvDesc.Texture2D.MipSlice;
            break;
        case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
            mipSlice = rtvDesc.Texture2DArray.MipSlice;
            break;
        case D3D11_RTV_DIMENSION_TEXTURE2DMS:
        case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY:
            break;
        default:
            return false;
    }

    ComRef<ID3D11Resource> resource;
    colorTarget->GetResource(resource.put());
    if (!resource) return false;

    ComRef<ID3D11Texture2D> tex;
    if (FAILED(resource->QueryInterface(
            __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(tex.put()))) ||
        !tex) {
        return false;
    }

    D3D11_TEXTURE2D_DESC texDesc{};
    tex->GetDesc(&texDesc);
    const UINT width = field_reticle_detail::mipDimReticle(texDesc.Width, mipSlice);
    const UINT height = field_reticle_detail::mipDimReticle(texDesc.Height, mipSlice);
    if (width == 0u || height == 0u) return false;

    const pp::Viewport candidate{
        0.f, 0.f, static_cast<float>(width), static_cast<float>(height), 0.f, 1.f};
    if (!field_reticle_detail::isValidReticleViewport(candidate)) return false;
    outViewport = candidate;
    return true;
}

// Builds a screen-space NDC DrawBatch for the centered high-contrast reticle.
// Returns false on invalid inputs or allocation failure. When disabled or fully transparent,
// returns true with empty vertices/indices so callers skip submission cleanly.
inline bool buildFieldReticleBatch(const pp::Viewport& viewport,
                                   const FieldReticleParams& params,
                                   pp::DrawBatch& outBatch) noexcept {
    outBatch.vertices.clear();
    outBatch.indices.clear();
    outBatch.sourceFaceIndices.clear();

    if (!field_reticle_detail::isValidReticleViewport(viewport) || !isValidFieldReticleParams(params)) {
        return false;
    }

    try {
        outBatch.source = pp::BatchSourceKind::Custom;
        outBatch.layerOrdinal = 0u;
        outBatch.materialGroup = 0u;
        outBatch.world = field_reticle_detail::makeIdentityMatrix();
        outBatch.viewProjection = field_reticle_detail::makeIdentityMatrix();
        outBatch.fog = pp::FogParams{};

        pp::DrawState state{};
        state.addressU = pp::AddressMode::Clamp;
        state.addressV = pp::AddressMode::Clamp;
        state.filter = pp::FilterMode::Point;
        state.alpha = pp::AlphaMode::AlphaBlend;
        state.alphaReference = 0.5f;
        state.depth = pp::DepthMode::Disabled;
        state.cull = pp::CullMode::None;
        state.frontCounterClockwise = false;
        state.colorOrder = pp::ColorChannelOrder::Rgb;
        state.vertexColor = pp::VertexColorMode::ModulateRgba;
        outBatch.state = state;
        outBatch.texture = pp::TextureRef{0xFFFFFFFFu, true, "field_reticle_white"};

        if (!params.enabled || !(params.opacity > 0.f)) {
            return true;
        }

        const double vpW = static_cast<double>(viewport.width);
        const double vpH = static_cast<double>(viewport.height);
        const double scale = (params.scale > 0.f)
            ? static_cast<double>(params.scale)
            : field_reticle_detail::clampD(field_reticle_detail::minD(vpW, vpH) / 720.0, 0.75, 2.5);

        const double thickPx = field_reticle_detail::maxD(1.0, std::round(static_cast<double>(params.armThicknessPx) * scale));
        const double armLenPx = field_reticle_detail::maxD(1.0, std::round(static_cast<double>(params.armLengthPx) * scale));
        const double gapPx = field_reticle_detail::maxD(0.0, std::round(static_cast<double>(params.centerGapPx) * scale));
        const double outlinePx = (params.outlinePx > 0.f)
            ? field_reticle_detail::maxD(1.0, std::round(static_cast<double>(params.outlinePx) * scale))
            : 0.0;
        const double dotPx = (params.centerDotSizePx > 0.f)
            ? field_reticle_detail::maxD(1.0, std::round(static_cast<double>(params.centerDotSizePx) * scale))
            : 0.0;

        const double cx = field_reticle_detail::snapCenterForSize(vpW * 0.5, thickPx);
        const double cy = field_reticle_detail::snapCenterForSize(vpH * 0.5, thickPx);
        const double halfThick = 0.5 * thickPx;
        const double halfGap = ((static_cast<long long>(thickPx) & 1LL) != 0LL) ? (gapPx + 0.5) : gapPx;
        const double dotCx = field_reticle_detail::snapCenterForSize(vpW * 0.5, dotPx);
        const double dotCy = field_reticle_detail::snapCenterForSize(vpH * 0.5, dotPx);
        const double halfDot = 0.5 * dotPx;

        const double masterOpacity = static_cast<double>(params.opacity);
        const std::uint8_t coreAlpha = field_reticle_detail::scaleAlphaByte(params.coreColor.a, masterOpacity);
        const std::uint8_t outlineAlpha = (outlinePx > 0.0)
            ? field_reticle_detail::scaleAlphaByte(params.outlineColor.a, masterOpacity)
            : 0u;

        struct RectPx { double x0, y0, x1, y1; };
        const std::array<RectPx, 4> arms{{
            {cx - halfGap - armLenPx, cy - halfThick, cx - halfGap, cy + halfThick},
            {cx + halfGap,            cy - halfThick, cx + halfGap + armLenPx, cy + halfThick},
            {cx - halfThick, cy - halfGap - armLenPx, cx + halfThick, cy - halfGap},
            {cx - halfThick, cy + halfGap,            cx + halfThick, cy + halfGap + armLenPx},
        }};

        outBatch.vertices.reserve(72u);
        outBatch.indices.reserve(108u);

        // Pass 1: Dark outlines first so bright cores always render cleanly on top.
        if (outlineAlpha > 0u) {
            for (const RectPx& r : arms) {
                field_reticle_detail::appendRectPx(
                    outBatch, vpW, vpH,
                    r.x0 - outlinePx, r.y0 - outlinePx, r.x1 + outlinePx, r.y1 + outlinePx,
                    params.outlineColor, outlineAlpha);
            }
            if (dotPx > 0.0) {
                field_reticle_detail::appendRectPx(
                    outBatch, vpW, vpH,
                    dotCx - halfDot - outlinePx, dotCy - halfDot - outlinePx,
                    dotCx + halfDot + outlinePx, dotCy + halfDot + outlinePx,
                    params.outlineColor, outlineAlpha);
            }
        }

        // Pass 2: High-contrast bright base reticle cores.
        if (coreAlpha > 0u) {
            for (const RectPx& r : arms) {
                field_reticle_detail::appendRectPx(
                    outBatch, vpW, vpH, r.x0, r.y0, r.x1, r.y1, params.coreColor, coreAlpha);
            }
            if (dotPx > 0.0) {
                field_reticle_detail::appendRectPx(
                    outBatch, vpW, vpH,
                    dotCx - halfDot, dotCy - halfDot, dotCx + halfDot, dotCy + halfDot,
                    params.coreColor, coreAlpha);
            }
        }

        // Pass 3: Optional recent hit feedback (4 diagonal confirmation ticks at 45 deg).
        if (params.hit.intensity > 0.f) {
            const double hitFactor = static_cast<double>(params.hit.intensity) * masterOpacity;
            const FieldReticleColor& hitCore =
                params.hit.critical ? params.criticalHitColor : params.hitColor;
            const std::uint8_t hitCoreAlpha = field_reticle_detail::scaleAlphaByte(hitCore.a, hitFactor);
            const std::uint8_t hitOutlineAlpha = (outlinePx > 0.0)
                ? field_reticle_detail::scaleAlphaByte(params.hitOutlineColor.a, hitFactor)
                : 0u;

            if (hitCoreAlpha > 0u || hitOutlineAlpha > 0u) {
                const double lenMult = params.hit.critical ? 1.25 : 1.0;
                const double hitLen = field_reticle_detail::maxD(
                    1.0, static_cast<double>(params.hitArmLengthPx) * scale * lenMult);
                const double hitHalfW = 0.5 * field_reticle_detail::maxD(
                    1.0, static_cast<double>(params.hitArmThicknessPx) * scale);
                const double hitR0 =
                    static_cast<double>(params.hitGapPx) * scale +
                    static_cast<double>(params.hitKickPx) * scale * static_cast<double>(params.hit.intensity);
                const double hitR1 = hitR0 + hitLen;

                constexpr double kInvSqrt2 = 0.70710678118654752440;
                const std::array<std::pair<double, double>, 4> dirs{{
                    { kInvSqrt2,  kInvSqrt2},
                    {-kInvSqrt2,  kInvSqrt2},
                    {-kInvSqrt2, -kInvSqrt2},
                    { kInvSqrt2, -kInvSqrt2},
                }};

                if (hitOutlineAlpha > 0u) {
                    const double outR0 = field_reticle_detail::maxD(0.0, hitR0 - outlinePx);
                    for (const auto& dir : dirs) {
                        field_reticle_detail::appendOrientedBarPx(
                            outBatch, vpW, vpH, cx, cy, dir.first, dir.second,
                            outR0, hitR1 + outlinePx, hitHalfW + outlinePx,
                            params.hitOutlineColor, hitOutlineAlpha);
                    }
                }
                if (hitCoreAlpha > 0u) {
                    for (const auto& dir : dirs) {
                        field_reticle_detail::appendOrientedBarPx(
                            outBatch, vpW, vpH, cx, cy, dir.first, dir.second,
                            hitR0, hitR1, hitHalfW, hitCore, hitCoreAlpha);
                    }
                }
            }
        }

        return true;
    } catch (...) {
        outBatch.vertices.clear();
        outBatch.indices.clear();
        outBatch.sourceFaceIndices.clear();
        return false;
    }
}

// Full-screen alpha-blended color flash parameters (e.g. SPlayer::vtable[37] hurt flash:
// 0x004B669C pushes arg0=1.125f, r=1.0f, g=0.0f, b=0.0f, alpha=0.8f at 0x004B6754..0x004B6762).
struct FieldScreenFlashParams {
    bool enabled = true;
    float r = 1.f;
    float g = 0.f;
    float b = 0.f;
    float alpha = 0.f; // [0, 1]; 0 skips drawing.
};

inline bool isValidFieldScreenFlashParams(const FieldScreenFlashParams& p) noexcept {
    auto inUnit = [](float v) noexcept {
        return std::isfinite(v) && v >= 0.f && v <= 1.f;
    };
    return inUnit(p.r) && inUnit(p.g) && inUnit(p.b) && inUnit(p.alpha);
}

// Lightweight decay tracker for full-screen color flashes.
// Note: 0x0047094F / 0x00408DB0 callee decay curve is pending disassembly; linear fade over
// durationSeconds (arg0) is used as a clean placeholder.
class FieldScreenFlashTimer {
public:
    void trigger(float durationSeconds,
                 float r,
                 float g,
                 float b,
                 float alpha) noexcept {
        if (!std::isfinite(durationSeconds) || !(durationSeconds > 0.f) ||
            !std::isfinite(alpha) || !(alpha > 0.f) ||
            !std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
            reset();
            return;
        }
        auto clamp01 = [](float v) noexcept {
            return (v < 0.f) ? 0.f : ((v > 1.f) ? 1.f : v);
        };
        active_ = true;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = durationSeconds;
        r_ = clamp01(r);
        g_ = clamp01(g);
        b_ = clamp01(b);
        peakAlpha_ = clamp01(alpha);
    }

    void advance(float dtSeconds) noexcept {
        if (!active_ || !std::isfinite(dtSeconds) || !(dtSeconds > 0.f)) {
            return;
        }
        elapsedSeconds_ += dtSeconds;
        if (!std::isfinite(elapsedSeconds_) || elapsedSeconds_ >= durationSeconds_) {
            reset();
        }
    }

    void reset() noexcept {
        active_ = false;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = 0.f;
        r_ = 1.f;
        g_ = 0.f;
        b_ = 0.f;
        peakAlpha_ = 0.f;
    }

    bool active() const noexcept { return active_; }

    FieldScreenFlashParams params() const noexcept {
        FieldScreenFlashParams out{};
        out.r = r_;
        out.g = g_;
        out.b = b_;
        if (!active_ || !(durationSeconds_ > 0.f)) {
            out.alpha = 0.f;
            return out;
        }
        const float remaining = 1.f - (elapsedSeconds_ / durationSeconds_);
        const float clamped = (remaining < 0.f) ? 0.f : ((remaining > 1.f) ? 1.f : remaining);
        out.alpha = peakAlpha_ * clamped;
        return out;
    }

private:
    bool active_ = false;
    float elapsedSeconds_ = 0.f;
    float durationSeconds_ = 0.f;
    float r_ = 1.f;
    float g_ = 0.f;
    float b_ = 0.f;
    float peakAlpha_ = 0.f;
};

// Builds a single fullscreen NDC quad batch with DepthMode::Disabled and fog off.
inline bool buildFieldScreenFlashBatch(const pp::Viewport& viewport,
                                       const FieldScreenFlashParams& params,
                                       pp::DrawBatch& outBatch) noexcept {
    outBatch.vertices.clear();
    outBatch.indices.clear();
    outBatch.sourceFaceIndices.clear();

    if (!field_reticle_detail::isValidReticleViewport(viewport) ||
        !isValidFieldScreenFlashParams(params)) {
        return false;
    }

    try {
        outBatch.source = pp::BatchSourceKind::Custom;
        outBatch.layerOrdinal = 0u;
        outBatch.materialGroup = 0u;
        outBatch.world = field_reticle_detail::makeIdentityMatrix();
        outBatch.viewProjection = field_reticle_detail::makeIdentityMatrix();
        outBatch.fog = pp::FogParams{};

        pp::DrawState state{};
        state.addressU = pp::AddressMode::Clamp;
        state.addressV = pp::AddressMode::Clamp;
        state.filter = pp::FilterMode::Point;
        state.alpha = pp::AlphaMode::AlphaBlend;
        state.alphaReference = 0.5f;
        state.depth = pp::DepthMode::Disabled;
        state.cull = pp::CullMode::None;
        state.frontCounterClockwise = false;
        state.colorOrder = pp::ColorChannelOrder::Rgb;
        state.vertexColor = pp::VertexColorMode::ModulateRgba;
        outBatch.state = state;
        outBatch.texture = pp::TextureRef{0xFFFFFFFFu, true, "field_screen_flash_white"};

        if (!params.enabled || !(params.alpha > 0.f)) {
            return true;
        }

        const auto toByte = [](float v) noexcept -> std::uint8_t {
            const float c = (v < 0.f) ? 0.f : ((v > 1.f) ? 1.f : v);
            const int rounded = static_cast<int>(std::lround(static_cast<double>(c) * 255.0));
            return static_cast<std::uint8_t>((rounded < 0) ? 0 : ((rounded > 255) ? 255 : rounded));
        };
        const FieldReticleColor color{toByte(params.r), toByte(params.g), toByte(params.b), 255u};
        const std::uint8_t alpha = toByte(params.alpha);
        if (alpha == 0u) {
            return true;
        }

        const double vpW = static_cast<double>(viewport.width);
        const double vpH = static_cast<double>(viewport.height);
        field_reticle_detail::appendRectPx(outBatch, vpW, vpH, 0.0, 0.0, vpW, vpH, color, alpha);
        return true;
    } catch (...) {
        outBatch.vertices.clear();
        outBatch.indices.clear();
        outBatch.sourceFaceIndices.clear();
        return false;
    }
}

struct FieldOutOfBoundsBannerParams {
    bool enabled = true;
    float opacity = 0.f; // [0, 1]; 0 disables banner draw.
    const char* messageKey = nullptr;
    FieldReticleColor backdropColor{16u, 10u, 8u, 200u};
    FieldReticleColor borderColor{224u, 76u, 36u, 240u};
    FieldReticleColor stripeColor{244u, 180u, 72u, 232u};
};

inline bool isValidFieldOutOfBoundsBannerParams(const FieldOutOfBoundsBannerParams& p) noexcept {
    return std::isfinite(p.opacity) && p.opacity >= 0.f && p.opacity <= 1.f;
}

// Lightweight display timer for the SPlayer::vtable[26] (0x004B6BD0..0x004B6BE1)
// out-of-bounds dialog ("screens.scr:outofbounds", 5000 ms).
// PLACEHOLDER: pending PrimalPrey.exe parity — HUD banner fade/layout pending
// screens.scr / message-box renderer disassembly.
class FieldOutOfBoundsBannerTimer {
public:
    void trigger(float durationSeconds, const char* messageKey = nullptr) noexcept {
        if (!std::isfinite(durationSeconds) || !(durationSeconds > 0.f)) {
            reset();
            return;
        }
        active_ = true;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = durationSeconds;
        messageKey_ = messageKey;
    }

    void advance(float dtSeconds) noexcept {
        if (!active_ || !std::isfinite(dtSeconds) || !(dtSeconds > 0.f)) {
            return;
        }
        elapsedSeconds_ += dtSeconds;
        if (!std::isfinite(elapsedSeconds_) || elapsedSeconds_ >= durationSeconds_) {
            reset();
        }
    }

    void reset() noexcept {
        active_ = false;
        elapsedSeconds_ = 0.f;
        durationSeconds_ = 0.f;
        messageKey_ = nullptr;
    }

    bool active() const noexcept { return active_; }
    const char* messageKey() const noexcept { return messageKey_; }

    FieldOutOfBoundsBannerParams params() const noexcept {
        FieldOutOfBoundsBannerParams out{};
        out.messageKey = messageKey_;
        if (!active_ || !(durationSeconds_ > 0.f)) {
            out.opacity = 0.f;
            return out;
        }
        const float remaining = durationSeconds_ - elapsedSeconds_;
        if (!(remaining > 0.f)) {
            out.opacity = 0.f;
            return out;
        }
        const float fadeWindow = (durationSeconds_ >= 0.5f) ? 0.5f : durationSeconds_;
        const float alpha = (remaining >= fadeWindow) ? 1.f : (remaining / fadeWindow);
        out.opacity = (alpha < 0.f) ? 0.f : ((alpha > 1.f) ? 1.f : alpha);
        return out;
    }

private:
    bool active_ = false;
    float elapsedSeconds_ = 0.f;
    float durationSeconds_ = 0.f;
    const char* messageKey_ = nullptr;
};

// Builds a top-center warning banner indicator batch (backdrop + border + inner warning
// stripe) with DepthMode::Disabled and fog off. Reuses the cached 1x1 white SRV so no
// font/bitmap asset is required in headless or offscreen builds.
// PLACEHOLDER: pending PrimalPrey.exe parity — localized text glyph rendering for
// "screens.scr:outofbounds" pending HUD font renderer port.
inline bool buildFieldOutOfBoundsBannerBatch(const pp::Viewport& viewport,
                                             const FieldOutOfBoundsBannerParams& params,
                                             pp::DrawBatch& outBatch) noexcept {
    outBatch.vertices.clear();
    outBatch.indices.clear();
    outBatch.sourceFaceIndices.clear();

    if (!field_reticle_detail::isValidReticleViewport(viewport) ||
        !isValidFieldOutOfBoundsBannerParams(params)) {
        return false;
    }

    try {
        outBatch.source = pp::BatchSourceKind::Custom;
        outBatch.layerOrdinal = 0u;
        outBatch.materialGroup = 0u;
        outBatch.world = field_reticle_detail::makeIdentityMatrix();
        outBatch.viewProjection = field_reticle_detail::makeIdentityMatrix();
        outBatch.fog = pp::FogParams{};

        pp::DrawState state{};
        state.addressU = pp::AddressMode::Clamp;
        state.addressV = pp::AddressMode::Clamp;
        state.filter = pp::FilterMode::Point;
        state.alpha = pp::AlphaMode::AlphaBlend;
        state.alphaReference = 0.5f;
        state.depth = pp::DepthMode::Disabled;
        state.cull = pp::CullMode::None;
        state.frontCounterClockwise = false;
        state.colorOrder = pp::ColorChannelOrder::Rgb;
        state.vertexColor = pp::VertexColorMode::ModulateRgba;
        outBatch.state = state;
        outBatch.texture = pp::TextureRef{0xFFFFFFFFu, true, "field_oob_banner_white"};

        if (!params.enabled || !(params.opacity > 0.f)) {
            return true;
        }

        const double vpW = static_cast<double>(viewport.width);
        const double vpH = static_cast<double>(viewport.height);
        const double scale = field_reticle_detail::clampD(
            field_reticle_detail::minD(vpW, vpH) / 720.0, 0.5, 2.5);

        const double bannerW = field_reticle_detail::minD(vpW * 0.62, 380.0 * scale);
        const double bannerH = field_reticle_detail::minD(vpH * 0.14, 34.0 * scale);
        if (!(bannerW > 4.0) || !(bannerH > 4.0)) {
            return true;
        }
        const double left = (vpW - bannerW) * 0.5;
        const double top = field_reticle_detail::clampD(vpH * 0.06, 6.0, 48.0 * scale);
        const double right = left + bannerW;
        const double bottom = top + bannerH;
        const double border = field_reticle_detail::maxD(1.0, std::floor(2.0 * scale + 0.5));

        const std::uint8_t bgA =
            field_reticle_detail::scaleAlphaByte(params.backdropColor.a, params.opacity);
        const std::uint8_t brA =
            field_reticle_detail::scaleAlphaByte(params.borderColor.a, params.opacity);
        const std::uint8_t stA =
            field_reticle_detail::scaleAlphaByte(params.stripeColor.a, params.opacity);
        if (bgA == 0u && brA == 0u && stA == 0u) {
            return true;
        }

        // Translucent dark backdrop.
        field_reticle_detail::appendRectPx(
            outBatch, vpW, vpH, left, top, right, bottom, params.backdropColor, bgA);
        // Border strips (top, bottom, left, right).
        field_reticle_detail::appendRectPx(
            outBatch, vpW, vpH, left, top, right, top + border, params.borderColor, brA);
        field_reticle_detail::appendRectPx(
            outBatch, vpW, vpH, left, bottom - border, right, bottom, params.borderColor, brA);
        field_reticle_detail::appendRectPx(
            outBatch, vpW, vpH, left, top + border, left + border, bottom - border, params.borderColor, brA);
        field_reticle_detail::appendRectPx(
            outBatch, vpW, vpH, right - border, top + border, right, bottom - border, params.borderColor, brA);
        // Centered inner warning bar indicating active OOB message.
        const double innerPadX = field_reticle_detail::minD(bannerW * 0.12, 18.0 * scale);
        const double stripeH = field_reticle_detail::maxD(2.0, std::floor(bannerH * 0.22 + 0.5));
        const double stripeTop = top + (bannerH - stripeH) * 0.5;
        if (right - innerPadX > left + innerPadX) {
            field_reticle_detail::appendRectPx(
                outBatch, vpW, vpH,
                left + innerPadX, stripeTop, right - innerPadX, stripeTop + stripeH,
                params.stripeColor, stA);
        }
        return true;
    } catch (...) {
        outBatch.vertices.clear();
        outBatch.indices.clear();
        outBatch.sourceFaceIndices.clear();
        return false;
    }
}

// Reusable D3D11 overlay helper owning a cached 1x1 white SRV and scratch DrawBatch.
class FieldReticleOverlay {
public:
    FieldReticleOverlay() noexcept = default;
    ~FieldReticleOverlay() noexcept = default;

    FieldReticleOverlay(const FieldReticleOverlay&) = delete;
    FieldReticleOverlay& operator=(const FieldReticleOverlay&) = delete;
    FieldReticleOverlay(FieldReticleOverlay&&) = delete;
    FieldReticleOverlay& operator=(FieldReticleOverlay&&) = delete;

    HRESULT initialize(ID3D11Device* device) noexcept {
        reset();
        if (!device) return E_INVALIDARG;
        if (device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) return DXGI_ERROR_UNSUPPORTED;

        D3D11_TEXTURE2D_DESC texDesc{};
        texDesc.Width = 1u;
        texDesc.Height = 1u;
        texDesc.MipLevels = 1u;
        texDesc.ArraySize = 1u;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1u;
        texDesc.Usage = D3D11_USAGE_IMMUTABLE;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        const std::uint32_t whitePixel = 0xFFFFFFFFu;
        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = &whitePixel;
        initData.SysMemPitch = static_cast<UINT>(sizeof(whitePixel));

        ComRef<ID3D11Texture2D> whiteTex;
        HRESULT hr = device->CreateTexture2D(&texDesc, &initData, whiteTex.put());
        if (FAILED(hr) || !whiteTex) return FAILED(hr) ? hr : E_FAIL;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1u;

        ComRef<ID3D11ShaderResourceView> whiteSrv;
        hr = device->CreateShaderResourceView(whiteTex.get(), &srvDesc, whiteSrv.put());
        if (FAILED(hr) || !whiteSrv) return FAILED(hr) ? hr : E_FAIL;

        try {
            batchScratch_.vertices.reserve(72u);
            batchScratch_.indices.reserve(108u);
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }

        device_ = ComRef<ID3D11Device>::fromBorrowed(device);
        whiteSrv_ = std::move(whiteSrv);
        initialized_ = true;
        return S_OK;
    }

    void reset() noexcept {
        initialized_ = false;
        batchScratch_.vertices.clear();
        batchScratch_.indices.clear();
        batchScratch_.sourceFaceIndices.clear();
        whiteSrv_.reset();
        device_.reset();
    }

    bool isInitialized() const noexcept { return initialized_; }
    ID3D11ShaderResourceView* whiteTextureSrv() const noexcept { return whiteSrv_.get(); }

    HRESULT draw(D3D11Renderer& renderer,
                 const OffscreenPassTarget& target,
                 const FieldReticleParams& params = {}) noexcept {
        return drawImpl(renderer, target.colorTarget, target.viewport, params);
    }

    HRESULT draw(ProductionD3D11Submitter& submitter,
                 const OffscreenPassTarget& target,
                 const FieldReticleParams& params = {}) noexcept {
        return drawImpl(submitter, target.colorTarget, target.viewport, params);
    }

    HRESULT draw(D3D11Renderer& renderer,
                 ID3D11RenderTargetView* colorTarget,
                 const FieldReticleParams& params = {}) noexcept {
        return drawFullTargetImpl(renderer, colorTarget, params);
    }

    HRESULT draw(ProductionD3D11Submitter& submitter,
                 ID3D11RenderTargetView* colorTarget,
                 const FieldReticleParams& params = {}) noexcept {
        return drawFullTargetImpl(submitter, colorTarget, params);
    }

    HRESULT drawScreenFlash(D3D11Renderer& renderer,
                            const OffscreenPassTarget& target,
                            const FieldScreenFlashParams& params) noexcept {
        return drawScreenFlashImpl(renderer, target.colorTarget, target.viewport, params);
    }

    HRESULT drawScreenFlash(ProductionD3D11Submitter& submitter,
                            const OffscreenPassTarget& target,
                            const FieldScreenFlashParams& params) noexcept {
        return drawScreenFlashImpl(submitter, target.colorTarget, target.viewport, params);
    }

    HRESULT drawScreenFlash(D3D11Renderer& renderer,
                            ID3D11RenderTargetView* colorTarget,
                            const FieldScreenFlashParams& params) noexcept {
        return drawScreenFlashFullTargetImpl(renderer, colorTarget, params);
    }

    HRESULT drawScreenFlash(ProductionD3D11Submitter& submitter,
                            ID3D11RenderTargetView* colorTarget,
                            const FieldScreenFlashParams& params) noexcept {
        return drawScreenFlashFullTargetImpl(submitter, colorTarget, params);
    }

    HRESULT drawOutOfBoundsBanner(D3D11Renderer& renderer,
                                  const OffscreenPassTarget& target,
                                  const FieldOutOfBoundsBannerParams& params) noexcept {
        return drawOutOfBoundsBannerImpl(renderer, target.colorTarget, target.viewport, params);
    }

    HRESULT drawOutOfBoundsBanner(ProductionD3D11Submitter& submitter,
                                  const OffscreenPassTarget& target,
                                  const FieldOutOfBoundsBannerParams& params) noexcept {
        return drawOutOfBoundsBannerImpl(submitter, target.colorTarget, target.viewport, params);
    }

    HRESULT drawOutOfBoundsBanner(D3D11Renderer& renderer,
                                  ID3D11RenderTargetView* colorTarget,
                                  const FieldOutOfBoundsBannerParams& params) noexcept {
        return drawOutOfBoundsBannerFullTargetImpl(renderer, colorTarget, params);
    }

    HRESULT drawOutOfBoundsBanner(ProductionD3D11Submitter& submitter,
                                  ID3D11RenderTargetView* colorTarget,
                                  const FieldOutOfBoundsBannerParams& params) noexcept {
        return drawOutOfBoundsBannerFullTargetImpl(submitter, colorTarget, params);
    }

private:
    template <class RendererT>
    HRESULT drawFullTargetImpl(RendererT& renderer,
                               ID3D11RenderTargetView* colorTarget,
                               const FieldReticleParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        pp::Viewport vp{};
        if (!resolveRenderTargetViewport(colorTarget, vp)) {
            return E_INVALIDARG;
        }
        return drawImpl(renderer, colorTarget, vp, params);
    }

    template <class RendererT>
    HRESULT drawScreenFlashFullTargetImpl(RendererT& renderer,
                                          ID3D11RenderTargetView* colorTarget,
                                          const FieldScreenFlashParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        pp::Viewport vp{};
        if (!resolveRenderTargetViewport(colorTarget, vp)) {
            return E_INVALIDARG;
        }
        return drawScreenFlashImpl(renderer, colorTarget, vp, params);
    }

    template <class RendererT>
    HRESULT drawScreenFlashImpl(RendererT& renderer,
                                ID3D11RenderTargetView* colorTarget,
                                const pp::Viewport& viewport,
                                const FieldScreenFlashParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!colorTarget || !field_reticle_detail::isValidReticleViewport(viewport) ||
            !isValidFieldScreenFlashParams(params)) {
            return E_INVALIDARG;
        }
        if (!field_reticle_detail::childBelongsToDevice(colorTarget, device_.get())) {
            return E_INVALIDARG;
        }
        if (!params.enabled || !(params.alpha > 0.f)) {
            return S_OK;
        }
        if (!buildFieldScreenFlashBatch(viewport, params, batchScratch_)) {
            return E_OUTOFMEMORY;
        }
        if (batchScratch_.indices.empty()) {
            return S_OK;
        }

        OffscreenPassTarget overlayTarget{};
        overlayTarget.colorTarget = colorTarget;
        overlayTarget.depthTarget = nullptr;
        overlayTarget.viewport = viewport;
        overlayTarget.boundaryFog = nullptr;
        overlayTarget.cameraXZ = pp::BoundaryPoint2D{};
        overlayTarget.farClipGuard = BoundaryFarClipGuard{};
        overlayTarget.boundaryFogRangePolicy = BoundaryFogRangePolicy::RespectPolicyConstraint;

        return renderer.submitBatch(
            overlayTarget, batchScratch_, whiteSrv_.get(), BlendMode::Standard);
    }

    template <class RendererT>
    HRESULT drawOutOfBoundsBannerFullTargetImpl(RendererT& renderer,
                                                ID3D11RenderTargetView* colorTarget,
                                                const FieldOutOfBoundsBannerParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        pp::Viewport vp{};
        if (!resolveRenderTargetViewport(colorTarget, vp)) {
            return E_INVALIDARG;
        }
        return drawOutOfBoundsBannerImpl(renderer, colorTarget, vp, params);
    }

    template <class RendererT>
    HRESULT drawOutOfBoundsBannerImpl(RendererT& renderer,
                                      ID3D11RenderTargetView* colorTarget,
                                      const pp::Viewport& viewport,
                                      const FieldOutOfBoundsBannerParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!colorTarget || !field_reticle_detail::isValidReticleViewport(viewport) ||
            !isValidFieldOutOfBoundsBannerParams(params)) {
            return E_INVALIDARG;
        }
        if (!field_reticle_detail::childBelongsToDevice(colorTarget, device_.get())) {
            return E_INVALIDARG;
        }
        if (!params.enabled || !(params.opacity > 0.f)) {
            return S_OK;
        }
        if (!buildFieldOutOfBoundsBannerBatch(viewport, params, batchScratch_)) {
            return E_OUTOFMEMORY;
        }
        if (batchScratch_.indices.empty()) {
            return S_OK;
        }

        OffscreenPassTarget overlayTarget{};
        overlayTarget.colorTarget = colorTarget;
        overlayTarget.depthTarget = nullptr;
        overlayTarget.viewport = viewport;
        overlayTarget.boundaryFog = nullptr;
        overlayTarget.cameraXZ = pp::BoundaryPoint2D{};
        overlayTarget.farClipGuard = BoundaryFarClipGuard{};
        overlayTarget.boundaryFogRangePolicy = BoundaryFogRangePolicy::RespectPolicyConstraint;

        return renderer.submitBatch(
            overlayTarget, batchScratch_, whiteSrv_.get(), BlendMode::Standard);
    }

    template <class RendererT>
    HRESULT drawImpl(RendererT& renderer,
                     ID3D11RenderTargetView* colorTarget,
                     const pp::Viewport& viewport,
                     const FieldReticleParams& params) noexcept {
        if (!initialized_ || !device_ || !whiteSrv_ || !renderer.isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!colorTarget || !field_reticle_detail::isValidReticleViewport(viewport) ||
            !isValidFieldReticleParams(params)) {
            return E_INVALIDARG;
        }
        if (!field_reticle_detail::childBelongsToDevice(colorTarget, device_.get())) {
            return E_INVALIDARG;
        }
        if (!params.enabled) {
            return S_OK;
        }
        if (!buildFieldReticleBatch(viewport, params, batchScratch_)) {
            return E_OUTOFMEMORY;
        }
        if (batchScratch_.indices.empty()) {
            return S_OK;
        }

        // Isolated pass target: color + viewport only, no depth target and no boundary fog.
        OffscreenPassTarget overlayTarget{};
        overlayTarget.colorTarget = colorTarget;
        overlayTarget.depthTarget = nullptr;
        overlayTarget.viewport = viewport;
        overlayTarget.boundaryFog = nullptr;
        overlayTarget.cameraXZ = pp::BoundaryPoint2D{};
        overlayTarget.farClipGuard = BoundaryFarClipGuard{};
        overlayTarget.boundaryFogRangePolicy = BoundaryFogRangePolicy::RespectPolicyConstraint;

        return renderer.submitBatch(
            overlayTarget, batchScratch_, whiteSrv_.get(), BlendMode::Standard);
    }

    bool initialized_ = false;
    ComRef<ID3D11Device> device_;
    ComRef<ID3D11ShaderResourceView> whiteSrv_;
    pp::DrawBatch batchScratch_{};
};

} // namespace d3d11
} // namespace pp
