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
inline constexpr char kWaterSceneVsEntry[] = "VSWaterScene";
inline constexpr char kWaterScenePsEntry[] = "PSWaterScene";
inline constexpr char kBoundaryWaterScenePsEntry[] = "PSBoundaryWaterScene";
inline constexpr char kBoundarySkyVsEntry[] = "VSBoundarySky";
inline constexpr char kBoundarySkyPsEntry[] = "PSBoundarySky";
inline constexpr char kBoundarySkyboxVsEntry[] = "VSBoundarySkybox";
inline constexpr char kBoundarySkyboxPsEntry[] = "PSBoundarySkybox";
inline constexpr char kShadowDepthVsEntry[] = "VSShadowDepth";
inline constexpr char kShadowDepthPsEntry[] = "PSShadowDepth";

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
    uint4 gFlags; // x = colorOrder, y = vertexColor, z = alphaTest, w = blendFlags (bit 0 = additive One/One)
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

cbuffer WaterShorelineConstants : register(b3) {
    float4 gWaterDepthParams;    // x = negZTrans, y = qMinusOne, z = invFadeDepth, w = eyeY
    float4 gWaterViewportBounds; // x = minPixelX, y = minPixelY, z = maxPixelX, w = maxPixelY
    float4 gWaterShoreParams;    // x = fadeDepth, y = rayDepthWeight, z = maxNegH, w = maxNegRayFraction
    uint4  gWaterFlags;          // x = depthFadeEnabled, y = hasEyeY, z = alphaPassMode (0=all, 1=opaque, 2=translucent), w = opaqueBaseAlpha (1=AlphaMode::Opaque)
};

struct BoundaryEdge {
    float4 ab;
    float4 dirLen;
};

Texture2D gTexture : register(t0);
StructuredBuffer<BoundaryEdge> gBoundaryEdges : register(t1);
Texture2D<float> gSceneDepth : register(t2);
SamplerState gSampler : register(s0);

// Modern graphics options (shadows / reflections). All-zero defaults keep the
// original rendering bit-identical when every modern option is Off.
cbuffer ModernGraphicsConstants : register(b5) {
    row_major float4x4 gLightViewProj;
    float4 gModernParams;   // x = dynamic shadow map active, y = shadow strength, z = reflections on, w = time seconds
    float4 gModernCamera;   // xyz = camera eye (world)
    float4 gModernSky;      // rgb = sky colour
    float4 gModernHorizon;  // rgb = horizon/fog colour, w = shadow map texel size
    float4 gModernSun;      // xyz = direction toward the sun, w = surface kind (0 normal, 1 water, 2 weapon)
    float4 gModernMisc;     // x = this draw receives shadows
};
Texture2D<float> gShadowMap : register(t3);
SamplerState gShadowSampler : register(s1);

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
    float3 modernWorld : TEXCOORD3;
};

struct BoundaryPSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float  fogDepth : TEXCOORD1;
    float2 worldXZ  : TEXCOORD2;
    float3 modernWorld : TEXCOORD3;
};

struct WaterPSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float  fogDepth : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
    float3 modernWorld : TEXCOORD3;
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
)HLSL"
R"HLSL(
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
        float f = saturate(fogFactor);
        if ((gFlags.w & 1u) != 0u) {
            rgb *= (1.0f - f);
        } else {
            rgb = lerp(rgb, gFogColor.rgb, f);
        }
    }
    return rgb;
}

// SD3D6Parser::vtable[135] (0x005131F0..0x0051329C, vt=0x005C4AE4)
// forces renderer RGB tint [this+0x268..0x270] to (0.0f, 1.0f, 0.0f) and adds a
// downward directional light (0.5f, 1.0f, 0.5f) dir (0, -1, 0) range 500.0f via vtable[0x1a8].
// Thermal vision: dark purple-blue world; actor batches (bit 8) show a multi-stop
// thermal palette (white-yellow hot core -> yellow -> red-orange -> green -> cyan -> blue
// on cooler extremities, shaded undersides and grazing edges).
float3 thermalActorPalette(float t) {
    t = saturate(t);
    const float3 coldBlue = float3(0.06f, 0.10f, 0.62f);
    const float3 cyan = float3(0.05f, 0.62f, 0.92f);
    const float3 green = float3(0.18f, 0.86f, 0.22f);
    const float3 yellow = float3(0.98f, 0.92f, 0.16f);
    const float3 redOrange = float3(1.00f, 0.34f, 0.04f);
    const float3 hotWhite = float3(1.00f, 0.98f, 0.78f);
    if (t < 0.18f) return lerp(coldBlue, cyan, t / 0.18f);
    if (t < 0.38f) return lerp(cyan, green, (t - 0.18f) / 0.20f);
    if (t < 0.56f) return lerp(green, yellow, (t - 0.38f) / 0.18f);
    if (t < 0.72f) return lerp(yellow, redOrange, (t - 0.56f) / 0.16f);
    if (t < 0.88f) return lerp(redOrange, yellow, (t - 0.72f) / 0.16f);
    return lerp(yellow, hotWhite, (t - 0.88f) / 0.12f);
}

