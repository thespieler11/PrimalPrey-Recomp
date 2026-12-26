#pragma once

#include "core/field_session.hpp"
#include "core/scene.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <functional>
#include <vector>

namespace pp {

// Maps a DinosaurSpecies to its exact stock footprint STX corpus label.
// Derived from H:\PP-scratch\native\verify-1215\stx (0034..0043-footprint_*.stx)
// and verified against original binary 0x00450649..0x00450685
// (format string 0x005F2D5C: "Overlays-footprint_%s--24-0" -> decal spawner 0x0046DF34).
// Note stock spellings: "footprint_styrachosaurus.stx" and "footprint_iguanadon.stx".
// Quetzalcoatlus is a flyer (Dinosaurs.sss FootSound00 = "none") and has no footprint STX.
inline constexpr const char* footprintTextureLabelForSpecies(DinosaurSpecies species) noexcept {
    switch (species) {
        case DinosaurSpecies::Gastonia:       return "footprint_gastonia.stx";
        case DinosaurSpecies::Utahraptor:     return "footprint_utahraptor.stx";
        case DinosaurSpecies::Styracosaurus:  return "footprint_styrachosaurus.stx";
        case DinosaurSpecies::Iguanodon:      return "footprint_iguanadon.stx";
        case DinosaurSpecies::Troodon:        return "footprint_troodon.stx";
        case DinosaurSpecies::Triceratops:    return "footprint_triceratops.stx";
        case DinosaurSpecies::Lambeosaurus:   return "footprint_lambeosaurus.stx";
        case DinosaurSpecies::TRex:           return "footprint_trex.stx";
        case DinosaurSpecies::Quetzalcoatlus:
        case DinosaurSpecies::Unknown:        break;
    }
    return nullptr;
}

// Inverse mapping from a lowercased corpus STX indexLabel to DinosaurSpecies.
// Returns DinosaurSpecies::Unknown for non-species textures (e.g. footprint_hunter.stx,
// footprint_raptor.stx, or unrelated textures).
inline DinosaurSpecies speciesFromFootprintTextureLabel(std::string_view lowerLabel) noexcept {
    if (lowerLabel == "footprint_gastonia.stx")       return DinosaurSpecies::Gastonia;
    if (lowerLabel == "footprint_utahraptor.stx")     return DinosaurSpecies::Utahraptor;
    if (lowerLabel == "footprint_styrachosaurus.stx") return DinosaurSpecies::Styracosaurus;
    if (lowerLabel == "footprint_iguanadon.stx")      return DinosaurSpecies::Iguanodon;
    if (lowerLabel == "footprint_troodon.stx")        return DinosaurSpecies::Troodon;
    if (lowerLabel == "footprint_triceratops.stx")    return DinosaurSpecies::Triceratops;
    if (lowerLabel == "footprint_lambeosaurus.stx")   return DinosaurSpecies::Lambeosaurus;
    if (lowerLabel == "footprint_trex.stx")           return DinosaurSpecies::TRex;
    return DinosaurSpecies::Unknown;
}

inline constexpr const char* kHunterFootprintTextureLabel = "footprint_hunter.stx";

inline bool isHunterFootprintTextureLabel(std::string_view lowerLabel) noexcept {
    return lowerLabel == kHunterFootprintTextureLabel;
}

inline constexpr std::size_t kMaxDinosaurSpeciesSlot = 11u;

inline std::size_t footprintSpeciesSlot(DinosaurSpecies species) noexcept {
    const std::size_t idx = static_cast<std::size_t>(species);
    return (idx < kMaxDinosaurSpeciesSlot) ? idx : 0u;
}

// Batch-builder options for ground-projected footprint decals driven by
// Dinosaurs.sss FootPrintScale (100 = full size) and stock footprint_*.stx textures.
// Verified in _local_disasm/helium_extra15.txt:
//   - 0x00450649..0x00450685 formats 0x005F2D5C ("Overlays-footprint_%s--24-0") and
//     calls shared decal spawner 0x0046DF34 with (x, z, yaw, scale, 0, 3, 0).
//   - 0x0045068A..0x004506B2 increments footprint counter [this+0x350] and compares < 3.
//   - 0x0046DFA2 caps shared world decals per cell at 60 (0x3c), evicting the oldest entry.
// The quad geometry/tint parameters below remain placeholders pending decal mesh layout parity.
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
    // Maximum world half-extent cap so large FootPrintScale species (e.g. TRex 750)
    // stay realistic and hug terrain slopes cleanly instead of spanning meters of air.
    float maxHalfExtent = 1.35f;
    // Optional terrain height sampler (x, z) -> outGroundY; when provided, each of the
    // 4 footprint quad corners is projected individually onto the terrain surface.
    std::function<bool(float, float, float&)> sampleGroundY{};
};

