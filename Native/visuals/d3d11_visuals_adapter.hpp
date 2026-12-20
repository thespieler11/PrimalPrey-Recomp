#pragma once

// Win64 D3D11 submission adapter connecting pp::visuals::D3D11VisualFrameBinding
// and pp::visuals::LiveVisualsPipeline directly to pp::d3d11::ProductionD3D11Submitter.
// Kept header-only so the core PreyVisuals library stays portable and <d3d11.h>-free.

#if !defined(_WIN32) || !defined(_WIN64)
#error "d3d11_visuals_adapter.hpp requires 64-bit Windows"
#endif

// Include live_visuals_pipeline.hpp (and therefore core/scene.hpp) BEFORE <d3d11.h>
// so <winuser.h>'s `#define DrawState DrawStateA/W` macro does not rename pp::DrawState.
#include "live_visuals_pipeline.hpp"
#include "../renderer/d3d11.hpp"
#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pp::visuals::d3d11_adapter {

// Copies an OffscreenPassTarget while enforcing the mandatory boundary fog clamp policy
// expected by ProductionD3D11Submitter.
[[nodiscard]] inline pp::d3d11::OffscreenPassTarget makeMandatoryFogTarget(
    const pp::d3d11::OffscreenPassTarget& baseTarget) noexcept {
    pp::d3d11::OffscreenPassTarget out = baseTarget;
    out.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
    return out;
}

// Extracts the resolved BoundaryFogRange (fog start, fog end, far clip) from a frame binding
// so host loops can construct or refresh a BoundaryFogPolicy without duplicating fields.
[[nodiscard]] inline pp::BoundaryFogRange makeFrameBoundaryFogRange(
    const D3D11VisualFrameBinding& binding) noexcept {
    return pp::BoundaryFogRange{binding.fog.start, binding.fog.end, binding.farClip};
}

// Synchronizes per-frame renderer toggle state (e.g., NightVision tint) from the
// resolved D3D11VisualFrameBinding onto ProductionD3D11Submitter.
inline void applyVisualFrameToSubmitter(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const D3D11VisualFrameBinding& binding) noexcept {
    submitter.setNightVisionActive(binding.nightVisionActive);
}

// Submits the sky pass (5-face skybox when any face SRV is bound, otherwise the
// gradient boundary sky fallback) using the frame binding's sky zenith color.
inline HRESULT submitSkyPassWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::d3d11::BoundarySkyboxParams* skyboxParams = nullptr,
    float fallbackHorizonY = 0.5f,
    bool useFallbackPitch = false,
    float fallbackPitchRadians = 0.0f,
    float fallbackVerticalFovRadians = 0.0f) noexcept {
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    if (skyboxParams != nullptr) {
        bool anyFaceBound = false;
        for (ID3D11ShaderResourceView* srv : skyboxParams->faceSrvs) {
            if (srv != nullptr) {
                anyFaceBound = true;
                break;
            }
        }
        if (anyFaceBound) {
            pp::d3d11::BoundarySkyboxParams params = *skyboxParams;
            params.fallbackZenith = binding.skyZenithColor;
            return submitter.drawBoundarySkybox(clampedTarget, params);
        }
    }
    if (useFallbackPitch &&
        std::isfinite(fallbackPitchRadians) &&
        std::isfinite(fallbackVerticalFovRadians) &&
        fallbackVerticalFovRadians > 0.0f) {
        return submitter.drawBoundarySky(
            clampedTarget,
            binding.skyZenithColor,
            fallbackPitchRadians,
            fallbackVerticalFovRadians);
    }
    return submitter.drawBoundarySky(clampedTarget, binding.skyZenithColor, fallbackHorizonY);
}

// Applies resolved fog (honoring no_fog materials) and additive vs standard blend mode
// from VisualMaterialCache before submitting a world/FX DrawBatch.
inline HRESULT submitSceneBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    const DrawQueueItem& item,
    const VisualMaterialCache& materials) noexcept {
    pp::DrawBatch submitted = batch;
    const bool materialFogEnabled = materials.isFogEnabled(item.materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);

    const pp::d3d11::BlendMode blendMode = isAdditiveDrawItem(item, materials)
                                               ? pp::d3d11::BlendMode::Additive
                                               : pp::d3d11::BlendMode::Standard;
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, submitted, textureSrv, blendMode);
}

// Applies frame fog, wind/rain UV scrolling, and depth fade before submitting a water DrawBatch.
inline HRESULT submitWaterBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    ID3D11ShaderResourceView* sceneDepthSrv) noexcept {
    pp::DrawBatch submitted = batch;
    applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
    applyWaterUvScrollToBatch(submitted, binding.waterUvOffset);

    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitWaterBatch(
        clampedTarget, submitted, textureSrv, sceneDepthSrv, binding.waterFadeDepth);
}

// Applies frame fog and deterministic canopy wind sway (anchoring base vertices) before
// submitting a flora DrawBatch.
inline HRESULT submitFloraBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    const WindState& wind,
    float timeSec,
    const DrawQueueItem& item,
    const VisualMaterialCache& materials,
    float heightThresholdY = 0.05f,
    float swayGain = 0.015f) noexcept {
    pp::DrawBatch submitted = batch;
    const bool materialFogEnabled = materials.isFogEnabled(item.materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);
    applyFloraWindSwayToBatch(submitted, wind, timeSec, heightThresholdY, swayGain);

    const pp::d3d11::BlendMode blendMode = isAdditiveDrawItem(item, materials)
                                               ? pp::d3d11::BlendMode::Additive
                                               : pp::d3d11::BlendMode::Standard;
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, submitted, textureSrv, blendMode);
}

// Row-major matrix multiplication matching D3D11Renderer's row-vector convention (v * world * vp).
[[nodiscard]] inline pp::Matrix multiplyRowMajor(const pp::Matrix& a,
                                                 const pp::Matrix& b) noexcept {
    pp::Matrix out{};
    for (std::size_t r = 0u; r < 4u; ++r) {
        for (std::size_t c = 0u; c < 4u; ++c) {
            float sum = 0.0f;
            for (std::size_t k = 0u; k < 4u; ++k) {
                sum += a[r][k] * b[k][c];
            }
            out[r][c] = sum;
        }
    }
    return out;
}

