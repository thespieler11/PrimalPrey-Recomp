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
    float fallbackHorizonY = 0.5f) noexcept {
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
// a first-person weapon/equipment viewmodel DrawBatch.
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
    pp::DrawBatch& outBatch) {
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
            const float cx = p.headPos[0];
            const float cy = p.headPos[1];
            const float cz = p.headPos[2];
            outBatch.vertices.push_back(pp::SceneVertex{{cx - s, cy - s, cz}, 0.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx + s, cy - s, cz}, 1.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx + s, cy + s, cz}, 1.0f, 0.0f, headRgb, p.headRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{cx - s, cy + s, cz}, 0.0f, 0.0f, headRgb, p.headRgba[3]});
        } else {
            outBatch.vertices.push_back(pp::SceneVertex{{p.tailPos[0] - halfW, p.tailPos[1], p.tailPos[2]}, 0.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.tailPos[0] + halfW, p.tailPos[1], p.tailPos[2]}, 1.0f, 1.0f, tailRgb, p.tailRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.headPos[0] + halfW, p.headPos[1], p.headPos[2]}, 1.0f, 0.0f, headRgb, p.headRgba[3]});
            outBatch.vertices.push_back(pp::SceneVertex{{p.headPos[0] - halfW, p.headPos[1], p.headPos[2]}, 0.0f, 0.0f, headRgb, p.headRgba[3]});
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
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Additive) noexcept {
    pp::DrawBatch batch{};
    if (!buildWeatherParticleBatch(
            particles, viewProjection, texture, ribbonHalfWidth, maxParticles, batch)) {
        return S_OK;
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    return submitter.submitBatch(clampedTarget, batch, textureSrv, blendMode);
}

} // namespace pp::visuals::d3d11_adapter
