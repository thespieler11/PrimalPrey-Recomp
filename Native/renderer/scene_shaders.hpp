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

Texture2D gTexture : register(t0);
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
    float4 vtx = input.color;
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
    if (gFogParams.z > 0.5f) {
        float fogFactor = saturate((input.fogDepth - gFogParams.x) * gFogParams.y);
        outColor.rgb = lerp(outColor.rgb, gFogColor.rgb, fogFactor);
    }
    return outColor;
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

} // namespace d3d11
} // namespace pp
