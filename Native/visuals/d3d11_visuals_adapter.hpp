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
    const bool thermalActive =
        binding.hasActiveOpticOverlay &&
        binding.activeOptic == OpticsOverlayKind::ThermalOptics;
    submitter.setNightVisionActive(binding.nightVisionActive && !thermalActive);
    submitter.setThermalVisionActive(thermalActive);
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
    if (textureSrv != nullptr) {
        submitted.texture.bound = true;
    }
    const bool materialFogEnabled = materials.isFogEnabled(item.materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);

    const pp::d3d11::BlendMode blendMode = isAdditiveDrawItem(item, materials)
                                               ? pp::d3d11::BlendMode::Additive
                                               : pp::d3d11::BlendMode::Standard;
    pp::d3d11::OffscreenPassTarget sceneTarget =
        materialFogEnabled ? makeMandatoryFogTarget(target) : target;
    if (!materialFogEnabled) {
        sceneTarget.boundaryFog = nullptr;
        sceneTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(sceneTarget, submitted, textureSrv, blendMode);
}

// Applies frame fog, wind/rain UV scrolling, and depth fade before submitting a water DrawBatch.
// When sceneDepthSrv is null, falls back to standard fogged, UV-scrolled alpha blending.
inline HRESULT submitWaterBatchWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const pp::DrawBatch& batch,
    ID3D11ShaderResourceView* textureSrv,
    ID3D11ShaderResourceView* sceneDepthSrv) noexcept {
    pp::DrawBatch submitted = batch;
    if (textureSrv != nullptr) {
        submitted.texture.bound = true;
    }
    applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/false, /*materialFogEnabled=*/true);
    applyWaterUvScrollToBatch(submitted, binding.waterUvOffset);

    const pp::d3d11::OffscreenPassTarget clampedTarget = makeMandatoryFogTarget(target);
    if (sceneDepthSrv == nullptr) {
        return submitter.submitBatch(
            clampedTarget, submitted, textureSrv, pp::d3d11::BlendMode::Standard);
    }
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
    if (textureSrv != nullptr) {
        submitted.texture.bound = true;
    }
    const bool materialFogEnabled = materials.isFogEnabled(item.materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);
    applyFloraWindSwayToBatch(submitted, wind, timeSec, heightThresholdY, swayGain);

    const pp::d3d11::BlendMode blendMode = isAdditiveDrawItem(item, materials)
                                               ? pp::d3d11::BlendMode::Additive
                                               : pp::d3d11::BlendMode::Standard;
    pp::d3d11::OffscreenPassTarget sceneTarget =
        materialFogEnabled ? makeMandatoryFogTarget(target) : target;
    if (!materialFogEnabled) {
        sceneTarget.boundaryFog = nullptr;
        sceneTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(sceneTarget, submitted, textureSrv, blendMode);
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
    rotX[1][2] = -sp;
    rotX[2][1] = sp;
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

// Result of inspecting a first-person weapon viewmodel's local vertex bounds.
struct ViewmodelBarrelOrientation {
    int axis = 2;    // 0 = X, 1 = Y, 2 = Z (longest weapon axis)
    int sign = 1;    // +1 or -1 pointing from stock/receiver toward muzzle tip
    pp::Point center{0.0f, 0.0f, 0.0f};
    float normScale = 1.0f;
    float barrelHalfLength = 0.0f; // Half-length in normalized camera-space meters.
    pp::Point muzzleTipLocal{0.0f, 0.0f, 0.0f}; // Exact local-space barrel bore tip centroid.
    bool valid = false;
};

// Infers a weapon viewmodel's center, normalized scale, barrel axis, and barrel sign
// from its local vertices. Uses the narrower/tapered outer quartile along the longest
// axis to identify the muzzle tip so weapons do not render backwards or sideways.
[[nodiscard]] inline ViewmodelBarrelOrientation inferViewmodelBarrelOrientation(
    const std::vector<const pp::DrawBatch*>& batches,
    float targetLengthMeters = 0.58f) noexcept {
    ViewmodelBarrelOrientation out{};
    bool anyVert = false;
    std::array<float, 3> minP{0.0f, 0.0f, 0.0f};
    std::array<float, 3> maxP{0.0f, 0.0f, 0.0f};

    for (const pp::DrawBatch* batch : batches) {
        if (batch == nullptr) {
            continue;
        }
        for (const pp::SceneVertex& v : batch->vertices) {
            const std::array<float, 3> p{v.position.x, v.position.y, v.position.z};
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                continue;
            }
            if (!anyVert) {
                minP = p;
                maxP = p;
                anyVert = true;
            } else {
                for (std::size_t a = 0u; a < 3u; ++a) {
                    minP[a] = std::min(minP[a], p[a]);
                    maxP[a] = std::max(maxP[a], p[a]);
                }
            }
        }
    }
    if (!anyVert) {
        return out;
    }

    const std::array<float, 3> ext{
        maxP[0] - minP[0], maxP[1] - minP[1], maxP[2] - minP[2]};
    int axis = 2;
    if (ext[0] >= ext[1] && ext[0] >= ext[2]) {
        axis = 0;
    } else if (ext[1] >= ext[0] && ext[1] >= ext[2]) {
        axis = 1;
    }
    const float maxDim = ext[static_cast<std::size_t>(axis)];
    out.axis = axis;
    out.center = pp::Point{
        (minP[0] + maxP[0]) * 0.5f,
        (minP[1] + maxP[1]) * 0.5f,
        (minP[2] + maxP[2]) * 0.5f,
    };
    const float len = (std::isfinite(targetLengthMeters) && targetLengthMeters > 0.01f)
                          ? targetLengthMeters
                          : 0.58f;
    out.normScale = (std::isfinite(maxDim) && maxDim > 1e-4f) ? (len / maxDim) : 1.0f;
    out.barrelHalfLength = 0.5f * maxDim * out.normScale;

    // Compare cross-sectional spread of the negative vs positive outer 25% slices.
    // The narrower end is treated as the muzzle tip pointing forward (+Z).
    const int o0 = (axis == 0) ? 1 : 0;
    const int o1 = (axis == 2) ? 1 : 2;
    const float loCut = minP[static_cast<std::size_t>(axis)] + maxDim * 0.25f;
    const float hiCut = maxP[static_cast<std::size_t>(axis)] - maxDim * 0.25f;
    bool hasNeg = false;
    bool hasPos = false;
    std::array<float, 2> negMin{0.0f, 0.0f}, negMax{0.0f, 0.0f};
    std::array<float, 2> posMin{0.0f, 0.0f}, posMax{0.0f, 0.0f};
    for (const pp::DrawBatch* batch : batches) {
        if (batch == nullptr) {
            continue;
        }
        for (const pp::SceneVertex& v : batch->vertices) {
            const float p[3]{v.position.x, v.position.y, v.position.z};
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                continue;
            }
            const float coord = p[axis];
            if (coord <= loCut) {
                if (!hasNeg) {
                    negMin = {p[o0], p[o1]};
                    negMax = {p[o0], p[o1]};
                    hasNeg = true;
                } else {
                    negMin[0] = std::min(negMin[0], p[o0]);
                    negMin[1] = std::min(negMin[1], p[o1]);
                    negMax[0] = std::max(negMax[0], p[o0]);
                    negMax[1] = std::max(negMax[1], p[o1]);
                }
            }
            if (coord >= hiCut) {
                if (!hasPos) {
                    posMin = {p[o0], p[o1]};
                    posMax = {p[o0], p[o1]};
                    hasPos = true;
                } else {
                    posMin[0] = std::min(posMin[0], p[o0]);
                    posMin[1] = std::min(posMin[1], p[o1]);
                    posMax[0] = std::max(posMax[0], p[o0]);
                    posMax[1] = std::max(posMax[1], p[o1]);
                }
            }
        }
    }
    if (hasNeg && hasPos) {
        const float negSpread = (negMax[0] - negMin[0]) + (negMax[1] - negMin[1]);
        const float posSpread = (posMax[0] - posMin[0]) + (posMax[1] - posMin[1]);
        if (negSpread + 1e-4f < posSpread) {
            out.sign = -1;
        } else {
            out.sign = 1;
        }
    }
    // Compute exact local-space barrel bore tip centroid from vertices within the outermost 3%
    // of the muzzle end along axis in direction out.sign. This handles stocks/grips that
    // shift AABB boundsCenter below the actual barrel bore (rifles, pistols, railgun, etc.).
    const float tipCoord = (out.sign > 0) ? maxP[static_cast<std::size_t>(axis)]
                                          : minP[static_cast<std::size_t>(axis)];
    const float tipSlice = std::max(maxDim * 0.03f, 1e-4f);
    double sumX = 0.0, sumY = 0.0, sumZ = 0.0;
    std::size_t tipCount = 0u;
    for (const pp::DrawBatch* batch : batches) {
        if (batch == nullptr) continue;
        for (const pp::SceneVertex& v : batch->vertices) {
            const float p[3]{v.position.x, v.position.y, v.position.z};
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            if (std::fabs(p[static_cast<std::size_t>(axis)] - tipCoord) <= tipSlice) {
                sumX += static_cast<double>(p[0]);
                sumY += static_cast<double>(p[1]);
                sumZ += static_cast<double>(p[2]);
                ++tipCount;
            }
        }
    }
    if (tipCount > 0u) {
        float tip[3]{
            static_cast<float>(sumX / static_cast<double>(tipCount)),
            static_cast<float>(sumY / static_cast<double>(tipCount)),
            static_cast<float>(sumZ / static_cast<double>(tipCount)),
        };
        tip[static_cast<std::size_t>(axis)] = tipCoord;
        out.muzzleTipLocal = pp::Point{tip[0], tip[1], tip[2]};
    } else {
        float tip[3]{out.center.x, out.center.y, out.center.z};
        tip[static_cast<std::size_t>(axis)] = tipCoord;
        out.muzzleTipLocal = pp::Point{tip[0], tip[1], tip[2]};
    }
    out.valid = true;
    return out;
}

