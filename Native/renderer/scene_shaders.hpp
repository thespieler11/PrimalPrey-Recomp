#pragma once
#include "core/scene.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3dcompiler.h>
#endif

namespace pp {
namespace d3d11 {

inline constexpr char kSceneShaderSourceName[] = "pp_inline_d3d11.hlsl";
inline constexpr char kSceneVsEntry[] = "VSMain";
inline constexpr char kSceneVsProfile[] = "vs_5_0";
inline constexpr char kScenePsEntry[] = "PSMain";
inline constexpr char kScenePsProfile[] = "ps_5_0";
inline constexpr char kBoundarySceneVsEntry[] = "VSBoundaryScene";
inline constexpr char kBoundaryScenePsEntry[] = "PSBoundaryScene";
inline constexpr char kBoundarySkyVsEntry[] = "VSBoundarySky";
inline constexpr char kBoundarySkyPsEntry[] = "PSBoundarySky";

#if defined(_WIN32)
inline constexpr UINT kSceneShaderCompileFlags = D3DCOMPILE_ENABLE_STRICTNESS;
inline constexpr UINT kSceneShaderEffectFlags = 0u;
#endif

inline constexpr char kSceneShaderSource[] = R"HLSL(
cbuffer BatchConstants : register(b0) {
    row_major float4x4 gWorld;
    row_major float4x4 gViewProjection;
    float4 gFogParams;
    float4 gFogColor;
    uint4 gFlags;
};

cbuffer BoundaryFogConstants : register(b1) {
    float4 gBoundaryParams;  // x = farClip, y = wallFadeWidth, z = guardStart, w = invGuardRange
    float4 gBoundaryBounds;
    uint4 gBoundaryFlags;    // x = boundaryEnabled, y = edgeCount, z = farClipGuardActive, w = reserved
};

cbuffer BoundarySkyConstants : register(b2) {
    float4 gSkyFogColor;     // rgb = fog color, w = boundary view blendFactor
    float4 gSkyZenithColor;  // rgb = zenith color, w = normalized projected horizonY from viewport top
};

struct BoundaryEdge {
    float4 ab;
    float4 dirLen;
};

Texture2D gTexture : register(t0);
StructuredBuffer<BoundaryEdge> gBoundaryEdges : register(t1);
SamplerState gSampler : register(s0);

struct VSInput {
    float3 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float  fogDepth : TEXCOORD1;
};

struct BoundaryPSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float  fogDepth : TEXCOORD1;
    float2 worldXZ  : TEXCOORD2;
};

float safeHypot(float2 v) {
    float2 a = abs(v);
    float hi = max(a.x, a.y);
    if (hi <= 0.0f) {
        return 0.0f;
    }
    if (isinf(hi)) {
        return hi;
    }
    float lo = min(a.x, a.y);
    float r = lo / hi;
    return hi * sqrt(1.0f + r * r);
}

float smootherstep01(float t) {
    if (!(t > 0.0f)) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    return saturate(t * t * t * (t * (6.0f * t - 15.0f) + 10.0f));
}

float evaluateEffectiveWallFadeWidth(float wallFadeWidth, float fogDepth) {
    if (!(wallFadeWidth > 0.0f) || isinf(wallFadeWidth)) {
        return wallFadeWidth;
    }
    // Scale the minimum perimeter fade width with camera depth so distant hills soften
    // continuously in screen space while preserving the near-distance wallFadeWidth floor
    // and keeping policies whose configured width already exceeds the angular band unchanged.
    float depth = (fogDepth > 0.0f && !isinf(fogDepth)) ? fogDepth : 0.0f;
    float distanceFadeWidth = depth * 0.16f;
    float blendRadius = wallFadeWidth * 0.14f;
    float gap = abs(wallFadeWidth - distanceFadeWidth);
    if (!(blendRadius > 0.0f) || gap >= blendRadius) {
        return max(wallFadeWidth, distanceFadeWidth);
    }
    float h = (blendRadius - gap) / blendRadius;
    return max(wallFadeWidth, distanceFadeWidth) + 0.25f * blendRadius * h * h;
}

float evaluateBoundaryWallOpacity(float2 p, float fogDepth) {
    if (p.x < gBoundaryBounds.x || p.x > gBoundaryBounds.z ||
        p.y < gBoundaryBounds.y || p.y > gBoundaryBounds.w) {
        return 1.0f;
    }

    uint edgeCount = gBoundaryFlags.y;
    if (edgeCount < 3u) {
        return 1.0f;
    }

    float minDist = 0.0f;
    int winding = 0;

    [loop]
    for (uint i = 0u; i < edgeCount; ++i) {
        BoundaryEdge edge = gBoundaryEdges[i];
        float2 a = edge.ab.xy;
        float2 b = edge.ab.zw;
        float2 dir = edge.dirLen.xy;
        float len = edge.dirLen.z;

        float2 ap = p - a;
        float proj = dot(ap, dir);
        float2 diff;
        if (proj <= 0.0f) {
            diff = ap;
        } else if (proj >= len) {
            diff = p - b;
        } else {
            diff = ap - dir * proj;
        }

        float dist = safeHypot(diff);
        if (i == 0u || dist < minDist) {
            minDist = dist;
        }

        if (a.y <= p.y) {
            if (b.y > p.y) {
                float crossVal = dir.x * (p.y - a.y) - dir.y * (p.x - a.x);
                if (crossVal > 0.0f) {
                    winding += 1;
                }
            }
        } else {
            if (b.y <= p.y) {
                float crossVal = dir.x * (p.y - b.y) - dir.y * (p.x - b.x);
                if (crossVal < 0.0f) {
                    winding -= 1;
                }
            }
        }
    }

    if (winding == 0 || !(minDist > 0.0f)) {
        return 1.0f;
    }

    float effectiveWallFadeWidth = evaluateEffectiveWallFadeWidth(gBoundaryParams.y, fogDepth);
    if (!(effectiveWallFadeWidth > 0.0f) || minDist >= effectiveWallFadeWidth) {
        return 0.0f;
    }
    if (isinf(effectiveWallFadeWidth)) {
        return 1.0f;
    }

    float remaining = (effectiveWallFadeWidth - minDist) / effectiveWallFadeWidth;
    return smootherstep01(remaining);
}

float4 shadeSceneColor(float4 texel, float4 color) {
    float4 vtx = color;
    if (gFlags.x == 1u) {
        vtx = float4(vtx.bgr, vtx.a);
    }
    float4 outColor = texel;
    if (gFlags.y == 1u) {
        outColor.rgb *= vtx.rgb;
    } else if (gFlags.y == 2u) {
        outColor *= vtx;
    } else if (gFlags.y == 3u) {
        outColor.a *= vtx.a;
    }
    if (gFlags.z != 0u) {
        clip(outColor.a - gFogParams.w);
    }
    return outColor;
}

float evaluateDistanceFogFactor(float fogDepth) {
    if (gFogParams.z > 0.5f) {
        return saturate((fogDepth - gFogParams.x) * gFogParams.y);
    }
    return 0.0f;
}

float3 applySceneFog(float3 rgb, float distanceFogFactor, float extraFogFactor, bool forceFog) {
    float fogFactor = distanceFogFactor;
    if (forceFog) {
        fogFactor = max(fogFactor, extraFogFactor);
    }
    if (gFogParams.z > 0.5f || forceFog) {
        rgb = lerp(rgb, gFogColor.rgb, saturate(fogFactor));
    }
    return rgb;
}

PSInput VSMain(VSInput input) {
    PSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    float4 clipPos = mul(worldPos, gViewProjection);
    output.clipPos = clipPos;
    output.uv = input.uv;
    output.color = input.color;
    output.fogDepth = clipPos.w;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    float4 outColor = shadeSceneColor(texel, input.color);
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    outColor.rgb = applySceneFog(outColor.rgb, distanceFogFactor, 0.0f, false);
    return outColor;
}

BoundaryPSInput VSBoundaryScene(VSInput input) {
    BoundaryPSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    float4 clipPos = mul(worldPos, gViewProjection);
    output.clipPos = clipPos;
    output.uv = input.uv;
    output.color = input.color;
    output.fogDepth = clipPos.w;
    output.worldXZ = worldPos.xz;
    return output;
}

float applyFarClipSeamGuard(float distanceFogFactor, float fogDepth) {
    // Opt-in additive protective fade active ONLY when gBoundaryFlags.z != 0u (guarded mode
    // with stock farClip < fogEnd). Preserves stock linear fog identically for fogDepth <= guardStart
    // and smoothly blends to full fog color (1.0) by guardEnd ahead of farClip with C2 continuity.
    if (gBoundaryFlags.z == 0u || !(gBoundaryParams.w > 0.0f)) {
        return distanceFogFactor;
    }
    float guardT = (fogDepth - gBoundaryParams.z) * gBoundaryParams.w;
    float guardFade = smootherstep01(guardT);
    return lerp(distanceFogFactor, 1.0f, guardFade);
}

float applyBoundaryHorizonTransition(float distanceFogFactor) {
    // Smooths the upper distance-fog tail into full stock fog color ahead of farClip when
    // production fogEnd sits tightly against farClip (e.g. clamped wall fog where fogEnd == farClip),
    // eliminating the linear slope kink at the horizon while preserving stock linear fog for
    // t <= 0.52, raw stock farClip < fogEnd passes, and wide-margin passes (farMargin >= 0.25).
    if (gBoundaryFlags.z != 0u || gFogParams.z <= 0.5f ||
        !(gFogParams.y > 0.0f) || !(gBoundaryParams.x > 0.0f)) {
        return distanceFogFactor;
    }
    if (!(distanceFogFactor > 0.52f) || distanceFogFactor >= 1.0f) {
        return distanceFogFactor;
    }
    float linearAtFarClip = (gBoundaryParams.x - gFogParams.x) * gFogParams.y;
    if (!(linearAtFarClip >= 0.99999f)) {
        return distanceFogFactor;
    }
    float farMargin = max(0.0f, linearAtFarClip - 1.0f);
    if (farMargin >= 0.25f) {
        return distanceFogFactor;
    }
    float tightClipWeight = 1.0f - smootherstep01(farMargin * 4.0f);
    float tailT = (distanceFogFactor - 0.52f) / 0.38f;
    float smoothTail = lerp(distanceFogFactor, 1.0f, smootherstep01(tailT));
    return lerp(distanceFogFactor, smoothTail, tightClipWeight);
}

float4 PSBoundaryScene(BoundaryPSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    bool boundaryEnabled = (gBoundaryFlags.x != 0u);
    if (boundaryEnabled) {
        clip(gBoundaryParams.x - input.fogDepth);
    }
    float4 outColor = shadeSceneColor(texel, input.color);
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    if (boundaryEnabled) {
        distanceFogFactor = applyFarClipSeamGuard(distanceFogFactor, input.fogDepth);
        distanceFogFactor = applyBoundaryHorizonTransition(distanceFogFactor);
    }
    float wallOpacity = 0.0f;
    [branch]
    if (boundaryEnabled && distanceFogFactor < 1.0f) {
        wallOpacity = evaluateBoundaryWallOpacity(input.worldXZ, input.fogDepth);
    }
    outColor.rgb = applySceneFog(outColor.rgb, distanceFogFactor, wallOpacity, boundaryEnabled);
    return outColor;
}

struct SkyPSInput {
    float4 clipPos : SV_POSITION;
    float2 uv      : TEXCOORD0;
};

SkyPSInput VSBoundarySky(uint vertexId : SV_VertexID) {
    SkyPSInput output;
    float2 uv = float2((vertexId == 1u) ? 2.0f : 0.0f,
                       (vertexId == 2u) ? 2.0f : 0.0f);
    output.clipPos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    output.uv = uv;
    return output;
}

float4 PSBoundarySky(SkyPSInput input) : SV_TARGET {
    float t = saturate(2.0f * (gSkyZenithColor.w - input.uv.y));
    float skyWeight = saturate(gSkyFogColor.w) * smoothstep(0.0f, 1.0f, t);
    float3 color = lerp(gSkyFogColor.rgb, gSkyZenithColor.rgb, skyWeight);
    return float4(color, 1.0f);
}
)HLSL";