// Builds a local-space row-vector transform from LiveViewmodelTransform (roll around Z,
// pitch around X, translation in row 3).
[[nodiscard]] inline pp::Matrix composeViewmodelLocalMatrix(
    const LiveViewmodelTransform& vm) noexcept {
    const float cp = std::cos(vm.pitchRad);
    const float sp = std::sin(vm.pitchRad);
    const float cr = std::cos(vm.rollRad);
    const float sr = std::sin(vm.rollRad);

    pp::Matrix rotZ = pp::identityMatrix();
    rotZ[0][0] = cr;
    rotZ[0][1] = sr;
    rotZ[1][0] = -sr;
    rotZ[1][1] = cr;

    pp::Matrix rotX = pp::identityMatrix();
    rotX[1][1] = cp;
    rotX[1][2] = sp;
    rotX[2][1] = -sp;
    rotX[2][2] = cp;

    pp::Matrix local = multiplyRowMajor(rotZ, rotX);
    local[3][0] = vm.offsetLocal[0];
    local[3][1] = vm.offsetLocal[1];
    local[3][2] = vm.offsetLocal[2];
    return local;
}

// Applies recoil kick, sway offset, and pitch/roll rotation from LiveViewmodelTransform
// onto a viewmodel DrawBatch's world matrix (pre-multiplied in row-vector space).
inline void applyViewmodelTransformToBatch(pp::DrawBatch& batch,
                                           const LiveViewmodelTransform& vm) noexcept {
    batch.world = multiplyRowMajor(composeViewmodelLocalMatrix(vm), batch.world);
}

// Applies viewmodel local recoil/sway/rotation transform and frame fog before submitting
// a first-person weapon/equipment viewmodel DrawBatch. Standard (non-additive) viewmodel
// parts still receive TOD lighting with a readable 0.35f ambient floor even when applyFog
// is false, so guns respond to night/lightning without being washed out by distance fog.
inline HRESULT submitViewmodelBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    bool applyFog = true,
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard) noexcept {
    pp::DrawBatch submitted = batch;
    applyViewmodelTransformToBatch(submitted, binding.viewmodelTransform);
    if (applyFog || blendMode == pp::d3d11::BlendMode::Standard) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash, 0.35f);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, applyFog);

    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, submitted, textureSrv, blendMode);
}

// Builds an indexed quad DrawBatch for active rain streaks or snow sprites generated by
// LiveVisualsPipeline. Returns false if no renderable particles were emitted.
[[nodiscard]] inline bool buildWeatherParticleBatch(
    const std::vector<WeatherParticleInstance>& particles,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    float ribbonHalfWidth,
    std::size_t maxParticles,
    pp::DrawBatch& outBatch,
    const std::array<float, 3>* cameraRight = nullptr,
    const std::array<float, 3>* cameraUp = nullptr) {
    outBatch = pp::DrawBatch{};
    if (particles.empty() || maxParticles == 0u) {
        return false;
    }

    const std::size_t count = std::min(particles.size(), maxParticles);
    const float halfW = (std::isfinite(ribbonHalfWidth) && ribbonHalfWidth > 0.0005f)
                            ? ribbonHalfWidth
                            : 0.015f;

    outBatch.source = pp::BatchSourceKind::Custom;
    outBatch.texture = texture;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = viewProjection;
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::ReadOnly;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;
    outBatch.vertices.reserve(count * 4u);
    outBatch.indices.reserve(count * 6u);

    std::array<float, 3> rightDir{1.0f, 0.0f, 0.0f};
    if (cameraRight != nullptr) {
        const float rx = (*cameraRight)[0];
        const float ry = (*cameraRight)[1];
        const float rz = (*cameraRight)[2];
        const float lenSq = rx * rx + ry * ry + rz * rz;
        if (std::isfinite(lenSq) && lenSq > 1e-6f) {
            const float invLen = 1.0f / std::sqrt(lenSq);
            rightDir = {rx * invLen, ry * invLen, rz * invLen};
        }
    }
    std::array<float, 3> upDir{0.0f, 1.0f, 0.0f};
    if (cameraUp != nullptr) {
        const float ux = (*cameraUp)[0];
        const float uy = (*cameraUp)[1];
        const float uz = (*cameraUp)[2];
        const float lenSq = ux * ux + uy * uy + uz * uz;
        if (std::isfinite(lenSq) && lenSq > 1e-6f) {
            const float invLen = 1.0f / std::sqrt(lenSq);
            upDir = {ux * invLen, uy * invLen, uz * invLen};
        }
    }
    const std::array<float, 3> side{
        rightDir[0] * halfW, rightDir[1] * halfW, rightDir[2] * halfW};

    for (std::size_t i = 0u; i < count; ++i) {
        const WeatherParticleInstance& p = particles[i];
        const std::uint32_t base = static_cast<std::uint32_t>(outBatch.vertices.size());

        const std::array<std::uint8_t, 3> headRgb{
            p.headRgba[0], p.headRgba[1], p.headRgba[2]};
        const std::array<std::uint8_t, 3> tailRgb{
            p.tailRgba[0], p.tailRgba[1], p.tailRgba[2]};

        if (p.isSprite) {
            const float s = (std::isfinite(p.spriteScale) && p.spriteScale > 0.0f)
                                ? std::max(halfW, p.spriteScale * 0.02f)
                                : halfW;
            const std::array<float, 3> sx{rightDir[0] * s, rightDir[1] * s, rightDir[2] * s};
            const std::array<float, 3> sy{upDir[0] * s, upDir[1] * s, upDir[2] * s};
            const float cx = p.headPos[0];
            const float cy = p.headPos[1];
            const float cz = p.headPos[2];
            outBatch.vertices.push_back(pp::SceneVertex{{cx - sx[0] - sy[0], cy - sx[1] - sy[1], cz - sx[2] - sy[2]}, 0.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx + sx[0] - sy[0], cy + sx[1] - sy[1], cz + sx[2] - sy[2]}, 1.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx + sx[0] + sy[0], cy + sx[1] + sy[1], cz + sx[2] + sy[2]}, 1.0f, 0.0f, headRgb, p.headRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx - sx[0] + sy[0], cy - sx[1] + sy[1], cz - sx[2] + sy[2]}, 0.0f, 0.0f, headRgb, p.headRgba[3]});
        } else {
            outBatch.vertices.push_back(pp::SceneVertex{{p.tailPos[0] - side[0], p.tailPos[1] - side[1], p.tailPos[2] - side[2]}, 0.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.tailPos[0] + side[0], p.tailPos[1] + side[1], p.tailPos[2] + side[2]}, 1.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.headPos[0] + side[0], p.headPos[1] + side[1], p.headPos[2] + side[2]}, 1.0f, 0.0f, headRgb, p.headRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.headPos[0] - side[0], p.headPos[1] - side[1], p.headPos[2] - side[2]}, 0.0f, 0.0f, headRgb, p.headRgba[3]});
        }

        outBatch.indices.push_back(base + 0u);
        outBatch.indices.push_back(base + 1u);
        outBatch.indices.push_back(base + 2u);
        outBatch.indices.push_back(base + 0u);
        outBatch.indices.push_back(base + 2u);
        outBatch.indices.push_back(base + 3u);
    }
    return !outBatch.indices.empty();
}