// Authentic Primal Prey weapon viewmodel hip offset: fixed camera-space offset
// regardless of 16:9 / 21:9 widescreen aspect ratio so weapons remain compactly
// framed right beside the centered bottom HUD bar (~60-65% across screen on 21:9,
// matching OBS 03_spawn_hud.png & 08_styra_dart.png).
inline std::array<float, 3> computeAuthenticWeaponHipOffset(
    std::string_view weaponIdLower,
    float /*aspectRatio*/) noexcept {
    if (weaponIdLower.find("tranq") != std::string_view::npos ||
        weaponIdLower.find("trank") != std::string_view::npos) {
        return {0.21f, -0.24f, 0.48f};
    }
    return {0.19f, -0.17f, 0.52f};
}

// Parameters for building a camera-space first-person viewmodel MVP matrix.
// Barrel axis+sign maps cleanly to D3D LH camera forward (+Z) with +Y preserved up.
struct ViewmodelCameraSpaceParams {
    pp::Point boundsCenter{0.0f, 0.0f, 0.0f};
    float scale = 1.0f;
    int barrelAxis = 2;
    int barrelSign = 1;
    bool aiming = false;
    std::array<float, 3> hipOffset{0.19f, -0.17f, 0.52f};
    std::array<float, 3> adsOffset{0.0f, -0.11f, 0.42f};
    float hipYawToeInRad = -0.045f;
    float pitchTrimRad = 0.0f;
    float animOffsetScale = 0.20f;
    float verticalFovRadians = 50.0f * (3.14159265358979323846f / 180.0f);
    float aspectRatio = 16.0f / 9.0f;
    float nearPlane = 0.05f;
    float farPlane = 10.0f;
    float barrelHalfLength = 0.29f; // Distance from center to muzzle tip in camera-space meters.
};