inline constexpr std::size_t kSceneShaderSourceLength = sizeof(kSceneShaderSource) - 1u;

struct alignas(16) BatchConstants {
    Matrix world{};
    Matrix viewProjection{};
    std::array<float, 4> fogParams{};
    std::array<float, 4> fogColor{};
    std::array<std::uint32_t, 4> flags{};
};

static_assert(std::is_standard_layout_v<BatchConstants>, "BatchConstants must be standard-layout");
static_assert(std::is_trivially_copyable_v<BatchConstants>, "BatchConstants must be trivially copyable");
static_assert(sizeof(BatchConstants) == 176u, "BatchConstants size must match HLSL cbuffer");
static_assert((sizeof(BatchConstants) % 16u) == 0u, "BatchConstants must be 16-byte aligned");
static_assert(offsetof(BatchConstants, world) == 0u, "BatchConstants world offset");
static_assert(offsetof(BatchConstants, viewProjection) == 64u, "BatchConstants viewProjection offset");
static_assert(offsetof(BatchConstants, fogParams) == 128u, "BatchConstants fogParams offset");
static_assert(offsetof(BatchConstants, fogColor) == 144u, "BatchConstants fogColor offset");
static_assert(offsetof(BatchConstants, flags) == 160u, "BatchConstants flags offset");