float3 applyThermalVision(float3 rgb, bool actor, float3 wp) {
    float lum = dot(rgb, float3(0.299f, 0.587f, 0.114f));
    if (actor) {
        // Surface facing: grazing edges (silhouette, thin legs/tail edges) read cooler.
        float facing = 1.0f;
        float3 fn = cross(ddx(wp), ddy(wp));
        float len = length(fn);
        if (len > 1e-8f) {
            float3 n = fn / len;
            float3 v = normalize(gModernCamera.xyz - wp);
            facing = abs(dot(n, v));
        }
        // Body shading: texture detail modulates temperature so muscles, folds and
        // undersides vary instead of one flat orange.
        float shade = saturate((lum - 0.08f) / 0.62f);
        // Warmer body curve (Clint): lift the base heat so torso/head/back read yellow-orange-red
        // with yellow-white hot spots, while the stronger grazing-edge cooling keeps rims,
        // undersides, legs and tail tips in green/cyan/blue.
        float heat = 0.30f + 0.55f * shade + 0.25f * facing - 0.18f + 0.17f;
        heat -= (1.0f - facing) * 0.34f;
        return thermalActorPalette(heat);
    }
    float3 dark = float3(0.03f, 0.02f, 0.10f);
    float3 mid = float3(0.16f, 0.12f, 0.38f);
    return lerp(dark, mid, saturate(lum * 1.3f));
}

float3 applyNightVisionTint(float3 rgb, float3 wp) {
    if ((gFlags.w & 4u) != 0u) {
        return applyThermalVision(rgb, (gFlags.w & 8u) != 0u, wp);
    }
    if ((gFlags.w & 2u) != 0u) {
        float lum = dot(rgb, float3(0.299f, 0.587f, 0.114f));
        // Dimmer phosphor response: readable dark-green tones without the blown-out look.
        float g = saturate(pow(saturate(lum), 1.15f) * 0.78f + 0.015f);
        return float3(g * 0.16f, g, g * 0.20f);
    }
    return rgb;
}

float3 applyVisionSky(float3 color) {
    if (gSkyFogColor.w < -1.5f) {
        float lum = dot(color, float3(0.299f, 0.587f, 0.114f));
        return float3(0.02f, 0.015f, 0.07f) + float3(0.05f, 0.03f, 0.12f) * lum;
    }
    if (gSkyFogColor.w < -0.5f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    return color;
}

PSInput VSMain(VSInput input) {
    PSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    float4 clipPos = mul(worldPos, gViewProjection);
    output.clipPos = clipPos;
    output.uv = input.uv;
    output.color = input.color;
    output.fogDepth = clipPos.w;
    output.modernWorld = worldPos.xyz;
    return output;
}


float modernShadowFactor(float3 wp, float distanceFogFactor) {
    if (gModernParams.x < 0.5f || gModernMisc.x < 0.5f) {
        return 1.0f;
    }
    float4 lp = mul(float4(wp, 1.0f), gLightViewProj);
    if (!(lp.w > 0.0f)) {
        return 1.0f;
    }
    float3 ndc = lp.xyz / lp.w;
    float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x <= 0.002f || uv.x >= 0.998f || uv.y <= 0.002f || uv.y >= 0.998f || ndc.z <= 0.0f || ndc.z >= 1.0f) {
        return 1.0f;
    }
    // Smoothly fade shadow attenuation to 0 near the shadow frustum boundary and as
    // atmospheric fog thickens, preventing any visible shadow cutoff or near-dark/far-bright pop-in.
    float edgeDist = max(abs(ndc.x), abs(ndc.y));
    float frustumFade = 1.0f - smoothstep(0.50f, 0.96f, edgeDist);
    float fogFade = 1.0f - smoothstep(0.35f, 0.88f, saturate(distanceFogFactor));
    float effectiveStrength = saturate(gModernParams.y) * frustumFade * fogFade;
    if (effectiveStrength <= 0.001f) {
        return 1.0f;
    }
    float texel = (gModernHorizon.w > 0.0f) ? gModernHorizon.w : (1.0f / 2048.0f);
    float bias = 0.0030f;
    float lit = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            float d = gShadowMap.SampleLevel(gShadowSampler, uv + float2((float)x, (float)y) * texel, 0).r;
            lit += ((ndc.z - bias) <= d) ? 1.0f : 0.0f;
        }
    }
    lit /= 9.0f;
    return lerp(1.0f - effectiveStrength, 1.0f, lit);
}

float3 modernEnvColor(float3 r) {
    float up = saturate(r.y);
    float3 sky = lerp(gModernHorizon.rgb, gModernSky.rgb, pow(up, 0.6f));
    float3 ground = float3(0.20f, 0.24f, 0.14f);
    return (r.y >= 0.0f) ? sky : lerp(gModernHorizon.rgb, ground, saturate(-r.y * 2.0f));
}

