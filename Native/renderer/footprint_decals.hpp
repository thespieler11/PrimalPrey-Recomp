#pragma once

#include "core/field_session.hpp"
#include "core/scene.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pp {

// Batch-builder options for ground-projected footprint decals driven by
// Dinosaurs.sss FootPrintScale (100 = full size) and stock footprint_*.stx textures.
// Exact exe footprint decal spawner VA is not yet in _local_disasm/.
struct FootprintDecalBatchOptions {
    // PLACEHOLDER: pending PrimalPrey.exe parity (ground lift offset).
    float yOffset = 0.025f;
    // PLACEHOLDER: pending PrimalPrey.exe parity (base quad half-extent).
    float baseHalfExtent = 0.45f;
    // PLACEHOLDER: pending PrimalPrey.exe parity (footprint decal RGB tint).
    std::array<std::uint8_t, 3> color{255u, 255u, 255u};
    // PLACEHOLDER: pending PrimalPrey.exe parity (footprint decal alpha).
    std::uint8_t alpha = 200u;
    TextureRef texture{};
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    bool enableDepthTest = true;
};

// Builds a single indexed DrawBatch containing one yaw-oriented horizontal quad per
// valid FieldFootprintEvent (finite position, finite yawRad, finite positive scale).
// Yaw matches core convention: yaw = 0 faces +Z, +yaw turns +Z toward +X.
// Left footprints mirror U horizontally (u0=1, u1=0).
// Returns false and leaves `out` cleared when no valid decals are emitted.
inline bool buildFootprintDecalBatch(const std::vector<FieldFootprintEvent>& decals,
                                     const FootprintDecalBatchOptions& options,
                                     DrawBatch& out) {
    out = DrawBatch{};
    if (decals.empty()) {
        return false;
    }
    if (!std::isfinite(options.yOffset) || !std::isfinite(options.baseHalfExtent) ||
        !(options.baseHalfExtent > 0.0f)) {
        return false;
    }

    out.source = BatchSourceKind::Custom;
    out.world = identityMatrix();
    out.viewProjection = options.viewProjection;
    out.fog = options.fog;
    out.texture = options.texture;
    out.state.addressU = AddressMode::Clamp;
    out.state.addressV = AddressMode::Clamp;
    out.state.filter = FilterMode::Linear;
    out.state.alpha = AlphaMode::AlphaBlend;
    out.state.depth = options.enableDepthTest ? DepthMode::ReadOnly : DepthMode::Disabled;
    out.state.cull = CullMode::None;
    out.state.frontCounterClockwise = false;
    out.state.colorOrder = ColorChannelOrder::Rgb;
    out.state.vertexColor = VertexColorMode::ModulateRgba;

    out.vertices.reserve(decals.size() * 4u);
    out.indices.reserve(decals.size() * 6u);

    std::size_t emitted = 0u;
    for (const FieldFootprintEvent& fp : decals) {
        if (!std::isfinite(fp.position.x) || !std::isfinite(fp.position.y) ||
            !std::isfinite(fp.position.z) || !std::isfinite(fp.yawRad) ||
            !std::isfinite(fp.scale) || !(fp.scale > 0.0f)) {
            continue;
        }
        const float half = options.baseHalfExtent * fp.scale;
        if (!std::isfinite(half) || !(half > 0.0f)) {
            continue;
        }
        const float y = fp.position.y + options.yOffset;
        if (!std::isfinite(y)) {
            continue;
        }

        const float sy = std::sin(fp.yawRad);
        const float cy = std::cos(fp.yawRad);
        // Forward = (sin(yaw), 0, cos(yaw)), Right = (cos(yaw), 0, -sin(yaw)).
        const float fx = sy * half;
        const float fz = cy * half;
        const float rx = cy * half;
        const float rz = -sy * half;

        const float uLeft = fp.leftFoot ? 1.0f : 0.0f;
        const float uRight = fp.leftFoot ? 0.0f : 1.0f;

        const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
        const Point p0{fp.position.x - rx - fx, y, fp.position.z - rz - fz};
        const Point p1{fp.position.x + rx - fx, y, fp.position.z + rz - fz};
        const Point p2{fp.position.x + rx + fx, y, fp.position.z + rz + fz};
        const Point p3{fp.position.x - rx + fx, y, fp.position.z - rz + fz};

        out.vertices.push_back(SceneVertex{p0, uLeft, 1.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p1, uRight, 1.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p2, uRight, 0.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p3, uLeft, 0.0f, options.color, options.alpha});

        out.indices.push_back(base + 0u);
        out.indices.push_back(base + 1u);
        out.indices.push_back(base + 2u);
        out.indices.push_back(base + 0u);
        out.indices.push_back(base + 2u);
        out.indices.push_back(base + 3u);
        ++emitted;
    }

    if (emitted == 0u) {
        out = DrawBatch{};
        return false;
    }
    return true;
}

} // namespace pp
