#include "core/scene.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <type_traits>

namespace pp {
static_assert(std::is_standard_layout_v<SceneVertex>, "SceneVertex must be standard-layout");
static_assert(std::is_trivially_copyable_v<SceneVertex>, "SceneVertex must be trivially copyable");
static_assert(sizeof(SceneVertex) == 24, "SceneVertex must be packed at 24 bytes");
static_assert(offsetof(SceneVertex, position) == 0, "SceneVertex position offset");
static_assert(offsetof(SceneVertex, u) == 12, "SceneVertex UV offset");
static_assert(offsetof(SceneVertex, color) == 20, "SceneVertex color offset");
static_assert(offsetof(SceneVertex, alpha) == 23, "SceneVertex alpha offset");

namespace {
constexpr std::uint32_t kInvalidVertex = std::numeric_limits<std::uint32_t>::max();

std::uint32_t floatBits(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

bool isFinitePoint(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

bool isOutOfUnitUv(float u, float v) noexcept {
    return u < 0.f || u > 1.f || v < 0.f || v > 1.f;
}

bool isBlendedAlpha(AlphaMode mode) noexcept {
    return mode == AlphaMode::AlphaBlend || mode == AlphaMode::AlphaTestAndBlend;
}

bool isValidMissingPolicy(MissingMaterialPolicy policy) noexcept {
    return policy == MissingMaterialPolicy::Reject ||
           policy == MissingMaterialPolicy::Skip ||
           policy == MissingMaterialPolicy::AllowUnbound;
}

bool isValidGrouping(BatchGrouping grouping) noexcept {
    return grouping == BatchGrouping::ByLayerAndMaterial ||
           grouping == BatchGrouping::PreserveFaceOrder;
}

bool sameVertexAttributes(const SceneVertex& a, const SceneVertex& b) noexcept {
    return floatBits(a.u) == floatBits(b.u) &&
           floatBits(a.v) == floatBits(b.v) &&
           a.color == b.color &&
           a.alpha == b.alpha;
}

// Reuses vertices only when original vertex ID and all corner attributes match bit-for-bit.
// Preserves UV/color/alpha seams and hard geometry boundaries with zero per-face allocations.
class BatchVertexTable {
public:
    explicit BatchVertexTable(std::size_t sourceVertexCount)
        : head_(sourceVertexCount, kInvalidVertex) {}

    void beginBatch(std::size_t expectedCorners) {
        for (std::uint32_t src : touched_) {
            head_[src] = kInvalidVertex;
        }
        touched_.clear();
        next_.clear();
        if (next_.capacity() < expectedCorners) {
            next_.reserve(expectedCorners);
        }
    }

    std::uint32_t emitCorner(DrawBatch& batch, std::uint32_t sourceVertex, const SceneVertex& corner) {
        std::uint32_t existing = head_[sourceVertex];
        while (existing != kInvalidVertex) {
            if (sameVertexAttributes(batch.vertices[existing], corner)) {
                return existing;
            }
            existing = next_[existing];
        }
        require(batch.vertices.size() < static_cast<std::size_t>(kInvalidVertex),
                "batch vertex count overflow");
        const auto index = static_cast<std::uint32_t>(batch.vertices.size());
        batch.vertices.push_back(corner);
        batch.sourceVertexIndices.push_back(sourceVertex);
        next_.push_back(head_[sourceVertex]);
        if (head_[sourceVertex] == kInvalidVertex) {
            touched_.push_back(sourceVertex);
        }
        head_[sourceVertex] = index;
        return index;
    }

private:
    std::vector<std::uint32_t> head_;
    std::vector<std::uint32_t> next_;
    std::vector<std::uint32_t> touched_;
};

struct ResolvedMaterial {
    bool skip = false;
    std::optional<std::uint32_t> sourceMaterialId;
    TextureRef texture{};
    DrawState state{};
};

struct ZoneLayerWorkItem {
    std::uint32_t layerOrdinal = 0;
    std::uint32_t textureId = 0;
    std::uint32_t faceIndex = 0;
    std::uint32_t inputOrder = 0;
    bool blended = false;
};

DrawBatch makeEmptyBatch(BatchSourceKind source, std::uint32_t materialGroup,
                         std::uint32_t layerOrdinal,
                         std::optional<std::uint32_t> sourceMaterialId,
                         const TextureRef& texture, const Matrix& world,
                         const Matrix& viewProjection, const FogParams& fog,
                         const DrawState& state, std::size_t triangleCount) {
    DrawBatch batch{};
    batch.source = source;
    batch.materialGroup = materialGroup;
    batch.layerOrdinal = layerOrdinal;
    batch.sourceMaterialId = sourceMaterialId;
    batch.texture = texture;
    batch.world = world;
    batch.viewProjection = viewProjection;
    batch.fog = fog;
    batch.state = state;
    batch.indices.reserve(triangleCount * 3u);
    batch.sourceFaceIndices.reserve(triangleCount);
    batch.vertices.reserve(triangleCount * 3u);
    batch.sourceVertexIndices.reserve(triangleCount * 3u);
    return batch;
}
} // namespace

void validateMatrix(const Matrix& matrix, const char* msg) {
    for (const auto& row : matrix) {
        for (float value : row) {
            require(std::isfinite(value), msg);
        }
    }
}

void validateViewport(const Viewport& viewport) {
    require(std::isfinite(viewport.x) && std::isfinite(viewport.y) &&
            std::isfinite(viewport.width) && std::isfinite(viewport.height) &&
            std::isfinite(viewport.minDepth) && std::isfinite(viewport.maxDepth),
            "non-finite viewport");
    require(viewport.width > 0.f && viewport.height > 0.f, "viewport dimensions must be positive");
    require(viewport.minDepth >= 0.f && viewport.maxDepth <= 1.f &&
            viewport.minDepth <= viewport.maxDepth, "invalid viewport depth range");
}

void validateFog(const FogParams& fog) {
    require(std::isfinite(fog.start) && std::isfinite(fog.end), "non-finite fog distance");
    for (float channel : fog.color) {
        require(std::isfinite(channel) && channel >= 0.f && channel <= 1.f, "invalid fog color");
    }
    if (fog.enabled) {
        require(fog.end > fog.start, "fog end must exceed fog start");
        const float range = fog.end - fog.start;
        require(std::isfinite(range) && range > 0.f, "fog distance range must be finite and positive");
        const float invRange = 1.f / range;
        require(std::isfinite(invRange) && invRange > 0.f, "fog inverse range must be finite and positive");
    }
}

void validateDrawState(const DrawState& state) {
    require(state.addressU == AddressMode::Wrap || state.addressU == AddressMode::Clamp,
            "invalid U address mode");
    require(state.addressV == AddressMode::Wrap || state.addressV == AddressMode::Clamp,
            "invalid V address mode");
    require(state.filter == FilterMode::Point || state.filter == FilterMode::Linear,
            "invalid filter mode");
    require(state.alpha == AlphaMode::Opaque || state.alpha == AlphaMode::AlphaBlend ||
            state.alpha == AlphaMode::AlphaTest || state.alpha == AlphaMode::AlphaTestAndBlend,
            "invalid alpha mode");
    require(std::isfinite(state.alphaReference) &&
            state.alphaReference >= 0.f && state.alphaReference <= 1.f,
            "invalid alpha reference");
    require(state.depth == DepthMode::ReadWrite || state.depth == DepthMode::ReadOnly ||
            state.depth == DepthMode::Disabled,
            "invalid depth mode");
    require(state.cull == CullMode::None || state.cull == CullMode::Back ||
            state.cull == CullMode::Front,
            "invalid cull mode");
    require(state.colorOrder == ColorChannelOrder::Rgb || state.colorOrder == ColorChannelOrder::Bgr,
            "invalid color channel order");
    require(state.vertexColor == VertexColorMode::Ignore ||
            state.vertexColor == VertexColorMode::ModulateRgb ||
            state.vertexColor == VertexColorMode::ModulateRgba ||
            state.vertexColor == VertexColorMode::AlphaOnly,
            "invalid vertex color mode");
}

void validateDrawBatch(const DrawBatch& batch, bool requireBoundTexture) {
    validateMatrix(batch.world, "non-finite world matrix");
    validateMatrix(batch.viewProjection, "non-finite viewProjection matrix");
    validateFog(batch.fog);
    validateDrawState(batch.state);
    if (requireBoundTexture) {
        require(batch.texture.bound, "unbound texture in draw batch");
    }
    require(!batch.vertices.empty() && !batch.indices.empty(), "empty draw batch geometry");
    require((batch.indices.size() % 3u) == 0u, "draw batch index count must be a multiple of 3");
    require(batch.sourceVertexIndices.empty() ||
            batch.sourceVertexIndices.size() == batch.vertices.size(),
            "draw batch sourceVertexIndices size mismatch");
    require(batch.sourceFaceIndices.empty() ||
            batch.sourceFaceIndices.size() == batch.indices.size() / 3u,
            "draw batch sourceFaceIndices size mismatch");
    for (const auto& vertex : batch.vertices) {
        require(isFinitePoint(vertex.position), "non-finite vertex position");
        require(std::isfinite(vertex.u) && std::isfinite(vertex.v), "non-finite vertex UV");
    }
    for (std::uint32_t index : batch.indices) {
        require(index < batch.vertices.size(), "draw batch index out of range");
    }
}

SceneBatchList buildModelScene(const Model& model, const ModelSceneOptions& options) {
    validateMatrix(options.world, "non-finite model world matrix");
    validateMatrix(options.viewProjection, "non-finite model viewProjection matrix");
    validateFog(options.fog);
    validateDrawState(options.defaultState);
    require(isValidMissingPolicy(options.missingMaterial), "invalid missing material policy");
    require(options.frameIndex < model.frames.size(), "model frame index out of range");

    const std::size_t groupCount = model.groupskins.size();
    require(options.groupVisible.empty() || options.groupVisible.size() == groupCount,
            "model groupVisible size mismatch");
    require(options.groupSkinIndex.empty() || options.groupSkinIndex.size() == groupCount,
            "model groupSkinIndex size mismatch");
    require(options.materialBindings.empty() ||
            options.materialBindings.size() == model.textures.size(),
            "model materialBindings size mismatch");
    for (const auto& binding : options.materialBindings) {
        if (binding.has_value()) {
            validateDrawState(binding->state);
        }
    }

    const auto& frame = model.frames[options.frameIndex];
    SceneBatchList result{};
    result.stats.inputFaces = model.faces.size();
    if (model.faces.empty()) {
        return result;
    }
    require(groupCount > 0u, "model has faces without material groups");

    // Validate all face references and floats before emitting any geometry.
    std::vector<std::size_t> groupFaceCounts(groupCount, 0u);
    for (const auto& face : model.faces) {
        require(face.group < groupCount, "model face group out of range");
        for (unsigned corner = 0; corner < 3u; ++corner) {
            require(face.idx[corner] < frame.size(), "model vertex index out of range");
            require(isFinitePoint(frame[face.idx[corner]]), "non-finite model vertex position");
            require(std::isfinite(face.uv[2u * corner]) && std::isfinite(face.uv[2u * corner + 1u]),
                    "non-finite model UV");
        }
        const bool visible = options.groupVisible.empty() || options.groupVisible[face.group];
        if (!visible) {
            ++result.stats.skippedInvisibleFaces;
            continue;
        }
        ++groupFaceCounts[face.group];
    }

    // Resolve each visible group's material binding explicitly.
    std::vector<ResolvedMaterial> resolvedGroups(groupCount);
    for (std::size_t g = 0; g < groupCount; ++g) {
        if (groupFaceCounts[g] == 0u) {
            continue;
        }
        const auto& skins = model.groupskins[g];
        ResolvedMaterial resolved{};
        resolved.state = options.defaultState;
        if (!skins.empty()) {
            const std::size_t skinIdx = options.groupSkinIndex.empty() ? 0u : options.groupSkinIndex[g];
            require(skinIdx < skins.size(), "model group skin index out of range");
            const unsigned materialId = skins[skinIdx].first;
            require(materialId < model.textures.size(), "model material index out of range");
            resolved.sourceMaterialId = static_cast<std::uint32_t>(materialId);
            const bool hasBinding = !options.materialBindings.empty() &&
                                    options.materialBindings[materialId].has_value() &&
                                    options.materialBindings[materialId]->texture.bound;
            if (hasBinding) {
                const auto& binding = *options.materialBindings[materialId];
                resolved.texture = binding.texture;
                if (resolved.texture.name.empty()) {
                    resolved.texture.name = model.textures[materialId];
                }
                resolved.state = binding.state;
            } else if (options.missingMaterial == MissingMaterialPolicy::Reject) {
                require(false, "missing model material binding");
            } else if (options.missingMaterial == MissingMaterialPolicy::Skip) {
                resolved.skip = true;
            } else {
                resolved.texture = TextureRef{static_cast<std::uint32_t>(materialId), false,
                                              model.textures[materialId]};
            }
        } else {
            if (options.missingMaterial == MissingMaterialPolicy::Reject) {
                require(false, "model group has no material");
            } else if (options.missingMaterial == MissingMaterialPolicy::Skip) {
                resolved.skip = true;
            } else {
                resolved.texture = TextureRef{0u, false, {}};
            }
        }
        resolvedGroups[g] = std::move(resolved);
    }

    // Bucket face indices per group without per-face allocations.
    std::vector<std::size_t> groupOffsets(groupCount + 1u, 0u);
    for (std::size_t g = 0; g < groupCount; ++g) {
        const std::size_t count = resolvedGroups[g].skip ? 0u : groupFaceCounts[g];
        groupOffsets[g + 1u] = groupOffsets[g] + count;
        if (resolvedGroups[g].skip) {
            result.stats.skippedUnboundPrimitives += groupFaceCounts[g];
        }
    }
    std::vector<std::uint32_t> groupedFaces(groupOffsets[groupCount]);
    std::vector<std::size_t> writePos = groupOffsets;
    for (std::size_t f = 0; f < model.faces.size(); ++f) {
        const unsigned g = model.faces[f].group;
        if (groupFaceCounts[g] == 0u || resolvedGroups[g].skip) {
            continue;
        }
        groupedFaces[writePos[g]++] = static_cast<std::uint32_t>(f);
    }

    BatchVertexTable table(frame.size());
    for (std::size_t g = 0; g < groupCount; ++g) {
        const std::size_t begin = groupOffsets[g];
        const std::size_t end = groupOffsets[g + 1u];
        if (begin == end) {
            continue;
        }
        const std::size_t triCount = end - begin;
        DrawBatch batch = makeEmptyBatch(
            BatchSourceKind::Model, static_cast<std::uint32_t>(g), 0u,
            resolvedGroups[g].sourceMaterialId, resolvedGroups[g].texture,
            options.world, options.viewProjection, options.fog,
            resolvedGroups[g].state, triCount);
        table.beginBatch(triCount * 3u);
        for (std::size_t i = begin; i < end; ++i) {
            const std::uint32_t faceIndex = groupedFaces[i];
            const Face& face = model.faces[faceIndex];
            for (unsigned corner = 0; corner < 3u; ++corner) {
                const auto srcVertex = static_cast<std::uint32_t>(face.idx[corner]);
                const float u = face.uv[2u * corner];
                const float v = face.uv[2u * corner + 1u];
                if (isOutOfUnitUv(u, v)) {
                    ++result.stats.outOfUnitUvCorners;
                }
                const SceneVertex vertex{frame[srcVertex], u, v, {255u, 255u, 255u}, 255u};
                batch.indices.push_back(table.emitCorner(batch, srcVertex, vertex));
            }
            batch.sourceFaceIndices.push_back(faceIndex);
        }
        result.stats.emittedTriangles += triCount;
        result.stats.emittedVertices += batch.vertices.size();
        result.batches.push_back(std::move(batch));
    }
    return result;
}

SceneBatchList buildZoneScene(const ZoneMap& map, const ZoneSceneOptions& options) {
    validateMatrix(options.world, "non-finite zone world matrix");
    validateMatrix(options.viewProjection, "non-finite zone viewProjection matrix");
    validateFog(options.fog);
    validateDrawState(options.defaultState);
    require(isValidMissingPolicy(options.missingMaterial), "invalid missing material policy");
    require(isValidGrouping(options.grouping), "invalid zone batch grouping");
    require(options.textureBindings.empty() ||
            options.textureBindings.size() == map.textures.size(),
            "zone textureBindings size mismatch");
    for (const auto& binding : options.textureBindings) {
        if (binding.has_value()) {
            validateDrawState(binding->state);
        }
    }
    for (const auto& overrideState : options.layerStateOverrides) {
        if (overrideState.has_value()) {
            validateDrawState(*overrideState);
        }
    }

    SceneBatchList result{};
    const bool useSubset = options.visibleFaces.has_value();
    const std::size_t faceCount = useSubset ? options.visibleFaces->size() : map.triangles.size();
    result.stats.inputFaces = faceCount;
    if (faceCount == 0u) {
        return result;
    }

    auto resolveLayerMaterial = [&](std::uint32_t textureId, std::uint32_t layerOrdinal) -> ResolvedMaterial {
        ResolvedMaterial resolved{};
        resolved.sourceMaterialId = textureId;
        resolved.state = options.defaultState;
        const bool hasBinding = !options.textureBindings.empty() &&
                                options.textureBindings[textureId].has_value() &&
                                options.textureBindings[textureId]->texture.bound;
        if (hasBinding) {
            const auto& binding = *options.textureBindings[textureId];
            resolved.texture = binding.texture;
            if (resolved.texture.name.empty()) {
                resolved.texture.name = map.textures[textureId];
            }
            resolved.state = binding.state;
        } else if (options.missingMaterial == MissingMaterialPolicy::Reject) {
            require(false, "missing zone texture binding");
        } else if (options.missingMaterial == MissingMaterialPolicy::Skip) {
            resolved.skip = true;
            return resolved;
        } else {
            resolved.texture = TextureRef{textureId, false, map.textures[textureId]};
        }
        if (layerOrdinal < options.layerStateOverrides.size() &&
            options.layerStateOverrides[layerOrdinal].has_value()) {
            resolved.state = *options.layerStateOverrides[layerOrdinal];
        }
        return resolved;
    };

    // First pass: validate face indices, vertices, and layer corners, and gather flat work items.
    std::size_t estimatedLayers = 0u;
    for (std::size_t i = 0; i < faceCount; ++i) {
        const std::uint32_t faceIndex = useSubset ? (*options.visibleFaces)[i]
                                                  : static_cast<std::uint32_t>(i);
        require(faceIndex < map.triangles.size(), "zone visible face index out of range");
        estimatedLayers += map.triangles[faceIndex].layers.size();
    }

    std::vector<ZoneLayerWorkItem> items;
    items.reserve(estimatedLayers);

    for (std::size_t i = 0; i < faceCount; ++i) {
        const std::uint32_t faceIndex = useSubset ? (*options.visibleFaces)[i]
                                                  : static_cast<std::uint32_t>(i);
        const auto& face = map.triangles[faceIndex];
        for (unsigned c = 0; c < 3u; ++c) {
            require(face.vertices[c] < map.vertices.size(), "zone vertex index out of range");
            require(isFinitePoint(map.vertices[face.vertices[c]].position),
                    "non-finite zone vertex position");
        }
        require(face.vertices[0] != face.vertices[1] &&
                face.vertices[0] != face.vertices[2] &&
                face.vertices[1] != face.vertices[2],
                "repeated zone vertex");
        require(face.firstLayer <= map.layerAttributes.size() &&
                face.layers.size() <= map.layerAttributes.size() - face.firstLayer,
                "zone layer attributes out of range");
        if (face.layers.empty()) {
            ++result.stats.zeroLayerFaces;
            continue;
        }
        for (std::size_t layer = 0; layer < face.layers.size(); ++layer) {
            for (std::size_t corner = 0; corner < 3u; ++corner) {
                const auto lc = map.layerCorner(faceIndex, layer, corner);
                require(isFinitePoint(lc.position), "non-finite zone corner position");
                require(std::isfinite(lc.u) && std::isfinite(lc.v), "non-finite zone UV");
            }
            const auto textureId = static_cast<std::uint32_t>(face.layers[layer]);
            const auto layerOrdinal = static_cast<std::uint32_t>(layer);
            const ResolvedMaterial resolved = resolveLayerMaterial(textureId, layerOrdinal);
            if (resolved.skip) {
                ++result.stats.skippedUnboundPrimitives;
                continue;
            }
            items.push_back(ZoneLayerWorkItem{
                layerOrdinal,
                textureId,
                faceIndex,
                static_cast<std::uint32_t>(i),
                isBlendedAlpha(resolved.state.alpha),
            });
        }
    }

    if (items.empty()) {
        return result;
    }

    // Order strictly by layer ordinal first. Blended layers never reorder across faces.
    std::sort(items.begin(), items.end(), [&](const ZoneLayerWorkItem& a, const ZoneLayerWorkItem& b) {
        if (a.layerOrdinal != b.layerOrdinal) {
            return a.layerOrdinal < b.layerOrdinal;
        }
        if (options.grouping == BatchGrouping::PreserveFaceOrder) {
            return a.inputOrder < b.inputOrder;
        }
        if (a.blended != b.blended) {
            return !a.blended && b.blended;
        }
        if (!a.blended) {
            if (a.textureId != b.textureId) {
                return a.textureId < b.textureId;
            }
        }
        return a.inputOrder < b.inputOrder;
    });

    BatchVertexTable table(map.vertices.size());
    std::size_t runBegin = 0u;
    while (runBegin < items.size()) {
        const auto& headItem = items[runBegin];
        std::size_t runEnd = runBegin + 1u;
        while (runEnd < items.size() &&
               items[runEnd].layerOrdinal == headItem.layerOrdinal &&
               items[runEnd].textureId == headItem.textureId &&
               items[runEnd].blended == headItem.blended) {
            ++runEnd;
        }
        const std::size_t triCount = runEnd - runBegin;
        const ResolvedMaterial resolved = resolveLayerMaterial(headItem.textureId, headItem.layerOrdinal);
        DrawBatch batch = makeEmptyBatch(
            BatchSourceKind::ZoneTerrain, headItem.textureId, headItem.layerOrdinal,
            resolved.sourceMaterialId, resolved.texture,
            options.world, options.viewProjection, options.fog,
            resolved.state, triCount);
        table.beginBatch(triCount * 3u);
        for (std::size_t idx = runBegin; idx < runEnd; ++idx) {
            const std::uint32_t faceIndex = items[idx].faceIndex;
            for (std::size_t corner = 0; corner < 3u; ++corner) {
                const auto lc = map.layerCorner(faceIndex, headItem.layerOrdinal, corner);
                if (isOutOfUnitUv(lc.u, lc.v)) {
                    ++result.stats.outOfUnitUvCorners;
                }
                if (lc.alpha != 0u && lc.alpha != 255u) {
                    ++result.stats.nonBinaryAlphaCorners;
                }
                const SceneVertex vertex{lc.position, lc.u, lc.v, lc.color, lc.alpha};
                batch.indices.push_back(table.emitCorner(batch, static_cast<std::uint32_t>(lc.vertex), vertex));
            }
            batch.sourceFaceIndices.push_back(faceIndex);
        }
        result.stats.emittedTriangles += triCount;
        result.stats.emittedVertices += batch.vertices.size();
        result.batches.push_back(std::move(batch));
        runBegin = runEnd;
    }

    return result;
}

} // namespace pp