// Builds the camera-space model matrix for a first-person weapon viewmodel.
// Maps (barrelAxis * barrelSign) to +Z forward while keeping +Y up (det > 0),
// applies hip/ADS toe-in, recoil/reload/sway motion (positive pitch tilts muzzle UP),
// and places the weapon at hipOffset or adsOffset in D3D LH camera space.
[[nodiscard]] inline pp::Matrix buildViewmodelCameraSpaceModelMatrix(
    const ViewmodelCameraSpaceParams& params,
    const LiveViewmodelTransform& vm = {}) noexcept {
    const float s = (std::isfinite(params.scale) && params.scale > 1e-5f) ? params.scale : 1.0f;
    const int sign = (params.barrelSign < 0) ? -1 : 1;

    pp::Matrix shift = pp::identityMatrix();
    shift[3][0] = -params.boundsCenter.x;
    shift[3][1] = -params.boundsCenter.y;
    shift[3][2] = -params.boundsCenter.z;

    // Proper orthonormal basis mapping (barrelAxis * sign) -> +Z with det > 0.
    pp::Matrix orient{};
    orient[3][3] = 1.0f;
    if (params.barrelAxis == 0) {
        if (sign > 0) {
            orient[0][2] = s;
            orient[1][1] = s;
            orient[2][0] = -s;
        } else {
            orient[0][2] = -s;
            orient[1][1] = s;
            orient[2][0] = s;
        }
    } else if (params.barrelAxis == 1) {
        if (sign > 0) {
            orient[0][0] = s;
            orient[1][2] = s;
            orient[2][1] = -s;
        } else {
            orient[0][0] = s;
            orient[1][2] = -s;
            orient[2][1] = s;
        }
    } else {
        if (sign > 0) {
            orient[0][0] = s;
            orient[1][1] = s;
            orient[2][2] = s;
        } else {
            // 180-deg yaw around Y keeps +Y up and flips X/Z (det = +1).
            orient[0][0] = -s;
            orient[1][1] = s;
            orient[2][2] = -s;
        }
    }

    const float yaw = params.aiming ? 0.0f : params.hipYawToeInRad;
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    pp::Matrix rotY = pp::identityMatrix();
    rotY[0][0] = cy;
    rotY[0][2] = -sy;
    rotY[2][0] = sy;
    rotY[2][2] = cy;

    // Positive pitch tilts the +Z barrel UP (+Y) in row-vector space.
    const float pt = params.pitchTrimRad;
    const float cp = std::cos(pt);
    const float sp = std::sin(pt);
    pp::Matrix rotX = pp::identityMatrix();
    rotX[1][1] = cp;
    rotX[1][2] = -sp;
    rotX[2][1] = sp;
    rotX[2][2] = cp;

    LiveViewmodelTransform scaledVm = vm;
    const float offScale =
        (std::isfinite(params.animOffsetScale) && params.animOffsetScale >= 0.0f)
            ? params.animOffsetScale
            : 0.20f;
    scaledVm.offsetLocal[0] *= offScale;
    scaledVm.offsetLocal[1] *= offScale;
    scaledVm.offsetLocal[2] *= offScale;
    const pp::Matrix animLocal = composeViewmodelLocalMatrix(scaledVm);

    // Pivot recoil/reload pitch and roll around the rear stock (-barrelHalfLength)
    // so recoil kicks the muzzle up while anchoring the buttstock, and reload
    // lowers the whole weapon instead of flipping the stock up into the camera.
    const float pivotBack =
        (std::isfinite(params.barrelHalfLength) && params.barrelHalfLength > 0.0f)
            ? params.barrelHalfLength
            : 0.0f;
    pp::Matrix toPivot = pp::identityMatrix();
    toPivot[3][2] = pivotBack;
    pp::Matrix fromPivot = pp::identityMatrix();
    fromPivot[3][2] = -pivotBack;
    const pp::Matrix animPivoted =
        multiplyRowMajor(multiplyRowMajor(toPivot, animLocal), fromPivot);

    const std::array<float, 3>& baseOffset =
        params.aiming ? params.adsOffset : params.hipOffset;
    pp::Matrix place = pp::identityMatrix();
    place[3][0] = baseOffset[0];
    place[3][1] = baseOffset[1];
    place[3][2] = baseOffset[2];

    pp::Matrix model = multiplyRowMajor(shift, orient);
    model = multiplyRowMajor(model, rotY);
    model = multiplyRowMajor(model, rotX);
    model = multiplyRowMajor(model, animPivoted);
    model = multiplyRowMajor(model, place);
    return model;
}