// Builds and submits live rain/snow particle geometry from LiveVisualsPipeline through
// ProductionD3D11Submitter with clamped mandatory fog. Returns S_OK with no draw if empty.
inline HRESULT submitWeatherParticlesWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const std::vector<WeatherParticleInstance>& particles,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    float ribbonHalfWidth = 0.015f,
    std::size_t maxParticles = 256u,
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Additive,
    const std::array<float, 3>* cameraRight = nullptr,
    const std::array<float, 3>* cameraUp = nullptr) noexcept {
    pp::DrawBatch batch{};
    if (!buildWeatherParticleBatch(
            particles, viewProjection, texture, ribbonHalfWidth, maxParticles, batch,
            cameraRight, cameraUp)) {
        return S_OK;
    }
    applyTodLightingToBatch(batch, binding.daylightFactor, binding.lightningFlash, 0.40f);
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, blendMode);
}

// Returns true when a TransientFxKind stays crisp through storm fog (no_fog).
[[nodiscard]] inline bool isUnfoggedTransientFxKind(TransientFxKind kind) noexcept {
    switch (kind) {
    case TransientFxKind::MuzzleFlash:
    case TransientFxKind::RailTrail:
    case TransientFxKind::SpecialArc:
    case TransientFxKind::StasisField:
    case TransientFxKind::LensFlare:
        return true;
    default:
        return false;
    }
}

// Returns true when a TransientFxKind uses additive (One/One) blending.
[[nodiscard]] inline bool isAdditiveTransientFxKind(TransientFxKind kind) noexcept {
    switch (kind) {
    case TransientFxKind::MuzzleFlash:
    case TransientFxKind::RailTrail:
    case TransientFxKind::SpecialArc:
    case TransientFxKind::StasisField:
    case TransientFxKind::LensFlare:
        return true;
    default:
        return false;
    }
}

// Builds an indexed quad DrawBatch for a single TransientVisualFx entry.
// Horizontal decals/footprints/ripples/shadows lie on the XZ plane; particles,
// muzzle flashes, rail beams, arcs, and flares orient toward the camera basis.
// When hasTextureSrv is false, applies semantic fallback tinting (blood red,
// dirt tan, water aqua) so untextured FX remain legible on live frames.
// Returns false if the FX is expired or has non-positive scale.
[[nodiscard]] inline bool buildTransientFxBatch(
    const TransientVisualFx& fx,
    const pp::Matrix& viewProjection,
    const std::array<float, 3>& cameraRight,
    const std::array<float, 3>& cameraUp,
    const pp::TextureRef& texture,
    pp::DrawBatch& outBatch,
    bool hasTextureSrv = true) {
    outBatch = pp::DrawBatch{};
    if (!fx.isAlive()) {
        return false;
    }
    const float halfSize = (std::isfinite(fx.scale) && fx.scale > 0.0f) ? (fx.scale * 0.5f) : 0.0f;
    if (halfSize <= 0.0001f) {
        return false;
    }
    const float alphaF = std::clamp(fx.opacity(), 0.0f, 1.0f);
    const auto alphaByte = static_cast<std::uint8_t>(std::lround(alphaF * 255.0f));
    if (alphaByte == 0u) {
        return false;
    }

    std::array<std::uint8_t, 3> rgb{255u, 255u, 255u};
    switch (fx.kind) {
    case TransientFxKind::MuzzleFlash:
        rgb = {255u, 224u, 150u};
        break;
    case TransientFxKind::RailTrail:
        rgb = {150u, 220u, 255u};
        break;
    case TransientFxKind::SpecialArc:
    case TransientFxKind::StasisField:
        rgb = {120u, 200u, 255u};
        break;
    case TransientFxKind::GroundShadow:
        rgb = {24u, 24u, 28u};
        break;
    default:
        if (!hasTextureSrv) {
            const std::string stemLow = detail::toLowerAscii(fx.assetStem);
            if (stemLow.find("blood") != std::string::npos) {
                rgb = {196u, 28u, 28u};
            } else if (fx.kind == TransientFxKind::WaterSplash ||
                       fx.kind == TransientFxKind::WaterRipple) {
                rgb = {190u, 225u, 245u};
            } else if (stemLow.find("dirt") != std::string::npos ||
                       stemLow.find("dust") != std::string::npos) {
                rgb = {168u, 138u, 102u};
            } else if (fx.kind == TransientFxKind::FootprintDecal) {
                rgb = {64u, 52u, 40u};
            }
        }
        break;
    }

    const bool horizontal =
        fx.kind == TransientFxKind::FootprintDecal ||
        fx.kind == TransientFxKind::WaterRipple ||
        fx.kind == TransientFxKind::GroundShadow ||
        fx.kind == TransientFxKind::ImpactDecal;

    std::array<float, 3> c = fx.position;
    std::array<float, 3> axisU{};
    std::array<float, 3> axisV{};
    if (horizontal) {
        // Lift horizontal ground decals/ripples slightly to avoid terrain z-fighting.
        constexpr float kHorizontalDecalYOffsetMeters = 0.025f;
        c[1] += kHorizontalDecalYOffsetMeters;
        const float cy = std::cos(fx.yawRad);
        const float sy = std::sin(fx.yawRad);
        axisU = {cy * halfSize, 0.0f, -sy * halfSize};
        axisV = {sy * halfSize, 0.0f, cy * halfSize};
    } else {
        axisU = {cameraRight[0] * halfSize, cameraRight[1] * halfSize, cameraRight[2] * halfSize};
        axisV = {cameraUp[0] * halfSize, cameraUp[1] * halfSize, cameraUp[2] * halfSize};
    }

    outBatch.source = pp::BatchSourceKind::Custom;
    outBatch.texture = texture;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = viewProjection;
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::ReadOnly;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    outBatch.vertices = {
        pp::SceneVertex{{c[0] - axisU[0] - axisV[0], c[1] - axisU[1] - axisV[1], c[2] - axisU[2] - axisV[2]}, 0.0f, 1.0f, rgb, alphaByte},
        pp::SceneVertex{{c[0] + axisU[0] - axisV[0], c[1] + axisU[1] - axisV[1], c[2] + axisU[2] - axisV[2]}, 1.0f, 1.0f, rgb, alphaByte},
        pp::SceneVertex{{c[0] + axisU[0] + axisV[0], c[1] + axisU[1] + axisV[1], c[2] + axisU[2] + axisV[2]}, 1.0f, 0.0f, rgb, alphaByte},
        pp::SceneVertex{{c[0] - axisU[0] + axisV[0], c[1] - axisU[1] + axisV[1], c[2] - axisU[2] + axisV[2]}, 0.0f, 0.0f, rgb, alphaByte},
    };
    outBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return true;
}