struct alignas(16) BoundaryFogConstants {
    std::array<float, 4> boundaryParams{};
    std::array<float, 4> boundaryBounds{};
    std::array<std::uint32_t, 4> boundaryFlags{};
};

static_assert(std::is_standard_layout_v<BoundaryFogConstants>, "BoundaryFogConstants must be standard-layout");
static_assert(std::is_trivially_copyable_v<BoundaryFogConstants>, "BoundaryFogConstants must be trivially copyable");
static_assert(sizeof(BoundaryFogConstants) == 48u, "BoundaryFogConstants size must match HLSL cbuffer");
static_assert((sizeof(BoundaryFogConstants) % 16u) == 0u, "BoundaryFogConstants must be 16-byte aligned");
static_assert(offsetof(BoundaryFogConstants, boundaryParams) == 0u, "BoundaryFogConstants boundaryParams offset");
static_assert(offsetof(BoundaryFogConstants, boundaryBounds) == 16u, "BoundaryFogConstants boundaryBounds offset");
static_assert(offsetof(BoundaryFogConstants, boundaryFlags) == 32u, "BoundaryFogConstants boundaryFlags offset");

struct alignas(16) BoundaryEdgeGpu {
    std::array<float, 4> ab{};
    std::array<float, 4> dirLen{};
};