float3 applyModernEffects(float3 rgb, float3 wp, float distanceFogFactor) {
    float kind = gModernSun.w;
    if (gModernParams.z > 0.5f && kind > 0.5f && kind < 1.5f) {
        // Water: sky/horizon reflection with Fresnel and a subtle animated shimmer.
        float t = gModernParams.w;
        float2 p = wp.xz;
        float nx = 0.070f * sin(p.x * 0.55f + t * 1.30f) + 0.045f * sin((p.x + p.y) * 0.90f - t * 0.80f);
        float nz = 0.070f * cos(p.y * 0.60f + t * 1.10f) + 0.045f * cos((p.x - p.y) * 0.80f + t * 0.70f);
        float3 n = normalize(float3(nx, 1.0f, nz));
        float3 v = normalize(gModernCamera.xyz - wp);
        float3 r = reflect(-v, n);
        r.y = abs(r.y);
        float fres = 0.18f + 0.72f * pow(1.0f - saturate(dot(n, v)), 3.0f);
        float3 env = modernEnvColor(r);
        rgb = lerp(rgb, env, saturate(fres * 0.62f));
        float3 h = normalize(v + normalize(gModernSun.xyz + float3(0.0f, 0.001f, 0.0f)));
        rgb += pow(saturate(dot(n, h)), 90.0f) * 0.45f;
    } else if (gModernParams.z > 0.5f && kind > 1.5f && kind < 2.5f) {
        // First-person weapon: environment sheen on metal plus a specular highlight.
        float3 fn = cross(ddx(wp), ddy(wp));
        float len = length(fn);
        if (len > 1e-8f) {
            float3 n = fn / len;
            float3 v = normalize(gModernCamera.xyz - wp);
            if (dot(n, v) < 0.0f) {
                n = -n;
            }
            float3 r = reflect(-v, n);
            float fres = 0.10f + 0.50f * pow(1.0f - saturate(dot(n, v)), 3.0f);
            float3 env = modernEnvColor(r);
            float lum = dot(rgb, float3(0.299f, 0.587f, 0.114f));
            float metal = saturate(0.35f + 0.65f * (1.0f - lum));
            rgb = lerp(rgb, rgb * 0.55f + env * 0.75f, saturate(fres * 0.60f) * metal);
            float3 h = normalize(v + normalize(gModernSun.xyz + float3(0.0f, 0.001f, 0.0f)));
            rgb += pow(saturate(dot(n, h)), 40.0f) * 0.30f * metal;
        }
    }
    if ((kind < 1.5f || kind > 2.5f) && (gModernMisc.y > 0.001f || gModernMisc.z > 0.001f || gModernMisc.w > 0.001f)) {
        rgb *= gModernMisc.yzw;
    }
    rgb *= modernShadowFactor(wp, distanceFogFactor);
    return rgb;
}

float2 animateSurfaceUv(float2 uv) {
    float kind = gModernSun.w;
    if (kind > 2.5f) {
        float t = gModernParams.w;
        if (kind < 3.5f) {
            // Primary quicksand layer: slow viscous flow + gentle swirling churn.
            uv.x += t * 0.035f + 0.025f * sin(t * 0.85f + uv.y * 6.283185f);
            uv.y += -t * 0.028f + 0.025f * cos(t * 0.72f + uv.x * 6.283185f);
        } else {
            // Secondary quicksand2 layer: counter-churning drift for authentic boiling mud look.
            uv.x += -t * 0.024f + 0.020f * cos(t * 0.65f + uv.y * 6.283185f);
            uv.y += t * 0.032f + 0.020f * sin(t * 0.78f + uv.x * 6.283185f);
        }
    }
    return uv;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, animateSurfaceUv(input.uv));
    float4 outColor = shadeSceneColor(texel, input.color);
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    outColor.rgb = applyModernEffects(outColor.rgb, input.modernWorld, distanceFogFactor);
    outColor.rgb = applySceneFog(outColor.rgb, distanceFogFactor, 0.0f, false);
    outColor.rgb = applyNightVisionTint(outColor.rgb, input.modernWorld);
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
    output.modernWorld = worldPos.xyz;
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