// Submits a single TransientVisualFx through ProductionD3D11Submitter with
// kind-appropriate fog bypass (no_fog for flashes/beams/arcs/flares) and blending.
// Set useSemanticTintFallback=true when binding a plain white fallback SRV so
// blood/dirt/water impacts keep their semantic colors on live frames.
inline HRESULT submitTransientFxWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const TransientVisualFx& fx,
    const pp::Matrix& viewProjection,
    const std::array<float, 3>& cameraRight,
    const std::array<float, 3>& cameraUp,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    bool useSemanticTintFallback = false) noexcept {
    pp::DrawBatch batch{};
    if (!buildTransientFxBatch(
            fx, viewProjection, cameraRight, cameraUp, texture, batch,
            textureSrv != nullptr && !useSemanticTintFallback)) {
        return S_OK;
    }
    const bool fogEnabled = !isUnfoggedTransientFxKind(fx.kind);
    if (fogEnabled) {
        applyTodLightingToBatch(batch, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/true, fogEnabled);
    const pp::d3d11::BlendMode blendMode = isAdditiveTransientFxKind(fx.kind)
                                               ? pp::d3d11::BlendMode::Additive
                                               : pp::d3d11::BlendMode::Standard;
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, blendMode);
}

// Builds a camera-facing billboard DrawBatch for a visible CelestialObjectDrawDesc
// (sun or moon) placed at distanceMeters along desc.direction from cameraPos.
// Returns false if opacity is zero.
[[nodiscard]] inline bool buildCelestialBillboardBatch(
    const CelestialObjectDrawDesc& desc,
    const std::array<float, 3>& cameraPos,
    const std::array<float, 3>& cameraRight,
    const std::array<float, 3>& cameraUp,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    float distanceMeters,
    float halfSizeMeters,
    pp::DrawBatch& outBatch) {
    outBatch = pp::DrawBatch{};
    const float opacity = std::clamp(desc.opacity, 0.0f, 1.0f);
    const auto alphaByte = static_cast<std::uint8_t>(std::lround(opacity * 255.0f));
    if (alphaByte == 0u || !std::isfinite(distanceMeters) || distanceMeters <= 0.0f ||
        !std::isfinite(halfSizeMeters) || halfSizeMeters <= 0.0f) {
        return false;
    }

    const std::array<float, 3> center{
        cameraPos[0] + desc.direction[0] * distanceMeters,
        cameraPos[1] + desc.direction[1] * distanceMeters,
        cameraPos[2] + desc.direction[2] * distanceMeters,
    };
    const std::array<float, 3> axisU{
        cameraRight[0] * halfSizeMeters,
        cameraRight[1] * halfSizeMeters,
        cameraRight[2] * halfSizeMeters,
    };
    const std::array<float, 3> axisV{
        cameraUp[0] * halfSizeMeters,
        cameraUp[1] * halfSizeMeters,
        cameraUp[2] * halfSizeMeters,
    };
    const std::array<std::uint8_t, 3> rgb =
        (desc.type == CelestialObjectType::Sun)
            ? std::array<std::uint8_t, 3>{255u, 244u, 214u}
            : std::array<std::uint8_t, 3>{205u, 220u, 255u};

    outBatch.source = pp::BatchSourceKind::Custom;
    outBatch.texture = texture;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = viewProjection;
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::ReadOnly;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    outBatch.vertices = {
        pp::SceneVertex{{center[0] - axisU[0] - axisV[0], center[1] - axisU[1] - axisV[1], center[2] - axisU[2] - axisV[2]}, 0.0f, 1.0f, rgb, alphaByte},
        pp::SceneVertex{{center[0] + axisU[0] - axisV[0], center[1] + axisU[1] - axisV[1], center[2] + axisU[2] - axisV[2]}, 1.0f, 1.0f, rgb, alphaByte},
        pp::SceneVertex{{center[0] + axisU[0] + axisV[0], center[1] + axisU[1] + axisV[1], center[2] + axisU[2] + axisV[2]}, 1.0f, 0.0f, rgb, alphaByte},
        pp::SceneVertex{{center[0] - axisU[0] + axisV[0], center[1] - axisU[1] + axisV[1], center[2] - axisU[2] + axisV[2]}, 0.0f, 0.0f, rgb, alphaByte},
    };
    outBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return true;
}

