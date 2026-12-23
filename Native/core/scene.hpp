#pragma once
#include "assets.hpp"
#include "core/geometry.hpp"
#include "core/zone.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pp {

constexpr Matrix identityMatrix() noexcept {
    return Matrix{{
        {1.f, 0.f, 0.f, 0.f},
        {0.f, 1.f, 0.f, 0.f},
        {0.f, 0.f, 1.f, 0.f},
        {0.f, 0.f, 0.f, 1.f},
    }};
}

enum class AddressMode : std::uint8_t {
    Wrap = 0,
    Clamp = 1,
};

enum class FilterMode : std::uint8_t {
    Point = 0,
    Linear = 1,
};

enum class AlphaMode : std::uint8_t {
    Opaque = 0,
    AlphaBlend = 1,
    AlphaTest = 2,
    AlphaTestAndBlend = 3,
};

enum class DepthMode : std::uint8_t {
    ReadWrite = 0,
    ReadOnly = 1,
    Disabled = 2,
};

enum class CullMode : std::uint8_t {
    None = 0,
    Back = 1,
    Front = 2,
};

enum class ColorChannelOrder : std::uint8_t {
    Rgb = 0,
    Bgr = 1,
};

enum class VertexColorMode : std::uint8_t {
    Ignore = 0,
    ModulateRgb = 1,
    ModulateRgba = 2,
    AlphaOnly = 3,
};

enum class MissingMaterialPolicy : std::uint8_t {
    Reject = 0,
    Skip = 1,
    AllowUnbound = 2,
};

enum class BatchGrouping : std::uint8_t {
    ByLayerAndMaterial = 0,
    PreserveFaceOrder = 1,
};

enum class BatchSourceKind : std::uint8_t {
    Custom = 0,
    Model = 1,
    ZoneTerrain = 2,
};

struct Viewport {
    float x = 0.f;
    float y = 0.f;
    float width = 0.f;
    float height = 0.f;
    float minDepth = 0.f;
    float maxDepth = 1.f;
};

struct FogParams {
    bool enabled = false;
    float start = 0.f;
    float end = 1.f;
    std::array<float, 3> color{0.f, 0.f, 0.f};
};

struct DrawState {
    AddressMode addressU = AddressMode::Wrap;
    AddressMode addressV = AddressMode::Wrap;
    FilterMode filter = FilterMode::Linear;
    AlphaMode alpha = AlphaMode::Opaque;
    float alphaReference = 0.5f;
    DepthMode depth = DepthMode::ReadWrite;
    CullMode cull = CullMode::None;
    bool frontCounterClockwise = false;
    ColorChannelOrder colorOrder = ColorChannelOrder::Rgb;
    VertexColorMode vertexColor = VertexColorMode::Ignore;
};

struct TextureRef {
    std::uint32_t id = 0;
    bool bound = false;
    std::string name;
};

struct MaterialBinding {
    TextureRef texture{};
    DrawState state{};
};

struct SceneVertex {
    Point position{};
    float u = 0.f;
    float v = 0.f;
    std::array<std::uint8_t, 3> color{255u, 255u, 255u}; // 3 file-order RGB bytes
    std::uint8_t alpha = 255u;                           // raw layer alpha byte
};

struct DrawBatch {
    BatchSourceKind source = BatchSourceKind::Custom;
    std::uint32_t materialGroup = 0;                // Model group index or Zone texture ID
    std::uint32_t layerOrdinal = 0;                 // 0 for models; exact layer index for ZoneMap
    std::optional<std::uint32_t> sourceMaterialId;  // Model material ID or Zone texture ID when present
    TextureRef texture{};
    Matrix world = identityMatrix();
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    DrawState state{};
    std::vector<SceneVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint32_t> sourceVertexIndices; // original vertex ID per emitted vertex
    std::vector<std::uint32_t> sourceFaceIndices;   // original face ID per emitted triangle
    std::uint64_t staticGeometryKey = 0u;           // non-zero => cache immutable GPU VB/IB in D3D11Renderer
};

struct SceneBuildStats {
    std::size_t inputFaces = 0;
    std::size_t emittedTriangles = 0;
    std::size_t emittedVertices = 0;
    std::size_t zeroLayerFaces = 0;
    std::size_t skippedInvisibleFaces = 0;
    std::size_t skippedUnboundPrimitives = 0;
    std::size_t outOfUnitUvCorners = 0;
    std::size_t nonBinaryAlphaCorners = 0;
};

struct SceneBatchList {
    std::vector<DrawBatch> batches;
    SceneBuildStats stats{};
};

struct ModelSceneOptions {
    std::size_t frameIndex = 0;
    Matrix world = identityMatrix();
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    DrawState defaultState{};
    // Empty includes all groups; non-empty must match model.groupskins.size().
    std::vector<bool> groupVisible;
    // Empty selects skin 0 for groups with skins; non-empty must match model.groupskins.size().
    std::vector<std::size_t> groupSkinIndex;
    // Indexed by model.textures ID. Empty supplies no bindings; non-empty must match model.textures.size().
    std::vector<std::optional<MaterialBinding>> materialBindings;
    MissingMaterialPolicy missingMaterial = MissingMaterialPolicy::Reject;
};

struct ZoneSceneOptions {
    Matrix world = identityMatrix();
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    DrawState defaultState{};
    // Nullopt includes all faces; empty vector emits zero faces.
    std::optional<std::vector<std::uint32_t>> visibleFaces;
    // Indexed by map.textures ID. Empty supplies no bindings; non-empty must match map.textures.size().
    std::vector<std::optional<MaterialBinding>> textureBindings;
    // Optional state overrides indexed by layer ordinal.
    std::vector<std::optional<DrawState>> layerStateOverrides;
    MissingMaterialPolicy missingMaterial = MissingMaterialPolicy::Reject;
    BatchGrouping grouping = BatchGrouping::ByLayerAndMaterial;
};

void validateMatrix(const Matrix& matrix, const char* msg);
void validateViewport(const Viewport& viewport);
void validateFog(const FogParams& fog);
void validateDrawState(const DrawState& state);
void validateDrawBatch(const DrawBatch& batch, bool requireBoundTexture = false);

// Builds indexed per-group batches for one decoded model frame using exact stored UVs.
SceneBatchList buildModelScene(const Model& model, const ModelSceneOptions& options);

// Builds indexed per-layer terrain batches directly from ZoneMap::layerCorner attributes.
SceneBatchList buildZoneScene(const ZoneMap& map, const ZoneSceneOptions& options);

} // namespace pp