// Builds a single indexed DrawBatch containing one yaw-oriented horizontal quad per
// valid FieldFootprintEvent (finite position, finite yawRad, finite positive scale).
// If `filterBySpecies` is true, only decals whose `species` equals `speciesFilter` are emitted.
// Yaw matches core convention: yaw = 0 faces +Z, +yaw turns +Z toward +X.
// Left footprints mirror U horizontally (u0=1, u1=0).
// Returns false and leaves `out` cleared when no valid decals are emitted.
inline bool buildFootprintDecalBatchFiltered(const std::vector<FieldFootprintEvent>& decals,
                                             const FootprintDecalBatchOptions& options,
                                             bool filterBySpecies,
                                             DinosaurSpecies speciesFilter,
                                             bool filterHunterOnly,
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
        if (filterHunterOnly) {
            if (!fp.isHunter) {
                continue;
            }
        } else if (filterBySpecies) {
            if (fp.isHunter || fp.species != speciesFilter) {
                continue;
            }
        }
        if (!std::isfinite(fp.position.x) || !std::isfinite(fp.position.y) ||
            !std::isfinite(fp.position.z) || !std::isfinite(fp.yawRad) ||
            !std::isfinite(fp.scale) || !(fp.scale > 0.0f)) {
            continue;
        }
        float half = options.baseHalfExtent * fp.scale;
        if (std::isfinite(options.maxHalfExtent) && options.maxHalfExtent > 0.0f &&
            half > options.maxHalfExtent) {
            half = options.maxHalfExtent;
        }
        if (!std::isfinite(half) || !(half > 0.0f)) {
            continue;
        }
        const float baseY = fp.position.y + options.yOffset;
        if (!std::isfinite(baseY)) {
            continue;
        }

        const float sy = std::sin(fp.yawRad);
        const float cy = std::cos(fp.yawRad);
        // Forward = (sin(yaw), 0, cos(yaw)), Right = (cos(yaw), 0, -sin(yaw)).
        const float fx = sy * half;
        const float fz = cy * half;
        const float rx = cy * half;
        const float rz = -sy * half;

        const float cx[4] = {
            fp.position.x - rx - fx,
            fp.position.x + rx - fx,
            fp.position.x + rx + fx,
            fp.position.x - rx + fx,
        };
        const float cz[4] = {
            fp.position.z - rz - fz,
            fp.position.z + rz - fz,
            fp.position.z + rz + fz,
            fp.position.z - rz + fz,
        };
        float cyArr[4] = {baseY, baseY, baseY, baseY};
        for (std::size_t ci = 0u; ci < 4u; ++ci) {
            float sampledGround = 0.0f;
            if (options.sampleGroundY && options.sampleGroundY(cx[ci], cz[ci], sampledGround) &&
                std::isfinite(sampledGround)) {
                cyArr[ci] = sampledGround + options.yOffset;
            } else if (fp.hasCornerHeights && std::isfinite(fp.cornerGroundY[ci])) {
                cyArr[ci] = fp.cornerGroundY[ci] + options.yOffset;
            }
        }

        const float uLeft = fp.leftFoot ? 1.0f : 0.0f;
        const float uRight = fp.leftFoot ? 0.0f : 1.0f;

        const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
        const Point p0{cx[0], cyArr[0], cz[0]};
        const Point p1{cx[1], cyArr[1], cz[1]};
        const Point p2{cx[2], cyArr[2], cz[2]};
        const Point p3{cx[3], cyArr[3], cz[3]};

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

inline bool buildFootprintDecalBatch(const std::vector<FieldFootprintEvent>& decals,
                                     const FootprintDecalBatchOptions& options,
                                     DrawBatch& out) {
    return buildFootprintDecalBatchFiltered(
        decals, options, false, DinosaurSpecies::Unknown, false, out);
}

inline bool buildFootprintDecalBatchForSpecies(const std::vector<FieldFootprintEvent>& decals,
                                               DinosaurSpecies species,
                                               const FootprintDecalBatchOptions& options,
                                               DrawBatch& out) {
    return buildFootprintDecalBatchFiltered(
        decals, options, true, species, false, out);
}

inline bool buildHunterFootprintDecalBatch(const std::vector<FieldFootprintEvent>& decals,
                                           const FootprintDecalBatchOptions& options,
                                           DrawBatch& out) {
    return buildFootprintDecalBatchFiltered(
        decals, options, false, DinosaurSpecies::Unknown, true, out);
}

} // namespace pp