// Submits a celestial sun/moon billboard through ProductionD3D11Submitter with no_fog
// and additive blending so it stays legible against the sky dome.
inline HRESULT submitCelestialWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const CelestialObjectDrawDesc& desc,
    const std::array<float, 3>& cameraPos,
    const std::array<float, 3>& cameraRight,
    const std::array<float, 3>& cameraUp,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    float distanceMeters = 90.0f,
    float halfSizeMeters = 6.0f) noexcept {
    pp::DrawBatch batch{};
    if (!buildCelestialBillboardBatch(
            desc, cameraPos, cameraRight, cameraUp, viewProjection, texture,
            distanceMeters, halfSizeMeters, batch)) {
        return S_OK;
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/true, /*materialFogEnabled=*/false);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, pp::d3d11::BlendMode::Additive);
}

// Builds a full-screen NDC overlay DrawBatch for an active OpticsOverlayDrawDesc
// (binoculars, weapon scope, night vision, or thermal optics).
// Returns false if the overlay is inactive or has zero opacity.
[[nodiscard]] inline bool buildOpticsOverlayBatch(
    const OpticsOverlayDrawDesc& desc,
    const pp::TextureRef& texture,
    pp::DrawBatch& outBatch) {
    outBatch = pp::DrawBatch{};
    if (!desc.active || desc.kind == OpticsOverlayKind::None) {
        return false;
    }
    const float opacity = std::clamp(std::isfinite(desc.opacity01) ? desc.opacity01 : 0.0f, 0.0f, 1.0f);
    const auto alphaByte = static_cast<std::uint8_t>(std::lround(opacity * 255.0f));
    if (alphaByte == 0u) {
        return false;
    }

    outBatch.source = pp::BatchSourceKind::Custom;
    outBatch.texture = texture;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = pp::identityMatrix();
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::Disabled;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    outBatch.vertices = {
        pp::SceneVertex{{-1.0f, -1.0f, 0.0f}, 0.0f, 1.0f, desc.tintRgb, alphaByte},
        pp::SceneVertex{{ 1.0f, -1.0f, 0.0f}, 1.0f, 1.0f, desc.tintRgb, alphaByte},
        pp::SceneVertex{{ 1.0f,  1.0f, 0.0f}, 1.0f, 0.0f, desc.tintRgb, alphaByte},
        pp::SceneVertex{{-1.0f,  1.0f, 0.0f}, 0.0f, 0.0f, desc.tintRgb, alphaByte},
    };
    outBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return true;
}

// Submits an active full-screen optics overlay (binoculars/scope/night vision/thermal)
// through ProductionD3D11Submitter with fog bypassed when desc.disablesFog is set.
inline HRESULT submitOpticsOverlayWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const OpticsOverlayDrawDesc& desc,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard) noexcept {
    pp::DrawBatch batch{};
    if (!buildOpticsOverlayBatch(desc, texture, batch)) {
        return S_OK;
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/true, !desc.disablesFog);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, blendMode);
}

// Builds a wind-scrolled horizontal cloud plane quad centered over cameraPos at altitudeMeters.
// Returns false if altitude or extent are non-positive.
[[nodiscard]] inline bool buildCloudPlaneBatch(
    const D3D11VisualFrameBinding& binding,
    const std::array<float, 3>& cameraPos,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    float altitudeMeters,
    float halfExtentMeters,
    float uvTileScale,
    pp::DrawBatch& outBatch) {
    outBatch = pp::DrawBatch{};
    if (!std::isfinite(altitudeMeters) || altitudeMeters <= 0.0f ||
        !std::isfinite(halfExtentMeters) || halfExtentMeters <= 1.0f) {
        return false;
    }
    const float tile = (std::isfinite(uvTileScale) && uvTileScale > 0.01f) ? uvTileScale : 4.0f;
    const float du = std::isfinite(binding.cloudUvOffset[0]) ? binding.cloudUvOffset[0] : 0.0f;
    const float dv = std::isfinite(binding.cloudUvOffset[1]) ? binding.cloudUvOffset[1] : 0.0f;
    const float y = cameraPos[1] + altitudeMeters;
    const float cx = cameraPos[0];
    const float cz = cameraPos[2];
    const float daylight = std::clamp(binding.daylightFactor, 0.15f, 1.0f);
    const float flash = (std::isfinite(binding.lightningFlash) && binding.lightningFlash > 0.0f)
                            ? std::min(binding.lightningFlash, 1.0f)
                            : 0.0f;
    const std::array<std::uint8_t, 3> rgb{
        static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(235.0f * std::min(1.0f, daylight + flash * 0.55f))), 0, 255)),
        static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(240.0f * std::min(1.0f, daylight + flash * 0.60f))), 0, 255)),
        static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(248.0f * std::min(1.0f, daylight + flash * 0.72f))), 0, 255)),
    };
    const std::uint8_t alpha = 140u;

    outBatch.source = pp::BatchSourceKind::Custom;
    outBatch.texture = texture;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = viewProjection;
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::ReadOnly;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    outBatch.vertices = {
        pp::SceneVertex{{cx - halfExtentMeters, y, cz - halfExtentMeters}, du, dv, rgb, alpha},
        pp::SceneVertex{{cx + halfExtentMeters, y, cz - halfExtentMeters}, du + tile, dv, rgb, alpha},
        pp::SceneVertex{{cx + halfExtentMeters, y, cz + halfExtentMeters}, du + tile, dv + tile, rgb, alpha},
        pp::SceneVertex{{cx - halfExtentMeters, y, cz + halfExtentMeters}, du, dv + tile, rgb, alpha},
    };
    outBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return true;
}

// Submits the wind-scrolled cloud plane through ProductionD3D11Submitter.
inline HRESULT submitCloudPlaneWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const std::array<float, 3>& cameraPos,
    const pp::Matrix& viewProjection,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    float altitudeMeters = 55.0f,
    float halfExtentMeters = 120.0f,
    float uvTileScale = 4.0f) noexcept {
    pp::DrawBatch batch{};
    if (!buildCloudPlaneBatch(
            binding, cameraPos, viewProjection, texture,
            altitudeMeters, halfExtentMeters, uvTileScale, batch)) {
        return S_OK;
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, pp::d3d11::BlendMode::Standard);
}