float2 applyBoundaryTerrainHorizonTransition(float distanceFogFactor) {
    // Perspective-aware C2 horizon blend for tight-clip boundary geometry (fogEnd near farClip):
    // maps linear depth progress u in [0, 1] into reciprocal-depth (screen-space linear)
    // progress s = u / (r + (1 - r) * u) where r = z0 / z1, then applies the unique monotonic
    // C2 quintic matching incoming value, slope, and curvature at f = 0.52 while landing at
    // full stock fog (1.0) with zero 1st and 2nd derivatives at f = 0.99 (eliminating Mach-band
    // curvature kinks). Returns (adjustedFogFactor, perceptualLinearBlendWeight) so high-contrast
    // dark-surface-to-bright-fog transitions avoid sRGB gamma darkening near the horizon while
    // keeping f <= 0.52, guarded passes, raw stock farClip < fogEnd, wide-margin passes
    // (farMargin >= 0.25), and non-boundary shaders unchanged.
    if (gBoundaryFlags.z != 0u || gFogParams.z <= 0.5f ||
        !(gFogParams.y > 0.0f) || !(gBoundaryParams.x > 0.0f)) {
        return float2(distanceFogFactor, 0.0f);
    }
    if (!(distanceFogFactor > 0.52f) || distanceFogFactor >= 1.0f) {
        return float2(distanceFogFactor, 0.0f);
    }
    float linearAtFarClip = (gBoundaryParams.x - gFogParams.x) * gFogParams.y;
    if (!(linearAtFarClip >= 0.99999f)) {
        return float2(distanceFogFactor, 0.0f);
    }
    float farMargin = max(0.0f, linearAtFarClip - 1.0f);
    if (farMargin >= 0.25f) {
        return float2(distanceFogFactor, 0.0f);
    }
    float tightClipWeight = 1.0f - smootherstep01(farMargin * 4.0f);
    float u = saturate((distanceFogFactor - 0.52f) / 0.47f);
    float fogSpan = 1.0f / gFogParams.y;
    float z0 = gFogParams.x + 0.52f * fogSpan;
    float z1 = gFogParams.x + 0.99f * fogSpan;
    float r = (z1 > 0.0f && !isinf(z1)) ? clamp(z0 / z1, 0.52f, 1.0f) : 1.0f;
    float s = saturate(u / (r + (1.0f - r) * u));
    float oneMinusS = 1.0f - s;
    float m0 = (0.47f / 0.48f) * r;
    float c0 = 2.0f * m0 * (1.0f - r);
    float b = 3.0f - m0;
    float c = 6.0f - 3.0f * m0 - 0.5f * c0;
    float y = 1.0f - oneMinusS * oneMinusS * oneMinusS * (1.0f + s * (b + c * s));
    float smoothTail = saturate(0.52f + 0.48f * y);
    float blendedFog = lerp(distanceFogFactor, smoothTail, tightClipWeight);
    float perceptualBlend = tightClipWeight * smootherstep01(s);
    return float2(blendedFog, perceptualBlend);
}

float3 applyBoundaryTerrainFog(float3 rgb,
                               float distanceFogFactor,
                               float extraFogFactor,
                               bool forceFog,
                               float perceptualHorizonBlend) {
    float fogFactor = distanceFogFactor;
    if (forceFog) {
        fogFactor = max(fogFactor, extraFogFactor);
    }
    if (gFogParams.z > 0.5f || forceFog) {
        float f = saturate(fogFactor);
        if ((gFlags.w & 1u) != 0u) {
            return rgb * (1.0f - f);
        }
        float3 srgbFogged = lerp(rgb, gFogColor.rgb, f);
        if (perceptualHorizonBlend > 0.0f && f > 0.0f && f < 1.0f) {
            float3 srcClamped = max(rgb, float3(0.0f, 0.0f, 0.0f));
            float3 fogClamped = max(gFogColor.rgb, float3(0.0f, 0.0f, 0.0f));
            float3 linFogged = sqrt(lerp(srcClamped * srcClamped, fogClamped * fogClamped, f));
            return lerp(srgbFogged, linFogged, saturate(perceptualHorizonBlend));
        }
        return srgbFogged;
    }
    return rgb;
}

float4 PSBoundaryScene(BoundaryPSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, animateSurfaceUv(input.uv));
    bool boundaryEnabled = (gBoundaryFlags.x != 0u);
    if (boundaryEnabled) {
        clip(gBoundaryParams.x - input.fogDepth);
    }
    float4 outColor = shadeSceneColor(texel, input.color);
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    float perceptualHorizonBlend = 0.0f;
    if (boundaryEnabled) {
        distanceFogFactor = applyFarClipSeamGuard(distanceFogFactor, input.fogDepth);
        float2 horizonFog = applyBoundaryTerrainHorizonTransition(distanceFogFactor);
        distanceFogFactor = horizonFog.x;
        perceptualHorizonBlend = horizonFog.y;
    }
    float wallOpacity = 0.0f;
    [branch]
    if (boundaryEnabled && distanceFogFactor < 1.0f) {
        wallOpacity = evaluateBoundaryWallOpacity(input.worldXZ, input.fogDepth);
    }
    outColor.rgb = applyModernEffects(outColor.rgb, input.modernWorld, distanceFogFactor);
    outColor.rgb = applyBoundaryTerrainFog(
        outColor.rgb, distanceFogFactor, wallOpacity, boundaryEnabled, perceptualHorizonBlend);
    outColor.rgb = applyNightVisionTint(outColor.rgb, input.modernWorld);
    return outColor;
}
)HLSL"
R"HLSL(
struct WaterDepthSample {
    bool valid;
    bool isBank;
    float ndcDelta;
    float rayDeltaZ;
    float waterStepViewZ;
};