// Computes the camera-space position of the oriented weapon's muzzle tip using the
// exact same rotation/recoil/reload/placement chain as buildViewmodelCameraSpaceMvp.
[[nodiscard]] inline std::array<float, 3> computeViewmodelMuzzleTipCameraSpace(
    const ViewmodelCameraSpaceParams& params,
    const LiveViewmodelTransform& vm = {}) noexcept {
    const float s = (std::isfinite(params.scale) && params.scale > 1e-5f) ? params.scale : 1.0f;
    const float halfLen =
        (std::isfinite(params.barrelHalfLength) && params.barrelHalfLength > 0.0f)
            ? params.barrelHalfLength
            : 0.29f;
    const int sign = (params.barrelSign < 0) ? -1 : 1;
    const float localOffset = (halfLen / s) * static_cast<float>(sign);

    std::array<float, 3> localTip{
        params.boundsCenter.x,
        params.boundsCenter.y,
        params.boundsCenter.z,
    };
    const int axis = (params.barrelAxis == 0 || params.barrelAxis == 1) ? params.barrelAxis : 2;
    localTip[static_cast<std::size_t>(axis)] += localOffset;

    const pp::Matrix model = buildViewmodelCameraSpaceModelMatrix(params, vm);
    return {
        localTip[0] * model[0][0] + localTip[1] * model[1][0] + localTip[2] * model[2][0] + model[3][0],
        localTip[0] * model[0][1] + localTip[1] * model[1][1] + localTip[2] * model[2][1] + model[3][1],
        localTip[0] * model[0][2] + localTip[1] * model[1][2] + localTip[2] * model[2][2] + model[3][2],
    };
}

// Builds a proper det>0 camera-space row-vector MVP matrix for a first-person weapon
// viewmodel. Maps (barrelAxis * barrelSign) to +Z forward while keeping +Y up, applies
// hip/ADS offset plus LiveViewmodelTransform recoil/reload/sway motion, and projects
// through a dedicated viewmodel perspective camera (eye=0, look=+Z, up=+Y).
[[nodiscard]] inline pp::Matrix buildViewmodelCameraSpaceMvp(
    const ViewmodelCameraSpaceParams& params,
    const LiveViewmodelTransform& vm = {}) noexcept {
    const pp::Matrix model = buildViewmodelCameraSpaceModelMatrix(params, vm);

    pp::CameraPose vmPose{};
    vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
    vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
    vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
    pp::PerspectiveParams vmPersp{};
    vmPersp.verticalFovRadians =
        (std::isfinite(params.verticalFovRadians) && params.verticalFovRadians > 0.05f)
            ? params.verticalFovRadians
            : (50.0f * (3.14159265358979323846f / 180.0f));
    vmPersp.aspectRatio =
        (std::isfinite(params.aspectRatio) && params.aspectRatio > 0.05f)
            ? params.aspectRatio
            : (16.0f / 9.0f);
    vmPersp.nearPlane =
        (std::isfinite(params.nearPlane) && params.nearPlane > 0.001f) ? params.nearPlane : 0.05f;
    vmPersp.farPlane =
        (std::isfinite(params.farPlane) && params.farPlane > vmPersp.nearPlane + 0.1f)
            ? params.farPlane
            : 10.0f;
    const pp::CameraMatrices vmCam = pp::buildCameraMatrices(vmPose, vmPersp);
    return multiplyRowMajor(model, vmCam.viewProjection);
}