// Builds a local-space row-vector matrix from LiveDinoPoseOffset (scaleY, rollZ, pitchX, translation).
[[nodiscard]] inline pp::Matrix composeDinoPoseLocalMatrix(
    const LiveDinoPoseOffset& pose) noexcept {
    pp::Matrix scaleM = pp::identityMatrix();
    scaleM[1][1] = std::isfinite(pose.scaleY) && pose.scaleY > 0.1f ? pose.scaleY : 1.0f;

    const float cp = std::cos(pose.pitchRad);
    const float sp = std::sin(pose.pitchRad);
    const float cr = std::cos(pose.rollRad);
    const float sr = std::sin(pose.rollRad);

    pp::Matrix rotZ = pp::identityMatrix();
    rotZ[0][0] = cr;
    rotZ[0][1] = sr;
    rotZ[1][0] = -sr;
    rotZ[1][1] = cr;

    pp::Matrix rotX = pp::identityMatrix();
    rotX[1][1] = cp;
    rotX[1][2] = sp;
    rotX[2][1] = -sp;
    rotX[2][2] = cp;

    pp::Matrix local = multiplyRowMajor(scaleM, multiplyRowMajor(rotZ, rotX));
    local[3][0] = pose.offsetLocal[0];
    local[3][1] = pose.offsetLocal[1];
    local[3][2] = pose.offsetLocal[2];
    return local;
}

// Applies procedural dinosaur animation pose offset onto a DrawBatch's world matrix.
inline void applyDinoAnimTransformToBatch(pp::DrawBatch& batch,
                                          const LiveDinoAnimInstance& inst) noexcept {
    const LiveDinoPoseOffset pose = computeDinoAnimPoseOffset(inst);
    batch.world = multiplyRowMajor(composeDinoPoseLocalMatrix(pose), batch.world);
}

// Submits a single 3D dinosaur DrawBatch with frame fog and optional procedural animation pose.
inline HRESULT submitDinoBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    const LiveDinoAnimInstance* animInstance,
    const std::string& materialStem,
    const VisualMaterialCache& materials) noexcept {
    pp::DrawBatch submitted = batch;
    if (animInstance != nullptr) {
        applyDinoAnimTransformToBatch(submitted, *animInstance);
    }
    const bool materialFogEnabled = materials.isFogEnabled(materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, submitted, textureSrv, pp::d3d11::BlendMode::Standard);
}

// Per-actor batch entry for visible 3D dinosaurs submitted through submitLiveVisualsFrame.
struct LiveDinoBatchEntry {
    ActorId actorId = kInvalidActorId;
    const pp::DrawBatch* batch = nullptr;
    ID3D11ShaderResourceView* textureSrv = nullptr;
    std::string materialStem = "bark";
    const LiveDinoAnimInstance* animInstance = nullptr;
};

// Per-material batch entry for multi-batch first-person weapon/equipment viewmodels.
struct LiveViewmodelBatchEntry {
    const pp::DrawBatch* batch = nullptr;
    ID3D11ShaderResourceView* textureSrv = nullptr;
    bool applyFog = true;
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard;
};

// Per-item batch entry for caller-supplied world or flora geometry submitted through
// submitLiveVisualsFrame in deterministic pass order.
struct LiveSceneBatchEntry {
    const pp::DrawBatch* batch = nullptr;
    ID3D11ShaderResourceView* textureSrv = nullptr;
    DrawQueueItem item{};
    bool isFlora = false;
    float floraHeightThresholdY = 0.05f;
    float floraSwayGain = 0.015f;
};

// Lightweight non-owning inputs for one-call ordered D3D11 submission of a
// LiveVisualsPipeline frame. All pointers are optional except frame/materials.
struct LiveVisualsFramePassInput {
    const LiveVisualsFrameOutput* frame = nullptr;
    const VisualMaterialCache* materials = nullptr;
    const std::vector<TransientVisualFx>* transientFx = nullptr;
    const pp::d3d11::BoundarySkyboxParams* skyboxParams = nullptr;
    float skyFallbackHorizonY = 0.5f;
    // When true and skyFallbackVerticalFovRadians > 0, the gradient sky fallback
    // tracks camera pitch and FOV instead of pinning the horizon at skyFallbackHorizonY.
    bool useSkyFallbackPitch = false;
    float skyFallbackPitchRadians = 0.0f;
    float skyFallbackVerticalFovRadians = 0.0f;

    pp::Matrix viewProjection = pp::identityMatrix();
    std::array<float, 3> cameraPos{0.0f, 0.0f, 0.0f};
    std::array<float, 3> cameraRight{1.0f, 0.0f, 0.0f};
    std::array<float, 3> cameraUp{0.0f, 1.0f, 0.0f};
    float windTimeSec = 0.0f;
    WindState wind{};

    const std::vector<LiveSceneBatchEntry>* sceneBatches = nullptr;
    const std::vector<LiveDinoBatchEntry>* dinoBatches = nullptr;
    // Optional map from LiveVisualsPipeline::dinoAnims() used to auto-bind
    // procedural animation poses when LiveDinoBatchEntry::animInstance is null.
    const std::unordered_map<ActorId, LiveDinoAnimInstance>* dinoAnims = nullptr;

    pp::TextureRef cloudTexture{};
    ID3D11ShaderResourceView* cloudSrv = nullptr;
    bool submitCloudPlane = false;
    float cloudAltitudeMeters = 55.0f;
    float cloudHalfExtentMeters = 120.0f;
    float cloudUvTileScale = 4.0f;

    const pp::DrawBatch* waterBatch = nullptr;
    ID3D11ShaderResourceView* waterSrv = nullptr;
    ID3D11ShaderResourceView* sceneDepthSrv = nullptr;

    pp::TextureRef weatherTexture{};
    ID3D11ShaderResourceView* weatherSrv = nullptr;
    float weatherRibbonHalfWidth = 0.015f;
    std::size_t maxWeatherParticles = 256u;

    pp::TextureRef celestialTexture{};
    ID3D11ShaderResourceView* celestialSrv = nullptr;
    float celestialDistanceMeters = 90.0f;
    float celestialHalfSizeMeters = 6.0f;