WaterDepthSample sampleWaterShoreOffset(int2 centerCoord,
                                        int2 offset,
                                        int2 minCoord,
                                        int2 maxCoord,
                                        float waterNdcZ,
                                        float2 waterNdcGrad,
                                        float refViewZ) {
    WaterDepthSample s;
    s.valid = false;
    s.isBank = false;
    s.ndcDelta = 0.0f;
    s.rayDeltaZ = 0.0f;
    s.waterStepViewZ = 0.0f;

    int2 coord = centerCoord + offset;
    if (coord.x < minCoord.x || coord.x > maxCoord.x ||
        coord.y < minCoord.y || coord.y > maxCoord.y) {
        return s;
    }
    float terrainNdcZ = gSceneDepth.Load(int3(coord, 0));
    if (terrainNdcZ >= 0.999999f) {
        return s;
    }
    float waterStepNdc = waterNdcGrad.x * (float)offset.x + waterNdcGrad.y * (float)offset.y;
    float sampleWaterNdcZ = waterNdcZ + waterStepNdc;
    if (!(sampleWaterNdcZ > 0.0f && sampleWaterNdcZ < 1.0f)) {
        return s;
    }
    float dSampleWater = (1.0f - sampleWaterNdcZ) + gWaterDepthParams.y;
    float dSampleTerrain = (1.0f - terrainNdcZ) + gWaterDepthParams.y;
    if (!(dSampleWater > 1e-7f) || !(dSampleTerrain > 1e-7f)) {
        return s;
    }

    float ndcDelta = terrainNdcZ - sampleWaterNdcZ;
    float terrainViewZ = gWaterDepthParams.x / dSampleTerrain;
    s.valid = true;
    s.isBank = (ndcDelta < -1.2e-7f);
    s.ndcDelta = ndcDelta;
    s.rayDeltaZ = terrainViewZ * (ndcDelta / dSampleWater);
    s.waterStepViewZ = abs(refViewZ * (waterStepNdc / dSampleWater));
    return s;
}

float evaluateShoreRayDistance(int2 centerCoord,
                               int2 dir,
                               float unitLen,
                               int2 minCoord,
                               int2 maxCoord,
                               float waterNdcZ,
                               float2 waterNdcGrad,
                               float refViewZ,
                               bool hasCenterTerrain,
                               float centerNdcDelta,
                               float centerRayDeltaZ,
                               float baseNegRay,
                               float basePosRay,
                               float maxStepRay,
                               float maxShoreDist) {
    WaterDepthSample s1 = sampleWaterShoreOffset(
        centerCoord, dir, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ);

    bool crossingAtStep1 = s1.valid && s1.isBank;
    WaterDepthSample sBank = s1;
    bool hasWaterSide = false;
    float waterNdcDelta = 0.0f;
    float waterRayDeltaZ = 0.0f;
    float baseDist = 0.0f;
    float bankStepLen = unitLen;
    float bankWaterStepViewZ = s1.waterStepViewZ;

    if (crossingAtStep1) {
        hasWaterSide = hasCenterTerrain;
        waterNdcDelta = centerNdcDelta;
        waterRayDeltaZ = centerRayDeltaZ;
    } else {
        if (unitLen >= maxShoreDist) {
            return maxShoreDist;
        }
        WaterDepthSample s2 = sampleWaterShoreOffset(
            centerCoord, dir * 2, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ);
        if (!(s2.valid && s2.isBank)) {
            return maxShoreDist;
        }
        sBank = s2;
        hasWaterSide = s1.valid && !s1.isBank;
        waterNdcDelta = hasWaterSide ? max(s1.ndcDelta, 0.0f) : 0.0f;
        waterRayDeltaZ = hasWaterSide ? max(s1.rayDeltaZ, 0.0f) : 0.0f;
        baseDist = unitLen;
        bankStepLen = 2.0f * unitLen;
        bankWaterStepViewZ = s2.waterStepViewZ;
    }

    float maxBankNegRay = max(
        min(baseNegRay * bankStepLen, maxStepRay),
        min(bankWaterStepViewZ * 2.5f, maxStepRay));
    if (-sBank.rayDeltaZ > maxBankNegRay) {
        return maxShoreDist;
    }

    float stepWaterViewZ = crossingAtStep1 ? bankWaterStepViewZ : (0.5f * bankWaterStepViewZ);
    float maxWaterPosRay = max(
        min(basePosRay * unitLen, maxStepRay),
        min(stepWaterViewZ * 3.0f, maxStepRay));
    bool waterSideValid = hasWaterSide && (waterRayDeltaZ <= maxWaterPosRay);

    float a = -sBank.ndcDelta;
    float dist = maxShoreDist;
    bool resolved = false;
    if (waterSideValid) {
        float t = waterNdcDelta / (waterNdcDelta + a);
        dist = baseDist + t * unitLen;
        resolved = true;
    }

    [branch]
    if (!waterSideValid || waterNdcDelta > 2.0f * a) {
        int2 bank2Offset = crossingAtStep1 ? (dir * 2) : (dir * 3);
        WaterDepthSample sBank2 = sampleWaterShoreOffset(
            centerCoord, bank2Offset, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ);
        float maxBank2NegRay = max(
            min(baseNegRay * (bankStepLen + unitLen) * 1.5f, refViewZ * 0.50f),
            min(sBank2.waterStepViewZ * 3.0f, refViewZ * 0.50f));
        bool hasBank2 = sBank2.valid && sBank2.isBank && (-sBank2.rayDeltaZ <= maxBank2NegRay);

        if (hasBank2) {
            float b = -sBank2.ndcDelta;
            float bankSlope = b - a;
            if (bankSlope > 1.2e-7f) {
                if (!waterSideValid) {
                    float frac = saturate(a / bankSlope);
                    dist = baseDist + (1.0f - frac) * unitLen;
                    resolved = true;
                } else if (b > 2.0f * a && (waterNdcDelta + a) > 3.0f * bankSlope) {
                    float frac = saturate(a / bankSlope);
                    dist = min(dist, baseDist + (1.0f - frac) * unitLen);
                }
            }
        }
    }
    if (!resolved && crossingAtStep1 && (-sBank.rayDeltaZ <= baseNegRay * 0.75f)) {
        dist = 0.5f * unitLen;
    }

    return dist;
}

