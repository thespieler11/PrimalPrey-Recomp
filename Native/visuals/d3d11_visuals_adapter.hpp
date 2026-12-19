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

} // namespace pp::visuals::d3d11_adapter