    pp::TextureRef fxTexture{};
    ID3D11ShaderResourceView* fxSrv = nullptr;
    // Set true when fxSrv is a plain white 1x1 fallback so blood/dirt/water FX
    // receive semantic vertex tinting instead of rendering solid white.
    bool fxSrvIsFallbackWhite = false;
    // Optional per-FX SRV resolver (e.g. bind 0047-Blood.stx, 0252-flash_*.stx,
    // 0046-ripple.stx by fx.assetStem). Falls back to fxSrv when it returns nullptr.
    ID3D11ShaderResourceView* (*resolveFxSrv)(const TransientVisualFx&, void*) noexcept = nullptr;
    void* resolveFxSrvContext = nullptr;

    const pp::DrawBatch* viewmodelBatch = nullptr;
    ID3D11ShaderResourceView* viewmodelSrv = nullptr;
    bool viewmodelApplyFog = true;
    pp::d3d11::BlendMode viewmodelBlendMode = pp::d3d11::BlendMode::Standard;
    // Optional multi-material viewmodel batches (e.g. PlacedModelScene::batches for
    // v_rifle/v_shotgun). All entries receive the same recoil/reload/sway/lighting/fog.
    const std::vector<LiveViewmodelBatchEntry>* viewmodelBatches = nullptr;

    pp::TextureRef opticsOverlayTexture{};
    ID3D11ShaderResourceView* opticsOverlaySrv = nullptr;
    bool submitOpticsOverlay = true;
    pp::d3d11::BlendMode opticsOverlayBlendMode = pp::d3d11::BlendMode::Standard;
};

// Diagnostic summary returned by submitLiveVisualsFrame.
struct LiveVisualsFramePassResult {
    HRESULT firstError = S_OK;
    bool skySubmitted = false;
    std::size_t celestialSubmitted = 0u;
    std::size_t sceneSubmitted = 0u;
    std::size_t floraSubmitted = 0u;
    std::size_t dinoSubmitted = 0u;
    bool cloudSubmitted = false;
    bool waterSubmitted = false;
    bool weatherSubmitted = false;
    std::size_t fxSubmitted = 0u;
    bool viewmodelSubmitted = false;
    std::size_t viewmodelBatchCount = 0u;
    bool opticsOverlaySubmitted = false;
    bool nightVisionActive = false;
    bool fogClampedToWall = false;

    [[nodiscard]] bool succeeded() const noexcept { return SUCCEEDED(firstError); }
};