float evaluateShoreKnightDistance(int2 centerCoord,
                                  int2 offset,
                                  int2 minCoord,
                                  int2 maxCoord,
                                  float waterNdcZ,
                                  float2 waterNdcGrad,
                                  float refViewZ,
                                  float centerNdcDelta,
                                  float centerRayDeltaZ,
                                  float baseNegRay,
                                  float basePosRay,
                                  float maxStepRay,
                                  float maxShoreDist) {
    WaterDepthSample s = sampleWaterShoreOffset(
        centerCoord, offset, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ);
    if (!(s.valid && s.isBank)) {
        return maxShoreDist;
    }
    float knightLen = 2.23606798f;
    float maxBankNegRay = max(
        min(baseNegRay * knightLen, maxStepRay),
        min(s.waterStepViewZ * 2.5f, maxStepRay));
    float maxCenterPosRay = max(
        min(basePosRay * knightLen, maxStepRay),
        min(s.waterStepViewZ * 3.0f, maxStepRay));
    if (-s.rayDeltaZ > maxBankNegRay || centerRayDeltaZ > maxCenterPosRay) {
        return maxShoreDist;
    }
    float t = centerNdcDelta / (centerNdcDelta - s.ndcDelta);
    return t * knightLen;
}
)HLSL"
R"HLSL(
float evaluateWaterShorelineAlpha(float4 clipPos,
                                  float2 waterNdcGrad,
                                  float waterViewZ) {
    if (gWaterFlags.x == 0u || !(gWaterDepthParams.z > 0.0f) || !(gWaterShoreParams.x > 0.0f)) {
        return 1.0f;
    }
    int2 minCoord = int2((int)gWaterViewportBounds.x, (int)gWaterViewportBounds.y);
    int2 maxCoord = int2((int)gWaterViewportBounds.z, (int)gWaterViewportBounds.w);
    int2 centerCoord = clamp(int2(clipPos.xy), minCoord, maxCoord);

    float waterNdcZ = saturate(clipPos.z);
    float dWater = (1.0f - waterNdcZ) + gWaterDepthParams.y;
    if (!(dWater > 1e-7f)) {
        return 1.0f;
    }
    float refViewZ = gWaterDepthParams.x / dWater;
    if (!(refViewZ > 1e-5f)) {
        refViewZ = max(waterViewZ, 0.0f);
    }

    float centerTerrainNdcZ = gSceneDepth.Load(int3(centerCoord, 0));
    bool hasCenterTerrain = false;
    float centerNdcDelta = 0.0f;
    float centerRayDeltaZ = 0.0f;
    if (centerTerrainNdcZ < 0.999999f) {
        float dCenterTerrain = (1.0f - centerTerrainNdcZ) + gWaterDepthParams.y;
        if (dCenterTerrain > 1e-7f) {
            hasCenterTerrain = true;
            centerNdcDelta = max(centerTerrainNdcZ - waterNdcZ, 0.0f);
            float centerTerrainViewZ = gWaterDepthParams.x / dCenterTerrain;
            centerRayDeltaZ = centerTerrainViewZ * (centerNdcDelta / dWater);
        }
    }

    float fadeDepth = gWaterShoreParams.x;
    float negRayFrac = (gWaterShoreParams.w > 0.0f) ? gWaterShoreParams.w : 0.05f;
    float baseNegRay = max(refViewZ * negRayFrac, min(fadeDepth * 1.5f, refViewZ * 0.15f));
    float basePosRay = max(refViewZ * (negRayFrac * 1.5f), min(fadeDepth * 2.0f, refViewZ * 0.20f));
    float maxStepRay = refViewZ * 0.35f;
    float maxShoreDist = 1.90f;

    float dLeft = evaluateShoreRayDistance(
        centerCoord, int2(-1, 0), 1.0f, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist);
    float dRight = evaluateShoreRayDistance(
        centerCoord, int2(1, 0), 1.0f, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist);
    float dUp = evaluateShoreRayDistance(
        centerCoord, int2(0, -1), 1.0f, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist);
    float dDown = evaluateShoreRayDistance(
        centerCoord, int2(0, 1), 1.0f, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist);

    float dX = min(dLeft, dRight);
    float dY = min(dUp, dDown);
    float minDist = min(dX, dY);
    if (dX < maxShoreDist && dY < maxShoreDist) {
        float invX = 1.0f / max(dX, 1e-4f);
        float invY = 1.0f / max(dY, 1e-4f);
        minDist = min(minDist, rsqrt(invX * invX + invY * invY));
    }

    float diagLen = 1.41421356f;
    minDist = min(minDist, evaluateShoreRayDistance(
        centerCoord, int2(-1, -1), diagLen, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
    minDist = min(minDist, evaluateShoreRayDistance(
        centerCoord, int2(1, -1), diagLen, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
    minDist = min(minDist, evaluateShoreRayDistance(
        centerCoord, int2(-1, 1), diagLen, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
    minDist = min(minDist, evaluateShoreRayDistance(
        centerCoord, int2(1, 1), diagLen, minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
        hasCenterTerrain, centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));

    [branch]
    if (hasCenterTerrain && centerRayDeltaZ <= maxStepRay && minDist > 1e-4f) {
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(-2, -1), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(2, -1), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(-2, 1), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(2, 1), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(-1, -2), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(1, -2), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(-1, 2), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
        minDist = min(minDist, evaluateShoreKnightDistance(
            centerCoord, int2(1, 2), minCoord, maxCoord, waterNdcZ, waterNdcGrad, refViewZ,
            centerNdcDelta, centerRayDeltaZ, baseNegRay, basePosRay, maxStepRay, maxShoreDist));
    }

    if (minDist >= maxShoreDist) {
        return 1.0f;
    }
    float u = saturate(minDist / maxShoreDist);
    float smoothU = u * u * (3.0f - 2.0f * u);
    return saturate(lerp(u, smoothU, 0.35f));
}
)HLSL"
R"HLSL(
float waterAlphaPassMetric(float alpha) {
    if (gWaterFlags.z == 1u) {
        return (alpha >= 0.999f) ? 1.0f : -1.0f;
    }
    if (gWaterFlags.z == 2u) {
        return (alpha > 1e-4f && alpha < 0.999f) ? 1.0f : -1.0f;
    }
    return (alpha > 1e-4f) ? 1.0f : -1.0f;
}

WaterPSInput VSWaterScene(VSInput input) {
    WaterPSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    float4 clipPos = mul(worldPos, gViewProjection);
    output.clipPos = clipPos;
    output.uv = input.uv;
    output.color = input.color;
    output.fogDepth = clipPos.w;
    output.worldPos = worldPos.xyz;
    output.modernWorld = worldPos.xyz;
    return output;
}

float4 PSWaterScene(WaterPSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    float2 waterNdcGrad = float2(ddx_fine(input.clipPos.z), ddy_fine(input.clipPos.z));
    float4 outColor = shadeSceneColor(texel, input.color);
    float shoreAlpha = evaluateWaterShorelineAlpha(
        input.clipPos, waterNdcGrad, input.fogDepth);
    float baseAlpha = (gWaterFlags.w != 0u) ? 1.0f : outColor.a;
    outColor.a = baseAlpha * shoreAlpha;
    clip(waterAlphaPassMetric(outColor.a));
    if (gWaterFlags.z == 1u) {
        outColor.a = 1.0f;
    }
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    outColor.rgb = applyModernEffects(outColor.rgb, input.modernWorld, distanceFogFactor);
    outColor.rgb = applySceneFog(outColor.rgb, distanceFogFactor, 0.0f, false);
    outColor.rgb = applyNightVisionTint(outColor.rgb, input.modernWorld);
    return outColor;
}

float4 PSBoundaryWaterScene(WaterPSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    float2 waterNdcGrad = float2(ddx_fine(input.clipPos.z), ddy_fine(input.clipPos.z));
    bool boundaryEnabled = (gBoundaryFlags.x != 0u);
    if (boundaryEnabled) {
        clip(gBoundaryParams.x - input.fogDepth);
    }
    float4 outColor = shadeSceneColor(texel, input.color);
    float shoreAlpha = evaluateWaterShorelineAlpha(
        input.clipPos, waterNdcGrad, input.fogDepth);
    float baseAlpha = (gWaterFlags.w != 0u) ? 1.0f : outColor.a;
    outColor.a = baseAlpha * shoreAlpha;
    clip(waterAlphaPassMetric(outColor.a));
    if (gWaterFlags.z == 1u) {
        outColor.a = 1.0f;
    }
    float distanceFogFactor = evaluateDistanceFogFactor(input.fogDepth);
    float perceptualHorizonBlend = 0.0f;
    if (boundaryEnabled) {
        distanceFogFactor = applyFarClipSeamGuard(distanceFogFactor, input.fogDepth);
        float2 horizonFog = applyBoundaryTerrainHorizonTransition(distanceFogFactor);
        distanceFogFactor = horizonFog.x;
        perceptualHorizonBlend = horizonFog.y;
    }
    float wallOpacity = 0.0f;
    [branch]
    if (boundaryEnabled && distanceFogFactor < 1.0f) {
        wallOpacity = evaluateBoundaryWallOpacity(input.worldPos.xz, input.fogDepth);
    }
    outColor.rgb = applyModernEffects(outColor.rgb, input.modernWorld, distanceFogFactor);
    outColor.rgb = applyBoundaryTerrainFog(
        outColor.rgb, distanceFogFactor, wallOpacity, boundaryEnabled, perceptualHorizonBlend);
    outColor.rgb = applyNightVisionTint(outColor.rgb, input.modernWorld);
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
    color = applyVisionSky(color);
    return float4(color, 1.0f);
}
)HLSL"
R"HLSL(
cbuffer BoundarySkyboxConstants : register(b4) {
    row_major float4x4 gSkyboxViewProjection;
    float4 gSkyboxHorizonParams; // x = horizonFadeSin in [0, 1], yzw = reserved
};

struct SkyboxVSInput {
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

struct SkyboxPSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float3 worldDir : TEXCOORD1;
};

SkyboxPSInput VSBoundarySkybox(SkyboxVSInput input) {
    SkyboxPSInput output;
    output.clipPos = mul(float4(input.pos, 1.0f), gSkyboxViewProjection);
    output.uv = input.uv;
    output.worldDir = input.pos;
    return output;
}

float4 PSBoundarySkybox(SkyboxPSInput input) : SV_TARGET {
    float dirLenSq = dot(input.worldDir, input.worldDir);
    float dirY = (dirLenSq > 1e-12f) ? (input.worldDir.y * rsqrt(dirLenSq)) : 0.0f;
    float4 texel = gTexture.Sample(gSampler, input.uv);
    float horizonFade = (gSkyboxHorizonParams.x > 0.0f)
        ? smoothstep(0.0f, gSkyboxHorizonParams.x, dirY)
        : ((dirY >= 0.0f) ? 1.0f : 0.0f);
    // Weight skybox faces by both boundary viewFog.blendFactor (gSkyFogColor.w) and horizonFade
    // so open-sky faces stay fully visible away from the boundary (blendFactor == 1), blend
    // smoothly through the boundary transition band, and suppress completely to mandatory
    // boundary fog at/outside the boundary (blendFactor == 0) and at/below the horizon.
    float skyWeight = saturate(gSkyFogColor.w) * horizonFade;
    float3 color = lerp(gSkyFogColor.rgb, texel.rgb, skyWeight);
    color = applyVisionSky(color);
    return float4(color, 1.0f);
}
)HLSL"
R"HLSL(
struct ShadowDepthPSInput {
    float4 clipPos : SV_POSITION;
    float2 uv      : TEXCOORD0;
};

ShadowDepthPSInput VSShadowDepth(VSInput input) {
    ShadowDepthPSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    output.clipPos = mul(worldPos, gLightViewProj);
    output.uv = input.uv;
    return output;
}

void PSShadowDepth(ShadowDepthPSInput input) {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    if (gFlags.z != 0u) {
        clip(texel.a - gFogParams.w);
    }
}
)HLSL";

inline constexpr std::size_t kSceneShaderSourceLength = sizeof(kSceneShaderSource) - 1u;

inline constexpr std::uint32_t kBatchFlagAdditiveBlend = 1u;
// SD3D6Parser::vtable[135]/[136] (0x005131F0..0x005132A0, vt=0x005C4AE4)
// scene RGB tint (0.0f, 1.0f, 0.0f) flag in BatchConstants::flags[3].
inline constexpr std::uint32_t kBatchFlagNightVision = 2u;
// Thermal vision world tint (bit 4) and actor/dinosaur batch marker (bit 8).
inline constexpr std::uint32_t kBatchFlagThermalVision = 4u;
inline constexpr std::uint32_t kBatchFlagActorBatch = 8u;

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

struct alignas(16) WaterShorelineConstants {
    std::array<float, 4> depthParams{};
    std::array<float, 4> viewportBounds{};
    std::array<float, 4> shoreParams{};
    std::array<std::uint32_t, 4> flags{};
};

static_assert(std::is_standard_layout_v<WaterShorelineConstants>, "WaterShorelineConstants must be standard-layout");
static_assert(std::is_trivially_copyable_v<WaterShorelineConstants>, "WaterShorelineConstants must be trivially copyable");
static_assert(sizeof(WaterShorelineConstants) == 64u, "WaterShorelineConstants size must match HLSL cbuffer");
static_assert((sizeof(WaterShorelineConstants) % 16u) == 0u, "WaterShorelineConstants must be 16-byte aligned");
static_assert(offsetof(WaterShorelineConstants, depthParams) == 0u, "WaterShorelineConstants depthParams offset");
static_assert(offsetof(WaterShorelineConstants, viewportBounds) == 16u, "WaterShorelineConstants viewportBounds offset");
static_assert(offsetof(WaterShorelineConstants, shoreParams) == 32u, "WaterShorelineConstants shoreParams offset");
static_assert(offsetof(WaterShorelineConstants, flags) == 48u, "WaterShorelineConstants flags offset");

struct alignas(16) BoundarySkyboxConstants {
    Matrix viewProjection{};
    std::array<float, 4> horizonParams{}; // x = horizonFadeSin in [0, 1], yzw = reserved
};

static_assert(std::is_standard_layout_v<BoundarySkyboxConstants>, "BoundarySkyboxConstants must be standard-layout");
static_assert(std::is_trivially_copyable_v<BoundarySkyboxConstants>, "BoundarySkyboxConstants must be trivially copyable");
static_assert(sizeof(BoundarySkyboxConstants) == 80u, "BoundarySkyboxConstants size must match HLSL cbuffer");
static_assert((sizeof(BoundarySkyboxConstants) % 16u) == 0u, "BoundarySkyboxConstants must be 16-byte aligned");
static_assert(offsetof(BoundarySkyboxConstants, viewProjection) == 0u, "BoundarySkyboxConstants viewProjection offset");
static_assert(offsetof(BoundarySkyboxConstants, horizonParams) == 64u, "BoundarySkyboxConstants horizonParams offset");

} // namespace d3d11
} // namespace pp
