#pragma once

#include "core/field_session.hpp"
#include "core/scene.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pp {

// Batch-builder options for ground-projected blood-drop decals emitted by
// SDinosaur::vtable[42] (0x0044F08A..0x0044F148, vt=0x005C1EA4) -> 0x004500F7.
// Verified in _local_disasm/helium_extra3.txt, helium_extra14.txt, helium_extra15.txt
// and implemented in core/wildlife.hpp (computeBloodDropSpawnScale / computeBloodDropJitterOffset):
//   - vt42 passes scale = (actor->scale * bloodDropScale) * rand_range(0.8, 1.2)
//     (0x0044F11F..0x0044F148; 0x3FE99999A0000000 = 0.8, 0x3FF3333340000000 = 1.2).
//   - 0x0042C8E0..0x0042C906 confirmed symmetric rand_range(-range, +range).
//   - 0x004500F7 adds 0x0042C8E0(1.0) jitter to X and Y (0x00450133..0x0045016C),
//     applied to FieldBloodDropEvent::position X/Z in core/field_session.hpp.
//   - When arg0 == 0.0f (0x00450183..0x004501BD), 0x004500F7 computes
//     u = rand_range(0.5, 1.0); scale = u * u * 2.0 + 1.0 (range [1.5, 3.0], f64[0x5C0EE0] = 1.0).
//   - 0x004501C5..0x00450244 spawns 3 drops in a rand_range(-1.0, +1.0) X/Z random walk,
//     calling 0x0046DF34("Markings-Blood--24-0", x, z, y, scale, 0, 1, 0).
//   - 0x0046DFA2 caps shared world decals per cell at 60 (0x3c), evicting the oldest entry.
// The quad geometry/tint parameters below remain placeholders pending decal mesh layout parity.
struct BloodDropDecalBatchOptions {
    // PLACEHOLDER: pending PrimalPrey.exe parity (0x004500F7 ground lift offset).
    float yOffset = 0.03f;
    // PLACEHOLDER: pending PrimalPrey.exe parity (0x004500F7 base quad half-extent).
    float baseHalfExtent = 0.5f;
    // PLACEHOLDER: pending PrimalPrey.exe parity (0x004500F7 blood decal RGB tint/texture).
    std::array<std::uint8_t, 3> color{180u, 18u, 18u};
    // PLACEHOLDER: pending PrimalPrey.exe parity (0x004500F7 blood decal alpha).
    std::uint8_t alpha = 220u;
    TextureRef texture{};
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    bool enableDepthTest = true;
};

// Builds a single indexed DrawBatch containing one horizontal quad per valid
// FieldBloodDropEvent (finite position, finite positive scale).
// Returns false and leaves `out` cleared when no valid decals are emitted.
inline bool buildBloodDropDecalBatch(const std::vector<FieldBloodDropEvent>& decals,
                                     const BloodDropDecalBatchOptions& options,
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
    for (const FieldBloodDropEvent& drop : decals) {
        if (!std::isfinite(drop.position.x) || !std::isfinite(drop.position.y) ||
            !std::isfinite(drop.position.z) || !std::isfinite(drop.scale) ||
            !(drop.scale > 0.0f)) {
            continue;
        }
        const float half = options.baseHalfExtent * drop.scale;
        if (!std::isfinite(half) || !(half > 0.0f)) {
            continue;
        }
        const float y = drop.position.y + options.yOffset;
        if (!std::isfinite(y)) {
            continue;
        }

        const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
        const Point p0{drop.position.x - half, y, drop.position.z - half};
        const Point p1{drop.position.x + half, y, drop.position.z - half};
        const Point p2{drop.position.x + half, y, drop.position.z + half};
        const Point p3{drop.position.x - half, y, drop.position.z + half};

        out.vertices.push_back(SceneVertex{p0, 0.0f, 0.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p1, 1.0f, 0.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p2, 1.0f, 1.0f, options.color, options.alpha});
        out.vertices.push_back(SceneVertex{p3, 0.0f, 1.0f, options.color, options.alpha});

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