// Executes the complete ordered D3D11 visuals pass sequence for one LiveVisualsPipeline
// frame: NightVision sync -> Sky -> Celestial -> World/Flora -> Water -> Weather particles
// -> Transient FX -> Viewmodel -> Active Optics Overlay. Stops recording new errors after
// firstError fails while issuing no further GPU draws.
inline LiveVisualsFramePassResult submitLiveVisualsFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const LiveVisualsFramePassInput& input) noexcept {
    LiveVisualsFramePassResult result{};
    if (input.frame == nullptr || input.materials == nullptr) {
        result.firstError = E_INVALIDARG;
        return result;
    }

    const LiveVisualsFrameOutput& frame = *input.frame;
    const VisualMaterialCache& materials = *input.materials;
    const D3D11VisualFrameBinding binding = buildD3D11VisualFrameBinding(frame);
    result.nightVisionActive = binding.nightVisionActive;
    result.fogClampedToWall = binding.fogClampedToWall;

    applyVisualFrameToSubmitter(submitter, binding);

    // 1. Sky pass.
    HRESULT hr = submitSkyPassWithVisualFrame(
        submitter, target, binding, input.skyboxParams, input.skyFallbackHorizonY,
        input.useSkyFallbackPitch, input.skyFallbackPitchRadians,
        input.skyFallbackVerticalFovRadians);
    if (FAILED(hr)) {
        result.firstError = hr;
        return result;
    }
    result.skySubmitted = true;

    // 2. Celestial sun/moon billboards (no_fog, additive).
    if (input.celestialSrv != nullptr) {
        for (const CelestialObjectDrawDesc& desc : frame.submission.celestialDraws) {
            hr = submitCelestialWithVisualFrame(
                submitter, target, binding, desc,
                input.cameraPos, input.cameraRight, input.cameraUp,
                input.viewProjection, input.celestialTexture, input.celestialSrv,
                input.celestialDistanceMeters, input.celestialHalfSizeMeters);
            if (FAILED(hr)) {
                result.firstError = hr;
                return result;
            }
            if (desc.opacity > 0.0f) {
                ++result.celestialSubmitted;
            }
        }
    }

    // 2b. Wind-scrolled cloud plane.
    if (input.submitCloudPlane && input.cloudSrv != nullptr) {
        hr = submitCloudPlaneWithVisualFrame(
            submitter, target, binding, input.cameraPos, input.viewProjection,
            input.cloudTexture, input.cloudSrv,
            input.cloudAltitudeMeters, input.cloudHalfExtentMeters, input.cloudUvTileScale);
        if (FAILED(hr)) {
            result.firstError = hr;
            return result;
        }
        result.cloudSubmitted = true;
    }

    // 3. World & flora batches.
    if (input.sceneBatches != nullptr) {
        const WindState effectiveWind =
            (input.wind.speedMps > 0.0f) ? input.wind : binding.wind;
        const float effectiveWindTimeSec =
            (input.windTimeSec > 0.0f) ? input.windTimeSec : binding.windTimeSec;
        for (const LiveSceneBatchEntry& entry : *input.sceneBatches) {
            if (entry.batch == nullptr || entry.textureSrv == nullptr) {
                continue;
            }
            if (entry.isFlora) {
                hr = submitFloraBatchWithVisualFrame(
                    submitter, target, binding, *entry.batch, entry.textureSrv,
                    effectiveWind, effectiveWindTimeSec, entry.item, materials,
                    entry.floraHeightThresholdY, entry.floraSwayGain);
                if (FAILED(hr)) {
                    result.firstError = hr;
                    return result;
                }
                ++result.floraSubmitted;
            } else {
                hr = submitSceneBatchWithVisualFrame(
                    submitter, target, binding, *entry.batch, entry.textureSrv,
                    entry.item, materials);
                if (FAILED(hr)) {
                    result.firstError = hr;
                    return result;
                }
                ++result.sceneSubmitted;
            }
        }
    }

    // 3b. Animated 3D dinosaur batches.
    if (input.dinoBatches != nullptr) {
        for (const LiveDinoBatchEntry& entry : *input.dinoBatches) {
            if (entry.batch == nullptr || entry.textureSrv == nullptr) {
                continue;
            }
            const LiveDinoAnimInstance* anim = entry.animInstance;
            if (anim == nullptr && input.dinoAnims != nullptr &&
                entry.actorId != kInvalidActorId) {
                const auto it = input.dinoAnims->find(entry.actorId);
                if (it != input.dinoAnims->end()) {
                    anim = &it->second;
                }
            }
            hr = submitDinoBatchWithVisualFrame(
                submitter, target, binding, *entry.batch, entry.textureSrv,
                anim, entry.materialStem, materials);
            if (FAILED(hr)) {
                result.firstError = hr;
                return result;
            }
            ++result.dinoSubmitted;
        }
    }

    // 4. Water surface pass. Uses depth-aware soft shoreline fade when sceneDepthSrv
    //    is provided; falls back to standard fogged, UV-scrolled alpha blending when
    //    a separate depth SRV copy is not bound on the live frame.
    if (input.waterBatch != nullptr && input.waterSrv != nullptr) {
        if (input.sceneDepthSrv != nullptr) {
            hr = submitWaterBatchWithVisualFrame(
                submitter, target, binding, *input.waterBatch, input.waterSrv,
                input.sceneDepthSrv);
        } else {
            pp::DrawBatch submitted = *input.waterBatch;
            applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
            binding.applyFogToBatch(
                submitted, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
            applyWaterUvScrollToBatch(submitted, binding.waterUvOffset);
            const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
            hr = submitter.submitBatch(
                clampedTarget, submitted, input.waterSrv, pp::d3d11::BlendMode::Standard);
        }
        if (FAILED(hr)) {
            result.firstError = hr;
            return result;
        }
        result.waterSubmitted = true;
    }

    // 5. Weather particle box (rain streaks / snow sprites).
    // Use Standard alpha blending for snow sprites so flakes stay visible against
    // bright daytime skies; keep Additive blending for translucent rain streaks.
    if (!frame.weatherParticles.empty() && input.maxWeatherParticles > 0u &&
        input.weatherSrv != nullptr) {
        const pp::d3d11::BlendMode weatherBlend =
            frame.weatherParticles.front().isSprite
                ? pp::d3d11::BlendMode::Standard
                : pp::d3d11::BlendMode::Additive;
        hr = submitWeatherParticlesWithVisualFrame(
            submitter, target, binding, frame.weatherParticles, input.viewProjection,
            input.weatherTexture, input.weatherSrv,
            input.weatherRibbonHalfWidth, input.maxWeatherParticles,
            weatherBlend, &input.cameraRight, &input.cameraUp);
        if (FAILED(hr)) {
            result.firstError = hr;
            return result;
        }
        result.weatherSubmitted = true;
    }

    // 6. Live transient FX (muzzle flashes, rail trails, impacts, decals, ripples).
    if (input.transientFx != nullptr &&
        (input.fxSrv != nullptr || input.resolveFxSrv != nullptr)) {
        for (const TransientVisualFx& fx : *input.transientFx) {
            if (!fx.isAlive()) {
                continue;
            }
            ID3D11ShaderResourceView* resolvedSrv =
                (input.resolveFxSrv != nullptr)
                    ? input.resolveFxSrv(fx, input.resolveFxSrvContext)
                    : nullptr;
            const bool usingFallback = (resolvedSrv == nullptr);
            ID3D11ShaderResourceView* activeSrv = usingFallback ? input.fxSrv : resolvedSrv;
            if (activeSrv == nullptr) {
                continue;
            }
            hr = submitTransientFxWithVisualFrame(
                submitter, target, binding, fx, input.viewProjection,
                input.cameraRight, input.cameraUp, input.fxTexture, activeSrv,
                usingFallback && input.fxSrvIsFallbackWhite);
            if (FAILED(hr)) {
                result.firstError = hr;
                return result;
            }
            ++result.fxSubmitted;
        }
    }

    // 7. First-person weapon/equipment viewmodel (single-batch and/or multi-material batches).
    if (input.viewmodelBatch != nullptr && input.viewmodelSrv != nullptr) {
        hr = submitViewmodelBatchWithVisualFrame(
            submitter, target, binding, *input.viewmodelBatch, input.viewmodelSrv,
            input.viewmodelApplyFog, input.viewmodelBlendMode);
        if (FAILED(hr)) {
            result.firstError = hr;
            return result;
        }
        result.viewmodelSubmitted = true;
        ++result.viewmodelBatchCount;
    }
    if (input.viewmodelBatches != nullptr) {
        for (const LiveViewmodelBatchEntry& entry : *input.viewmodelBatches) {
            if (entry.batch == nullptr || entry.textureSrv == nullptr) {
                continue;
            }
            hr = submitViewmodelBatchWithVisualFrame(
                submitter, target, binding, *entry.batch, entry.textureSrv,
                entry.applyFog, entry.blendMode);
            if (FAILED(hr)) {
                result.firstError = hr;
                return result;
            }
            result.viewmodelSubmitted = true;
            ++result.viewmodelBatchCount;
        }
    }

    // 8. Active full-screen optics overlay (binoculars, scope, night vision, thermal).
    if (input.submitOpticsOverlay &&
        input.opticsOverlaySrv != nullptr &&
        frame.viewmodel.opticsOverlay.has_value() &&
        frame.viewmodel.opticsOverlay->active &&
        frame.viewmodel.opticsOverlay->kind != OpticsOverlayKind::None &&
        frame.viewmodel.opticsOverlay->opacity01 > 0.0f) {
        hr = submitOpticsOverlayWithVisualFrame(
            submitter, target, binding, *frame.viewmodel.opticsOverlay,
            input.opticsOverlayTexture, input.opticsOverlaySrv,
            input.opticsOverlayBlendMode);
        if (FAILED(hr)) {
            result.firstError = hr;
            return result;
        }
        result.opticsOverlaySubmitted = true;
    }

    return result;
}

} // namespace pp::visuals::d3d11_adapter