// Projects a weapon-local 3D point (e.g. muzzleTipLocal) through the exact same row-major
// viewmodel MVP used to draw the 3D gun into viewport pixel coordinates (origin top-left).
[[nodiscard]] inline bool projectViewmodelPointToViewport(
    const pp::Point& localPoint,
    const pp::Matrix& vmMvp,
    float viewportW,
    float viewportH,
    float& outX,
    float& outY) noexcept {
    if (!std::isfinite(viewportW) || !std::isfinite(viewportH) || viewportW <= 0.0f || viewportH <= 0.0f) {
        return false;
    }
    const float cx = localPoint.x * vmMvp[0][0] + localPoint.y * vmMvp[1][0] + localPoint.z * vmMvp[2][0] + vmMvp[3][0];
    const float cy = localPoint.x * vmMvp[0][1] + localPoint.y * vmMvp[1][1] + localPoint.z * vmMvp[2][1] + vmMvp[3][1];
    const float cw = localPoint.x * vmMvp[0][3] + localPoint.y * vmMvp[1][3] + localPoint.z * vmMvp[2][3] + vmMvp[3][3];
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw) || cw <= 1e-4f) {
        return false;
    }
    const float ndcX = cx / cw;
    const float ndcY = cy / cw;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) {
        return false;
    }
    outX = (ndcX * 0.5f + 0.5f) * viewportW;
    outY = (0.5f - ndcY * 0.5f) * viewportH;
    return true;
}

// Upright 3D Loadout / Equipment store preview transform.
// Strictly preserves +Y up (never rotates a tall item's Y axis onto horizontal Z),
// centers the model at its AABB center, scales uniformly to fit the preview frame,
// spins strictly around the vertical +Y axis, and views from a gently elevated camera
// with zero roll.
struct LoadoutPreviewParams {
    pp::Point boundsCenter{};
    float scale = 1.0f;
    float yawRadians = -0.28f;
    float cameraPitchRadians = 0.16f;
    float cameraDistance = 0.56f;
    float verticalFovRadians = 32.0f * (3.14159265358979323846f / 180.0f);
    float aspectRatio = 320.0f / 114.0f;
    float nearPlane = 0.05f;
    float farPlane = 10.0f;
};

[[nodiscard]] inline float computeLoadoutPreviewUniformScale(
    float extX,
    float extY,
    float extZ,
    float cameraDistance = 0.56f,
    float verticalFovRadians = 32.0f * (3.14159265358979323846f / 180.0f),
    float aspectRatio = 320.0f / 114.0f,
    float fillFraction = 0.78f) noexcept {
    const float dist = (std::isfinite(cameraDistance) && cameraDistance > 0.05f) ? cameraDistance : 0.56f;
    const float fov = (std::isfinite(verticalFovRadians) && verticalFovRadians > 0.05f)
                          ? verticalFovRadians
                          : (32.0f * (3.14159265358979323846f / 180.0f));
    const float asp = (std::isfinite(aspectRatio) && aspectRatio > 0.1f) ? aspectRatio : (320.0f / 114.0f);
    const float fill = std::clamp(fillFraction, 0.25f, 0.92f);
    const float visibleH = 2.0f * dist * std::tan(fov * 0.5f) * fill;
    const float visibleW = visibleH * asp;
    const float sx = std::max(0.0f, std::isfinite(extX) ? extX : 0.0f);
    const float sy = std::max(1e-4f, std::isfinite(extY) ? extY : 1e-4f);
    const float sz = std::max(0.0f, std::isfinite(extZ) ? extZ : 0.0f);
    const float horizDiag = std::max(1e-4f, std::sqrt(sx * sx + sz * sz));
    const float effHeight = sy + 0.22f * horizDiag;
    const float scaleH = visibleH / effHeight;
    const float scaleW = visibleW / horizDiag;
    const float s = std::min(scaleH, scaleW);
    return (std::isfinite(s) && s > 1e-5f) ? s : 1.0f;
}

[[nodiscard]] inline pp::Matrix buildLoadoutPreviewModelMatrix(
    const LoadoutPreviewParams& params) noexcept {
    const float s = (std::isfinite(params.scale) && params.scale > 1e-5f) ? params.scale : 1.0f;
    pp::Matrix shift = pp::identityMatrix();
    shift[3][0] = -params.boundsCenter.x;
    shift[3][1] = -params.boundsCenter.y;
    shift[3][2] = -params.boundsCenter.z;

    pp::Matrix scaleMat{};
    scaleMat[0][0] = s;
    scaleMat[1][1] = s;
    scaleMat[2][2] = s;
    scaleMat[3][3] = 1.0f;

    const float yaw = std::isfinite(params.yawRadians) ? params.yawRadians : 0.0f;
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    pp::Matrix rotY = pp::identityMatrix();
    rotY[0][0] = cy;
    rotY[0][2] = -sy;
    rotY[2][0] = sy;
    rotY[2][2] = cy;

    return multiplyRowMajor(multiplyRowMajor(shift, scaleMat), rotY);
}