static_assert(std::is_standard_layout_v<BoundaryEdgeGpu>, "BoundaryEdgeGpu must be standard-layout");
static_assert(std::is_trivially_copyable_v<BoundaryEdgeGpu>, "BoundaryEdgeGpu must be trivially copyable");
static_assert(sizeof(BoundaryEdgeGpu) == 32u, "BoundaryEdgeGpu size must match HLSL struct");
static_assert((sizeof(BoundaryEdgeGpu) % 16u) == 0u, "BoundaryEdgeGpu must be 16-byte aligned");
static_assert(offsetof(BoundaryEdgeGpu, ab) == 0u, "BoundaryEdgeGpu ab offset");
static_assert(offsetof(BoundaryEdgeGpu, dirLen) == 16u, "BoundaryEdgeGpu dirLen offset");

struct alignas(16) BoundarySkyConstants {
    std::array<float, 4> fogColorBlend{}; // rgb = fog color, w = boundary view blendFactor
    std::array<float, 4> zenithColor{};   // rgb = zenith color, w = normalized projected horizonY from viewport top
};

static_assert(std::is_standard_layout_v<BoundarySkyConstants>, "BoundarySkyConstants must be standard-layout");
static_assert(std::is_trivially_copyable_v<BoundarySkyConstants>, "BoundarySkyConstants must be trivially copyable");
static_assert(sizeof(BoundarySkyConstants) == 32u, "BoundarySkyConstants size must match HLSL cbuffer");
static_assert((sizeof(BoundarySkyConstants) % 16u) == 0u, "BoundarySkyConstants must be 16-byte aligned");
static_assert(offsetof(BoundarySkyConstants, fogColorBlend) == 0u, "BoundarySkyConstants fogColorBlend offset");
static_assert(offsetof(BoundarySkyConstants, zenithColor) == 16u, "BoundarySkyConstants zenithColor offset");

} // namespace d3d11
} // namespace pp