[[nodiscard]] inline pp::Matrix buildLoadoutPreviewMvp(
    const LoadoutPreviewParams& params) noexcept {
    const pp::Matrix model = buildLoadoutPreviewModelMatrix(params);
    const float dist = (std::isfinite(params.cameraDistance) && params.cameraDistance > 0.05f)
                           ? params.cameraDistance
                           : 0.56f;
    const float pitch = std::isfinite(params.cameraPitchRadians)
                            ? std::clamp(params.cameraPitchRadians, -1.2f, 1.2f)
                            : 0.16f;
    const float eyeY = dist * std::sin(pitch);
    const float eyeZ = -dist * std::cos(pitch);
    pp::CameraPose camPose{};
    camPose.eye = pp::Point{0.0f, eyeY, eyeZ};
    camPose.lookDirection = pp::Point{0.0f, -std::sin(pitch), std::cos(pitch)};
    camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
    pp::PerspectiveParams persp{};
    persp.verticalFovRadians =
        (std::isfinite(params.verticalFovRadians) && params.verticalFovRadians > 0.05f)
            ? params.verticalFovRadians
            : (32.0f * (3.14159265358979323846f / 180.0f));
    persp.aspectRatio =
        (std::isfinite(params.aspectRatio) && params.aspectRatio > 0.1f)
            ? params.aspectRatio
            : (320.0f / 114.0f);
    persp.nearPlane =
        (std::isfinite(params.nearPlane) && params.nearPlane > 0.001f) ? params.nearPlane : 0.05f;
    persp.farPlane =
        (std::isfinite(params.farPlane) && params.farPlane > persp.nearPlane + 0.1f)
            ? params.farPlane
            : 10.0f;
    const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);
    return multiplyRowMajor(model, cam.viewProjection);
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
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard,
    bool applyTransform = true) noexcept {
    pp::DrawBatch submitted = batch;
    if (textureSrv != nullptr) {
        submitted.texture.bound = true;
    }
    if (applyTransform) {
        applyViewmodelTransformToBatch(submitted, binding.viewmodelTransform);
    }
    if (applyFog || blendMode == pp::d3d11::BlendMode::Standard) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash, 0.35f);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, applyFog);

    pp::d3d11::OffscreenPassTarget vmTarget =
        applyFog ? makeMandatoryFogTarget(target) : target;
    if (!applyFog) {
        vmTarget.boundaryFog = nullptr;
        vmTarget.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(vmTarget, submitted, textureSrv, blendMode);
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
    outBatch.texture.bound = true;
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
            } else if (stemLow.find("wound") != std::string::npos) {
                rgb = {168u, 24u, 24u};
            } else if (stemLow.find("hole") != std::string::npos) {
                rgb = {42u, 38u, 34u};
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

    // Keep ground/static decals flat on the XZ plane, but billboard Animal-surface
    // impact decals toward the camera so dinosaur wounds remain visible side-on.
    const bool horizontal =
        fx.kind == TransientFxKind::FootprintDecal ||
        fx.kind == TransientFxKind::WaterRipple ||
        fx.kind == TransientFxKind::GroundShadow ||
        (fx.kind == TransientFxKind::ImpactDecal &&
         fx.surface != ImpactSurfaceKind::Animal);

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
    outBatch.texture.bound = true;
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
    pp::d3d11::OffscreenPassTarget fxTarget =
        fogEnabled ? makeMandatoryFogTarget(target) : target;
    if (!fogEnabled) {
        fxTarget.boundaryFog = nullptr;
        fxTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(fxTarget, batch, textureSrv, blendMode);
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
    outBatch.texture.bound = true;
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

// Submits a celestial sun/moon billboard through ProductionD3D11Submitter with no_fog,
// boundary-fog bypass (sky-dome object), and additive blending so it stays legible
// against the sky dome regardless of ground fog distance.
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
    pp::d3d11::OffscreenPassTarget skyTarget = target;
    skyTarget.boundaryFog = nullptr;
    skyTarget.boundaryFogRangePolicy =
        pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    return submitter.submitBatch(skyTarget, batch, textureSrv, pp::d3d11::BlendMode::Additive);
}

// Builds a full-screen NDC overlay DrawBatch for an active OpticsOverlayDrawDesc
// (binoculars, weapon scope, night vision, or thermal optics).
// Returns false if the overlay is inactive or has zero opacity.
[[nodiscard]] inline bool buildOpticsOverlayBatch(
    const OpticsOverlayDrawDesc& desc,
    const pp::TextureRef& texture,
    pp::DrawBatch& outBatch,
    float viewportAspect = (4.0f / 3.0f)) {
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
    outBatch.texture.bound = true;
    outBatch.world = pp::identityMatrix();
    outBatch.viewProjection = pp::identityMatrix();
    outBatch.state.alpha = pp::AlphaMode::AlphaBlend;
    outBatch.state.depth = pp::DepthMode::Disabled;
    outBatch.state.cull = pp::CullMode::None;
    outBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

    const bool circularOptic =
        (desc.kind == OpticsOverlayKind::WeaponScope ||
         desc.kind == OpticsOverlayKind::Binoculars);
    const float safeAspect = (std::isfinite(viewportAspect) && viewportAspect > 0.1f)
        ? viewportAspect : (4.0f / 3.0f);
    if (circularOptic && safeAspect > (4.0f / 3.0f) + 0.01f) {
        const float halfW = (4.0f / 3.0f) / safeAspect;
        const std::array<std::uint8_t, 3> blackRgb{0u, 0u, 0u};
        outBatch.vertices = {
            // Centered 4:3 circular optics quad
            pp::SceneVertex{{-halfW, -1.0f, 0.0f}, 0.0f, 1.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{ halfW, -1.0f, 0.0f}, 1.0f, 1.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{ halfW,  1.0f, 0.0f}, 1.0f, 0.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{-halfW,  1.0f, 0.0f}, 0.0f, 0.0f, desc.tintRgb, alphaByte},
            // Left opaque black pillarbox
            pp::SceneVertex{{-1.0f,  -1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{-halfW, -1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{-halfW,  1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{-1.0f,   1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            // Right opaque black pillarbox
            pp::SceneVertex{{ halfW, -1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{ 1.0f,  -1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{ 1.0f,   1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
            pp::SceneVertex{{ halfW,  1.0f, 0.0f}, 0.0f, 0.0f, blackRgb, 255u},
        };
        outBatch.indices = {
            0u, 1u, 2u, 0u, 2u, 3u,
            4u, 5u, 6u, 4u, 6u, 7u,
            8u, 9u, 10u, 8u, 10u, 11u,
        };
    } else {
        outBatch.vertices = {
            pp::SceneVertex{{-1.0f, -1.0f, 0.0f}, 0.0f, 1.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{ 1.0f, -1.0f, 0.0f}, 1.0f, 1.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{ 1.0f,  1.0f, 0.0f}, 1.0f, 0.0f, desc.tintRgb, alphaByte},
            pp::SceneVertex{{-1.0f,  1.0f, 0.0f}, 0.0f, 0.0f, desc.tintRgb, alphaByte},
        };
        outBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    }
    return true;
}

// Submits an active full-screen optics overlay (binoculars/scope/night vision/thermal)
// through ProductionD3D11Submitter with fog bypassed when desc.disablesFog is set.
// When NightVision is active underneath Binoculars or WeaponScope, multiplies the
// NightVision green tint onto the overlay so night-vision optics render tinted.
inline HRESULT submitOpticsOverlayWithVisualFrame(
    pp::d3d11::ProductionD3D11Submitter& submitter,
    const pp::d3d11::OffscreenPassTarget& target,
    const D3D11VisualFrameBinding& binding,
    const OpticsOverlayDrawDesc& desc,
    const pp::TextureRef& texture,
    ID3D11ShaderResourceView* textureSrv,
    pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard) noexcept {
    OpticsOverlayDrawDesc effectiveDesc = desc;
    if (binding.nightVisionActive &&
        (desc.kind == OpticsOverlayKind::Binoculars ||
         desc.kind == OpticsOverlayKind::WeaponScope)) {
        const OpticsOverlayDrawDesc nvDesc =
            buildOpticsOverlayDraw(OpticsOverlayKind::NightVision, 1.0f);
        for (std::size_t c = 0u; c < 3u; ++c) {
            effectiveDesc.tintRgb[c] = static_cast<std::uint8_t>(
                (static_cast<std::uint32_t>(effectiveDesc.tintRgb[c]) *
                 static_cast<std::uint32_t>(nvDesc.tintRgb[c])) / 255u);
        }
    }
    const bool effectiveNightVision =
        binding.nightVisionActive &&
        desc.kind != OpticsOverlayKind::ThermalOptics;
    submitter.setNightVisionActive(effectiveNightVision);
    pp::DrawBatch batch{};
    if (!buildOpticsOverlayBatch(effectiveDesc, texture, batch)) {
        return S_OK;
    }
    binding.applyFogToBatch(batch, /*respectMaterialFog=*/true, !effectiveDesc.disablesFog);
    pp::d3d11::OffscreenPassTarget overlayTarget =
        effectiveDesc.disablesFog ? target : makeMandatoryFogTarget(target);
    if (effectiveDesc.disablesFog) {
        overlayTarget.boundaryFog = nullptr;
        overlayTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(overlayTarget, batch, textureSrv, blendMode);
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
    outBatch.texture.bound = true;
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

// Applies procedural dinosaur animation pose offset and shrink scale onto a DrawBatch's world matrix.
inline void applyDinoAnimTransformToBatch(pp::DrawBatch& batch,
                                          const LiveDinoAnimInstance& inst) noexcept {
    LiveDinoPoseOffset pose = computeDinoAnimPoseOffset(inst);
    float worldSlumpY = 0.0f;
    // When FieldRuntime has already rolled an incapacitated dino onto its side,
    // batch.world maps local Y horizontally. Apply slump along world Y instead so
    // sleeping/dying dinosaurs settle downward instead of sliding sideways.
    if (std::abs(inst.lastRollRad) > 0.5f &&
        (inst.machine.current == DinoAnimState::Sleep ||
         inst.machine.current == DinoAnimState::Death)) {
        worldSlumpY = pose.offsetLocal[1];
        pose.offsetLocal[1] = 0.0f;
    }
    pp::Matrix local = composeDinoPoseLocalMatrix(pose);
    if (std::isfinite(inst.lastShrinkScale) && inst.lastShrinkScale > 0.0f &&
        inst.lastShrinkScale < 0.9999f) {
        const float s = std::clamp(inst.lastShrinkScale, 0.1f, 1.0f);
        pp::Matrix shrinkM = pp::identityMatrix();
        shrinkM[0][0] = s;
        shrinkM[1][1] = s;
        shrinkM[2][2] = s;
        local = multiplyRowMajor(shrinkM, local);
        worldSlumpY *= s;
    }
    batch.world = multiplyRowMajor(local, batch.world);
    batch.world[3][1] += worldSlumpY;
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
    if (textureSrv != nullptr) {
        submitted.texture.bound = true;
    }
    if (animInstance != nullptr) {
        applyDinoAnimTransformToBatch(submitted, *animInstance);
    }
    const bool materialFogEnabled = materials.isFogEnabled(materialStem);
    if (materialFogEnabled) {
        applyTodLightingToBatch(submitted, binding.daylightFactor, binding.lightningFlash);
    }
    binding.applyFogToBatch(submitted, /*respectMaterialFog=*/true, materialFogEnabled);
    pp::d3d11::OffscreenPassTarget dinoTarget =
        materialFogEnabled ? makeMandatoryFogTarget(target) : target;
    if (!materialFogEnabled) {
        dinoTarget.boundaryFog = nullptr;
        dinoTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
    }
    return submitter.submitBatch(dinoTarget, submitted, textureSrv, pp::d3d11::BlendMode::Standard);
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
    // Set false when batch.viewProjection was built with buildViewmodelCameraSpaceMvp
    // (which already bakes binding.viewmodelTransform in camera space) to avoid double-applying.
    bool applyTransform = true;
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
    // Set false when viewmodelBatch->viewProjection already includes viewmodelTransform
    // (e.g. via buildViewmodelCameraSpaceMvp) to avoid double-applying local motion.
    bool viewmodelApplyTransform = true;
    // Optional multi-material viewmodel batches (e.g. PlacedModelScene::batches for
    // v_rifle/v_shotgun). All entries receive the same recoil/reload/sway/lighting/fog.
    const std::vector<LiveViewmodelBatchEntry>* viewmodelBatches = nullptr;
    // Optional D3D11 device context used to clear target.depthTarget right before
    // submitting the first-person weapon viewmodel so it never clips into world geometry.
    ID3D11DeviceContext* viewmodelDepthClearContext = nullptr;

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
        hr = submitWaterBatchWithVisualFrame(
            submitter, target, binding, *input.waterBatch, input.waterSrv,
            input.sceneDepthSrv);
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
    // Hidden when frame.viewmodel.visible is false (e.g. binoculars/scope active).
    if (frame.viewmodel.visible) {
        bool hasAnyViewmodel = (input.viewmodelBatch != nullptr && input.viewmodelSrv != nullptr);
        if (!hasAnyViewmodel && input.viewmodelBatches != nullptr) {
            for (const LiveViewmodelBatchEntry& entry : *input.viewmodelBatches) {
                if (entry.batch != nullptr && entry.textureSrv != nullptr) {
                    hasAnyViewmodel = true;
                    break;
                }
            }
        }
        if (hasAnyViewmodel &&
            input.viewmodelDepthClearContext != nullptr &&
            target.depthTarget != nullptr) {
            input.viewmodelDepthClearContext->ClearDepthStencilView(
                target.depthTarget, D3D11_CLEAR_DEPTH, 1.0f, 0u);
        }
        if (input.viewmodelBatch != nullptr && input.viewmodelSrv != nullptr) {
            hr = submitViewmodelBatchWithVisualFrame(
                submitter, target, binding, *input.viewmodelBatch, input.viewmodelSrv,
                input.viewmodelApplyFog, input.viewmodelBlendMode, input.viewmodelApplyTransform);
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
                    entry.applyFog, entry.blendMode, entry.applyTransform);
                if (FAILED(hr)) {
                    result.firstError = hr;
                    return result;
                }
                result.viewmodelSubmitted = true;
                ++result.viewmodelBatchCount;
            }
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
