#pragma once

// <winuser.h> (pulled in by <windows.h> / <d3d11.h>) defines DrawState as
// DrawStateA/DrawStateW, which collides with pp::DrawState and mangles
// pp::validateDrawState(const pp::DrawState&) into an unresolved symbol.
#ifdef DrawState
#undef DrawState
#endif

#include "assets.hpp"
#include "core/bounds.hpp"
#include "core/camera.hpp"
#include "core/catalog.hpp"
#include "core/geometry.hpp"
#include "core/materials.hpp"
#include "core/scene.hpp"
#include "core/stex.hpp"
#include "core/stock_fog.hpp"
#include "core/texture_upload.hpp"
#include "core/zone.hpp"
#include "renderer/external_images.hpp"
#ifdef DrawState
#undef DrawState
#endif

#if !defined(PP_PLACED_MODELS_NO_AUTO_ZONE_PLACEMENTS) && defined(__has_include)
#if __has_include("core/zone_placements.hpp")
#include "core/zone_placements.hpp"
#define PP_PLACED_MODELS_HAS_ZONE_PLACEMENTS 1
#endif
#endif

#if !defined(PP_PLACED_MODELS_NO_AUTO_VEGETATION) && defined(__has_include)
#if __has_include("core/vegetation.hpp")
#include "core/vegetation.hpp"
#define PP_PLACED_MODELS_HAS_VEGETATION 1
#endif
#endif

#if !defined(PP_PLACED_MODELS_NO_AUTO_DINO_PLACEMENTS) && defined(__has_include)
#if __has_include("core/dino_placements.hpp")
#include "core/dino_placements.hpp"
#define PP_PLACED_MODELS_HAS_DINO_PLACEMENTS 1
#endif
#endif

#if defined(_WIN32) && defined(_WIN64) && !defined(PP_PLACED_MODELS_CPU_ONLY)
#include "renderer/d3d11.hpp"
#include "renderer/texture_upload.hpp"
#ifdef DrawState
#undef DrawState
#endif
#define PP_PLACED_MODELS_HAS_D3D11 1
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pp {

// Explicit per-group skin override pair mirroring Primal Prey 1.0.0.1
// SDinosaur::ApplySkinOverride (00449A84) / ApplyModelGroupSkin (0043D22B):
// matches `group` case-insensitively against SSM groupNames (SSMInst::FindGroupByName
// 00517840 via _stricmp) and resolves `texture` through STX / Dino.cat kind-24 /
// external JPEG companions (falling back to an embedded group skin label on that group
// when unbound). Empty or "none" (case-insensitive) entries are ignored cleanly.
struct PlacedModelGroupSkinOverride {
    std::string group;
    std::string texture;
};

// Explicit per-group visibility toggle mirroring Primal Prey 1.0.0.1
// SSMInst::SetGroupVisible (005178F0), which sets/clears SSM group flags0 bit 0x02
// on the group matched case-insensitively by SSMInst::FindGroupByName (00517840).
struct PlacedModelGroupVisibilityOverride {
    std::string group;
    bool visible = true;
};

// Portable placement record matching the field layout of pp::ZonePlacement
// (supplied by core/zone_placements.hpp). Templated assembly entry points accept
// either PlacedModelSpec or pp::ZonePlacement directly without conversion boilerplate.
// Trailing defaulted vectors preserve C++17 8-field aggregate initialization while
// allowing callers (e.g. live dinosaurs with Dinosaurs.sss SkinGroup00..02 pairs) to
// attach multi-group skin overrides and per-group visibility toggles with zero hunt.hpp
// dependency.
struct PlacedModelSpec {
    std::string model;
    std::string skin;
    std::string kind;
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    float yawRadians = 0.f;
    float scale = 1.f;
    std::vector<PlacedModelGroupSkinOverride> groupSkinOverrides{};
    std::vector<PlacedModelGroupVisibilityOverride> groupVisibilityOverrides{};
};

inline PlacedModelSpec toPlacedModelSpec(const PlacedModelSpec& src) {
    return src;
}

template <class PlacementT>
inline PlacedModelSpec toPlacedModelSpec(const PlacementT& src) {
    PlacedModelSpec out{};
    out.model = src.model;
    out.skin = src.skin;
    out.kind = src.kind;
    out.x = src.x;
    out.y = src.y;
    out.z = src.z;
    out.yawRadians = src.yawRadians;
    out.scale = src.scale;
    return out;
}

template <class PlacementT>
inline PlacedModelSpec makePlacedModelSpec(
    const PlacementT& src,
    std::vector<PlacedModelGroupSkinOverride> groupSkinOverrides,
    std::vector<PlacedModelGroupVisibilityOverride> groupVisibilityOverrides = {}) {
    PlacedModelSpec out = toPlacedModelSpec(src);
    out.groupSkinOverrides = std::move(groupSkinOverrides);
    out.groupVisibilityOverrides = std::move(groupVisibilityOverrides);
    return out;
}

// Explicit SSM local-to-world axis convention.
// Native/render.hpp observes Z as the vertical up axis in animal SSM meshes, whereas
// ZoneMap terrain vertices use Y-up (+Y vertical, XZ horizontal). Keep the choice explicit
// so callers and tests never rely on silent axis assumptions.
enum class ModelAxisConvention : std::uint8_t {
    // Leaves SSM coordinates unchanged (+Y up, XZ horizontal).
    YUpIdentity = 0,
    // Proper rotation by -90 deg around +X: (x, y, z)_ssm -> (x, z, -y)_world (det = +1,
    // preserves triangle winding).
    ZUpToYUpRotateXNeg90 = 1,
    // Swaps Y and Z: (x, y, z)_ssm -> (x, z, y)_world (det = -1, flips winding; mirrors SMAP XZY).
    ZUpToYUpSwapYZ = 2,
    // Verified 1.0.0.1 SSMObject_RemapAxes (0051DE40, called by Parser_LoadOrRegisterSSM
    // 004F2C8D..004F2CC0 with perm={1,2,0}, signs={-1,+1,+1}):
    //   (x, y, z)_ssm -> (-y, +z, +x)_remap (det = -1).
    // Post-0051DE40 .ssm triangles are already D3D LH CW front-facing, so
    // frontCounterClockwise is intentionally not inverted under this convention.
    ZUpToYUpRemap120NegYZX = 3,
};

enum class ModelGroupVisibilityPolicy : std::uint8_t {
    // Include every model group (matches render.hpp and scene_tests.cpp defaults).
    AllGroups = 0,
    // Hide groups whose frame 0 groupBytes entry is 0 (opt-in; exact 1.0.0.1 semantics unverified).
    Frame0GroupBytesNonZero = 1,
    // Verified 1.0.0.1 Render_Tree3DObject (0050182C..00501857): render group g iff
    // (ssmGroupFlags0[g] & 0x02) != 0 (visible bit; excludes "Normal" anchor groups with
    // flags0 = 0x08) AND frame0.groupBytes[g] != 0.
    SsmVisibleFlagAndFrame0GroupBytes = 2,
};

enum class ExternalSkinOverridePolicy : std::uint8_t {
    // Never substitute an external texture outside model.groupskins.
    NeverOverride = 0,
    // Allow an external STX/catalog skin override only when the model has a single material group.
    SingleGroupOnly = 1,
    // Apply a resolved external STX/catalog skin override to every visible group whose
    // groupskins did not match placement.skin by name.
    AllUnmatchedGroups = 2,
};

enum class ExplicitGroupSkinOverridePolicy : std::uint8_t {
    // Verified Primal Prey 1.0.0.1 behavior (00449933 -> 00449A84 -> 00517840):
    // strict _stricmp group match + direct/catalog/embedded-label lookup only.
    // Preserves legacy callers and strict-parity accounting tests.
    StrictStock1001 = 0,
    // Evidence-backed resolution for verified stock Dinosaurs.sss / Dino.cat / .ssm
    // discrepancies without inventing group-name aliases or clobbering alpha groups:
    //   1. Corroborated kind-24 embedded-stem fallback: when a kind-24 composite key
    //      (e.g. Troodon FemaleSkin01 "FemaleDinos-uta_m_head_a--24-0") is absent from
    //      Dino.cat, match its item stem only against embedded materials already present
    //      on that specific SSM group (e.g. troodon.SSM G1 "Teeth & Claws" embeds
    //      "file;uta_m_head_a.stx" on both "male" and "female").
    //   2. Redundant already-covered absent-group classification: when an override targets
    //      an absent SSM group (e.g. Styracosaurus SkinGroup01 "frills" ->
    //      "FemaleDinos-sty_f--24-0" on styrachosaurus.SSM {"body", "Normal", "frills_alpha"}),
    //      classify it as redundant/covered (not a miss) only when every visible non-empty
    //      group in the model is already explicitly overridden AND the absent-group texture
    //      resolves validly to the exact same texture target already bound on a visible
    //      non-empty group of this placement.
    ResolveCorroboratedStockDiscrepancies = 1,
};

enum class InvalidPlacementPolicy : std::uint8_t {
    // Skip invalid, unresolved, or unreadable placements and record counts/details.
    Skip = 0,
    // Throw std::runtime_error on the first invalid placement or unresolved model.
    Reject = 1,
};

enum class ColorKeyPolicy : std::uint8_t {
    // Enable color keying only when requested by STEX tags or per-texture overrides.
    FromStexTagsOnly = 0,
    // Apply defaultColorKey to opaque STEX formats (888/555) that lack an alpha plane.
    ApplyDefaultToOpaqueFormats = 1,
    // Apply defaultColorKey to all STEX textures regardless of format.
    ApplyDefaultToAllFormats = 2,
};

enum class ModelRenderPass : std::uint8_t {
    Opaque = 0,
    AlphaTest = 1,
    AlphaBlend = 2,
};

enum class ModelPassFilter : std::uint8_t {
    All = 0,
    OpaqueOnly = 1,
    AlphaTestOnly = 2,
    OpaqueAndAlphaTest = 3,
    AlphaBlendOnly = 4,
};

enum class ModelTextureKind : std::uint8_t {
    StexFile = 0,
    SolidColorRgba8 = 1,
    DiagnosticWhite = 2,
};

enum class PlacedModelStatus : std::uint8_t {
    Assembled = 0,
    SkippedInvalidTransform = 1,
    SkippedInvalidModelName = 2,
    SkippedModelNotFound = 3,
    SkippedModelAmbiguous = 4,
    SkippedModelLoadFailed = 5,
    SkippedNoEmittedBatches = 6,
};

struct ColorKeySpec {
    bool enabled = false;
    std::array<std::uint8_t, 3> rgb{0u, 0u, 0u};
    std::uint8_t tolerance = 0u;
    bool applyToAllMips = true;
    // Promote Opaque DrawState to AlphaTest when color keying is active.
    bool promoteOpaqueToAlphaTest = true;
    // Bleed average RGB of non-keyed 8-neighbors into keyed-out pixels (alpha remains 0)
    // to avoid dark or magenta linear-filtering fringes at cutout edges.
    bool bleedRgbIntoKeyedPixels = true;

    bool operator==(const ColorKeySpec& rhs) const noexcept {
        return enabled == rhs.enabled &&
               rgb == rhs.rgb &&
               tolerance == rhs.tolerance &&
               applyToAllMips == rhs.applyToAllMips &&
               promoteOpaqueToAlphaTest == rhs.promoteOpaqueToAlphaTest &&
               bleedRgbIntoKeyedPixels == rhs.bleedRgbIntoKeyedPixels;
    }

    bool operator!=(const ColorKeySpec& rhs) const noexcept {
        return !(*this == rhs);
    }
};

struct ColorKeyApplyStats {
    std::size_t levelsProcessed = 0u;
    std::size_t levelsModified = 0u;
    std::size_t pixelsTested = 0u;
    std::size_t pixelsKeyedOut = 0u;
    std::size_t pixelsBled = 0u;
};

struct ModelTransformOptions {
    ModelAxisConvention axisConvention = ModelAxisConvention::ZUpToYUpRotateXNeg90;
    // Additional global unit scale multiplier applied on top of placement.scale.
    float modelUnitScale = 1.f;
    // When true, shifts frame 0 local bounds so transformed min Y rests at placement.y.
    bool groundBaseToPlacementY = false;
    // Sign multiplier for yawRadians (+1 matches D3D LH clockwise-from-above +Y rotation;
    // verified against 004F7C92..004F7D05 + 00501C71..00501C80 + 0050E6D5..0050E7F8).
    float yawSign = 1.f;
    // When true, applies the 1.0.0.1 frame-0 "Normal" 2-triangle anchor inverse transform
    // and anchor-length scale normalization (00517840, 0051C5D9..0051C918,
    // 00501BA0..00501CF9, 0050E838..0050E96F). Default false preserves legacy callers/tests.
    bool applyNormalAnchorTransform = false;
};

// Frame-0 orthonormal anchor basis extracted from a model's 2-triangle "Normal" group
// in post-axisConvention space (1.0.0.1: 00517840, 0051C5D9..0051C918, 00501BA0..00501CF9).
// M_anchorRotInv has columns [right, up, forward] so row-vector multiplication maps
// (right, up, forward) -> (+X, +Y, +Z) canonical D3D LH model space.
struct SsmNormalAnchorFrame {
    bool valid = false;
    std::size_t groupIndex = 0u;
    Point origin{};
    Point right{1.f, 0.f, 0.f};
    Point up{0.f, 1.f, 0.f};
    Point forward{0.f, 0.f, 1.f};
    float length = 1.f;
};

struct SsmCorpusEntry {
    std::uint32_t modelId = 0u;
    fs::path filePath;
    std::string filename;
    std::string indexLabel; // filename with optional dddd- prefix stripped
    std::string normalizedFilename;
    std::string normalizedStem;
    bool hadNumericPrefix = false;
};

struct SsmModelCorpus {
    std::vector<SsmCorpusEntry> entries;
    std::unordered_map<std::uint32_t, std::size_t> idToEntry;
    std::map<std::string, std::vector<std::size_t>> filenameMap;
    std::map<std::string, std::vector<std::size_t>> stemMap;
    std::size_t prefixedCount = 0u;
};

struct StxTextureCorpusEntry {
    std::uint32_t assetId = 0u;
    fs::path filePath;
    std::string filename;
    std::string indexLabel;
    bool hadNumericPrefix = false;
};

struct StxTextureCorpus {
    MaterialIndex index;
    std::vector<StxTextureCorpusEntry> entries;
    std::unordered_map<std::uint32_t, std::size_t> idToEntry;
    std::size_t prefixedCount = 0u;
    std::size_t skippedInvalidLabel = 0u;

    void addEntry(std::uint32_t assetId,
                  const fs::path& filePath,
                  const std::string& filename,
                  const std::string& indexLabel,
                  bool hadNumericPrefix = false) {
        index.add(assetId, indexLabel);
        const std::size_t idx = entries.size();
        idToEntry.emplace(assetId, idx);
        entries.push_back(StxTextureCorpusEntry{
            assetId,
            filePath,
            filename,
            indexLabel,
            hadNumericPrefix,
        });
        if (hadNumericPrefix) {
            ++prefixedCount;
        }
    }
};

struct ScopedStxSubset {
    bool active = false;
    MaterialIndex index;
    std::set<std::uint32_t> assetIds;
    std::size_t fileCount = 0u;
};

enum class StexAlphaCompareFunc : std::uint8_t {
    Unspecified = 0,
    Greater = 1,
    GreaterEqual = 2,
    NotEqual = 3,
    Always = 4,
    Never = 5,
    Less = 6,
    LessEqual = 7,
    Equal = 8,
};

struct StexMaterialMetadata {
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::string formatString;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::uint32_t declaredLevels = 0u;
    bool hasExternalizedTag = false;
    bool externalizedEnabled = false;
    std::string externalizedTagValue;
    bool is4x4ExternalizedStub = false;
    // Authoring metadata tags (never externalization flags; ExternRGBMIP-0 is never trusted
    // alone at placed-model assembly and is passed as a missing-RGB fallback hint only when
    // independently corroborated by a unique byte-identical sibling STEX matching its target).
    bool hasExternRgbMip0Tag = false;
    std::string externRgbMip0TagValue;
    bool hasExternAlphaMip0Tag = false;
    std::string externAlphaMip0TagValue;

    bool hasAlphaTestTag = false;
    bool alphaTestEnabled = false;
    StexAlphaCompareFunc alphaFunc = StexAlphaCompareFunc::Unspecified;
    bool hasAlphaRefTag = false;
    float alphaRefByte = 128.f;

    bool hasAlphaBlendTag = false;
    bool alphaBlendEnabled = false;
    bool srcBlendIsOne = false;
    bool dstBlendIsZero = false;
    bool dstBlendIsOne = false;
    bool effectiveAlphaBlend = false;
    bool additiveBlend = false;
    bool usesNonStandardBlendFactors = false;

    bool hasZTestTag = false;
    bool zTestEnabled = true;
    bool hasZWriteTag = false;
    bool zWriteEnabled = true;

    bool hasCullTag = false;
    CullMode cullMode = CullMode::None;

    bool hasAddressTag = false;
    AddressMode addressMode = AddressMode::Wrap;

    bool hasSortTypeTag = false;
    bool sortTypeIsAlpha = false;

    bool hasColorKeyTag = false;
    bool colorKeyEnabled = false;
    bool hasColorKeyRgbTag = false;
    std::array<std::uint8_t, 3> colorKeyRgb{0u, 0u, 0u};

    StockMaterialFogTag fogTag{};
    bool lit = true;
    bool colorOpSelectTextureOnly = false;

    // Measured on decoded base mip when inspected.
    bool inspectedBaseAlpha = false;
    bool baseHasTransparentPixels = false;
    bool baseHasNonBinaryAlpha = false;
    std::uint8_t baseMinAlpha = 255u;
    std::uint8_t baseMaxAlpha = 255u;
};

struct ModelTextureRequest {
    std::uint32_t textureId = 0u;
    ModelTextureKind kind = ModelTextureKind::StexFile;
    std::uint32_t stxAssetId = 0u;
    fs::path stxPath;
    std::string label;
    ColorKeySpec colorKey{};
    std::array<std::uint8_t, 4> solidRgba{255u, 255u, 255u, 255u};
    bool expand5551BinaryAlpha = true;
    bool applyFogViewLift = false;
    float fogViewLiftGain = 1.85f;
    std::uint32_t stexWidth = 0u;
    std::uint32_t stexHeight = 0u;
    std::uint32_t stexDeclaredLevels = 0u;
    bool isExternalizedStub = false;
    bool hasExternalImage = false;
    std::uint32_t externalRgbImageId = 0u;
    fs::path externalRgbPath;
    std::string externalRgbRelativePath;
    bool hasExternalAlpha = false;
    std::uint32_t externalAlphaImageId = 0u;
    fs::path externalAlphaPath;
    std::string externalAlphaRelativePath;
    ExternalImageMatchStatus externalMatchStatus = ExternalImageMatchStatus::NotApplicable;
    std::string externalMatchDetail;
    bool preserveCutoutMipCoverage = false;
    float cutoutAlphaReference = 0.5f;
};

struct BuiltModelTextureInfo {
    bool usedExternalImage = false;
    bool usedExternalAlpha = false;
    bool externalDecodeFallbackToStex = false;
    std::string externalDetail;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::uint32_t mipCount = 0u;
};

struct PlacedModelBatch {
    std::size_t placementIndex = 0u;
    std::uint32_t modelAssetId = 0u;
    ModelRenderPass pass = ModelRenderPass::Opaque;
    Point worldOrigin{};
    bool materialFogEnabled = true;
    bool materialLit = true;
    bool usesColorKey = false;
    bool usesNonStandardBlendFactors = false;
    bool usesAdditiveBlend = false;
    DrawBatch batch{};
};

struct PlacedModelInstanceReport {
    std::size_t placementIndex = 0u;
    std::string requestedModel;
    std::string requestedSkin;
    std::string kind;
    PlacedModelStatus status = PlacedModelStatus::Assembled;
    std::string matchedSsmFilename;
    std::size_t emittedBatches = 0u;
    std::size_t emittedTriangles = 0u;
    std::size_t matchedGroupSkins = 0u;
    std::size_t externalSkinOverrides = 0u;
    std::size_t fallbackFirstSkins = 0u;
    std::size_t skippedUnboundGroups = 0u;
    std::string detail;
    bool appliedNormalAnchor = false;
    float normalAnchorLength = 1.f;
    std::size_t explicitGroupSkinOverridesApplied = 0u;
    std::size_t explicitGroupSkinOverridesEmbeddedMatched = 0u;
    std::size_t explicitGroupSkinOverridesMissedGroup = 0u;
    std::size_t explicitGroupSkinOverridesUnresolvedTexture = 0u;
    std::size_t explicitGroupSkinOverridesHiddenOrEmptyGroup = 0u;
    std::size_t hiddenGroups = 0u;
    std::size_t groupVisibilityOverridesApplied = 0u;
    std::size_t groupVisibilityOverridesMissedGroup = 0u;
    std::size_t explicitGroupSkinOverridesRedundantAbsentGroup = 0u;
};

struct PlacedModelAssemblyStats {
    std::size_t inputPlacements = 0u;
    std::size_t assembledPlacements = 0u;
    std::size_t skippedInvalidPlacements = 0u;
    std::size_t skippedMissingModels = 0u;
    std::size_t skippedAmbiguousModels = 0u;
    std::size_t skippedModelLoadFailed = 0u;
    std::size_t uniqueModelsLoaded = 0u;
    std::size_t uniqueTextureRequests = 0u;
    std::size_t colorKeyedTextureRequests = 0u;
    std::size_t solidColorTextureRequests = 0u;
    std::size_t diagnosticTextureRequests = 0u;
    std::size_t batchesTotal = 0u;
    std::size_t batchesOpaque = 0u;
    std::size_t batchesAlphaTest = 0u;
    std::size_t batchesAlphaBlend = 0u;
    std::size_t batchesAdditiveBlend = 0u;
    std::size_t emittedTriangles = 0u;
    std::size_t emittedVertices = 0u;
    std::size_t skippedInvisibleFaces = 0u;
    std::size_t skippedUnboundGroups = 0u;
    std::size_t skippedUnboundPrimitives = 0u;
    std::size_t normalAnchorAppliedPlacements = 0u;
    std::size_t normalAnchorMissingPlacements = 0u;
    std::size_t externalizedStubTextureRequests = 0u;
    std::size_t externalImageBoundRgbOnlyRequests = 0u;
    std::size_t externalImageBoundRgbAndAlphaRequests = 0u;
    std::size_t externalImageMissingRgbRequests = 0u;
    std::size_t externalImageAmbiguousRgbRequests = 0u;
    std::size_t externalImageMissingAlphaRequests = 0u;
    std::size_t externalImageAmbiguousAlphaRequests = 0u;
    std::size_t externalImageNoRootRequests = 0u;
    std::size_t explicitGroupSkinOverridesApplied = 0u;
    std::size_t explicitGroupSkinOverridesEmbeddedMatched = 0u;
    std::size_t explicitGroupSkinOverridesMissedGroup = 0u;
    std::size_t explicitGroupSkinOverridesUnresolvedTexture = 0u;
    std::size_t explicitGroupSkinOverridesHiddenOrEmptyGroup = 0u;
    std::size_t explicitGroupSkinOverridesRedundantAbsentGroup = 0u;
};

struct PlacedModelScene {
    std::vector<PlacedModelBatch> batches;
    std::vector<ModelTextureRequest> textureRequests;
    std::vector<PlacedModelInstanceReport> instances;
    PlacedModelAssemblyStats stats{};
};

// Unified missed-binding accounting across dropped unbound default groups,
// missed explicit per-group skin overrides (missing SSM group or unresolved
// texture), externalized 4x4 stub fallbacks, and optional GPU upload/draw misses.
// Hidden or 0-face explicit override targets (e.g. lambeosaurus.SSM 0-face 'frill')
// are reported separately and NOT counted as missed bindings.
struct PlacedModelMissedBindingsSummary {
    std::size_t missedModelPlacements = 0u;
    std::size_t skippedZeroBatchInstances = 0u;
    std::size_t skippedUnboundGroups = 0u;
    std::size_t explicitSkinOverridesMissedGroup = 0u;
    std::size_t explicitSkinOverridesUnresolvedTexture = 0u;
    std::size_t explicitSkinOverridesHiddenOrEmptyGroup = 0u;
    std::size_t missedExplicitSkinBindings = 0u;
    std::size_t missedSkinGroups = 0u;
    std::size_t externalSkinStubFallbacks = 0u;
    std::size_t failedGpuSkinUploads = 0u;
    std::size_t skippedMissingSrvBatches = 0u;
    std::size_t explicitSkinOverridesRedundantAbsentGroup = 0u;
};

inline PlacedModelMissedBindingsSummary summarizePlacedModelMissedBindings(
    const PlacedModelScene& scene,
    std::size_t unresolvedModelPlacements = 0u,
    std::size_t failedGpuSkinUploads = 0u,
    std::size_t skippedMissingSrvBatches = 0u,
    std::size_t externalDecodeFallbacks = 0u) noexcept {
    PlacedModelMissedBindingsSummary out{};
    const auto& st = scene.stats;

    std::size_t instanceSkippedUnboundGroups = 0u;
    for (const PlacedModelInstanceReport& rep : scene.instances) {
        if (rep.status == PlacedModelStatus::SkippedNoEmittedBatches) {
            ++out.skippedZeroBatchInstances;
        }
        instanceSkippedUnboundGroups += rep.skippedUnboundGroups;
    }

    out.skippedUnboundGroups =
        (st.skippedUnboundGroups >= instanceSkippedUnboundGroups)
            ? st.skippedUnboundGroups
            : instanceSkippedUnboundGroups;
    out.missedModelPlacements =
        unresolvedModelPlacements +
        st.skippedInvalidPlacements +
        st.skippedMissingModels +
        st.skippedAmbiguousModels +
        st.skippedModelLoadFailed +
        out.skippedZeroBatchInstances;
    out.explicitSkinOverridesMissedGroup = st.explicitGroupSkinOverridesMissedGroup;
    out.explicitSkinOverridesUnresolvedTexture = st.explicitGroupSkinOverridesUnresolvedTexture;
    out.explicitSkinOverridesHiddenOrEmptyGroup = st.explicitGroupSkinOverridesHiddenOrEmptyGroup;
    out.explicitSkinOverridesRedundantAbsentGroup = st.explicitGroupSkinOverridesRedundantAbsentGroup;
    out.missedExplicitSkinBindings =
        out.explicitSkinOverridesMissedGroup + out.explicitSkinOverridesUnresolvedTexture;
    out.missedSkinGroups = out.skippedUnboundGroups + out.missedExplicitSkinBindings;
    out.externalSkinStubFallbacks =
        st.externalImageMissingRgbRequests +
        st.externalImageAmbiguousRgbRequests +
        st.externalImageMissingAlphaRequests +
        st.externalImageAmbiguousAlphaRequests +
        st.externalImageNoRootRequests +
        externalDecodeFallbacks;
    out.failedGpuSkinUploads = failedGpuSkinUploads;
    out.skippedMissingSrvBatches = skippedMissingSrvBatches;
    return out;
}

struct PlacedModelAssemblyOptions {
    Matrix viewProjection = identityMatrix();
    FogParams fog{};
    DrawState defaultState = [] {
        DrawState s{};
        s.addressU = AddressMode::Wrap;
        s.addressV = AddressMode::Wrap;
        s.filter = FilterMode::Linear;
        s.alpha = AlphaMode::Opaque;
        s.alphaReference = 0.5f;
        s.depth = DepthMode::ReadWrite;
        s.cull = CullMode::None;
        s.frontCounterClockwise = false;
        s.colorOrder = ColorChannelOrder::Rgb;
        s.vertexColor = VertexColorMode::ModulateRgb;
        return s;
    }();
    ModelTransformOptions transform{};
    ModelGroupVisibilityPolicy groupVisibility = ModelGroupVisibilityPolicy::AllGroups;
    ExternalSkinOverridePolicy externalSkinPolicy = ExternalSkinOverridePolicy::SingleGroupOnly;
    MissingMaterialPolicy missingMaterial = MissingMaterialPolicy::Skip;
    InvalidPlacementPolicy invalidPlacement = InvalidPlacementPolicy::Skip;
    // When true and missingMaterial == AllowUnbound, binds a synthetic 1x1 white diagnostic
    // texture request instead of leaving texture.bound == false.
    bool useDiagnosticWhiteForUnbound = false;
    // When true, respects STEX TXT-RSFog="No" by disabling batch.fog on that material.
    bool respectStexFogTag = true;
    // When true, expands 5551 alpha masks whose non-zero bytes are all 1 into 255 for RGBA8.
    bool expand5551BinaryAlpha = true;
    // Optional soft-shoulder daylight lift matching zone_capture --fog-view (disabled by default).
    bool applyFogViewTextureLift = false;
    float fogViewTextureLiftGain = 1.85f;
    // When true, skip the artificial --fog-view soft-shoulder texture lift on external JPEG
    // cutout materials bound to floating vegetation (explicit "ClipToWater" SSM tag, e.g.
    // Lilly_pad.SSM / Lilly_Blossom.SSM) so full-range external cutouts are not washed out
    // while preserving lift on all other models and terrain.
    bool skipFogViewLiftOnFloatingVegetationCutouts = true;
    // Color key configuration.
    ColorKeyPolicy colorKeyPolicy = ColorKeyPolicy::FromStexTagsOnly;
    ColorKeySpec defaultColorKey{};
    // Optional explicit per-texture color key overrides keyed by lowercased STX basename
    // (e.g. "leaf01.stx").
    std::map<std::string, ColorKeySpec> colorKeyOverridesByBasename;
    // Optional enumerated external JPEG corpus (--images <root>) for 4x4 Externalized STEX
    // model skins. Nullptr preserves the exact embedded-STEX path without touching disk.
    const ExternalImageCorpus* externalImages = nullptr;
    bool allowSameDirExternRgbHint = false;
    // Policy for handling verified stock Dinosaurs.sss / Dino.cat / .ssm explicit per-group
    // skin override discrepancies. Defaults to StrictStock1001 to preserve legacy callers
    // and strict-parity accounting tests.
    ExplicitGroupSkinOverridePolicy explicitGroupSkinPolicy =
        ExplicitGroupSkinOverridePolicy::StrictStock1001;
};

namespace detail {
namespace placed_models {

template <class T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <class T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

inline char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

inline bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

inline bool isAsciiControl(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return u < 0x20u || u == 0x7Fu;
}

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(asciiLower(c));
    }
    return out;
}

inline std::string_view trimAsciiSpaces(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1u);
    }
    return s;
}

inline bool endsWithAscii(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.substr(s.size() - suffix.size()) == suffix;
}

inline bool startsWithIgnoreCaseAscii(std::string_view s, std::string_view lowerPrefix) noexcept {
    if (s.size() < lowerPrefix.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < lowerPrefix.size(); ++i) {
        if (asciiLower(s[i]) != lowerPrefix[i]) {
            return false;
        }
    }
    return true;
}

inline bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

inline bool hasFourDigitPrefix(std::string_view name) noexcept {
    return name.size() > 5u &&
           isAsciiDigit(name[0]) &&
           isAsciiDigit(name[1]) &&
           isAsciiDigit(name[2]) &&
           isAsciiDigit(name[3]) &&
           name[4] == '-';
}

inline bool isSafeMetadataText(std::string_view s) noexcept {
    if (s.find('\0') != std::string_view::npos) {
        return false;
    }
    for (char c : s) {
        if (isAsciiControl(c)) {
            return false;
        }
    }
    return true;
}

inline float clamp01(float v) noexcept {
    if (!(v > 0.f)) return 0.f;
    if (v > 1.f) return 1.f;
    return v;
}

inline float canonicalZero(float v) noexcept {
    return (v == 0.f) ? 0.f : v;
}

inline std::uint8_t floatToByte(float v) noexcept {
    const float c = clamp01(v);
    const long iv = std::lround(c * 255.f);
    if (iv < 0L) return 0u;
    if (iv > 255L) return 255u;
    return static_cast<std::uint8_t>(iv);
}

inline float narrowToFloat(double value, const char* msg) {
    require(std::isfinite(value), msg);
    require(std::abs(value) <= static_cast<double>((std::numeric_limits<float>::max)()), msg);
    const float out = static_cast<float>(value);
    require(std::isfinite(out), msg);
    return canonicalZero(out);
}

inline bool isValidAxisConvention(ModelAxisConvention c) noexcept {
    return c == ModelAxisConvention::YUpIdentity ||
           c == ModelAxisConvention::ZUpToYUpRotateXNeg90 ||
           c == ModelAxisConvention::ZUpToYUpSwapYZ ||
           c == ModelAxisConvention::ZUpToYUpRemap120NegYZX;
}

inline bool isValidGroupVisibilityPolicy(ModelGroupVisibilityPolicy p) noexcept {
    return p == ModelGroupVisibilityPolicy::AllGroups ||
           p == ModelGroupVisibilityPolicy::Frame0GroupBytesNonZero ||
           p == ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
}

inline bool isValidExternalSkinPolicy(ExternalSkinOverridePolicy p) noexcept {
    return p == ExternalSkinOverridePolicy::NeverOverride ||
           p == ExternalSkinOverridePolicy::SingleGroupOnly ||
           p == ExternalSkinOverridePolicy::AllUnmatchedGroups;
}

inline bool isValidExplicitGroupSkinPolicy(ExplicitGroupSkinOverridePolicy p) noexcept {
    return p == ExplicitGroupSkinOverridePolicy::StrictStock1001 ||
           p == ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
}

inline bool isValidInvalidPlacementPolicy(InvalidPlacementPolicy p) noexcept {
    return p == InvalidPlacementPolicy::Skip ||
           p == InvalidPlacementPolicy::Reject;
}

inline bool isValidColorKeyPolicy(ColorKeyPolicy p) noexcept {
    return p == ColorKeyPolicy::FromStexTagsOnly ||
           p == ColorKeyPolicy::ApplyDefaultToOpaqueFormats ||
           p == ColorKeyPolicy::ApplyDefaultToAllFormats;
}

inline bool isValidPassFilter(ModelPassFilter f) noexcept {
    return f == ModelPassFilter::All ||
           f == ModelPassFilter::OpaqueOnly ||
           f == ModelPassFilter::AlphaTestOnly ||
           f == ModelPassFilter::OpaqueAndAlphaTest ||
           f == ModelPassFilter::AlphaBlendOnly;
}

inline bool matchesPassFilter(ModelRenderPass pass, ModelPassFilter filter) noexcept {
    switch (filter) {
        case ModelPassFilter::All:
            return true;
        case ModelPassFilter::OpaqueOnly:
            return pass == ModelRenderPass::Opaque;
        case ModelPassFilter::AlphaTestOnly:
            return pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::OpaqueAndAlphaTest:
            return pass == ModelRenderPass::Opaque || pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::AlphaBlendOnly:
            return pass == ModelRenderPass::AlphaBlend;
    }
    return false;
}

inline ModelRenderPass classifyRenderPass(AlphaMode mode) noexcept {
    switch (mode) {
        case AlphaMode::Opaque:
            return ModelRenderPass::Opaque;
        case AlphaMode::AlphaTest:
            return ModelRenderPass::AlphaTest;
        case AlphaMode::AlphaBlend:
        case AlphaMode::AlphaTestAndBlend:
            return ModelRenderPass::AlphaBlend;
    }
    return ModelRenderPass::Opaque;
}

// Extracts a safe lowercased basename from an in-memory path or "file;..." reference.
// Rejects embedded NULs, control chars, traversal segments ("." / ".."), trailing slashes,
// and non-"file" semicolon schemes. Never touches the filesystem.
inline std::optional<std::string> extractSafeLowerBasename(std::string_view raw) {
    if (raw.empty() || !isSafeMetadataText(raw)) {
        return std::nullopt;
    }
    std::string_view body = trimAsciiSpaces(raw);
    if (body.empty() || equalsIgnoreCaseAscii(body, "none")) {
        return std::nullopt;
    }
    if (startsWithIgnoreCaseAscii(body, "file;")) {
        body.remove_prefix(5u);
        body = trimAsciiSpaces(body);
        if (body.empty() || equalsIgnoreCaseAscii(body, "none")) {
            return std::nullopt;
        }
    }
    const std::size_t firstSlash = body.find_first_of("/\\");
    const std::size_t semi = body.find(';');
    if (semi != std::string_view::npos &&
        (firstSlash == std::string_view::npos || semi < firstSlash)) {
        return std::nullopt;
    }
    if (body.back() == '/' || body.back() == '\\') {
        return std::nullopt;
    }

    std::string lastSegment;
    std::size_t pos = 0u;
    while (pos < body.size()) {
        while (pos < body.size() && (body[pos] == '/' || body[pos] == '\\')) {
            ++pos;
        }
        if (pos >= body.size()) {
            break;
        }
        const std::size_t start = pos;
        while (pos < body.size() && body[pos] != '/' && body[pos] != '\\') {
            ++pos;
        }
        const std::string_view seg = body.substr(start, pos - start);
        if (seg == "." || seg == "..") {
            return std::nullopt;
        }
        lastSegment = toLowerAscii(seg);
    }
    if (lastSegment.empty()) {
        return std::nullopt;
    }
    return lastSegment;
}

inline std::string stripExtensionLower(std::string_view lowerFilename, std::string_view lowerExt) {
    if (endsWithAscii(lowerFilename, lowerExt) && lowerFilename.size() > lowerExt.size()) {
        return std::string(lowerFilename.substr(0u, lowerFilename.size() - lowerExt.size()));
    }
    return std::string(lowerFilename);
}

struct ParsedCatalogKind24Key {
    std::string categoryLower;
    std::string itemStemLower;
    std::string preferredSkinLabel;
};

// Strictly parses a Dino.cat kind-24 composite texture key of the form
// "<category>-<item>--24-0" (2-part) or "<category>-<item>-<subdir>-24-0" (3-part).
// Rejects path separators, traversal segments, schemes, empty components, or "none".
inline std::optional<ParsedCatalogKind24Key> parseCatalogKind24Key(std::string_view rawRef) {
    if (rawRef.empty() || !isSafeMetadataText(rawRef)) {
        return std::nullopt;
    }
    const std::string_view trimmed = trimAsciiSpaces(rawRef);
    constexpr std::string_view kSuffix = "-24-0";
    if (trimmed.size() <= kSuffix.size() || !endsWithAscii(trimmed, kSuffix)) {
        return std::nullopt;
    }
    const std::string_view body = trimmed.substr(0u, trimmed.size() - kSuffix.size());
    const std::size_t firstDash = body.find('-');
    if (firstDash == std::string_view::npos || firstDash == 0u || firstDash + 1u >= body.size()) {
        return std::nullopt;
    }
    const std::string_view category = body.substr(0u, firstDash);
    if (category.empty() || trimAsciiSpaces(category) != category ||
        category.find_first_of("/\\:;") != std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view item;
    if (body.back() == '-') {
        // Two-part key "<category>-<item>--24-0".
        if (body.size() <= firstDash + 2u) {
            return std::nullopt;
        }
        item = body.substr(firstDash + 1u, body.size() - firstDash - 2u);
    } else {
        // Three-part key "<category>-<item>-<subdir>-24-0".
        const std::size_t lastDash = body.rfind('-');
        if (lastDash == std::string_view::npos || lastDash <= firstDash + 1u ||
            lastDash + 1u >= body.size()) {
            return std::nullopt;
        }
        const std::string_view subdir = body.substr(lastDash + 1u);
        if (subdir.empty() || trimAsciiSpaces(subdir) != subdir ||
            subdir.find_first_of("/\\:;") != std::string_view::npos) {
            return std::nullopt;
        }
        item = body.substr(firstDash + 1u, lastDash - (firstDash + 1u));
    }
    if (item.empty() || trimAsciiSpaces(item) != item ||
        equalsIgnoreCaseAscii(item, "none") || item == "." || item == "..") {
        return std::nullopt;
    }
    if (item.find_first_of("/\\:;") != std::string_view::npos) {
        return std::nullopt;
    }

    const std::string itemLower = toLowerAscii(item);
    if (itemLower == ".stx") {
        return std::nullopt;
    }
    const std::string itemStemLower = stripExtensionLower(itemLower, ".stx");
    if (itemStemLower.empty() || itemStemLower == "." || itemStemLower == "..") {
        return std::nullopt;
    }

    ParsedCatalogKind24Key out{};
    out.categoryLower = toLowerAscii(category);
    out.itemStemLower = itemStemLower;
    if (out.categoryLower == "femaledinos") {
        out.preferredSkinLabel = "female";
    } else if (out.categoryLower == "corpsedinos") {
        out.preferredSkinLabel = "corpse";
    } else if (out.categoryLower == "hologramdinos" || out.categoryLower == "holograms") {
        out.preferredSkinLabel = "holo";
    }
    return out;
}

inline std::optional<bool> parseStexBoolToken(std::string_view raw) noexcept {
    if (!isSafeMetadataText(raw)) {
        return std::nullopt;
    }
    const std::string_view trimmed = trimAsciiSpaces(raw);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    const std::string lower = toLowerAscii(trimmed);
    if (lower == "yes" || lower == "1" || lower == "enable" ||
        lower == "true" || lower == "t" || lower == "y") {
        return true;
    }
    if (lower == "no" || lower == "0" || lower == "disable" ||
        lower == "false" || lower == "f" || lower == "n") {
        return false;
    }
    return std::nullopt;
}

inline std::optional<float> parseStexFloatToken(std::string_view raw) {
    if (!isSafeMetadataText(raw)) {
        return std::nullopt;
    }
    const std::string_view trimmed = trimAsciiSpaces(raw);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    std::istringstream iss(std::string(trimmed.data(), trimmed.size()));
    iss.imbue(std::locale::classic());
    double val = 0.0;
    iss >> val;
    if (!iss || !iss.eof() || !std::isfinite(val)) {
        return std::nullopt;
    }
    const float f = static_cast<float>(val);
    if (!std::isfinite(f)) {
        return std::nullopt;
    }
    return canonicalZero(f);
}

inline std::optional<std::array<std::uint8_t, 4>> parseRgbOrRgbaTokens(
    std::string_view raw,
    bool allowAlpha) {
    if (!isSafeMetadataText(raw)) {
        return std::nullopt;
    }
    const std::string_view trimmed = trimAsciiSpaces(raw);
    if (trimmed.empty()) {
        return std::nullopt;
    }

    // Optional 0xRRGGBB or #RRGGBB hex form.
    if ((trimmed.size() == 8u && (trimmed[0] == '0' && (trimmed[1] == 'x' || trimmed[1] == 'X'))) ||
        (trimmed.size() == 7u && trimmed[0] == '#')) {
        const std::string_view hex = (trimmed[0] == '#') ? trimmed.substr(1u) : trimmed.substr(2u);
        std::uint32_t packed = 0u;
        for (char c : hex) {
            std::uint32_t nib = 0u;
            if (c >= '0' && c <= '9') nib = static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') nib = static_cast<std::uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') nib = static_cast<std::uint32_t>(10 + (c - 'A'));
            else return std::nullopt;
            packed = (packed << 4u) | nib;
        }
        return std::array<std::uint8_t, 4>{
            static_cast<std::uint8_t>((packed >> 16u) & 0xFFu),
            static_cast<std::uint8_t>((packed >> 8u) & 0xFFu),
            static_cast<std::uint8_t>(packed & 0xFFu),
            255u,
        };
    }

    std::vector<int> comps;
    comps.reserve(4u);
    std::size_t pos = 0u;
    while (pos < trimmed.size()) {
        while (pos < trimmed.size() &&
               (trimmed[pos] == ' ' || trimmed[pos] == '\t' || trimmed[pos] == ',')) {
            ++pos;
        }
        if (pos >= trimmed.size()) {
            break;
        }
        const std::size_t start = pos;
        while (pos < trimmed.size() &&
               trimmed[pos] != ' ' && trimmed[pos] != '\t' && trimmed[pos] != ',') {
            if (!isAsciiDigit(trimmed[pos])) {
                return std::nullopt;
            }
            ++pos;
        }
        const std::string_view tok = trimmed.substr(start, pos - start);
        if (tok.empty() || tok.size() > 3u) {
            return std::nullopt;
        }
        int val = 0;
        for (char ch : tok) {
            val = val * 10 + (ch - '0');
        }
        if (val < 0 || val > 255) {
            return std::nullopt;
        }
        comps.push_back(val);
        if (comps.size() > 4u) {
            return std::nullopt;
        }
    }

    if (comps.size() == 3u) {
        return std::array<std::uint8_t, 4>{
            static_cast<std::uint8_t>(comps[0]),
            static_cast<std::uint8_t>(comps[1]),
            static_cast<std::uint8_t>(comps[2]),
            255u,
        };
    }
    if (allowAlpha && comps.size() == 4u) {
        return std::array<std::uint8_t, 4>{
            static_cast<std::uint8_t>(comps[0]),
            static_cast<std::uint8_t>(comps[1]),
            static_cast<std::uint8_t>(comps[2]),
            static_cast<std::uint8_t>(comps[3]),
        };
    }
    return std::nullopt;
}

inline const std::string* findStexTagCI(const StexTexture& stex, std::string_view key) noexcept {
    for (const auto& kv : stex.headerTags) {
        if (equalsIgnoreCaseAscii(kv.first, key)) {
            return &kv.second;
        }
    }
    for (const auto& kv : stex.descriptorTags) {
        if (equalsIgnoreCaseAscii(kv.first, key)) {
            return &kv.second;
        }
    }
    return nullptr;
}

inline StexAlphaCompareFunc parseStexAlphaFunc(std::string_view raw) noexcept {
    const std::string lower = toLowerAscii(trimAsciiSpaces(raw));
    if (lower == "greater" || lower == "gt") return StexAlphaCompareFunc::Greater;
    if (lower == "greaterequal" || lower == "ge") return StexAlphaCompareFunc::GreaterEqual;
    if (lower == "notequal" || lower == "ne") return StexAlphaCompareFunc::NotEqual;
    if (lower == "always") return StexAlphaCompareFunc::Always;
    if (lower == "never") return StexAlphaCompareFunc::Never;
    if (lower == "less" || lower == "lt") return StexAlphaCompareFunc::Less;
    if (lower == "lessequal" || lower == "le") return StexAlphaCompareFunc::LessEqual;
    if (lower == "equal" || lower == "eq") return StexAlphaCompareFunc::Equal;
    return StexAlphaCompareFunc::Unspecified;
}

inline float alphaRefForClipShader(StexAlphaCompareFunc func, float refByte) noexcept {
    const float clampedByte = maxVal(0.f, minVal(255.f, refByte));
    switch (func) {
        case StexAlphaCompareFunc::NotEqual:
            // D3D7 NotEqual 0 -> pass for alpha >= 1 -> clip(a - 0.5/255).
            return clamp01((clampedByte + 0.5f) / 255.f);
        case StexAlphaCompareFunc::Greater:
        case StexAlphaCompareFunc::Unspecified:
            // D3D7 Greater ref -> pass for alpha >= ref + 1 -> midpoint (ref + 0.5)/255.
            return clamp01((clampedByte + 0.5f) / 255.f);
        case StexAlphaCompareFunc::GreaterEqual:
            // D3D7 GreaterEqual ref -> pass for alpha >= ref -> midpoint (ref - 0.5)/255.
            return clamp01(maxVal(0.f, clampedByte - 0.5f) / 255.f);
        case StexAlphaCompareFunc::Always:
            return 0.f;
        case StexAlphaCompareFunc::Never:
            return 1.f;
        case StexAlphaCompareFunc::Less:
        case StexAlphaCompareFunc::LessEqual:
        case StexAlphaCompareFunc::Equal:
            return clamp01(clampedByte / 255.f);
    }
    return clamp01((clampedByte + 0.5f) / 255.f);
}

enum class CandidateStatus : std::uint8_t {
    Resolved = 0,
    Ambiguous = 1,
    NotFound = 2,
};

struct StxLookupResult {
    CandidateStatus status = CandidateStatus::NotFound;
    std::optional<std::uint32_t> assetId;
    bool swappedImageExtension = false;
    std::string matchedQuery;
    std::string pathHint;
};

inline StxLookupResult resolveStxInIndex(const MaterialIndex& index, std::string_view rawRef) {
    MaterialResolveOptions opts{};
    opts.allowUniqueBasename = true;
    opts.allowUnqualifiedStxExtension = true;

    const MaterialResolution first = index.resolve(rawRef, opts);
    if (first.resolved()) {
        return StxLookupResult{CandidateStatus::Resolved, first.textureId, false, std::string(rawRef)};
    }
    if (first.status == MaterialResolutionStatus::AmbiguousExactLabel ||
        first.status == MaterialResolutionStatus::AmbiguousBasename) {
        return StxLookupResult{CandidateStatus::Ambiguous, std::nullopt, false, std::string(rawRef)};
    }
    if (first.status != MaterialResolutionStatus::NotFound || first.normalizedBasename.empty()) {
        return StxLookupResult{CandidateStatus::NotFound, std::nullopt, false, {}};
    }

    const std::string& base = first.normalizedBasename;
    if (!endsWithAscii(base, ".stx")) {
        if (base.find('.') == std::string::npos) {
            const MaterialResolution byStem = index.resolve(base, opts);
            if (byStem.resolved()) {
                return StxLookupResult{CandidateStatus::Resolved, byStem.textureId, false, base};
            }
            if (byStem.status == MaterialResolutionStatus::AmbiguousExactLabel ||
                byStem.status == MaterialResolutionStatus::AmbiguousBasename) {
                return StxLookupResult{CandidateStatus::Ambiguous, std::nullopt, false, base};
            }
        } else {
            static constexpr std::array<std::string_view, 8> kSourceImageExts = {
                ".tga", ".bmp", ".pcx", ".dds", ".tif", ".tiff", ".png", ".jpg",
            };
            for (std::string_view ext : kSourceImageExts) {
                if (endsWithAscii(base, ext) && base.size() > ext.size()) {
                    const std::string swapped = base.substr(0u, base.size() - ext.size()) + ".stx";
                    const MaterialResolution bySwap = index.resolve(swapped, opts);
                    if (bySwap.resolved()) {
                        return StxLookupResult{CandidateStatus::Resolved, bySwap.textureId, true, swapped};
                    }
                    if (bySwap.status == MaterialResolutionStatus::AmbiguousExactLabel ||
                        bySwap.status == MaterialResolutionStatus::AmbiguousBasename) {
                        return StxLookupResult{CandidateStatus::Ambiguous, std::nullopt, true, swapped};
                    }
                    break;
                }
            }
        }
    }
    return StxLookupResult{CandidateStatus::NotFound, std::nullopt, false, {}};
}

struct CatalogKind24Index {
    struct Entry {
        CatalogId catalogId = 0u;
        std::optional<std::uint32_t> resolvedAssetId;
        bool ambiguousStx = false;
        std::optional<std::uint32_t> scopedAssetId;
        std::string resolvedPathHint;
        std::string scopedPathHint;
    };

    std::vector<Entry> items;
    std::map<std::string, std::vector<std::size_t>> fullKeyMap;
    std::map<std::string, std::vector<std::size_t>> twoPartKeyMap;

    static void appendUnique(std::vector<std::size_t>& dst, std::size_t idx) {
        if (std::find(dst.begin(), dst.end(), idx) == dst.end()) {
            dst.push_back(idx);
        }
    }

    static CatalogKind24Index build(const Catalog& catalog,
                                    const StxTextureCorpus& stxCorpus,
                                    const ScopedStxSubset* scopedSubset) {
        CatalogKind24Index out{};
        for (const auto& kv : catalog.records) {
            const CatalogId id = kv.first;
            const CatalogRecord& rec = kv.second;
            if (rec.className != "SCatalogItem" || rec.kind != 24u) {
                continue;
            }

            std::vector<std::string> childStrings;
            for (CatalogId childId : rec.children) {
                const auto childIt = catalog.records.find(childId);
                if (childIt == catalog.records.end() ||
                    childIt->second.className != "STextureData") {
                    continue;
                }
                for (const std::string& s : childIt->second.strings) {
                    childStrings.push_back(s);
                }
            }

            std::set<std::uint32_t> childIds;
            std::vector<StxLookupResult> childResults;
            childResults.reserve(childStrings.size());
            std::string singleResolvedHint;
            bool anyAmbig = false;
            for (const std::string& cs : childStrings) {
                const StxLookupResult res = resolveStxInIndex(stxCorpus.index, cs);
                if (res.status == CandidateStatus::Resolved && res.assetId.has_value()) {
                    childIds.insert(*res.assetId);
                    if (singleResolvedHint.empty()) {
                        singleResolvedHint = cs;
                    }
                } else if (res.status == CandidateStatus::Ambiguous) {
                    anyAmbig = true;
                }
                childResults.push_back(res);
            }

            Entry entry{};
            entry.catalogId = id;
            if (childIds.size() == 1u && !anyAmbig) {
                entry.resolvedAssetId = *childIds.begin();
                entry.resolvedPathHint = singleResolvedHint;
            } else if (anyAmbig || childIds.size() > 1u) {
                entry.ambiguousStx = true;
                if (scopedSubset != nullptr && scopedSubset->active) {
                    MaterialResolveOptions scopedOpts{};
                    scopedOpts.allowUniqueBasename = true;
                    scopedOpts.allowUnqualifiedStxExtension = true;
                    std::set<std::uint32_t> scopedIds;
                    std::string singleScopedHint;
                    bool anyScopedAmbig = false;
                    for (std::size_t ri = 0u; ri < childResults.size(); ++ri) {
                        const StxLookupResult& r = childResults[ri];
                        if (r.status == CandidateStatus::Resolved && r.assetId.has_value()) {
                            if (scopedSubset->assetIds.find(*r.assetId) != scopedSubset->assetIds.end()) {
                                scopedIds.insert(*r.assetId);
                                if (singleScopedHint.empty() && ri < childStrings.size()) {
                                    singleScopedHint = childStrings[ri];
                                }
                            }
                        } else if (r.status == CandidateStatus::Ambiguous && !r.matchedQuery.empty()) {
                            const MaterialResolution sr =
                                scopedSubset->index.resolve(r.matchedQuery, scopedOpts);
                            if (sr.resolved()) {
                                scopedIds.insert(*sr.textureId);
                                if (singleScopedHint.empty() && ri < childStrings.size()) {
                                    singleScopedHint = childStrings[ri];
                                }
                            } else if (sr.status == MaterialResolutionStatus::AmbiguousExactLabel ||
                                       sr.status == MaterialResolutionStatus::AmbiguousBasename) {
                                anyScopedAmbig = true;
                            }
                        }
                    }
                    if (scopedIds.size() == 1u && !anyScopedAmbig) {
                        entry.scopedAssetId = *scopedIds.begin();
                        entry.scopedPathHint = singleScopedHint;
                    }
                }
            }

            const std::size_t idx = out.items.size();
            out.items.push_back(entry);

            if (rec.strings.size() >= 2u &&
                !rec.strings[0].empty() && !rec.strings[1].empty() &&
                isSafeMetadataText(rec.strings[0]) && isSafeMetadataText(rec.strings[1])) {
                const std::string suffix = "-" + std::to_string(rec.kind) + "-0";
                if (rec.strings.size() >= 3u && isSafeMetadataText(rec.strings[2])) {
                    const std::string fullKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + suffix);
                    appendUnique(out.fullKeyMap[fullKey], idx);
                    if (!rec.strings[2].empty()) {
                        const std::string twoPartKey = toLowerAscii(
                            rec.strings[0] + "-" + rec.strings[1] + "-" + suffix);
                        appendUnique(out.twoPartKeyMap[twoPartKey], idx);
                    }
                } else if (rec.strings.size() == 2u) {
                    const std::string fullKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + suffix);
                    appendUnique(out.fullKeyMap[fullKey], idx);
                }
            }
        }
        return out;
    }

    StxLookupResult resolve(std::string_view rawRef) const {
        if (rawRef.empty() || !isSafeMetadataText(rawRef)) {
            return {};
        }
        const std::string_view trimmed = trimAsciiSpaces(rawRef);
        if (trimmed.empty()) {
            return {};
        }
        const std::string key = toLowerAscii(trimmed);

        auto evalCandidates = [&](const std::vector<std::size_t>& cands) -> StxLookupResult {
            if (cands.empty()) {
                return {};
            }
            if (cands.size() > 1u) {
                return StxLookupResult{CandidateStatus::Ambiguous, std::nullopt, false, key};
            }
            const Entry& e = items[cands[0]];
            if (e.resolvedAssetId.has_value()) {
                return StxLookupResult{CandidateStatus::Resolved, e.resolvedAssetId, false, key, e.resolvedPathHint};
            }
            if (e.ambiguousStx && e.scopedAssetId.has_value()) {
                return StxLookupResult{CandidateStatus::Resolved, e.scopedAssetId, false, key, e.scopedPathHint};
            }
            if (e.ambiguousStx) {
                return StxLookupResult{CandidateStatus::Ambiguous, std::nullopt, false, key, {}};
            }
            return StxLookupResult{CandidateStatus::NotFound, std::nullopt, false, key, {}};
        };

        if (const auto it = fullKeyMap.find(key); it != fullKeyMap.end()) {
            return evalCandidates(it->second);
        }
        if (const auto it = twoPartKeyMap.find(key); it != twoPartKeyMap.end()) {
            return evalCandidates(it->second);
        }
        return {};
    }
};

struct ModelLookupResult {
    CandidateStatus status = CandidateStatus::NotFound;
    std::optional<std::uint32_t> modelId;
};

inline ModelLookupResult resolveSsmInCorpus(const SsmModelCorpus& corpus, std::string_view rawRef) {
    const std::optional<std::string> base = extractSafeLowerBasename(rawRef);
    if (!base.has_value()) {
        return {};
    }
    const std::string& lowerBase = *base;

    if (endsWithAscii(lowerBase, ".ssm")) {
        const auto it = corpus.filenameMap.find(lowerBase);
        if (it == corpus.filenameMap.end()) {
            return {};
        }
        if (it->second.size() == 1u) {
            return ModelLookupResult{CandidateStatus::Resolved, corpus.entries[it->second[0]].modelId};
        }
        return ModelLookupResult{CandidateStatus::Ambiguous, std::nullopt};
    }

    // Bare stem match (e.g. "pine01" -> "pine01.ssm").
    const auto stemIt = corpus.stemMap.find(lowerBase);
    if (stemIt != corpus.stemMap.end()) {
        if (stemIt->second.size() == 1u) {
            return ModelLookupResult{CandidateStatus::Resolved, corpus.entries[stemIt->second[0]].modelId};
        }
        return ModelLookupResult{CandidateStatus::Ambiguous, std::nullopt};
    }

    const std::string withExt = lowerBase + ".ssm";
    const auto fnIt = corpus.filenameMap.find(withExt);
    if (fnIt != corpus.filenameMap.end()) {
        if (fnIt->second.size() == 1u) {
            return ModelLookupResult{CandidateStatus::Resolved, corpus.entries[fnIt->second[0]].modelId};
        }
        return ModelLookupResult{CandidateStatus::Ambiguous, std::nullopt};
    }
    return {};
}

inline std::string stripOptionalSsmPrefixLower(std::string_view raw) {
    std::string lower = toLowerAscii(trimAsciiSpaces(raw));
    if (lower.size() >= 4u && lower.compare(0u, 4u, "ssm:") == 0) {
        lower.erase(0u, 4u);
    }
    return lower;
}

inline bool isExplicitSsmBasenameLower(std::string_view lowerBase) noexcept {
    return lowerBase.size() > 4u && endsWithAscii(lowerBase, ".ssm");
}

using Kind22ContainerMap = std::unordered_map<std::string, std::vector<const CatalogRecord*>>;

inline Kind22ContainerMap buildKind22ContainerMap(const Catalog& catalog) {
    Kind22ContainerMap out;
    for (const auto& kv : catalog.records) {
        const CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 22u || rec.strings.size() < 3u ||
            !isSafeMetadataText(rec.strings[0]) || !isSafeMetadataText(rec.strings[1]) ||
            !isSafeMetadataText(rec.strings[2])) {
            continue;
        }
        const std::string depKey = toLowerAscii(
            rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + "-22-0");
        out[depKey].push_back(&rec);
    }
    return out;
}

struct CatalogModelFrameResolution {
    bool matchedAnyTargetContainer = false;
    bool matchedAnyFrameFinder = false;
    std::set<std::string> targetSsmBasenames;
    std::set<std::uint32_t> resolvedModelIds;
    bool ambiguousInCorpus = false;
};

// Evaluates a catalog item's SModelFrame -> kind-22 SFileFinder -> .ssm links without
// falling back to sibling entries or bare-stem guesses.
inline CatalogModelFrameResolution resolveCatalogRecordModelFrameSsm(
    const Catalog& catalog,
    const CatalogRecord& rec,
    const SsmModelCorpus& modelCorpus,
    const Kind22ContainerMap& kind22ByKey) {
    CatalogModelFrameResolution out{};
    for (CatalogId childId : rec.children) {
        const auto childIt = catalog.records.find(childId);
        if (childIt == catalog.records.end()) {
            continue;
        }
        const CatalogRecord& child = childIt->second;
        if (child.className != "SModelFrame" || child.strings.size() < 2u ||
            !isSafeMetadataText(child.strings[0]) || !isSafeMetadataText(child.strings[1])) {
            continue;
        }
        const std::string targetContainer = toLowerAscii(trimAsciiSpaces(child.strings[0]));
        const std::string targetFinder = stripOptionalSsmPrefixLower(child.strings[1]);
        if (targetFinder.empty()) {
            continue;
        }

        auto inspectKind22 = [&](const CatalogRecord& dep) -> bool {
            if (dep.className != "SCatalogItem" || dep.kind != 22u || dep.strings.size() < 3u ||
                !isSafeMetadataText(dep.strings[0]) || !isSafeMetadataText(dep.strings[1]) ||
                !isSafeMetadataText(dep.strings[2])) {
                return false;
            }
            const std::string depKey = toLowerAscii(
                dep.strings[0] + "-" + dep.strings[1] + "-" + dep.strings[2] + "-22-0");
            if (!targetContainer.empty() && depKey != targetContainer) {
                return false;
            }
            out.matchedAnyTargetContainer = true;
            for (CatalogId ffId : dep.children) {
                const auto ffIt = catalog.records.find(ffId);
                if (ffIt == catalog.records.end() ||
                    ffIt->second.className != "SFileFinder" ||
                    ffIt->second.strings.size() < 2u ||
                    !isSafeMetadataText(ffIt->second.strings[0]) ||
                    !isSafeMetadataText(ffIt->second.strings[1])) {
                    continue;
                }
                if (stripOptionalSsmPrefixLower(ffIt->second.strings[0]) != targetFinder) {
                    continue;
                }
                const auto lowerBase = extractSafeLowerBasename(ffIt->second.strings[1]);
                if (!lowerBase.has_value() || !isExplicitSsmBasenameLower(*lowerBase)) {
                    continue;
                }
                out.matchedAnyFrameFinder = true;
                out.targetSsmBasenames.insert(*lowerBase);
                const ModelLookupResult r = resolveSsmInCorpus(modelCorpus, *lowerBase);
                if (r.status == CandidateStatus::Ambiguous) {
                    out.ambiguousInCorpus = true;
                } else if (r.status == CandidateStatus::Resolved && r.modelId.has_value()) {
                    out.resolvedModelIds.insert(*r.modelId);
                }
            }
            return true;
        };

        bool matchedTargetContainerInDeps = false;
        for (CatalogId depId : rec.dependencies) {
            const auto depIt = catalog.records.find(depId);
            if (depIt != catalog.records.end() && depIt->second.kind == 22u) {
                if (inspectKind22(depIt->second)) {
                    matchedTargetContainerInDeps = true;
                }
            }
        }
        if (!matchedTargetContainerInDeps && !targetContainer.empty()) {
            const auto mapIt = kind22ByKey.find(targetContainer);
            if (mapIt != kind22ByKey.end()) {
                for (const CatalogRecord* depPtr : mapIt->second) {
                    if (depPtr != nullptr) {
                        inspectKind22(*depPtr);
                    }
                }
            }
        }
    }
    return out;
}

struct CatalogModelIndex {
    struct Entry {
        CatalogId catalogId = 0u;
        std::optional<std::uint32_t> resolvedModelId;
        bool ambiguousModel = false;
    };

    std::vector<Entry> items;
    std::map<std::string, std::vector<std::size_t>> compositeKeyMap;
    std::map<std::string, std::vector<std::size_t>> labelKeyMap;
    std::map<std::string, std::vector<std::size_t>> animalFinderKeyMap;

    static void appendUnique(std::vector<std::size_t>& dst, std::size_t idx) {
        if (std::find(dst.begin(), dst.end(), idx) == dst.end()) {
            dst.push_back(idx);
        }
    }

    static CatalogModelIndex build(const Catalog& catalog, const SsmModelCorpus& modelCorpus) {
        CatalogModelIndex out{};
        const Kind22ContainerMap kind22ByKey = buildKind22ContainerMap(catalog);
        for (const auto& kv : catalog.records) {
            const CatalogId id = kv.first;
            const CatalogRecord& rec = kv.second;
            if (rec.className != "SCatalogItem") {
                continue;
            }
            if (rec.kind != 19u && rec.kind != 3u && rec.kind != 17u && rec.kind != 1u) {
                continue;
            }

            // Tier 0 (verified Dino.cat kind-19 link chain): match each SModelFrame child's
            // (containerKey, finderKey) pair directly against the targeted kind-22 container's
            // matching SFileFinder child so shared containers (ModelFiles-Ambient--22-0,
            // ModelFiles-Trophies--22-0) never poison a unique item with sibling .ssm files,
            // and explicit missing targets never fall through to legacy scans or substitutions.
            const CatalogModelFrameResolution frameRes =
                resolveCatalogRecordModelFrameSsm(catalog, rec, modelCorpus, kind22ByKey);

            Entry entry{};
            entry.catalogId = id;
            if (frameRes.matchedAnyFrameFinder) {
                if (frameRes.targetSsmBasenames.size() > 1u ||
                    frameRes.resolvedModelIds.size() > 1u ||
                    frameRes.ambiguousInCorpus) {
                    entry.ambiguousModel = true;
                } else if (frameRes.resolvedModelIds.size() == 1u) {
                    entry.resolvedModelId = *frameRes.resolvedModelIds.begin();
                }
                // Explicit SModelFrame -> SFileFinder .ssm absent from modelCorpus: stay NotFound.
            } else if (frameRes.matchedAnyTargetContainer) {
                // Explicit SModelFrame targeted an existing kind-22 container without a matching
                // SFileFinder entry: stay NotFound rather than substituting sibling files.
            } else {
                std::vector<std::string> candidateStrings;
                for (std::size_t s = 0u; s < rec.strings.size(); ++s) {
                    if (!rec.strings[s].empty() && isSafeMetadataText(rec.strings[s])) {
                        candidateStrings.push_back(rec.strings[s]);
                    }
                }
                for (CatalogId childId : rec.children) {
                    const auto childIt = catalog.records.find(childId);
                    if (childIt == catalog.records.end()) {
                        continue;
                    }
                    const CatalogRecord& child = childIt->second;
                    if (child.className != "SModelFrame" &&
                        child.className != "SFrame" &&
                        child.className != "SFileFinder") {
                        continue;
                    }
                    for (const std::string& cs : child.strings) {
                        if (!cs.empty() && isSafeMetadataText(cs)) {
                            candidateStrings.push_back(cs);
                        }
                    }
                }
                for (CatalogId depId : rec.dependencies) {
                    const auto depIt = catalog.records.find(depId);
                    if (depIt == catalog.records.end() || depIt->second.kind != 22u) {
                        continue;
                    }
                    for (CatalogId ffId : depIt->second.children) {
                        const auto ffIt = catalog.records.find(ffId);
                        if (ffIt == catalog.records.end() || ffIt->second.className != "SFileFinder") {
                            continue;
                        }
                        for (const std::string& fsStr : ffIt->second.strings) {
                            if (!fsStr.empty() && isSafeMetadataText(fsStr)) {
                                candidateStrings.push_back(fsStr);
                            }
                        }
                    }
                }

                std::set<std::string> explicitSsmTargets;
                std::set<std::uint32_t> explicitSsmIds;
                std::set<std::uint32_t> stemIds;
                bool anyExplicitAmbig = false;
                bool anyStemAmbig = false;
                for (const std::string& cand : candidateStrings) {
                    const std::optional<std::string> lowerBase = extractSafeLowerBasename(cand);
                    if (!lowerBase.has_value()) {
                        continue;
                    }
                    const bool isExplicitSsm = isExplicitSsmBasenameLower(*lowerBase);
                    if (isExplicitSsm) {
                        explicitSsmTargets.insert(*lowerBase);
                    }
                    const ModelLookupResult r = resolveSsmInCorpus(modelCorpus, cand);
                    if (r.status == CandidateStatus::Ambiguous) {
                        if (isExplicitSsm) {
                            anyExplicitAmbig = true;
                        } else {
                            anyStemAmbig = true;
                        }
                    } else if (r.status == CandidateStatus::Resolved && r.modelId.has_value()) {
                        if (isExplicitSsm) {
                            explicitSsmIds.insert(*r.modelId);
                        } else {
                            stemIds.insert(*r.modelId);
                        }
                    }
                }

                if (!explicitSsmTargets.empty()) {
                    if (explicitSsmTargets.size() > 1u ||
                        explicitSsmIds.size() > 1u ||
                        anyExplicitAmbig) {
                        entry.ambiguousModel = true;
                    } else if (explicitSsmIds.size() == 1u) {
                        entry.resolvedModelId = *explicitSsmIds.begin();
                    }
                    // Explicit .ssm reference missing from modelCorpus: stay NotFound (no stem substitution).
                } else if (anyStemAmbig || stemIds.size() > 1u) {
                    entry.ambiguousModel = true;
                } else if (stemIds.size() == 1u) {
                    entry.resolvedModelId = *stemIds.begin();
                }
            }

            const std::size_t idx = out.items.size();
            out.items.push_back(entry);

            if (rec.strings.size() >= 2u &&
                !rec.strings[0].empty() && !rec.strings[1].empty() &&
                isSafeMetadataText(rec.strings[0]) && isSafeMetadataText(rec.strings[1])) {
                const std::string suffix = "-" + std::to_string(rec.kind) + "-0";
                if (rec.strings.size() >= 3u && isSafeMetadataText(rec.strings[2])) {
                    appendUnique(
                        out.compositeKeyMap[toLowerAscii(
                            rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + suffix)],
                        idx);
                    if (!rec.strings[2].empty()) {
                        appendUnique(
                            out.compositeKeyMap[toLowerAscii(
                                rec.strings[0] + "-" + rec.strings[1] + "-" + suffix)],
                            idx);
                    }
                } else {
                    appendUnique(
                        out.compositeKeyMap[toLowerAscii(
                            rec.strings[0] + "-" + rec.strings[1] + "-" + suffix)],
                        idx);
                }
                appendUnique(out.labelKeyMap[toLowerAscii(rec.strings[0] + "-" + rec.strings[1])], idx);
                appendUnique(out.labelKeyMap[toLowerAscii(rec.strings[1])], idx);
            }
        }

        // Verified Dino.cat ModelFiles-Animals--22-0 container fallback: resolves canonical
        // live animal SFileFinder keys (e.g. "Styracosaurus" -> styrachosaurus.SSM,
        // "Iguanodon" -> iguanadon.SSM, "TRex" -> t_rex.SSM) strictly after direct .ssm and
        // kind-19 keys, preserving all prop/vegetation/trophy resolution untouched.
        if (const auto animalsIt = kind22ByKey.find("modelfiles-animals--22-0");
            animalsIt != kind22ByKey.end() && animalsIt->second.size() == 1u &&
            animalsIt->second[0] != nullptr) {
            const CatalogRecord& animalsRec = *animalsIt->second[0];
            for (CatalogId ffId : animalsRec.children) {
                const auto ffIt = catalog.records.find(ffId);
                if (ffIt == catalog.records.end() ||
                    ffIt->second.className != "SFileFinder" ||
                    ffIt->second.strings.size() < 2u ||
                    !isSafeMetadataText(ffIt->second.strings[0]) ||
                    !isSafeMetadataText(ffIt->second.strings[1])) {
                    continue;
                }
                const std::string finderKey = stripOptionalSsmPrefixLower(ffIt->second.strings[0]);
                const auto lowerBase = extractSafeLowerBasename(ffIt->second.strings[1]);
                if (finderKey.empty() || !lowerBase.has_value() ||
                    !isExplicitSsmBasenameLower(*lowerBase)) {
                    continue;
                }
                Entry entry{};
                entry.catalogId = ffId;
                const ModelLookupResult r = resolveSsmInCorpus(modelCorpus, *lowerBase);
                if (r.status == CandidateStatus::Ambiguous) {
                    entry.ambiguousModel = true;
                } else if (r.status == CandidateStatus::Resolved && r.modelId.has_value()) {
                    entry.resolvedModelId = *r.modelId;
                }
                const std::size_t idx = out.items.size();
                out.items.push_back(entry);
                appendUnique(out.animalFinderKeyMap[finderKey], idx);
            }
        }
        return out;
    }

    ModelLookupResult resolve(std::string_view rawRef) const {
        if (rawRef.empty() || !isSafeMetadataText(rawRef)) {
            return {};
        }
        const std::string_view trimmed = trimAsciiSpaces(rawRef);
        if (trimmed.empty()) {
            return {};
        }
        const std::string key = toLowerAscii(trimmed);

        auto evalCandidates = [&](const std::vector<std::size_t>& cands) -> ModelLookupResult {
            if (cands.empty()) {
                return {};
            }
            if (cands.size() > 1u) {
                return ModelLookupResult{CandidateStatus::Ambiguous, std::nullopt};
            }
            const Entry& e = items[cands[0]];
            if (e.resolvedModelId.has_value()) {
                return ModelLookupResult{CandidateStatus::Resolved, e.resolvedModelId};
            }
            if (e.ambiguousModel) {
                return ModelLookupResult{CandidateStatus::Ambiguous, std::nullopt};
            }
            return ModelLookupResult{CandidateStatus::NotFound, std::nullopt};
        };

        if (const auto it = compositeKeyMap.find(key); it != compositeKeyMap.end()) {
            return evalCandidates(it->second);
        }
        if (const auto it = labelKeyMap.find(key); it != labelKeyMap.end()) {
            return evalCandidates(it->second);
        }
        if (const auto it = animalFinderKeyMap.find(key); it != animalFinderKeyMap.end()) {
            return evalCandidates(it->second);
        }
        return {};
    }
};

struct TextureRequestKey {
    ModelTextureKind kind = ModelTextureKind::StexFile;
    std::uint32_t stxAssetId = 0u;
    ColorKeySpec colorKey{};
    std::array<std::uint8_t, 4> solidRgba{255u, 255u, 255u, 255u};
    bool expand5551BinaryAlpha = true;
    bool applyFogViewLift = false;
    std::uint32_t fogLiftGainBits = 0u;
    bool hasExternalImage = false;
    std::uint32_t externalRgbImageId = 0u;
    std::uint32_t externalAlphaImageId = 0u;
    bool preserveCutoutMipCoverage = false;
    std::uint32_t cutoutAlphaRefBits = 0u;

    bool operator<(const TextureRequestKey& rhs) const noexcept {
        if (kind != rhs.kind) return kind < rhs.kind;
        if (stxAssetId != rhs.stxAssetId) return stxAssetId < rhs.stxAssetId;
        if (solidRgba != rhs.solidRgba) return solidRgba < rhs.solidRgba;
        if (expand5551BinaryAlpha != rhs.expand5551BinaryAlpha) {
            return expand5551BinaryAlpha < rhs.expand5551BinaryAlpha;
        }
        if (applyFogViewLift != rhs.applyFogViewLift) return applyFogViewLift < rhs.applyFogViewLift;
        if (fogLiftGainBits != rhs.fogLiftGainBits) return fogLiftGainBits < rhs.fogLiftGainBits;
        if (hasExternalImage != rhs.hasExternalImage) return hasExternalImage < rhs.hasExternalImage;
        if (externalRgbImageId != rhs.externalRgbImageId) return externalRgbImageId < rhs.externalRgbImageId;
        if (externalAlphaImageId != rhs.externalAlphaImageId) return externalAlphaImageId < rhs.externalAlphaImageId;
        if (preserveCutoutMipCoverage != rhs.preserveCutoutMipCoverage) {
            return preserveCutoutMipCoverage < rhs.preserveCutoutMipCoverage;
        }
        if (cutoutAlphaRefBits != rhs.cutoutAlphaRefBits) return cutoutAlphaRefBits < rhs.cutoutAlphaRefBits;
        if (colorKey.enabled != rhs.colorKey.enabled) return colorKey.enabled < rhs.colorKey.enabled;
        if (!colorKey.enabled) return false;
        if (colorKey.rgb != rhs.colorKey.rgb) return colorKey.rgb < rhs.colorKey.rgb;
        if (colorKey.tolerance != rhs.colorKey.tolerance) return colorKey.tolerance < rhs.colorKey.tolerance;
        if (colorKey.applyToAllMips != rhs.colorKey.applyToAllMips) {
            return colorKey.applyToAllMips < rhs.colorKey.applyToAllMips;
        }
        if (colorKey.promoteOpaqueToAlphaTest != rhs.colorKey.promoteOpaqueToAlphaTest) {
            return colorKey.promoteOpaqueToAlphaTest < rhs.colorKey.promoteOpaqueToAlphaTest;
        }
        return colorKey.bleedRgbIntoKeyedPixels < rhs.colorKey.bleedRgbIntoKeyedPixels;
    }
};

inline std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

inline bool pixelMatchesColorKey(std::uint8_t r,
                                 std::uint8_t g,
                                 std::uint8_t b,
                                 const ColorKeySpec& key) noexcept {
    const int dr = std::abs(static_cast<int>(r) - static_cast<int>(key.rgb[0]));
    const int dg = std::abs(static_cast<int>(g) - static_cast<int>(key.rgb[1]));
    const int db = std::abs(static_cast<int>(b) - static_cast<int>(key.rgb[2]));
    const int tol = static_cast<int>(key.tolerance);
    return dr <= tol && dg <= tol && db <= tol;
}

inline void applySoftShoulderLift(TextureUploadPlan& plan, float gain) noexcept {
    if (!std::isfinite(gain) || !(gain > 0.f) || gain == 1.f) {
        return;
    }
    std::array<std::uint8_t, 256> lut{};
    const float gainMinusOne = gain - 1.f;
    for (std::size_t i = 0u; i < lut.size(); ++i) {
        const float x = static_cast<float>(i) / 255.f;
        const float denom = 1.f + gainMinusOne * x;
        const float lifted = (denom > 0.f) ? ((gain * x) / denom) : x;
        lut[i] = floatToByte(lifted);
    }
    for (auto& lvl : plan.levels) {
        for (std::size_t p = 0u; p + 3u < lvl.rgba.size(); p += 4u) {
            lvl.rgba[p + 0u] = lut[lvl.rgba[p + 0u]];
            lvl.rgba[p + 1u] = lut[lvl.rgba[p + 1u]];
            lvl.rgba[p + 2u] = lut[lvl.rgba[p + 2u]];
        }
    }
}

inline void maybeExpand5551BinaryAlpha(TextureUploadPlan& plan) noexcept {
    if (plan.alphaSemantics != StexAlphaSemantics::MaskByte5551) {
        return;
    }
    std::uint8_t maxAlpha = 0u;
    for (const auto& lvl : plan.levels) {
        for (std::size_t p = 3u; p < lvl.rgba.size(); p += 4u) {
            if (lvl.rgba[p] > maxAlpha) {
                maxAlpha = lvl.rgba[p];
            }
        }
    }
    if (maxAlpha != 1u) {
        return;
    }
    for (auto& lvl : plan.levels) {
        for (std::size_t p = 3u; p < lvl.rgba.size(); p += 4u) {
            lvl.rgba[p] = (lvl.rgba[p] >= 1u) ? 255u : 0u;
        }
    }
}

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline double dot3d(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3d cross3d(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline Vec3d normalize3d(Vec3d v, Vec3d fallback) noexcept {
    const double lenSq = dot3d(v, v);
    if (!std::isfinite(lenSq) || !(lenSq > 1e-24)) {
        return fallback;
    }
    const double len = std::sqrt(lenSq);
    if (!std::isfinite(len) || !(len > 1e-12)) {
        return fallback;
    }
    return Vec3d{v.x / len, v.y / len, v.z / len};
}

inline std::array<std::array<double, 3>, 3> axisBasis3x3(ModelAxisConvention c) noexcept {
    switch (c) {
        case ModelAxisConvention::YUpIdentity:
            return {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
        case ModelAxisConvention::ZUpToYUpRotateXNeg90:
            return {{{1.0, 0.0, 0.0}, {0.0, 0.0, -1.0}, {0.0, 1.0, 0.0}}};
        case ModelAxisConvention::ZUpToYUpSwapYZ:
            return {{{1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}}};
        case ModelAxisConvention::ZUpToYUpRemap120NegYZX:
            return {{{0.0, 0.0, 1.0}, {-1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}};
    }
    return {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
}

inline Vec3d mulRowVec3x3(Vec3d v, const std::array<std::array<double, 3>, 3>& m) noexcept {
    return Vec3d{
        v.x * m[0][0] + v.y * m[1][0] + v.z * m[2][0],
        v.x * m[0][1] + v.y * m[1][1] + v.z * m[2][1],
        v.x * m[0][2] + v.y * m[1][2] + v.z * m[2][2],
    };
}

struct SsmGroupAndWaterTagInfo {
    std::vector<std::uint32_t> groupFlags0;
    bool hasExplicitClipToWaterTag = false;
};

// Extracts per-group flags0 u32 values and checks whether the SSMO v1 model carries an explicit
// "ClipToWater" model tag in a single in-memory pass without filesystem I/O.
inline SsmGroupAndWaterTagInfo readSsmGroupFlags0AndWaterTag(const std::vector<char>& bytes) {
    SsmGroupAndWaterTagInfo out{};
    const std::size_t end = bytes.size();
    std::size_t pos = 0u;
    auto readU8 = [&](std::uint8_t& val) noexcept -> bool {
        if (1u > end - pos) return false;
        val = static_cast<std::uint8_t>(bytes[pos]);
        pos += 1u;
        return true;
    };
    auto readU16 = [&](std::uint16_t& val) noexcept -> bool {
        if (2u > end - pos) return false;
        const std::uint8_t b0 = static_cast<std::uint8_t>(bytes[pos]);
        const std::uint8_t b1 = static_cast<std::uint8_t>(bytes[pos + 1u]);
        val = static_cast<std::uint16_t>(static_cast<std::uint16_t>(b0) |
                                         (static_cast<std::uint16_t>(b1) << 8u));
        pos += 2u;
        return true;
    };
    auto readU32 = [&](std::uint32_t& val) noexcept -> bool {
        if (4u > end - pos) return false;
        const std::uint32_t b0 = static_cast<std::uint8_t>(bytes[pos]);
        const std::uint32_t b1 = static_cast<std::uint8_t>(bytes[pos + 1u]);
        const std::uint32_t b2 = static_cast<std::uint8_t>(bytes[pos + 2u]);
        const std::uint32_t b3 = static_cast<std::uint8_t>(bytes[pos + 3u]);
        val = b0 | (b1 << 8u) | (b2 << 16u) | (b3 << 24u);
        pos += 4u;
        return true;
    };
    auto skipBytes = [&](std::size_t n) noexcept -> bool {
        if (n > end - pos) return false;
        pos += n;
        return true;
    };
    auto skipU16String = [&]() noexcept -> bool {
        std::uint16_t len = 0u;
        if (!readU16(len)) return false;
        return skipBytes(static_cast<std::size_t>(len));
    };

    if (end < 22u || std::memcmp(bytes.data(), "SSMO", 4u) != 0) {
        return out;
    }
    pos = 4u;
    std::uint32_t version = 0u;
    if (!readU32(version) || version != 1u) {
        return out;
    }
    std::uint16_t vertices = 0u, triangles = 0u, materials = 0u;
    std::uint16_t frameCount = 0u, animations = 0u, groups = 0u, modelTags = 0u;
    if (!readU16(vertices) || !readU16(triangles) || !readU16(materials) ||
        !readU16(frameCount) || !readU16(animations) || !readU16(groups) ||
        !readU16(modelTags)) {
        return out;
    }

    if (!skipBytes(static_cast<std::size_t>(triangles) * 36u)) {
        return out;
    }
    for (std::uint16_t m = 0u; m < materials; ++m) {
        if (!skipBytes(4u) || !skipU16String()) {
            return out;
        }
    }
    const std::size_t vertexFrameBytes = static_cast<std::size_t>(vertices) * 12u;
    for (std::uint16_t f = 0u; f < frameCount; ++f) {
        if (!skipBytes(8u) || !skipU16String() ||
            !skipBytes(static_cast<std::size_t>(groups)) ||
            !skipBytes(vertexFrameBytes)) {
            return out;
        }
    }
    for (std::uint16_t a = 0u; a < animations; ++a) {
        std::uint16_t keyCount = 0u;
        if (!skipBytes(8u) || !readU16(keyCount) || !skipU16String() ||
            !skipBytes(static_cast<std::size_t>(keyCount) * 6u)) {
            return out;
        }
    }

    out.groupFlags0.reserve(groups);
    for (std::uint16_t g = 0u; g < groups; ++g) {
        std::uint32_t gFlags0 = 0u;
        std::uint32_t gFlags1 = 0u;
        if (!readU32(gFlags0) || !readU32(gFlags1) || !skipU16String()) {
            out.groupFlags0.clear();
            return out;
        }
        (void)gFlags1;
        out.groupFlags0.push_back(gFlags0);

        std::uint16_t skinCount = 0u;
        if (!readU16(skinCount)) {
            out.groupFlags0.clear();
            return out;
        }
        for (std::uint16_t s = 0u; s < skinCount; ++s) {
            if (!skipBytes(2u) || !skipU16String()) {
                out.groupFlags0.clear();
                return out;
            }
        }
        std::uint16_t groupTags = 0u;
        if (!readU16(groupTags)) {
            out.groupFlags0.clear();
            return out;
        }
        if (groupTags > 0u) {
            std::uint8_t marker = 0u;
            if (!readU8(marker)) {
                out.groupFlags0.clear();
                return out;
            }
            (void)marker;
            for (std::uint16_t t = 0u; t < groupTags; ++t) {
                if (!skipU16String() || !skipU16String()) {
                    out.groupFlags0.clear();
                    return out;
                }
            }
        }
    }

    if (modelTags > 0u) {
        std::uint8_t marker = 0u;
        if (!readU8(marker)) {
            return out;
        }
        (void)marker;
        for (std::uint16_t t = 0u; t < modelTags; ++t) {
            std::uint16_t keyLen = 0u;
            if (!readU16(keyLen) || static_cast<std::size_t>(keyLen) > end - pos) {
                return out;
            }
            const std::string_view key(bytes.data() + pos, static_cast<std::size_t>(keyLen));
            pos += static_cast<std::size_t>(keyLen);
            if (!skipU16String()) {
                return out;
            }
            if (equalsIgnoreCaseAscii(key, "ClipToWater")) {
                out.hasExplicitClipToWaterTag = true;
            }
        }
    }
    return out;
}

// Extracts the per-group flags0 u32 from an in-memory SSMO v1 byte buffer without filesystem I/O.
// Used by ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes (0050182E: bit 0x02).
inline std::vector<std::uint32_t> readSsmGroupFlags0(const std::vector<char>& bytes) {
    return readSsmGroupFlags0AndWaterTag(bytes).groupFlags0;
}

inline bool isAffineRowMajor4x4(const Matrix& m) noexcept {
    return m[0][3] == 0.f && m[1][3] == 0.f &&
           m[2][3] == 0.f && m[3][3] == 1.f;
}

struct StaticBatchMergeKey {
    ModelRenderPass pass = ModelRenderPass::Opaque;
    std::uint32_t textureId = 0u;
    DrawState state{};
    std::uint32_t alphaRefBits = 0u;
    bool materialFogEnabled = true;
    bool fogEnabled = false;
    std::uint32_t fogStartBits = 0u;
    std::uint32_t fogEndBits = 0u;
    std::array<std::uint32_t, 3> fogColorBits{};
    std::array<std::uint32_t, 16> viewProjBits{};

    static StaticBatchMergeKey fromBatch(const PlacedModelBatch& pmb) noexcept {
        StaticBatchMergeKey k{};
        k.pass = pmb.pass;
        k.textureId = pmb.batch.texture.id;
        k.state = pmb.batch.state;
        k.alphaRefBits = floatBits(pmb.batch.state.alphaReference);
        k.materialFogEnabled = pmb.materialFogEnabled;
        k.fogEnabled = pmb.batch.fog.enabled;
        k.fogStartBits = floatBits(pmb.batch.fog.start);
        k.fogEndBits = floatBits(pmb.batch.fog.end);
        for (std::size_t c = 0u; c < 3u; ++c) {
            k.fogColorBits[c] = floatBits(pmb.batch.fog.color[c]);
        }
        for (std::size_t r = 0u; r < 4u; ++r) {
            for (std::size_t c = 0u; c < 4u; ++c) {
                k.viewProjBits[r * 4u + c] = floatBits(pmb.batch.viewProjection[r][c]);
            }
        }
        return k;
    }

    bool operator<(const StaticBatchMergeKey& rhs) const noexcept {
        if (pass != rhs.pass) return static_cast<std::uint8_t>(pass) < static_cast<std::uint8_t>(rhs.pass);
        if (textureId != rhs.textureId) return textureId < rhs.textureId;
        if (state.addressU != rhs.state.addressU) return static_cast<std::uint8_t>(state.addressU) < static_cast<std::uint8_t>(rhs.state.addressU);
        if (state.addressV != rhs.state.addressV) return static_cast<std::uint8_t>(state.addressV) < static_cast<std::uint8_t>(rhs.state.addressV);
        if (state.filter != rhs.state.filter) return static_cast<std::uint8_t>(state.filter) < static_cast<std::uint8_t>(rhs.state.filter);
        if (state.alpha != rhs.state.alpha) return static_cast<std::uint8_t>(state.alpha) < static_cast<std::uint8_t>(rhs.state.alpha);
        if (alphaRefBits != rhs.alphaRefBits) return alphaRefBits < rhs.alphaRefBits;
        if (state.depth != rhs.state.depth) return static_cast<std::uint8_t>(state.depth) < static_cast<std::uint8_t>(rhs.state.depth);
        if (state.cull != rhs.state.cull) return static_cast<std::uint8_t>(state.cull) < static_cast<std::uint8_t>(rhs.state.cull);
        if (state.frontCounterClockwise != rhs.state.frontCounterClockwise) return state.frontCounterClockwise < rhs.state.frontCounterClockwise;
        if (state.colorOrder != rhs.state.colorOrder) return static_cast<std::uint8_t>(state.colorOrder) < static_cast<std::uint8_t>(rhs.state.colorOrder);
        if (state.vertexColor != rhs.state.vertexColor) return static_cast<std::uint8_t>(state.vertexColor) < static_cast<std::uint8_t>(rhs.state.vertexColor);
        if (materialFogEnabled != rhs.materialFogEnabled) return materialFogEnabled < rhs.materialFogEnabled;
        if (fogEnabled != rhs.fogEnabled) return fogEnabled < rhs.fogEnabled;
        if (fogStartBits != rhs.fogStartBits) return fogStartBits < rhs.fogStartBits;
        if (fogEndBits != rhs.fogEndBits) return fogEndBits < rhs.fogEndBits;
        if (fogColorBits != rhs.fogColorBits) return fogColorBits < rhs.fogColorBits;
        return viewProjBits < rhs.viewProjBits;
    }
};

} // namespace placed_models
} // namespace detail

// ---------------------------------------------------------------------------
// 1. Explicit Scratch Corpus Scanning (SSM Models and STX Textures)
// ---------------------------------------------------------------------------

// Enumerates regular non-symlink .ssm files directly inside an explicit private scratch
// directory (never searching upward or reading from a game installation).
inline SsmModelCorpus scanFlatSsmFolder(const fs::path& modelDir) {
    std::error_code ec;
    const fs::file_status dirStatus = fs::symlink_status(modelDir, ec);
    require(!ec && !fs::is_symlink(dirStatus) && fs::is_directory(dirStatus),
            "SSM model directory does not exist, is a symlink, or is not a directory");

    struct DiscoveredFile {
        fs::path path;
        std::string filename;
        std::string lowerFilename;
    };
    std::vector<DiscoveredFile> files;

    for (const auto& entry : fs::directory_iterator(modelDir, ec)) {
        require(!ec, "failed while enumerating SSM model directory");
        std::error_code fileEc;
        const fs::file_status st = fs::symlink_status(entry.path(), fileEc);
        if (fileEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string lower = detail::placed_models::toLowerAscii(filename);
        if (!detail::placed_models::endsWithAscii(lower, ".ssm")) {
            continue;
        }
        files.push_back(DiscoveredFile{entry.path(), filename, lower});
    }
    require(!ec, "failed to finish enumerating SSM model directory");

    std::sort(files.begin(), files.end(), [](const DiscoveredFile& a, const DiscoveredFile& b) {
        if (a.lowerFilename != b.lowerFilename) {
            return a.lowerFilename < b.lowerFilename;
        }
        return a.filename < b.filename;
    });

    SsmModelCorpus corpus{};
    corpus.entries.reserve(files.size());
    for (std::size_t i = 0u; i < files.size(); ++i) {
        const auto& f = files[i];
        const bool prefixed = detail::placed_models::hasFourDigitPrefix(f.filename);
        const std::string label = prefixed ? f.filename.substr(5u) : f.filename;
        const std::string normFile = detail::placed_models::toLowerAscii(label);
        const std::string normStem = detail::placed_models::stripExtensionLower(normFile, ".ssm");
        const std::uint32_t modelId = static_cast<std::uint32_t>(i + 1u);
        if (prefixed) {
            ++corpus.prefixedCount;
        }
        const std::size_t idx = corpus.entries.size();
        corpus.idToEntry.emplace(modelId, idx);
        corpus.filenameMap[normFile].push_back(idx);
        if (!normStem.empty()) {
            corpus.stemMap[normStem].push_back(idx);
        }
        corpus.entries.push_back(SsmCorpusEntry{
            modelId,
            f.path,
            f.filename,
            label,
            normFile,
            normStem,
            prefixed,
        });
    }
    return corpus;
}

// Enumerates regular non-symlink .stx files directly inside an explicit private scratch
// directory into a reusable MaterialIndex-backed STX corpus.
inline StxTextureCorpus scanFlatStxTextureFolder(const fs::path& stxDir) {
    std::error_code ec;
    const fs::file_status dirStatus = fs::symlink_status(stxDir, ec);
    require(!ec && !fs::is_symlink(dirStatus) && fs::is_directory(dirStatus),
            "STX texture directory does not exist, is a symlink, or is not a directory");

    struct DiscoveredFile {
        fs::path path;
        std::string filename;
        std::string lowerFilename;
    };
    std::vector<DiscoveredFile> files;

    for (const auto& entry : fs::directory_iterator(stxDir, ec)) {
        require(!ec, "failed while enumerating STX directory");
        std::error_code fileEc;
        const fs::file_status st = fs::symlink_status(entry.path(), fileEc);
        if (fileEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string lower = detail::placed_models::toLowerAscii(filename);
        if (!detail::placed_models::endsWithAscii(lower, ".stx")) {
            continue;
        }
        files.push_back(DiscoveredFile{entry.path(), filename, lower});
    }
    require(!ec, "failed to finish enumerating STX directory");

    std::sort(files.begin(), files.end(), [](const DiscoveredFile& a, const DiscoveredFile& b) {
        if (a.lowerFilename != b.lowerFilename) {
            return a.lowerFilename < b.lowerFilename;
        }
        return a.filename < b.filename;
    });

    StxTextureCorpus corpus{};
    corpus.entries.reserve(files.size());
    for (std::size_t i = 0u; i < files.size(); ++i) {
        const auto& f = files[i];
        const bool prefixed = detail::placed_models::hasFourDigitPrefix(f.filename);
        const std::string label = prefixed ? f.filename.substr(5u) : f.filename;
        const std::uint32_t assetId = static_cast<std::uint32_t>(i + 1u);
        try {
            corpus.addEntry(assetId, f.path, f.filename, label, prefixed);
        } catch (const std::exception&) {
            ++corpus.skippedInvalidLabel;
        }
    }
    return corpus;
}

// ---------------------------------------------------------------------------
// 2. Transforms (Affine Row-Major World Matrices for Frame 0 Placements)
// ---------------------------------------------------------------------------

// Builds the axis-conversion basis matrix converting SSM local vertices into Y-up world space.
inline Matrix makeModelAxisBasisMatrix(ModelAxisConvention convention) {
    require(detail::placed_models::isValidAxisConvention(convention),
            "invalid ModelAxisConvention");
    switch (convention) {
        case ModelAxisConvention::YUpIdentity:
            return identityMatrix();
        case ModelAxisConvention::ZUpToYUpRotateXNeg90:
            // [x, y, z, 1] * M = [x, z, -y, 1] (det = +1)
            return Matrix{{
                {1.f, 0.f,  0.f, 0.f},
                {0.f, 0.f, -1.f, 0.f},
                {0.f, 1.f,  0.f, 0.f},
                {0.f, 0.f,  0.f, 1.f},
            }};
        case ModelAxisConvention::ZUpToYUpSwapYZ:
            // [x, y, z, 1] * M = [x, z, y, 1] (det = -1)
            return Matrix{{
                {1.f, 0.f, 0.f, 0.f},
                {0.f, 0.f, 1.f, 0.f},
                {0.f, 1.f, 0.f, 0.f},
                {0.f, 0.f, 0.f, 1.f},
            }};
        case ModelAxisConvention::ZUpToYUpRemap120NegYZX:
            // [x, y, z, 1] * M = [-y, z, x, 1] (det = -1; 0051DE40 perm={1,2,0} signs={-1,+1,+1})
            return Matrix{{
                { 0.f, 0.f, 1.f, 0.f},
                {-1.f, 0.f, 0.f, 0.f},
                { 0.f, 1.f, 0.f, 0.f},
                { 0.f, 0.f, 0.f, 1.f},
            }};
    }
    return identityMatrix();
}

// Extracts the frame-0 orthonormal anchor frame from the model's "Normal" 2-triangle group
// in post-axisConvention space, matching 1.0.0.1 SSMObject_FindGroupByName (00517840),
// SSMObject_PostLoad_C120 (0051C5D9..0051CE82), and Render_Tree3DObject (00501BA0..00501CF9).
// When ssmGroupFlags0 is provided and non-empty, enforces the 0051C5F8 flags0 bit 0x08 gate
// (groups without bit 0x08 remain identity / length 1.0f at 0051CDC8..0051CE6B).
// Returns std::nullopt when no valid 2-triangle "Normal" anchor exists or spine length is zero.
inline std::optional<SsmNormalAnchorFrame> extractFrame0NormalAnchor(
    const Model& model,
    ModelAxisConvention axisConvention = ModelAxisConvention::ZUpToYUpRemap120NegYZX,
    const std::vector<std::uint32_t>* ssmGroupFlags0 = nullptr) {
    require(detail::placed_models::isValidAxisConvention(axisConvention),
            "invalid ModelAxisConvention");
    if (model.frames.empty() || model.frames[0].empty() || model.groupNames.empty()) {
        return std::nullopt;
    }

    std::optional<std::size_t> normalGroup;
    for (std::size_t g = 0u; g < model.groupNames.size(); ++g) {
        if (detail::placed_models::equalsIgnoreCaseAscii(model.groupNames[g], "Normal")) {
            normalGroup = g;
            break;
        }
    }
    if (!normalGroup.has_value()) {
        return std::nullopt;
    }

    // 0051C5F8..0051C607: SSMObject_PostLoad_C120 only computes an anchor frame when the
    // group's header flags0 has bit 0x08 set (otherwise 0051CDC8 leaves identity, length = 1.0f).
    if (ssmGroupFlags0 != nullptr && !ssmGroupFlags0->empty()) {
        require(ssmGroupFlags0->size() == model.groupNames.size(),
                "ssmGroupFlags0 size mismatch");
        if (((*ssmGroupFlags0)[*normalGroup] & 0x08u) == 0u) {
            return std::nullopt;
        }
    }

    std::array<const Face*, 2> anchorFaces{nullptr, nullptr};
    std::size_t foundFaces = 0u;
    for (const Face& face : model.faces) {
        if (static_cast<std::size_t>(face.group) != *normalGroup) {
            continue;
        }
        if (foundFaces < 2u) {
            anchorFaces[foundFaces] = &face;
        }
        ++foundFaces;
    }
    // 0051C602: anchor extraction requires exactly 2 triangles.
    if (foundFaces != 2u || anchorFaces[0] == nullptr || anchorFaces[1] == nullptr) {
        return std::nullopt;
    }

    const Face& f0 = *anchorFaces[0];
    const Face& f1 = *anchorFaces[1];
    const auto& verts = model.frames[0];
    for (std::size_t k = 0u; k < 3u; ++k) {
        if (static_cast<std::size_t>(f0.idx[k]) >= verts.size() ||
            static_cast<std::size_t>(f1.idx[k]) >= verts.size()) {
            return std::nullopt;
        }
    }
    if (f0.idx[0] == f0.idx[1] || f0.idx[0] == f0.idx[2] || f0.idx[1] == f0.idx[2] ||
        f1.idx[0] == f1.idx[1] || f1.idx[0] == f1.idx[2] || f1.idx[1] == f1.idx[2]) {
        return std::nullopt;
    }

    // 0051C67C..0051C725: identify the 2 shared spine vertices and unshared wing vertices.
    std::array<unsigned, 2> shared{};
    std::size_t sharedCount = 0u;
    unsigned wing0 = 0u;
    std::size_t unshared0Count = 0u;
    for (std::size_t i = 0u; i < 3u; ++i) {
        const unsigned v = f0.idx[i];
        const bool inF1 = (v == f1.idx[0] || v == f1.idx[1] || v == f1.idx[2]);
        if (inF1) {
            if (sharedCount < 2u) {
                shared[sharedCount] = v;
            }
            ++sharedCount;
        } else {
            wing0 = v;
            ++unshared0Count;
        }
    }
    if (sharedCount != 2u || unshared0Count != 1u || shared[0] == shared[1]) {
        return std::nullopt;
    }

    unsigned wing1 = 0u;
    std::size_t unshared1Count = 0u;
    for (std::size_t i = 0u; i < 3u; ++i) {
        const unsigned v = f1.idx[i];
        if (v != shared[0] && v != shared[1]) {
            wing1 = v;
            ++unshared1Count;
        }
    }
    if (unshared1Count != 1u || wing1 == wing0) {
        return std::nullopt;
    }

    const auto basis = detail::placed_models::axisBasis3x3(axisConvention);
    auto remapVert = [&](unsigned idx, detail::placed_models::Vec3d& out) noexcept -> bool {
        const Point& p = verts[static_cast<std::size_t>(idx)];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
        out = detail::placed_models::mulRowVec3x3(
            detail::placed_models::Vec3d{
                static_cast<double>(p.x),
                static_cast<double>(p.y),
                static_cast<double>(p.z),
            },
            basis);
        return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
    };

    detail::placed_models::Vec3d pShared0{};
    detail::placed_models::Vec3d pShared1{};
    detail::placed_models::Vec3d pWing0{};
    detail::placed_models::Vec3d pF0_0{};
    detail::placed_models::Vec3d pF0_1{};
    detail::placed_models::Vec3d pF0_2{};
    if (!remapVert(shared[0], pShared0) ||
        !remapVert(shared[1], pShared1) ||
        !remapVert(wing0, pWing0) ||
        !remapVert(f0.idx[0], pF0_0) ||
        !remapVert(f0.idx[1], pF0_1) ||
        !remapVert(f0.idx[2], pF0_2)) {
        return std::nullopt;
    }

    // 0051C7A0..0051C818: closer shared vertex to tri0's unshared wing is tail (origin);
    // farther shared vertex is tip (forward arrow endpoint).
    const detail::placed_models::Vec3d d0{
        pShared0.x - pWing0.x, pShared0.y - pWing0.y, pShared0.z - pWing0.z};
    const detail::placed_models::Vec3d d1{
        pShared1.x - pWing0.x, pShared1.y - pWing0.y, pShared1.z - pWing0.z};
    const double distSq0 = detail::placed_models::dot3d(d0, d0);
    const double distSq1 = detail::placed_models::dot3d(d1, d1);
    if (!std::isfinite(distSq0) || !std::isfinite(distSq1)) {
        return std::nullopt;
    }
    const detail::placed_models::Vec3d tail = (distSq0 <= distSq1) ? pShared0 : pShared1;
    const detail::placed_models::Vec3d tip = (distSq0 <= distSq1) ? pShared1 : pShared0;

    const detail::placed_models::Vec3d spine{tip.x - tail.x, tip.y - tail.y, tip.z - tail.z};
    const double spineLenSq = detail::placed_models::dot3d(spine, spine);
    if (!std::isfinite(spineLenSq) || !(spineLenSq > 1e-18)) {
        return std::nullopt;
    }
    const double spineLen = std::sqrt(spineLenSq);
    if (!std::isfinite(spineLen) || !(spineLen > 1e-9)) {
        return std::nullopt;
    }
    const detail::placed_models::Vec3d fwd{
        spine.x / spineLen, spine.y / spineLen, spine.z / spineLen};

    // Tri0 normal matches 0051CB68..0051CC9D: (v1-v0) x (v2-v1) == (v1-v0) x (v2-v0).
    // Post-0051DE40, tri0 normal points +Y up on all audited Primal Prey .ssm assets.
    // 0051CC44..0051CC92: if tri0 has zero area, 1.0.0.1 falls back to up0 = (0, 1, 0).
    const detail::placed_models::Vec3d e1{pF0_1.x - pF0_0.x, pF0_1.y - pF0_0.y, pF0_1.z - pF0_0.z};
    const detail::placed_models::Vec3d e2{pF0_2.x - pF0_0.x, pF0_2.y - pF0_0.y, pF0_2.z - pF0_0.z};
    const detail::placed_models::Vec3d rawUp = detail::placed_models::cross3d(e1, e2);
    const double rawUpLenSq = detail::placed_models::dot3d(rawUp, rawUp);
    if (!std::isfinite(rawUpLenSq)) {
        return std::nullopt;
    }
    detail::placed_models::Vec3d up0{0.0, 1.0, 0.0};
    if (rawUpLenSq > 1e-24) {
        const double rawUpLen = std::sqrt(rawUpLenSq);
        if (!std::isfinite(rawUpLen)) {
            return std::nullopt;
        }
        if (rawUpLen > 1e-12) {
            up0 = {rawUp.x / rawUpLen, rawUp.y / rawUpLen, rawUp.z / rawUpLen};
        }
    }

    // Exact 1.0.0.1 Euler extraction (0051CCDA..0051CDB7) and transpose-inverse rotation
    // (00501C1B..00501C45, MatRotEuler 005BCD90, RotX/Y/Z 005BBEE0/005BBF20/005BBF60):
    //   M_anchorRotInv = (RotZ(rz) * RotX(-rx) * RotY(ry))^T
    //                  = RotY(-ry) * RotX(+rx) * RotZ(-rz)
    // Columns [right, up, fwdOut] form a proper orthonormal D3D LH basis (det = +1) for
    // every unit spine including degenerate tri0 normals and vertical spines.
    const double ry = (fwd.x == 0.0 && fwd.z == 0.0) ? 0.0 : -std::atan2(fwd.x, fwd.z);
    const double cy = std::cos(ry);
    const double sy = std::sin(ry);
    const double dzPrime = fwd.z * cy - fwd.x * sy;
    const double nxPrime = up0.x * cy + up0.z * sy;
    const double nzPrime = up0.z * cy - up0.x * sy;

    const double rx = (fwd.y == 0.0 && dzPrime == 0.0) ? 0.0 : -std::atan2(fwd.y, dzPrime);
    const double cx = std::cos(rx);
    const double sx = std::sin(rx);
    const double nyDoublePrime = up0.y * cx + nzPrime * sx;

    const double rz =
        (nxPrime == 0.0 && nyDoublePrime == 0.0) ? 0.0 : -std::atan2(-nxPrime, nyDoublePrime);
    const double cz = std::cos(rz);
    const double sz = std::sin(rz);
    if (!std::isfinite(ry) || !std::isfinite(rx) || !std::isfinite(rz) ||
        !std::isfinite(cy) || !std::isfinite(sy) ||
        !std::isfinite(cx) || !std::isfinite(sx) ||
        !std::isfinite(cz) || !std::isfinite(sz)) {
        return std::nullopt;
    }

    const detail::placed_models::Vec3d right{
        cy * cz + sy * sx * sz,
        -cx * sz,
        sy * cz - cy * sx * sz,
    };
    const detail::placed_models::Vec3d up{
        cy * sz - sy * sx * cz,
        cx * cz,
        sy * sz + cy * sx * cz,
    };
    const detail::placed_models::Vec3d fwdOut{
        -sy * cx,
        -sx,
        cy * cx,
    };

    auto toSafeFloat = [](double v, float& out) noexcept -> bool {
        if (!std::isfinite(v) ||
            std::abs(v) > static_cast<double>((std::numeric_limits<float>::max)())) {
            return false;
        }
        const float f = static_cast<float>(v);
        if (!std::isfinite(f)) {
            return false;
        }
        out = detail::placed_models::canonicalZero(f);
        return true;
    };

    SsmNormalAnchorFrame frame{};
    frame.groupIndex = *normalGroup;
    if (!toSafeFloat(tail.x, frame.origin.x) ||
        !toSafeFloat(tail.y, frame.origin.y) ||
        !toSafeFloat(tail.z, frame.origin.z) ||
        !toSafeFloat(right.x, frame.right.x) ||
        !toSafeFloat(right.y, frame.right.y) ||
        !toSafeFloat(right.z, frame.right.z) ||
        !toSafeFloat(up.x, frame.up.x) ||
        !toSafeFloat(up.y, frame.up.y) ||
        !toSafeFloat(up.z, frame.up.z) ||
        !toSafeFloat(fwdOut.x, frame.forward.x) ||
        !toSafeFloat(fwdOut.y, frame.forward.y) ||
        !toSafeFloat(fwdOut.z, frame.forward.z) ||
        !toSafeFloat(spineLen, frame.length) ||
        !(frame.length > 0.f)) {
        return std::nullopt;
    }
    frame.valid = true;
    return frame;
}

// Computes the axis-aligned bounding box of frame 0 after applying axisConvention
// (and optional "Normal" anchor origin/rotation normalization, unscaled).
inline Bounds computeFrame0OrientedBounds(const Model& model,
                                          ModelAxisConvention axisConvention,
                                          const SsmNormalAnchorFrame* normalAnchor = nullptr) {
    require(!model.frames.empty() && !model.frames[0].empty(),
            "model frame 0 is empty");
    const Matrix basis = makeModelAxisBasisMatrix(axisConvention);
    const bool useAnchor = (normalAnchor != nullptr && normalAnchor->valid);
    detail::placed_models::Vec3d anchorOrigin{};
    std::array<std::array<double, 3>, 3> anchorRotInv{};
    if (useAnchor) {
        require(std::isfinite(normalAnchor->origin.x) &&
                    std::isfinite(normalAnchor->origin.y) &&
                    std::isfinite(normalAnchor->origin.z) &&
                    std::isfinite(normalAnchor->right.x) &&
                    std::isfinite(normalAnchor->right.y) &&
                    std::isfinite(normalAnchor->right.z) &&
                    std::isfinite(normalAnchor->up.x) &&
                    std::isfinite(normalAnchor->up.y) &&
                    std::isfinite(normalAnchor->up.z) &&
                    std::isfinite(normalAnchor->forward.x) &&
                    std::isfinite(normalAnchor->forward.y) &&
                    std::isfinite(normalAnchor->forward.z),
                "non-finite normal anchor frame");
        anchorOrigin = {
            static_cast<double>(normalAnchor->origin.x),
            static_cast<double>(normalAnchor->origin.y),
            static_cast<double>(normalAnchor->origin.z),
        };
        anchorRotInv = {{
            {static_cast<double>(normalAnchor->right.x),
             static_cast<double>(normalAnchor->up.x),
             static_cast<double>(normalAnchor->forward.x)},
            {static_cast<double>(normalAnchor->right.y),
             static_cast<double>(normalAnchor->up.y),
             static_cast<double>(normalAnchor->forward.y)},
            {static_cast<double>(normalAnchor->right.z),
             static_cast<double>(normalAnchor->up.z),
             static_cast<double>(normalAnchor->forward.z)},
        }};
    }

    std::vector<Point> oriented;
    oriented.reserve(model.frames[0].size());
    for (const Point& p : model.frames[0]) {
        require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z),
                "non-finite frame 0 model vertex");
        const Point remapped = transformPoint(p, basis);
        if (!useAnchor) {
            oriented.push_back(remapped);
        } else {
            const detail::placed_models::Vec3d shifted{
                static_cast<double>(remapped.x) - anchorOrigin.x,
                static_cast<double>(remapped.y) - anchorOrigin.y,
                static_cast<double>(remapped.z) - anchorOrigin.z,
            };
            const detail::placed_models::Vec3d aligned =
                detail::placed_models::mulRowVec3x3(shifted, anchorRotInv);
            oriented.push_back(Point{
                detail::placed_models::narrowToFloat(aligned.x, "anchor bounds x overflow"),
                detail::placed_models::narrowToFloat(aligned.y, "anchor bounds y overflow"),
                detail::placed_models::narrowToFloat(aligned.z, "anchor bounds z overflow"),
            });
        }
    }
    const ModelBounds mb = computeModelBounds({std::move(oriented)});
    return mb.overall;
}

// Computes the minimum frame-0 Y coordinate across only visible groups' referenced vertices
// after applying axisConvention and optional "Normal" anchor normalization (unscaled).
// Excludes hidden anchor groups (e.g. "Normal") so floating water plants can lift only
// genuinely sub-anchor visible geometry above placement.y without affecting authored elevation.
inline std::optional<float> computeVisibleFrame0OrientedMinY(
    const Model& model,
    ModelAxisConvention axisConvention,
    const SsmNormalAnchorFrame* normalAnchor,
    const std::vector<bool>& groupVisible) {
    if (model.frames.empty() || model.frames[0].empty() || model.faces.empty()) {
        return std::nullopt;
    }
    const auto& verts = model.frames[0];
    std::vector<std::uint8_t> used(verts.size(), 0u);
    bool anyUsed = false;
    for (const Face& face : model.faces) {
        const std::size_t g = static_cast<std::size_t>(face.group);
        if (!groupVisible.empty() && (g >= groupVisible.size() || !groupVisible[g])) {
            continue;
        }
        for (unsigned corner = 0u; corner < 3u; ++corner) {
            const std::size_t vi = static_cast<std::size_t>(face.idx[corner]);
            if (vi < verts.size()) {
                used[vi] = 1u;
                anyUsed = true;
            }
        }
    }
    if (!anyUsed) {
        return std::nullopt;
    }

    const Matrix basis = makeModelAxisBasisMatrix(axisConvention);
    const bool useAnchor = (normalAnchor != nullptr && normalAnchor->valid);
    double originX = 0.0, originY = 0.0, originZ = 0.0;
    double upX = 0.0, upY = 1.0, upZ = 0.0;
    if (useAnchor) {
        if (!std::isfinite(normalAnchor->origin.x) ||
            !std::isfinite(normalAnchor->origin.y) ||
            !std::isfinite(normalAnchor->origin.z) ||
            !std::isfinite(normalAnchor->up.x) ||
            !std::isfinite(normalAnchor->up.y) ||
            !std::isfinite(normalAnchor->up.z)) {
            return std::nullopt;
        }
        originX = static_cast<double>(normalAnchor->origin.x);
        originY = static_cast<double>(normalAnchor->origin.y);
        originZ = static_cast<double>(normalAnchor->origin.z);
        upX = static_cast<double>(normalAnchor->up.x);
        upY = static_cast<double>(normalAnchor->up.y);
        upZ = static_cast<double>(normalAnchor->up.z);
    }

    bool hasMinY = false;
    double minY = 0.0;
    for (std::size_t vi = 0u; vi < verts.size(); ++vi) {
        if (used[vi] == 0u) {
            continue;
        }
        const Point& p = verts[vi];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return std::nullopt;
        }
        const Point remapped = transformPoint(p, basis);
        double y = static_cast<double>(remapped.y);
        if (useAnchor) {
            const double sx = static_cast<double>(remapped.x) - originX;
            const double sy = static_cast<double>(remapped.y) - originY;
            const double sz = static_cast<double>(remapped.z) - originZ;
            y = sx * upX + sy * upY + sz * upZ;
        }
        if (!std::isfinite(y)) {
            return std::nullopt;
        }
        if (!hasMinY || y < minY) {
            minY = y;
            hasMinY = true;
        }
    }
    if (!hasMinY || !std::isfinite(minY)) {
        return std::nullopt;
    }
    const float out = static_cast<float>(minY);
    return std::isfinite(out)
        ? std::optional<float>(detail::placed_models::canonicalZero(out))
        : std::nullopt;
}

// Builds a validated affine row-major world matrix for one placement:
//   Without Normal anchor:
//     M_world = M_axis * M_scale * M_groundShiftY * M_rotY(yaw * yawSign) * M_translate(x, y, z)
//   With options.applyNormalAnchorTransform && normalAnchor && normalAnchor->valid
//   (1.0.0.1 Render_Tree3DObject 00501BA0..00501CF9):
//     M_world = M_axis * M_translate(-origin) * M_anchorRotInv * M_scale(scale / length)
//               * M_groundShiftY * M_rotY(yaw * yawSign) * M_translate(x, y, z)
// Evaluated in double precision with checked narrowing to float32. Column 3 is strictly
// {0, 0, 0, 1} to satisfy D3D11Renderer::isAffineRowMajorMatrix.
inline Matrix makePlacementWorldMatrix(const PlacedModelSpec& placement,
                                       const ModelTransformOptions& options = {},
                                       const Bounds* frame0OrientedBounds = nullptr,
                                       const SsmNormalAnchorFrame* normalAnchor = nullptr) {
    require(detail::placed_models::isValidAxisConvention(options.axisConvention),
            "invalid ModelAxisConvention");
    require(std::isfinite(placement.x) && std::isfinite(placement.y) && std::isfinite(placement.z),
            "non-finite placement translation");
    require(std::isfinite(placement.yawRadians), "non-finite placement yawRadians");
    require(std::isfinite(placement.scale) && placement.scale > 0.f,
            "placement scale must be finite and positive");
    require(std::isfinite(options.modelUnitScale) && options.modelUnitScale > 0.f,
            "modelUnitScale must be finite and positive");
    require(std::isfinite(options.yawSign) && options.yawSign != 0.f,
            "yawSign must be finite and non-zero");

    const bool useNormalAnchor =
        options.applyNormalAnchorTransform && normalAnchor != nullptr && normalAnchor->valid;
    double anchorLength = 1.0;
    detail::placed_models::Vec3d anchorOrigin{};
    std::array<std::array<double, 3>, 3> anchorRotInv{{
        {1.0, 0.0, 0.0},
        {0.0, 1.0, 0.0},
        {0.0, 0.0, 1.0},
    }};
    if (useNormalAnchor) {
        require(std::isfinite(normalAnchor->length) && normalAnchor->length > 0.f,
                "normal anchor length must be finite and positive");
        require(std::isfinite(normalAnchor->origin.x) &&
                    std::isfinite(normalAnchor->origin.y) &&
                    std::isfinite(normalAnchor->origin.z) &&
                    std::isfinite(normalAnchor->right.x) &&
                    std::isfinite(normalAnchor->right.y) &&
                    std::isfinite(normalAnchor->right.z) &&
                    std::isfinite(normalAnchor->up.x) &&
                    std::isfinite(normalAnchor->up.y) &&
                    std::isfinite(normalAnchor->up.z) &&
                    std::isfinite(normalAnchor->forward.x) &&
                    std::isfinite(normalAnchor->forward.y) &&
                    std::isfinite(normalAnchor->forward.z),
                "non-finite normal anchor frame");
        anchorLength = static_cast<double>(normalAnchor->length);
        anchorOrigin = {
            static_cast<double>(normalAnchor->origin.x),
            static_cast<double>(normalAnchor->origin.y),
            static_cast<double>(normalAnchor->origin.z),
        };
        anchorRotInv = {{
            {static_cast<double>(normalAnchor->right.x),
             static_cast<double>(normalAnchor->up.x),
             static_cast<double>(normalAnchor->forward.x)},
            {static_cast<double>(normalAnchor->right.y),
             static_cast<double>(normalAnchor->up.y),
             static_cast<double>(normalAnchor->forward.y)},
            {static_cast<double>(normalAnchor->right.z),
             static_cast<double>(normalAnchor->up.z),
             static_cast<double>(normalAnchor->forward.z)},
        }};
    }

    const double baseScale =
        static_cast<double>(placement.scale) * static_cast<double>(options.modelUnitScale);
    const double effectiveScale = useNormalAnchor ? (baseScale / anchorLength) : baseScale;
    require(std::isfinite(effectiveScale) && effectiveScale > 0.0,
            "effective placement scale overflow");

    const double yaw = static_cast<double>(placement.yawRadians) * static_cast<double>(options.yawSign);
    const double c = std::cos(yaw);
    const double s = std::sin(yaw);
    require(std::isfinite(c) && std::isfinite(s), "non-finite placement yaw trig");

    double groundShiftY = 0.0;
    if (options.groundBaseToPlacementY && frame0OrientedBounds != nullptr) {
        require(std::isfinite(frame0OrientedBounds->min.y), "non-finite frame 0 bounds");
        groundShiftY = -static_cast<double>(frame0OrientedBounds->min.y) * effectiveScale;
    }

    // Basis * [AnchorRotInv] * Scale * RotY in double precision (row-vector convention):
    //   RotY(yaw) = [ c, 0, -s;  0, 1, 0;  s, 0, c ]
    //   [x, y, z] * RotY = [x*c + z*s, y, -x*s + z*c]
    const std::array<std::array<double, 3>, 3> basis =
        detail::placed_models::axisBasis3x3(options.axisConvention);

    const std::array<std::array<double, 3>, 3> rotY{{
        {c,   0.0, -s},
        {0.0, 1.0, 0.0},
        {s,   0.0,  c},
    }};

    Matrix world = identityMatrix();
    detail::placed_models::Vec3d anchorShiftWorld{0.0, 0.0, 0.0};
    if (!useNormalAnchor) {
        for (std::size_t r = 0u; r < 3u; ++r) {
            for (std::size_t col = 0u; col < 3u; ++col) {
                const double m = (basis[r][0] * rotY[0][col] +
                                  basis[r][1] * rotY[1][col] +
                                  basis[r][2] * rotY[2][col]) * effectiveScale;
                world[r][col] = detail::placed_models::narrowToFloat(m, "world matrix overflow");
            }
            world[r][3] = 0.f;
        }
    } else {
        std::array<std::array<double, 3>, 3> anchorToWorld{};
        for (std::size_t r = 0u; r < 3u; ++r) {
            for (std::size_t col = 0u; col < 3u; ++col) {
                anchorToWorld[r][col] = (anchorRotInv[r][0] * rotY[0][col] +
                                         anchorRotInv[r][1] * rotY[1][col] +
                                         anchorRotInv[r][2] * rotY[2][col]) * effectiveScale;
            }
        }
        for (std::size_t r = 0u; r < 3u; ++r) {
            for (std::size_t col = 0u; col < 3u; ++col) {
                const double m = basis[r][0] * anchorToWorld[0][col] +
                                 basis[r][1] * anchorToWorld[1][col] +
                                 basis[r][2] * anchorToWorld[2][col];
                world[r][col] = detail::placed_models::narrowToFloat(m, "world matrix overflow");
            }
            world[r][3] = 0.f;
        }
        anchorShiftWorld = detail::placed_models::mulRowVec3x3(
            detail::placed_models::Vec3d{-anchorOrigin.x, -anchorOrigin.y, -anchorOrigin.z},
            anchorToWorld);
    }

    world[3][0] = detail::placed_models::narrowToFloat(
        static_cast<double>(placement.x) + anchorShiftWorld.x, "world matrix tx overflow");
    world[3][1] = detail::placed_models::narrowToFloat(
        static_cast<double>(placement.y) + groundShiftY + anchorShiftWorld.y,
        "world matrix ty overflow");
    world[3][2] = detail::placed_models::narrowToFloat(
        static_cast<double>(placement.z) + anchorShiftWorld.z, "world matrix tz overflow");
    world[3][3] = 1.f;
    validateMatrix(world, "non-finite placement world matrix");
    return world;
}

// ---------------------------------------------------------------------------
// 3. STEX Material Metadata, Alpha State, Color Keys, and Upload Plans
// ---------------------------------------------------------------------------

// Parses solid color material strings using the "color;R,G,B[,A]" or "color;R G B" scheme.
inline bool tryParseColorSchemeMaterial(std::string_view rawRef,
                                        std::array<std::uint8_t, 4>& outRgba) {
    if (rawRef.empty() || !detail::placed_models::isSafeMetadataText(rawRef)) {
        return false;
    }
    const std::string_view trimmed = detail::placed_models::trimAsciiSpaces(rawRef);
    if (!detail::placed_models::startsWithIgnoreCaseAscii(trimmed, "color;")) {
        return false;
    }
    const std::optional<std::array<std::uint8_t, 4>> parsed =
        detail::placed_models::parseRgbOrRgbaTokens(trimmed.substr(6u), true);
    if (!parsed.has_value()) {
        return false;
    }
    outRgba = *parsed;
    return true;
}

// Extracts render-state metadata (alpha test/blend, depth, cull, addressing, fog, lighting,
// and color key tags) from a parsed StexTexture without mutating the texture.
inline StexMaterialMetadata inspectStexMaterialMetadata(const StexTexture& stex,
                                                        bool inspectBaseAlpha = true) {
    StexMaterialMetadata meta{};
    meta.format = stex.format;
    meta.alphaSemantics = stex.alphaSemantics;
    meta.formatString = stex.formatString;
    meta.width = stex.width;
    meta.height = stex.height;
    meta.declaredLevels = stex.declaredLevels;

    // Inspect STEX descriptorTags (with headerTags fallback) strictly for "Externalized".
    // ExternRGBMIP-0 / ExternAlphaMIP-0 are authoring metadata and are NOT externalization flags.
    auto findDescriptorFirstTagCI = [&](std::string_view key) -> const std::string* {
        for (const auto& kv : stex.descriptorTags) {
            if (detail::placed_models::equalsIgnoreCaseAscii(kv.first, key)) {
                return &kv.second;
            }
        }
        for (const auto& kv : stex.headerTags) {
            if (detail::placed_models::equalsIgnoreCaseAscii(kv.first, key)) {
                return &kv.second;
            }
        }
        return nullptr;
    };
    if (const std::string* extTag = findDescriptorFirstTagCI("Externalized")) {
        meta.hasExternalizedTag = true;
        meta.externalizedTagValue = *extTag;
        const std::optional<bool> parsedExtBool =
            detail::placed_models::parseStexBoolToken(*extTag);
        meta.externalizedEnabled = !(parsedExtBool.has_value() && !(*parsedExtBool));
    }
    if (const std::string* rgbMip0Tag = findDescriptorFirstTagCI("ExternRGBMIP-0")) {
        meta.hasExternRgbMip0Tag = true;
        meta.externRgbMip0TagValue = *rgbMip0Tag;
    }
    if (const std::string* alphaMip0Tag = findDescriptorFirstTagCI("ExternAlphaMIP-0")) {
        meta.hasExternAlphaMip0Tag = true;
        meta.externAlphaMip0TagValue = *alphaMip0Tag;
    }
    meta.is4x4ExternalizedStub =
        meta.externalizedEnabled && (stex.width == 4u) && (stex.height == 4u);

    // TXT-RSFog via verified stock_fog helper (headerTags first, descriptorTags fallback;
    // fail-safe on embedded NUL).
    try {
        meta.fogTag = parseMaterialFogTag(stex.headerTags);
        if (meta.fogTag.status == StockMaterialFogTagStatus::AbsentDefaultEnabled) {
            const StockMaterialFogTag descFog = parseMaterialFogTag(stex.descriptorTags);
            if (descFog.status != StockMaterialFogTagStatus::AbsentDefaultEnabled) {
                meta.fogTag = descFog;
            }
        }
    } catch (const std::exception&) {
        meta.fogTag = StockMaterialFogTag{};
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSAlphaTest")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.hasAlphaTestTag = true;
            meta.alphaTestEnabled = *b;
        }
    }
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSAlphaFunc")) {
        meta.alphaFunc = detail::placed_models::parseStexAlphaFunc(*v);
    }
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSAlphaRef")) {
        if (const std::optional<float> f = detail::placed_models::parseStexFloatToken(*v)) {
            meta.hasAlphaRefTag = true;
            meta.alphaRefByte = detail::placed_models::maxVal(0.f, detail::placed_models::minVal(255.f, *f));
        }
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSAlphaBlend")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.hasAlphaBlendTag = true;
            meta.alphaBlendEnabled = *b;
        }
    }
    std::string srcBlendLower;
    std::string dstBlendLower;
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSSrcBlend")) {
        srcBlendLower = detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        meta.srcBlendIsOne = (srcBlendLower == "one");
    }
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSDstBlend")) {
        dstBlendLower = detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        meta.dstBlendIsZero = (dstBlendLower == "zero");
        meta.dstBlendIsOne = (dstBlendLower == "one");
    }
    // branches.sss / todite.sss set RSAlphaBlend="Yes" with SrcBlend="One", DstBlend="Zero"
    // alongside RSAlphaTest="Yes" (effective no-op blend -> opaque cutout with depth write).
    meta.effectiveAlphaBlend = meta.alphaBlendEnabled && !(meta.srcBlendIsOne && meta.dstBlendIsZero);
    // Distinct additive blending (One/One) is enabled ONLY when RSAlphaBlend is active and the
    // material explicitly specifies both TXT-RSSrcBlend="One" and TXT-RSDstBlend="One".
    meta.additiveBlend = meta.effectiveAlphaBlend && meta.srcBlendIsOne && meta.dstBlendIsOne;
    if (meta.effectiveAlphaBlend && (!srcBlendLower.empty() || !dstBlendLower.empty())) {
        const bool standardSrc = srcBlendLower.empty() || srcBlendLower == "srcalpha";
        const bool standardDst = dstBlendLower.empty() || dstBlendLower == "invsrcalpha";
        meta.usesNonStandardBlendFactors = !(standardSrc && standardDst);
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSZTest")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.hasZTestTag = true;
            meta.zTestEnabled = *b;
        }
    }
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSZWrite")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.hasZWriteTag = true;
            meta.zWriteEnabled = *b;
        }
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSCull")) {
        const std::string lower =
            detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        if (lower == "none") {
            meta.hasCullTag = true;
            meta.cullMode = CullMode::None;
        } else if (lower == "ccw") {
            // D3D7 D3DCULL_CCW culls CCW faces -> CullMode::Back with frontCounterClockwise=false.
            meta.hasCullTag = true;
            meta.cullMode = CullMode::Back;
        } else if (lower == "cw") {
            // D3D7 D3DCULL_CW culls CW faces -> CullMode::Front with frontCounterClockwise=false.
            meta.hasCullTag = true;
            meta.cullMode = CullMode::Front;
        }
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-TSAddress")) {
        const std::string lower =
            detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        if (lower == "clamp") {
            meta.hasAddressTag = true;
            meta.addressMode = AddressMode::Clamp;
        } else if (lower == "wrap") {
            meta.hasAddressTag = true;
            meta.addressMode = AddressMode::Wrap;
        }
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-SortType")) {
        const std::string lower =
            detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        if (lower == "alpha") {
            meta.hasSortTypeTag = true;
            meta.sortTypeIsAlpha = true;
        } else if (lower == "opaque") {
            meta.hasSortTypeTag = true;
            meta.sortTypeIsAlpha = false;
        }
    }

    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-Light")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.lit = *b;
        }
    }
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-TSColorOp")) {
        const std::string lower =
            detail::placed_models::toLowerAscii(detail::placed_models::trimAsciiSpaces(*v));
        if (lower == "selectarg1") {
            meta.colorOpSelectTextureOnly = true;
        }
    }

    // Color key tag inspection (TXT-RSColorKey boolean + optional RGB value).
    if (const std::string* v = detail::placed_models::findStexTagCI(stex, "TXT-RSColorKey")) {
        if (const std::optional<bool> b = detail::placed_models::parseStexBoolToken(*v)) {
            meta.hasColorKeyTag = true;
            meta.colorKeyEnabled = *b;
        }
    }
    for (std::string_view keyName : {std::string_view("TXT-ColorKeyRGB"),
                                     std::string_view("TXT-ColorKey"),
                                     std::string_view("ColorKey")}) {
        if (const std::string* v = detail::placed_models::findStexTagCI(stex, keyName)) {
            if (const auto rgb = detail::placed_models::parseRgbOrRgbaTokens(*v, false)) {
                meta.hasColorKeyRgbTag = true;
                meta.colorKeyRgb = {(*rgb)[0], (*rgb)[1], (*rgb)[2]};
                if (!meta.hasColorKeyTag) {
                    meta.hasColorKeyTag = true;
                    meta.colorKeyEnabled = true;
                }
                break;
            }
        }
    }

    // Verified 1.0.0.1 Material STEX loader (0052DF5C..0052DF64, 0052E294..0052E29C):
    // enabling TXT-RSColorKey (+0x4A4 == 1) explicitly clears both ALPHABLENDENABLE (+0x494 = 0)
    // and ALPHATESTENABLE (+0x4A0 = 0). Keep the raw parsed tag booleans above intact, while
    // suppressing derived alpha-blend / additive flags when the STEX itself enables colour key.
    if (meta.colorKeyEnabled) {
        meta.effectiveAlphaBlend = false;
        meta.additiveBlend = false;
        meta.usesNonStandardBlendFactors = false;
    }

    if (inspectBaseAlpha && stex.hasAlphaMask()) {
        try {
            const StexImage base = stex.decodeLevel(0u);
            meta.inspectedBaseAlpha = true;
            std::uint8_t minA = 255u;
            std::uint8_t maxA = 0u;
            for (std::uint8_t a : base.alphaMask) {
                if (a < minA) minA = a;
                if (a > maxA) maxA = a;
            }
            meta.baseMinAlpha = minA;
            meta.baseMaxAlpha = maxA;
            if (stex.alphaSemantics == StexAlphaSemantics::MaskByte5551) {
                meta.baseHasTransparentPixels = (minA < 1u);
                meta.baseHasNonBinaryAlpha = (maxA > 1u && minA < 255u);
            } else {
                meta.baseHasTransparentPixels = (minA < 255u);
                for (std::uint8_t a : base.alphaMask) {
                    if (a > 0u && a < 255u) {
                        meta.baseHasNonBinaryAlpha = true;
                        break;
                    }
                }
            }
        } catch (const std::exception&) {
            meta.inspectedBaseAlpha = false;
        }
    }

    return meta;
}

// Resolves the effective ColorKeySpec for a texture given STEX metadata and assembly options.
inline ColorKeySpec resolveEffectiveColorKey(const StexMaterialMetadata& meta,
                                             std::string_view normalizedBasename,
                                             const PlacedModelAssemblyOptions& options) {
    if (!normalizedBasename.empty()) {
        const auto it = options.colorKeyOverridesByBasename.find(std::string(normalizedBasename));
        if (it != options.colorKeyOverridesByBasename.end()) {
            return it->second;
        }
    }

    if (meta.hasColorKeyTag) {
        if (!meta.colorKeyEnabled) {
            ColorKeySpec off{};
            off.enabled = false;
            return off;
        }
        ColorKeySpec spec = options.defaultColorKey;
        spec.enabled = true;
        if (meta.hasColorKeyRgbTag) {
            spec.rgb = meta.colorKeyRgb;
        }
        return spec;
    }

    const bool hasAlphaPlane = (meta.alphaSemantics != StexAlphaSemantics::Opaque);
    if (options.colorKeyPolicy == ColorKeyPolicy::ApplyDefaultToAllFormats &&
        options.defaultColorKey.enabled) {
        return options.defaultColorKey;
    }
    if (options.colorKeyPolicy == ColorKeyPolicy::ApplyDefaultToOpaqueFormats &&
        !hasAlphaPlane &&
        options.defaultColorKey.enabled) {
        return options.defaultColorKey;
    }

    ColorKeySpec off{};
    off.enabled = false;
    return off;
}

// Derives a validated pp::DrawState from STEX tags, alpha mask semantics, color key spec,
// and caller defaultState.
inline DrawState deriveModelDrawState(const StexMaterialMetadata& meta,
                                      const ColorKeySpec& colorKey,
                                      const DrawState& defaultState,
                                      bool hasExternalAlphaCompanion = false) {
    DrawState state = defaultState;

    if (meta.hasAddressTag) {
        state.addressU = meta.addressMode;
        state.addressV = meta.addressMode;
    }
    if (meta.hasCullTag) {
        state.cull = meta.cullMode;
        state.frontCounterClockwise = false;
    }

    // Lighting / vertex-color modulation from TXT-Light and TXT-TSColorOp.
    if (!meta.lit || meta.colorOpSelectTextureOnly) {
        state.vertexColor = VertexColorMode::Ignore;
    }

    // Alpha mode & reference.
    bool enableAlphaTest = meta.hasAlphaTestTag && meta.alphaTestEnabled;
    bool enableAlphaBlend = meta.effectiveAlphaBlend;
    float alphaRef = state.alphaReference;

    const bool stexColorKeyActive =
        colorKey.enabled && meta.hasColorKeyTag && meta.colorKeyEnabled;
    if (stexColorKeyActive) {
        // Verified 1.0.0.1 Material STEX loader (0052DF5C..0052DF64, 0052E294..0052E29C):
        // TXT-RSColorKey=Yes clears both ALPHABLENDENABLE and ALPHATESTENABLE so colour-key
        // cutout alone governs transparency (implemented in D3D11 via AlphaTest clip(a - 0.5/255)).
        enableAlphaBlend = false;
        enableAlphaTest = colorKey.promoteOpaqueToAlphaTest;
        if (enableAlphaTest) {
            alphaRef = detail::placed_models::alphaRefForClipShader(
                StexAlphaCompareFunc::NotEqual, 0.f);
        }
    } else if (enableAlphaTest) {
        const float refByte = meta.hasAlphaRefTag ? meta.alphaRefByte : 128.f;
        alphaRef = detail::placed_models::alphaRefForClipShader(meta.alphaFunc, refByte);
    } else if (!meta.hasAlphaTestTag && !meta.hasAlphaBlendTag &&
               meta.alphaSemantics != StexAlphaSemantics::Opaque) {
        // Fallback when STEX carries an alpha mask with no explicit TXT-RSAlpha* tags:
        // default to cutout AlphaTest when transparent pixels are present so foliage/props
        // write depth cleanly without translucent sorting artifacts.
        if (!meta.inspectedBaseAlpha || meta.baseHasTransparentPixels || hasExternalAlphaCompanion) {
            enableAlphaTest = true;
            if (!hasExternalAlphaCompanion &&
                meta.alphaSemantics == StexAlphaSemantics::MaskByte5551) {
                alphaRef = detail::placed_models::alphaRefForClipShader(
                    StexAlphaCompareFunc::NotEqual, 0.f);
            } else {
                // External _alpha.jpg/_mask.jpg companions decode as 8-bit grayscale [0..255] with JPEG
                // compression ringing near 0, so always cut out at > 128 (128.5/255).
                alphaRef = detail::placed_models::alphaRefForClipShader(
                    StexAlphaCompareFunc::Greater, 128.f);
            }
        }
    }

    if (!stexColorKeyActive && colorKey.enabled && colorKey.promoteOpaqueToAlphaTest &&
        !enableAlphaTest && !enableAlphaBlend) {
        enableAlphaTest = true;
        alphaRef = detail::placed_models::alphaRefForClipShader(
            StexAlphaCompareFunc::NotEqual, 0.f);
    }

    if (enableAlphaTest && enableAlphaBlend) {
        state.alpha = AlphaMode::AlphaTestAndBlend;
    } else if (enableAlphaTest) {
        state.alpha = AlphaMode::AlphaTest;
    } else if (enableAlphaBlend) {
        state.alpha = AlphaMode::AlphaBlend;
    } else {
        state.alpha = AlphaMode::Opaque;
    }
    state.alphaReference = detail::placed_models::clamp01(alphaRef);

    // Depth mode from TXT-RSZTest / TXT-RSZWrite (defaulting ReadOnly for pure AlphaBlend).
    bool zTest = meta.hasZTestTag ? meta.zTestEnabled : (defaultState.depth != DepthMode::Disabled);
    bool zWrite = meta.hasZWriteTag
        ? meta.zWriteEnabled
        : ((state.alpha == AlphaMode::AlphaBlend) ? false : (defaultState.depth == DepthMode::ReadWrite));
    if (!zTest) {
        state.depth = DepthMode::Disabled;
    } else if (zWrite) {
        state.depth = DepthMode::ReadWrite;
    } else {
        state.depth = DepthMode::ReadOnly;
    }

    validateDrawState(state);
    return state;
}

namespace detail {
namespace placed_models {

inline void applyColorKeyToRgbaBuffer(std::vector<std::uint8_t>& rgba,
                                      std::uint32_t width,
                                      std::uint32_t height,
                                      const ColorKeySpec& key,
                                      ColorKeyApplyStats& stats) {
    const std::size_t pixelCount =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    require(rgba.size() == pixelCount * 4u, "color-key RGBA buffer size mismatch");

    std::vector<std::uint8_t> keyedMask(pixelCount, 0u);
    std::size_t levelKeyed = 0u;

    ++stats.levelsProcessed;
    stats.pixelsTested += pixelCount;

    for (std::size_t i = 0u; i < pixelCount; ++i) {
        const std::size_t p = i * 4u;
        if (pixelMatchesColorKey(rgba[p + 0u], rgba[p + 1u], rgba[p + 2u], key)) {
            rgba[p + 3u] = 0u;
            keyedMask[i] = 1u;
            ++levelKeyed;
        }
    }

    if (levelKeyed > 0u) {
        ++stats.levelsModified;
        stats.pixelsKeyedOut += levelKeyed;
    }

    if (key.bleedRgbIntoKeyedPixels && levelKeyed > 0u && levelKeyed < pixelCount) {
        const std::vector<std::uint8_t> srcRgba = rgba;
        for (std::uint32_t y = 0u; y < height; ++y) {
            for (std::uint32_t x = 0u; x < width; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(x);
                if (keyedMask[idx] == 0u) {
                    continue;
                }
                std::uint32_t sumR = 0u;
                std::uint32_t sumG = 0u;
                std::uint32_t sumB = 0u;
                std::uint32_t count = 0u;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = static_cast<int>(y) + dy;
                    if (ny < 0 || ny >= static_cast<int>(height)) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const int nx = static_cast<int>(x) + dx;
                        if (nx < 0 || nx >= static_cast<int>(width)) {
                            continue;
                        }
                        const std::size_t nIdx =
                            static_cast<std::size_t>(ny) * static_cast<std::size_t>(width) +
                            static_cast<std::size_t>(nx);
                        if (keyedMask[nIdx] != 0u) {
                            continue;
                        }
                        const std::size_t np = nIdx * 4u;
                        if (srcRgba[np + 3u] == 0u) {
                            continue;
                        }
                        sumR += srcRgba[np + 0u];
                        sumG += srcRgba[np + 1u];
                        sumB += srcRgba[np + 2u];
                        ++count;
                    }
                }
                if (count > 0u) {
                    const std::size_t dst = idx * 4u;
                    rgba[dst + 0u] = static_cast<std::uint8_t>((sumR + count / 2u) / count);
                    rgba[dst + 1u] = static_cast<std::uint8_t>((sumG + count / 2u) / count);
                    rgba[dst + 2u] = static_cast<std::uint8_t>((sumB + count / 2u) / count);
                    rgba[dst + 3u] = 0u;
                    ++stats.pixelsBled;
                }
            }
        }
    }
}

} // namespace placed_models
} // namespace detail

// Applies a ColorKeySpec in-place to a validated CPU RGBA8 TextureUploadPlan.
// Keyed pixels have their alpha set to 0; when bleedRgbIntoKeyedPixels is enabled,
// keyed pixels adopt the average RGB of adjacent opaque pixels to avoid filtering halos.
inline ColorKeyApplyStats applyColorKeyToUploadPlan(TextureUploadPlan& plan,
                                                    const ColorKeySpec& key) {
    validateTextureUploadPlan(plan);
    ColorKeyApplyStats stats{};
    if (!key.enabled) {
        return stats;
    }

    const std::size_t levelLimit = key.applyToAllMips ? plan.levels.size() : 1u;
    for (std::size_t li = 0u; li < levelLimit; ++li) {
        TextureUploadLevel& lvl = plan.levels[li];
        detail::placed_models::applyColorKeyToRgbaBuffer(
            lvl.rgba, lvl.width, lvl.height, key, stats);
    }

    validateTextureUploadPlan(plan);
    return stats;
}

// Builds a validated external-image TextureUploadPlan from decoded base RGBA8 pixels,
// applying any enabled ColorKeySpec to mip 0 BEFORE mipmap generation so alpha-weighted
// downsampling and cutout alpha-coverage preservation prevent key-color halos and opaque
// fringes on mips 1..N.
inline TextureUploadPlan buildExternalImageUploadPlanFromRgbaWithColorKey(
    std::uint32_t width,
    std::uint32_t height,
    std::vector<std::uint8_t> baseRgba,
    const ExternalMipGenOptions& mipOpts,
    const ColorKeySpec& colorKey,
    ColorKeyApplyStats* outColorKeyStats = nullptr) {
    if (outColorKeyStats) {
        *outColorKeyStats = ColorKeyApplyStats{};
    }
    if (!colorKey.enabled) {
        return buildExternalImageUploadPlanFromRgba(
            width, height, std::move(baseRgba), mipOpts);
    }

    require(width > 0u && height > 0u &&
                width <= kMaxTextureUploadDimension && height <= kMaxTextureUploadDimension,
            "external image dimensions out of bounds");
    const std::size_t basePixels =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    require(baseRgba.size() == basePixels * 4u,
            "external image base RGBA buffer size mismatch");

    if (!mipOpts.hasAlpha) {
        for (std::size_t p = 3u; p < baseRgba.size(); p += 4u) {
            baseRgba[p] = 255u;
        }
    }

    ColorKeyApplyStats stats{};
    detail::placed_models::applyColorKeyToRgbaBuffer(baseRgba, width, height, colorKey, stats);
    if (outColorKeyStats) {
        *outColorKeyStats = stats;
    }

    ExternalMipGenOptions effectiveOpts = mipOpts;
    // Keyed mip-0 pixels now carry alpha == 0; enable alpha-bearing mip generation whenever
    // the texture had an external alpha companion OR any base pixels were keyed out.
    const bool hasActiveAlpha = mipOpts.hasAlpha || (stats.pixelsKeyedOut > 0u);
    effectiveOpts.hasAlpha = hasActiveAlpha;
    if (!hasActiveAlpha) {
        effectiveOpts.preserveCutoutCoverage = false;
    } else if (!mipOpts.hasAlpha && !colorKey.bleedRgbIntoKeyedPixels) {
        // Respect bleedRgbIntoKeyedPixels=false on RGB-only color-keyed textures while still
        // using alpha-weighted downsampling so keyed RGB never bleeds into mips 1..N.
        effectiveOpts.bleedPasses = 0u;
    }

    return buildExternalImageUploadPlanFromRgba(
        width, height, std::move(baseRgba), effectiveOpts);
}

// Builds a validated 1x1 RGBA8 TextureUploadPlan for solid "color;R,G,B[,A]" or diagnostic white.
inline TextureUploadPlan makeSolidColorUploadPlan(std::array<std::uint8_t, 4> rgba) {
    TextureUploadPlan plan{};
    plan.width = 1u;
    plan.height = 1u;
    plan.sourceFormat = (rgba[3] < 255u) ? StexFormat::Rgba8888 : StexFormat::Rgb888;
    plan.alphaSemantics = (rgba[3] < 255u)
        ? StexAlphaSemantics::MaskByte8888
        : StexAlphaSemantics::Opaque;
    plan.mipPolicy = TextureMipPolicy::BaseOnly;

    TextureUploadLevel lvl{};
    lvl.level = 0u;
    lvl.width = 1u;
    lvl.height = 1u;
    lvl.rowPitch = 4u;
    lvl.slicePitch = 4u;
    lvl.rgba = {rgba[0], rgba[1], rgba[2], rgba[3]};
    plan.levels.push_back(std::move(lvl));
    validateTextureUploadPlan(plan);
    return plan;
}

namespace detail {
namespace placed_models {

inline bool buildPlacedModelTextureUploadPlanImpl(const ModelTextureRequest& request,
                                                  TextureUploadPlan& outPlan,
                                                  bool& outUsedBaseOnlyFallback,
                                                  ColorKeyApplyStats* outColorKeyStats,
                                                  std::string* outError,
                                                  BuiltModelTextureInfo* outInfo,
                                                  void* sharedWicFactoryPtr) {
    outUsedBaseOnlyFallback = false;
    if (outColorKeyStats) {
        *outColorKeyStats = ColorKeyApplyStats{};
    }
    if (outError) {
        outError->clear();
    }
    BuiltModelTextureInfo info{};

    try {
        if (request.kind == ModelTextureKind::SolidColorRgba8) {
            outPlan = makeSolidColorUploadPlan(request.solidRgba);
            info.width = outPlan.width;
            info.height = outPlan.height;
            info.mipCount = static_cast<std::uint32_t>(outPlan.levels.size());
            if (outInfo) {
                *outInfo = std::move(info);
            }
            return true;
        }
        if (request.kind == ModelTextureKind::DiagnosticWhite) {
            outPlan = makeSolidColorUploadPlan({255u, 255u, 255u, 255u});
            info.width = outPlan.width;
            info.height = outPlan.height;
            info.mipCount = static_cast<std::uint32_t>(outPlan.levels.size());
            if (outInfo) {
                *outInfo = std::move(info);
            }
            return true;
        }

        // External RGB JPEG + optional _alpha.jpg/_mask.jpg companion path for uniquely matched
        // 4x4 Externalized STEX stubs. Falls back cleanly to embedded STEX if decoding fails.
        if (request.hasExternalImage && !request.externalRgbPath.empty()) {
#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
            const bool hasExternalAlpha =
                request.hasExternalAlpha && !request.externalAlphaPath.empty();
            ExternalMipGenOptions mipOpts{};
            mipOpts.hasAlpha = hasExternalAlpha;
            mipOpts.preserveCutoutCoverage =
                (hasExternalAlpha || request.colorKey.enabled) &&
                request.preserveCutoutMipCoverage;
            mipOpts.cutoutAlphaReference = request.cutoutAlphaReference;

            TextureUploadPlan extPlan{};
            std::string extErr;
            IWICImagingFactory* wicFactory =
                static_cast<IWICImagingFactory*>(sharedWicFactoryPtr);
            bool extOk = false;
            if (!request.colorKey.enabled) {
                const fs::path* alphaPathPtr =
                    hasExternalAlpha ? &request.externalAlphaPath : nullptr;
                extOk = tryBuildExternalImageUploadPlanWic(
                    request.externalRgbPath,
                    alphaPathPtr,
                    mipOpts,
                    extPlan,
                    &extErr,
                    wicFactory);
            } else {
                std::uint32_t w = 0u;
                std::uint32_t h = 0u;
                std::vector<std::uint8_t> rgba;
                std::string decErr;
                if (!decodeExternalRgbJpegWic(
                        request.externalRgbPath, w, h, rgba, &decErr, wicFactory)) {
                    extErr = "RGB JPEG decode failed: " + decErr;
                } else {
                    bool alphaOk = true;
                    if (hasExternalAlpha) {
                        std::uint32_t aw = 0u;
                        std::uint32_t ah = 0u;
                        std::vector<std::uint8_t> alphaBytes;
                        if (!decodeExternalAlphaJpegWic(
                                request.externalAlphaPath, aw, ah, alphaBytes, &decErr, wicFactory)) {
                            extErr = "alpha JPEG decode failed: " + decErr;
                            alphaOk = false;
                        } else if (aw != w || ah != h) {
                            // Keep full-resolution uprez RGB intact when a companion alpha mask is lower-res.
                            alphaBytes = resampleAlphaBilinear(alphaBytes, aw, ah, w, h);
                        }
                        if (alphaOk) {
                            const std::size_t pixelCount =
                                static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
                            for (std::size_t i = 0u; i < pixelCount; ++i) {
                                rgba[i * 4u + 3u] = alphaBytes[i];
                            }
                        }
                    }
                    if (alphaOk) {
                        try {
                            ColorKeyApplyStats keyStats{};
                            extPlan = buildExternalImageUploadPlanFromRgbaWithColorKey(
                                w, h, std::move(rgba), mipOpts, request.colorKey, &keyStats);
                            if (outColorKeyStats) {
                                *outColorKeyStats = keyStats;
                            }
                            extOk = true;
                        } catch (const std::exception& ex) {
                            extErr = ex.what();
                        }
                    }
                }
            }
            if (extOk) {
                if (request.applyFogViewLift) {
                    applySoftShoulderLift(extPlan, request.fogViewLiftGain);
                }
                validateTextureUploadPlan(extPlan);
                info.usedExternalImage = true;
                info.usedExternalAlpha = hasExternalAlpha;
                info.width = extPlan.width;
                info.height = extPlan.height;
                info.mipCount = static_cast<std::uint32_t>(extPlan.levels.size());
                outPlan = std::move(extPlan);
                if (outInfo) {
                    *outInfo = std::move(info);
                }
                return true;
            }
            info.externalDecodeFallbackToStex = true;
            info.externalDetail = extErr.empty() ? std::string("external JPEG decode failed") : std::move(extErr);
#else
            (void)sharedWicFactoryPtr;
            info.externalDecodeFallbackToStex = true;
            info.externalDetail = "WIC external JPEG decoding unavailable in CPU-only build";
#endif
        } else {
            (void)sharedWicFactoryPtr;
        }

        Reader reader(request.stxPath);
        StexTexture stex(reader);

        TextureUploadPlan plan{};
        const TextureUploadValidation fullCheck =
            tryBuildTextureUploadPlan(stex, TextureMipPolicy::DeclaredLevels, plan);
        if (!fullCheck.ok()) {
            const TextureUploadValidation baseCheck =
                tryBuildTextureUploadPlan(stex, TextureMipPolicy::BaseOnly, plan);
            if (!baseCheck.ok()) {
                if (outError) {
                    *outError = textureUploadErrorMessage(baseCheck.error);
                }
                if (outInfo) {
                    *outInfo = std::move(info);
                }
                return false;
            }
            outUsedBaseOnlyFallback = true;
        }

        if (request.expand5551BinaryAlpha) {
            maybeExpand5551BinaryAlpha(plan);
        }
        if (request.colorKey.enabled) {
            const ColorKeyApplyStats keyStats = applyColorKeyToUploadPlan(plan, request.colorKey);
            if (outColorKeyStats) {
                *outColorKeyStats = keyStats;
            }
        }
        if (request.applyFogViewLift) {
            applySoftShoulderLift(plan, request.fogViewLiftGain);
        }

        validateTextureUploadPlan(plan);
        info.width = plan.width;
        info.height = plan.height;
        info.mipCount = static_cast<std::uint32_t>(plan.levels.size());
        outPlan = std::move(plan);
        if (outInfo) {
            *outInfo = std::move(info);
        }
        return true;
    } catch (const std::exception& ex) {
        if (outError) {
            *outError = ex.what();
        }
        if (outInfo) {
            *outInfo = std::move(info);
        }
        return false;
    }
}

} // namespace placed_models
} // namespace detail

// Builds a CPU-validated TextureUploadPlan for one ModelTextureRequest (portable, no D3D11).
// Uses uniquely matched external RGB JPEG (+ _alpha.jpg/_mask.jpg) via WIC for 4x4 Externalized
// STEX stubs when available; otherwise tries DeclaredLevels first for STEX files, falling back to BaseOnly.
inline bool buildPlacedModelTextureUploadPlan(const ModelTextureRequest& request,
                                              TextureUploadPlan& outPlan,
                                              bool& outUsedBaseOnlyFallback,
                                              ColorKeyApplyStats* outColorKeyStats = nullptr,
                                              std::string* outError = nullptr,
                                              BuiltModelTextureInfo* outInfo = nullptr) {
    return detail::placed_models::buildPlacedModelTextureUploadPlanImpl(
        request,
        outPlan,
        outUsedBaseOnlyFallback,
        outColorKeyStats,
        outError,
        outInfo,
        nullptr);
}

// ---------------------------------------------------------------------------
// 4. Frame 0 SSM Scene Assembly (Group Visibility, Multi-Group Skins, Transforms)
// ---------------------------------------------------------------------------

// Extracts per-group flags0 u32 values from an in-memory SSMO v1 byte buffer without disk I/O.
inline std::vector<std::uint32_t> inspectSsmGroupFlags0(const std::vector<char>& ssmBytes) {
    return detail::placed_models::readSsmGroupFlags0(ssmBytes);
}

inline std::vector<std::uint32_t> inspectSsmGroupFlags0(const Reader& ssmReader) {
    return detail::placed_models::readSsmGroupFlags0(ssmReader.bytes);
}

// Verified Primal Prey 1.0.0.1 SSMInst::FindGroupByName (00517840..005178E0):
// strict linear scan over SSM groupNames using ASCII case-insensitive comparison (_stricmp via
// IAT [0x5C07C4]); returns the first matching group index or std::nullopt.
// Stock 1.0.0.1 has no group-name aliasing or prefix fallback: e.g., Dinosaurs.sss Styracosaurus
// SkinGroup01="frills" (with opaque FemaleSkin01="FemaleDinos-sty_f--24-0") legitimately returns
// std::nullopt against styrachosaurus.SSM (groups {"body", "Normal", "frills_alpha"}, where all
// 547 visible triangles are already covered by "body" and "frills_alpha").
inline std::optional<std::size_t> findSsmGroupByName(const Model& model,
                                                     std::string_view groupName) noexcept {
    if (groupName.empty() || !detail::placed_models::isSafeMetadataText(groupName)) {
        return std::nullopt;
    }
    const std::string_view trimmed = detail::placed_models::trimAsciiSpaces(groupName);
    if (trimmed.empty() || detail::placed_models::equalsIgnoreCaseAscii(trimmed, "none")) {
        return std::nullopt;
    }
    const std::size_t groupCount =
        detail::placed_models::minVal(model.groupNames.size(), model.groupskins.size());
    for (std::size_t g = 0u; g < groupCount; ++g) {
        if (detail::placed_models::equalsIgnoreCaseAscii(model.groupNames[g], trimmed)) {
            return g;
        }
    }
    return std::nullopt;
}

// Parses a Dino.cat kind-24 composite texture key ("<category>-<item>--24-0" or
// "<category>-<item>-<subdir>-24-0") and matches its lowercased STX stem strictly against
// materials already embedded on the target SSM group (model.groupskins[groupIndex]).
// Prefers an embedded skin label matching the catalog category (FemaleDinos -> "female",
// CorpseDinos -> "corpse", HologramDinos/Holograms -> "holo") and fails closed (std::nullopt)
// if absent or ambiguous across distinct material IDs.
// Verified evidence: Dinosaurs.sss Troodon FemaleSkin01 ("FemaleDinos-uta_m_head_a--24-0") is
// absent from Dino.cat while troodon.SSM G1 ("Teeth & Claws") embeds "file;uta_m_head_a.stx"
// on both [0] "male" and [1] "female".
inline std::optional<unsigned> findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
    const Model& model,
    std::size_t groupIndex,
    std::string_view rawTextureKey) {
    if (groupIndex >= model.groupskins.size()) {
        return std::nullopt;
    }
    const std::optional<detail::placed_models::ParsedCatalogKind24Key> parsed =
        detail::placed_models::parseCatalogKind24Key(rawTextureKey);
    if (!parsed.has_value()) {
        return std::nullopt;
    }

    std::optional<unsigned> preferredMatId;
    bool preferredAmbiguous = false;
    std::optional<unsigned> anyMatId;
    bool anyAmbiguous = false;

    const auto& skins = model.groupskins[groupIndex];
    for (const auto& sk : skins) {
        const unsigned matId = sk.first;
        if (matId >= model.textures.size()) {
            continue;
        }
        const std::optional<std::string> matBase =
            detail::placed_models::extractSafeLowerBasename(model.textures[matId]);
        if (!matBase.has_value()) {
            continue;
        }
        const std::string matStem = detail::placed_models::stripExtensionLower(*matBase, ".stx");
        if (matStem != parsed->itemStemLower) {
            continue;
        }

        if (!anyMatId.has_value()) {
            anyMatId = matId;
        } else if (*anyMatId != matId) {
            anyAmbiguous = true;
        }

        if (!parsed->preferredSkinLabel.empty() && !sk.second.empty() &&
            detail::placed_models::equalsIgnoreCaseAscii(sk.second, parsed->preferredSkinLabel)) {
            if (!preferredMatId.has_value()) {
                preferredMatId = matId;
            } else if (*preferredMatId != matId) {
                preferredAmbiguous = true;
            }
        }
    }

    if (preferredMatId.has_value()) {
        return preferredAmbiguous ? std::nullopt : preferredMatId;
    }
    if (anyMatId.has_value()) {
        return anyAmbiguous ? std::nullopt : anyMatId;
    }
    return std::nullopt;
}

struct ResolvedGroupVisibilityPlan {
    std::vector<bool> groupVisible;
    std::size_t visibleGroupCount = 0u;
    std::size_t hiddenByFlagsCount = 0u;
    std::size_t hiddenByFrame0BytesCount = 0u;
    std::size_t visibilityOverridesApplied = 0u;
    std::size_t visibilityOverridesMissedGroup = 0u;
};

// Resolves frame 0 per-group visibility according to policy (including verified 1.0.0.1
// Render_Tree3DObject 0050182C..00501857: (flags0 & 0x02) != 0 && frame0.groupBytes[g] != 0,
// hiding unbound "Normal" / "Camera" anchor groups with flags0 = 0x08) and optional ordered
// per-group visibility toggles mirroring SSMInst::SetGroupVisible (005178F0).
inline ResolvedGroupVisibilityPlan resolveModelGroupVisibility(
    const Model& model,
    const std::vector<std::uint32_t>& ssmGroupFlags0,
    ModelGroupVisibilityPolicy policy,
    const std::vector<PlacedModelGroupVisibilityOverride>& overrides = {}) {
    require(detail::placed_models::isValidGroupVisibilityPolicy(policy),
            "invalid ModelGroupVisibilityPolicy");
    const std::size_t groupCount = model.groupskins.size();
    ResolvedGroupVisibilityPlan plan{};
    plan.groupVisible.assign(groupCount, true);
    if (groupCount == 0u) {
        return plan;
    }

    const bool hasFlags0 = (ssmGroupFlags0.size() == groupCount);
    const bool hasFrame0Bytes =
        !model.frameInfo.empty() &&
        model.frameInfo[0].groupBytes.size() == groupCount;

    std::vector<bool> flagVis(groupCount, true);
    std::vector<bool> frameVis(groupCount, true);

    if (policy == ModelGroupVisibilityPolicy::Frame0GroupBytesNonZero) {
        if (hasFrame0Bytes) {
            for (std::size_t g = 0u; g < groupCount; ++g) {
                frameVis[g] = (model.frameInfo[0].groupBytes[g] != 0u);
            }
        }
    } else if (policy == ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes) {
        for (std::size_t g = 0u; g < groupCount; ++g) {
            if (hasFlags0) {
                flagVis[g] = ((ssmGroupFlags0[g] & 0x02u) != 0u);
            } else if (g < model.groupNames.size() && model.groupskins[g].empty() &&
                       (detail::placed_models::equalsIgnoreCaseAscii(model.groupNames[g], "Normal") ||
                        detail::placed_models::equalsIgnoreCaseAscii(model.groupNames[g], "Camera"))) {
                flagVis[g] = false;
            }
            if (hasFrame0Bytes) {
                frameVis[g] = (model.frameInfo[0].groupBytes[g] != 0u);
            }
        }
    }

    // Apply explicit per-group visibility toggles in order (005178F0 toggles flags0 bit 0x02).
    for (const PlacedModelGroupVisibilityOverride& ov : overrides) {
        if (ov.group.empty()) {
            continue;
        }
        if (!detail::placed_models::isSafeMetadataText(ov.group)) {
            ++plan.visibilityOverridesMissedGroup;
            continue;
        }
        const std::string_view grpTrim = detail::placed_models::trimAsciiSpaces(ov.group);
        if (grpTrim.empty() || detail::placed_models::equalsIgnoreCaseAscii(grpTrim, "none")) {
            continue;
        }
        const std::optional<std::size_t> matchedGroup = findSsmGroupByName(model, grpTrim);
        if (!matchedGroup.has_value() || *matchedGroup >= groupCount) {
            ++plan.visibilityOverridesMissedGroup;
            continue;
        }
        flagVis[*matchedGroup] = ov.visible;
        ++plan.visibilityOverridesApplied;
    }

    for (std::size_t g = 0u; g < groupCount; ++g) {
        const bool visible = flagVis[g] && frameVis[g];
        plan.groupVisible[g] = visible;
        if (visible) {
            ++plan.visibleGroupCount;
        } else if (!flagVis[g]) {
            ++plan.hiddenByFlagsCount;
        } else {
            ++plan.hiddenByFrame0BytesCount;
        }
    }

    return plan;
}

// Resolves per-group skin indices for one model against an optional placement.skin selector.
struct ResolvedGroupSkinPlan {
    std::vector<std::size_t> groupSkinIndex;
    std::vector<bool> useExternalOverride;
    std::size_t matchedGroupSkins = 0u;
    std::size_t externalSkinOverrides = 0u;
    std::size_t fallbackFirstSkins = 0u;
};

inline ResolvedGroupSkinPlan resolveModelGroupSkins(
    const Model& model,
    std::string_view requestedSkin,
    bool hasExternalSkinCandidate,
    ExternalSkinOverridePolicy externalPolicy) {
    const std::size_t groupCount = model.groupskins.size();
    ResolvedGroupSkinPlan plan{};
    plan.groupSkinIndex.assign(groupCount, 0u);
    plan.useExternalOverride.assign(groupCount, false);

    const std::string_view skinTrimmed = detail::placed_models::trimAsciiSpaces(requestedSkin);
    const bool hasSkinName =
        !skinTrimmed.empty() &&
        detail::placed_models::isSafeMetadataText(skinTrimmed) &&
        !detail::placed_models::equalsIgnoreCaseAscii(skinTrimmed, "none");
    const std::optional<std::string> requestedSkinBase =
        hasSkinName ? detail::placed_models::extractSafeLowerBasename(skinTrimmed) : std::nullopt;
    const std::string requestedSkinStem = requestedSkinBase.has_value()
        ? detail::placed_models::stripExtensionLower(*requestedSkinBase, ".stx")
        : std::string{};

    for (std::size_t g = 0u; g < groupCount; ++g) {
        const auto& skins = model.groupskins[g];
        if (!hasSkinName) {
            plan.groupSkinIndex[g] = 0u;
            continue;
        }

        bool matched = false;
        // 1. Exact case-insensitive match against SSM group skin label (groupskins[g][k].second).
        for (std::size_t k = 0u; k < skins.size(); ++k) {
            if (!skins[k].second.empty() &&
                detail::placed_models::equalsIgnoreCaseAscii(skins[k].second, skinTrimmed)) {
                plan.groupSkinIndex[g] = k;
                ++plan.matchedGroupSkins;
                matched = true;
                break;
            }
        }
        // 2. Match against referenced material basename or stem in model.textures.
        if (!matched && requestedSkinBase.has_value()) {
            for (std::size_t k = 0u; k < skins.size(); ++k) {
                const unsigned matId = skins[k].first;
                if (matId >= model.textures.size()) {
                    continue;
                }
                const auto texBase = detail::placed_models::extractSafeLowerBasename(model.textures[matId]);
                if (!texBase.has_value()) {
                    continue;
                }
                const std::string texStem = detail::placed_models::stripExtensionLower(*texBase, ".stx");
                if (*texBase == *requestedSkinBase ||
                    (!requestedSkinStem.empty() && texStem == requestedSkinStem)) {
                    plan.groupSkinIndex[g] = k;
                    ++plan.matchedGroupSkins;
                    matched = true;
                    break;
                }
            }
        }
        // 3. Optional external skin override (when placement.skin resolves to a texture outside groupskins).
        if (!matched && hasExternalSkinCandidate) {
            const bool allowOverride =
                (externalPolicy == ExternalSkinOverridePolicy::AllUnmatchedGroups) ||
                (externalPolicy == ExternalSkinOverridePolicy::SingleGroupOnly && groupCount == 1u);
            if (allowOverride) {
                plan.useExternalOverride[g] = true;
                ++plan.externalSkinOverrides;
                matched = true;
            }
        }
        // 4. Deterministic fallback to skin 0 when group has skins.
        if (!matched && !skins.empty()) {
            plan.groupSkinIndex[g] = 0u;
            ++plan.fallbackFirstSkins;
        }
    }

    return plan;
}

namespace detail {
namespace placed_models {

enum class ResolvedTextureTargetKind : std::uint8_t {
    NotFound = 0,
    Ambiguous = 1,
    StexAsset = 2,
    SolidColor = 3,
};

struct ResolvedTextureTarget {
    ResolvedTextureTargetKind kind = ResolvedTextureTargetKind::NotFound;
    std::uint32_t stxAssetId = 0u;
    std::string pathHint;
    std::array<std::uint8_t, 4> solidRgba{255u, 255u, 255u, 255u};

    bool sameResolvedResource(const ResolvedTextureTarget& rhs) const noexcept {
        if (kind != rhs.kind) {
            return false;
        }
        if (kind == ResolvedTextureTargetKind::StexAsset) {
            return stxAssetId == rhs.stxAssetId;
        }
        if (kind == ResolvedTextureTargetKind::SolidColor) {
            return solidRgba == rhs.solidRgba;
        }
        return false;
    }
};

} // namespace placed_models
} // namespace detail

// Reusable frame 0 SSM scene assembler with model/STX metadata caching across placements.
inline PlacedModelScene assemblePlacedModels(const std::vector<PlacedModelSpec>& placements,
                                             const SsmModelCorpus& modelCorpus,
                                             const StxTextureCorpus& stxCorpus,
                                             const PlacedModelAssemblyOptions& options = {},
                                             const Catalog* catalog = nullptr,
                                             const ScopedStxSubset* scopedStx = nullptr) {
    validateMatrix(options.viewProjection, "non-finite model assembly viewProjection matrix");
    validateFog(options.fog);
    validateDrawState(options.defaultState);
    require(detail::placed_models::isValidAxisConvention(options.transform.axisConvention),
            "invalid ModelAxisConvention");
    require(detail::placed_models::isValidGroupVisibilityPolicy(options.groupVisibility),
            "invalid ModelGroupVisibilityPolicy");
    require(detail::placed_models::isValidExternalSkinPolicy(options.externalSkinPolicy),
            "invalid ExternalSkinOverridePolicy");
    require(detail::placed_models::isValidExplicitGroupSkinPolicy(options.explicitGroupSkinPolicy),
            "invalid ExplicitGroupSkinOverridePolicy");
    require(detail::placed_models::isValidInvalidPlacementPolicy(options.invalidPlacement),
            "invalid InvalidPlacementPolicy");
    require(detail::placed_models::isValidColorKeyPolicy(options.colorKeyPolicy),
            "invalid ColorKeyPolicy");
    require(std::isfinite(options.transform.modelUnitScale) && options.transform.modelUnitScale > 0.f,
            "modelUnitScale must be finite and positive");
    require(std::isfinite(options.transform.yawSign) && options.transform.yawSign != 0.f,
            "yawSign must be finite and non-zero");

    const std::optional<detail::placed_models::CatalogModelIndex> catModels =
        (catalog != nullptr)
            ? std::optional<detail::placed_models::CatalogModelIndex>(
                  detail::placed_models::CatalogModelIndex::build(*catalog, modelCorpus))
            : std::nullopt;
    const std::optional<detail::placed_models::CatalogKind24Index> catTextures =
        (catalog != nullptr)
            ? std::optional<detail::placed_models::CatalogKind24Index>(
                  detail::placed_models::CatalogKind24Index::build(*catalog, stxCorpus, scopedStx))
            : std::nullopt;

    struct CachedModel {
        bool ok = false;
        std::string error;
        std::optional<Model> model;
        std::vector<std::uint32_t> ssmGroupFlags0;
        std::vector<std::size_t> groupFaceCounts;
        std::optional<SsmNormalAnchorFrame> normalAnchor;
        Bounds frame0OrientedBounds{};
        bool hasExplicitClipToWaterTag = false;
        std::optional<float> visibleFrame0OrientedMinY;
        MaterialResolutionReport directMaterials{};
    };
    struct CachedStexMeta {
        bool ok = false;
        StexMaterialMetadata meta{};
        std::vector<std::uint8_t> stubRawBytes;
        std::string error;
    };
    struct ResolvedTextureBinding {
        bool bound = false;
        MaterialBinding binding{};
        bool materialFogEnabled = true;
        bool materialLit = true;
        bool usesColorKey = false;
        bool usesNonStandardBlendFactors = false;
        bool usesAdditiveBlend = false;
    };

    std::unordered_map<std::uint32_t, CachedModel> modelCache;
    std::unordered_map<std::uint32_t, CachedStexMeta> stexMetaCache;
    std::map<detail::placed_models::TextureRequestKey, std::uint32_t> textureRequestDedupe;

    PlacedModelScene scene{};
    scene.stats.inputPlacements = placements.size();
    scene.instances.reserve(placements.size());

    auto getOrRegisterTextureRequest = [&](const detail::placed_models::TextureRequestKey& key,
                                           const fs::path& stxPath,
                                           const std::string& label,
                                           const StexMaterialMetadata* stexMeta = nullptr,
                                           const ExternalImageMatchResult* extMatch = nullptr,
                                           float cutoutAlphaRef = 0.5f) -> std::uint32_t {
        if (const auto it = textureRequestDedupe.find(key); it != textureRequestDedupe.end()) {
            return it->second;
        }
        const std::uint32_t newId = static_cast<std::uint32_t>(scene.textureRequests.size() + 1u);
        ModelTextureRequest req{};
        req.textureId = newId;
        req.kind = key.kind;
        req.stxAssetId = key.stxAssetId;
        req.stxPath = stxPath;
        req.label = label;
        req.colorKey = key.colorKey;
        req.solidRgba = key.solidRgba;
        req.expand5551BinaryAlpha = key.expand5551BinaryAlpha;
        req.applyFogViewLift = key.applyFogViewLift;
        req.fogViewLiftGain = options.fogViewTextureLiftGain;
        if (stexMeta != nullptr) {
            req.stexWidth = stexMeta->width;
            req.stexHeight = stexMeta->height;
            req.stexDeclaredLevels = stexMeta->declaredLevels;
            req.isExternalizedStub = stexMeta->is4x4ExternalizedStub;
        }
        if (extMatch != nullptr) {
            req.externalMatchStatus = extMatch->status;
            req.externalMatchDetail = extMatch->detail;
            if (extMatch->bound()) {
                req.hasExternalImage = true;
                req.externalRgbImageId = extMatch->rgbImageId;
                req.externalRgbPath = extMatch->rgbPath;
                req.externalRgbRelativePath = extMatch->rgbRelativePath;
                if (extMatch->hasAlpha()) {
                    req.hasExternalAlpha = true;
                    req.externalAlphaImageId = extMatch->alphaImageId;
                    req.externalAlphaPath = extMatch->alphaPath;
                    req.externalAlphaRelativePath = extMatch->alphaRelativePath;
                }
            }
        }
        req.preserveCutoutMipCoverage = key.preserveCutoutMipCoverage;
        req.cutoutAlphaReference = cutoutAlphaRef;

        if (req.isExternalizedStub) {
            ++scene.stats.externalizedStubTextureRequests;
            switch (req.externalMatchStatus) {
                case ExternalImageMatchStatus::BoundRgbOnly:
                    ++scene.stats.externalImageBoundRgbOnlyRequests;
                    break;
                case ExternalImageMatchStatus::BoundRgbAndAlpha:
                    ++scene.stats.externalImageBoundRgbAndAlphaRequests;
                    break;
                case ExternalImageMatchStatus::MissingRgb:
                    ++scene.stats.externalImageMissingRgbRequests;
                    break;
                case ExternalImageMatchStatus::AmbiguousRgb:
                    ++scene.stats.externalImageAmbiguousRgbRequests;
                    break;
                case ExternalImageMatchStatus::MissingAlphaCompanion:
                    ++scene.stats.externalImageMissingAlphaRequests;
                    break;
                case ExternalImageMatchStatus::AmbiguousAlphaCompanion:
                    ++scene.stats.externalImageAmbiguousAlphaRequests;
                    break;
                case ExternalImageMatchStatus::NoImageRoot:
                    ++scene.stats.externalImageNoRootRequests;
                    break;
                case ExternalImageMatchStatus::NotApplicable:
                    break;
            }
        }

        scene.textureRequests.push_back(std::move(req));
        textureRequestDedupe.emplace(key, newId);
        ++scene.stats.uniqueTextureRequests;
        if (key.kind == ModelTextureKind::StexFile && key.colorKey.enabled) {
            ++scene.stats.colorKeyedTextureRequests;
        } else if (key.kind == ModelTextureKind::SolidColorRgba8) {
            ++scene.stats.solidColorTextureRequests;
        } else if (key.kind == ModelTextureKind::DiagnosticWhite) {
            ++scene.stats.diagnosticTextureRequests;
        }
        return newId;
    };

    auto getStexMeta = [&](std::uint32_t stxAssetId) -> const CachedStexMeta& {
        auto it = stexMetaCache.find(stxAssetId);
        if (it != stexMetaCache.end()) {
            return it->second;
        }
        CachedStexMeta cached{};
        const auto entryIt = stxCorpus.idToEntry.find(stxAssetId);
        if (entryIt == stxCorpus.idToEntry.end()) {
            cached.error = "STX asset ID missing from corpus";
        } else {
            try {
                Reader reader(stxCorpus.entries[entryIt->second].filePath);
                StexTexture stex(reader);
                cached.meta = inspectStexMaterialMetadata(stex, true);
                if (cached.meta.is4x4ExternalizedStub) {
                    cached.stubRawBytes = std::move(stex.rawBytes);
                }
                cached.ok = true;
            } catch (const std::exception& ex) {
                cached.error = ex.what();
            }
        }
        return stexMetaCache.emplace(stxAssetId, std::move(cached)).first->second;
    };

    auto bindStxAsset = [&](std::uint32_t stxAssetId,
                            std::string_view rawRefHint = {},
                            bool isFloatingVegetation = false) -> ResolvedTextureBinding {
        ResolvedTextureBinding out{};
        const auto entryIt = stxCorpus.idToEntry.find(stxAssetId);
        if (entryIt == stxCorpus.idToEntry.end()) {
            return out;
        }
        const StxTextureCorpusEntry& stxEntry = stxCorpus.entries[entryIt->second];
        const CachedStexMeta& metaEntry = getStexMeta(stxAssetId);
        if (!metaEntry.ok) {
            return out;
        }

        ExternalImageMatchResult extMatch{};
        if (metaEntry.meta.is4x4ExternalizedStub) {
            if (options.externalImages == nullptr) {
                extMatch.status = ExternalImageMatchStatus::NoImageRoot;
                extMatch.detail = "4x4 Externalized STEX without --images root";
            } else {
                const bool stexHasAlpha =
                    (metaEntry.meta.alphaSemantics != StexAlphaSemantics::Opaque);
                const bool alphaRequired = stexHasAlpha &&
                    ((metaEntry.meta.hasAlphaTestTag && metaEntry.meta.alphaTestEnabled) ||
                     metaEntry.meta.effectiveAlphaBlend ||
                     metaEntry.meta.baseHasTransparentPixels);
                std::string_view corroboratedRgbHint =
                    corroborateExternRgbHintWithSiblingStex(
                        *options.externalImages,
                        stxCorpus,
                        stxAssetId,
                        stxEntry.filePath,
                        stxEntry.indexLabel,
                        metaEntry.stubRawBytes,
                        metaEntry.meta.externRgbMip0TagValue);
                if (corroboratedRgbHint.empty() && options.allowSameDirExternRgbHint &&
                    !metaEntry.meta.externRgbMip0TagValue.empty()) {
                    if (const auto parsedHint = detail::external_images::parseSafeExternRgbHint(
                            metaEntry.meta.externRgbMip0TagValue); parsedHint.has_value()) {
                        if (const auto stemIt = options.externalImages->stemMap.find(parsedHint->lowerStem);
                            stemIt != options.externalImages->stemMap.end()) {
                            const fs::path stxParent = stxEntry.filePath.parent_path();
                            for (std::size_t imgIdx : stemIt->second) {
                                if (imgIdx < options.externalImages->entries.size() &&
                                    options.externalImages->entries[imgIdx].filePath.parent_path() == stxParent) {
                                    corroboratedRgbHint = metaEntry.meta.externRgbMip0TagValue;
                                    break;
                                }
                            }
                        }
                    }
                }
                extMatch = resolveExternalImagesForStex(
                    *options.externalImages,
                    stxEntry.indexLabel,
                    stexHasAlpha,
                    alphaRequired,
                    rawRefHint,
                    metaEntry.meta.externAlphaMip0TagValue,
                    corroboratedRgbHint);
            }
        } else {
            extMatch.status = ExternalImageMatchStatus::NotApplicable;
        }

        const std::string lowerBase = detail::placed_models::toLowerAscii(stxEntry.indexLabel);
        const ColorKeySpec keySpec = resolveEffectiveColorKey(metaEntry.meta, lowerBase, options);
        const DrawState state = deriveModelDrawState(
            metaEntry.meta, keySpec, options.defaultState, extMatch.hasAlpha());
        const bool preserveCutoutMips =
            (extMatch.hasAlpha() || (extMatch.bound() && keySpec.enabled)) &&
            (state.alpha == AlphaMode::AlphaTest || state.alpha == AlphaMode::AlphaTestAndBlend);
        const bool effectiveApplyFogViewLift =
            options.applyFogViewTextureLift &&
            !(options.skipFogViewLiftOnFloatingVegetationCutouts &&
              isFloatingVegetation &&
              preserveCutoutMips);

        detail::placed_models::TextureRequestKey reqKey{};
        reqKey.kind = ModelTextureKind::StexFile;
        reqKey.stxAssetId = stxAssetId;
        reqKey.colorKey = keySpec;
        reqKey.expand5551BinaryAlpha = options.expand5551BinaryAlpha;
        reqKey.applyFogViewLift = effectiveApplyFogViewLift;
        reqKey.fogLiftGainBits =
            effectiveApplyFogViewLift
                ? detail::placed_models::floatBits(options.fogViewTextureLiftGain)
                : 0u;
        reqKey.hasExternalImage = extMatch.bound();
        reqKey.externalRgbImageId = extMatch.bound() ? extMatch.rgbImageId : 0u;
        reqKey.externalAlphaImageId = extMatch.hasAlpha() ? extMatch.alphaImageId : 0u;
        reqKey.preserveCutoutMipCoverage = preserveCutoutMips;
        reqKey.cutoutAlphaRefBits =
            preserveCutoutMips ? detail::placed_models::floatBits(state.alphaReference) : 0u;

        const std::uint32_t texId = getOrRegisterTextureRequest(
            reqKey,
            stxEntry.filePath,
            stxEntry.indexLabel,
            &metaEntry.meta,
            &extMatch,
            state.alphaReference);

        out.bound = true;
        out.binding = MaterialBinding{TextureRef{texId, true, stxEntry.indexLabel}, state};
        out.materialFogEnabled = metaEntry.meta.fogTag.fogEnabled;
        out.materialLit = metaEntry.meta.lit && !metaEntry.meta.colorOpSelectTextureOnly;
        const bool hasActiveAlphaBlend =
            (state.alpha == AlphaMode::AlphaBlend || state.alpha == AlphaMode::AlphaTestAndBlend);
        out.usesColorKey = keySpec.enabled;
        out.usesNonStandardBlendFactors =
            metaEntry.meta.usesNonStandardBlendFactors && hasActiveAlphaBlend;
        out.usesAdditiveBlend = metaEntry.meta.additiveBlend && hasActiveAlphaBlend;
        return out;
    };

    auto bindSolidColor = [&](const std::array<std::uint8_t, 4>& rgba,
                              const std::string& label) -> ResolvedTextureBinding {
        ResolvedTextureBinding out{};
        detail::placed_models::TextureRequestKey reqKey{};
        reqKey.kind = ModelTextureKind::SolidColorRgba8;
        reqKey.solidRgba = rgba;
        const std::uint32_t texId = getOrRegisterTextureRequest(reqKey, fs::path{}, label);

        DrawState state = options.defaultState;
        if (rgba[3] < 255u) {
            state.alpha = AlphaMode::AlphaBlend;
            state.depth = DepthMode::ReadOnly;
        } else {
            state.alpha = AlphaMode::Opaque;
            state.depth = DepthMode::ReadWrite;
        }
        validateDrawState(state);

        out.bound = true;
        out.binding = MaterialBinding{TextureRef{texId, true, label}, state};
        out.materialFogEnabled = true;
        out.materialLit = (state.vertexColor != VertexColorMode::Ignore);
        out.usesColorKey = false;
        return out;
    };

    auto bindDiagnosticWhite = [&](const std::string& label) -> ResolvedTextureBinding {
        ResolvedTextureBinding out{};
        detail::placed_models::TextureRequestKey reqKey{};
        reqKey.kind = ModelTextureKind::DiagnosticWhite;
        const std::uint32_t texId =
            getOrRegisterTextureRequest(reqKey, fs::path{}, "<diagnostic-white>");
        out.bound = true;
        out.binding = MaterialBinding{
            TextureRef{texId, true, label.empty() ? std::string("<diagnostic-white>") : label},
            options.defaultState,
        };
        out.materialFogEnabled = true;
        out.materialLit = (options.defaultState.vertexColor != VertexColorMode::Ignore);
        return out;
    };

    // Pure read-only texture target lookup (does not parse STEX or register textureRequests).
    auto resolveTextureTarget = [&](std::string_view rawRef,
                                    const MaterialResolution* preResolved)
        -> detail::placed_models::ResolvedTextureTarget {
        detail::placed_models::ResolvedTextureTarget out{};

        // 1. Solid color;R,G,B[,A] material scheme.
        std::array<std::uint8_t, 4> solidRgba{};
        if (tryParseColorSchemeMaterial(rawRef, solidRgba)) {
            out.kind = detail::placed_models::ResolvedTextureTargetKind::SolidColor;
            out.solidRgba = solidRgba;
            return out;
        }

        // 2. Direct MaterialIndex resolution from core/materials.hpp.
        if (preResolved != nullptr && preResolved->resolved() && preResolved->textureId.has_value()) {
            out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
            out.stxAssetId = *preResolved->textureId;
            return out;
        }

        bool sawAmbiguous = false;

        // 3. Fallback STX lookup with image-extension swap / unqualified .stx.
        const detail::placed_models::StxLookupResult direct =
            detail::placed_models::resolveStxInIndex(stxCorpus.index, rawRef);
        if (direct.status == detail::placed_models::CandidateStatus::Resolved &&
            direct.assetId.has_value()) {
            out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
            out.stxAssetId = *direct.assetId;
            return out;
        }
        if (direct.status == detail::placed_models::CandidateStatus::Ambiguous) {
            if (scopedStx != nullptr && scopedStx->active && !direct.matchedQuery.empty()) {
                const detail::placed_models::StxLookupResult scoped =
                    detail::placed_models::resolveStxInIndex(scopedStx->index, direct.matchedQuery);
                if (scoped.status == detail::placed_models::CandidateStatus::Resolved &&
                    scoped.assetId.has_value()) {
                    out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
                    out.stxAssetId = *scoped.assetId;
                    return out;
                }
            }
            sawAmbiguous = true;
        }

        // 4. Catalog kind 24 lookup (composite keys -> STextureData -> STX).
        if (catTextures.has_value()) {
            const detail::placed_models::StxLookupResult catRes = catTextures->resolve(rawRef);
            if (catRes.status == detail::placed_models::CandidateStatus::Resolved &&
                catRes.assetId.has_value()) {
                out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
                out.stxAssetId = *catRes.assetId;
                out.pathHint = catRes.pathHint;
                return out;
            }
            if (catRes.status == detail::placed_models::CandidateStatus::Ambiguous) {
                sawAmbiguous = true;
            }
        }

#if defined(PP_PLACED_MODELS_HAS_VEGETATION)
        // 5. Verified 1.0.0.1 Parser_LoadOrRegisterSSM (004F2E4E..004F3001) SeasonalModels fallback.
        if (const auto seasonalBase = seasonalModelTextureFallbackBasename(rawRef);
            seasonalBase.has_value()) {
            const detail::placed_models::StxLookupResult seasonal =
                detail::placed_models::resolveStxInIndex(stxCorpus.index, *seasonalBase);
            if (seasonal.status == detail::placed_models::CandidateStatus::Resolved &&
                seasonal.assetId.has_value()) {
                out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
                out.stxAssetId = *seasonal.assetId;
                return out;
            }
            if (seasonal.status == detail::placed_models::CandidateStatus::Ambiguous) {
                if (scopedStx != nullptr && scopedStx->active && !seasonal.matchedQuery.empty()) {
                    const detail::placed_models::StxLookupResult scoped =
                        detail::placed_models::resolveStxInIndex(scopedStx->index, seasonal.matchedQuery);
                    if (scoped.status == detail::placed_models::CandidateStatus::Resolved &&
                        scoped.assetId.has_value()) {
                        out.kind = detail::placed_models::ResolvedTextureTargetKind::StexAsset;
                        out.stxAssetId = *scoped.assetId;
                        return out;
                    }
                }
                sawAmbiguous = true;
            }
        }
#endif

        out.kind = sawAmbiguous ? detail::placed_models::ResolvedTextureTargetKind::Ambiguous
                                : detail::placed_models::ResolvedTextureTargetKind::NotFound;
        return out;
    };

    auto bindResolvedTextureTarget = [&](const detail::placed_models::ResolvedTextureTarget& target,
                                         std::string_view rawRef,
                                         bool isFloatingVegetation = false) -> ResolvedTextureBinding {
        if (target.kind == detail::placed_models::ResolvedTextureTargetKind::SolidColor) {
            return bindSolidColor(target.solidRgba, std::string(rawRef));
        }
        if (target.kind == detail::placed_models::ResolvedTextureTargetKind::StexAsset) {
            const std::string_view hint =
                !target.pathHint.empty() ? std::string_view(target.pathHint) : rawRef;
            return bindStxAsset(target.stxAssetId, hint, isFloatingVegetation);
        }
        return ResolvedTextureBinding{};
    };

    auto resolveTextureReference = [&](std::string_view rawRef,
                                       const MaterialResolution* preResolved,
                                       bool isFloatingVegetation = false) -> ResolvedTextureBinding {
        const detail::placed_models::ResolvedTextureTarget target =
            resolveTextureTarget(rawRef, preResolved);
        return bindResolvedTextureTarget(target, rawRef, isFloatingVegetation);
    };

    for (std::size_t pi = 0u; pi < placements.size(); ++pi) {
        const PlacedModelSpec& p = placements[pi];
        PlacedModelInstanceReport report{};
        report.placementIndex = pi;
        report.requestedModel = p.model;
        report.requestedSkin = p.skin;
        report.kind = p.kind;

        // 1. Validate placement transform inputs.
        const bool transformValid =
            std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
            std::isfinite(p.yawRadians) && std::isfinite(p.scale) && (p.scale > 0.f);
        if (!transformValid) {
            report.status = PlacedModelStatus::SkippedInvalidTransform;
            report.detail = "non-finite placement transform or non-positive scale";
            if (options.invalidPlacement == InvalidPlacementPolicy::Reject) {
                require(false, "invalid placement transform");
            }
            ++scene.stats.skippedInvalidPlacements;
            scene.instances.push_back(std::move(report));
            continue;
        }

        if (p.model.empty() || !detail::placed_models::isSafeMetadataText(p.model)) {
            report.status = PlacedModelStatus::SkippedInvalidModelName;
            report.detail = "empty or unsafe placement model reference";
            if (options.invalidPlacement == InvalidPlacementPolicy::Reject) {
                require(false, "invalid placement model reference");
            }
            ++scene.stats.skippedInvalidPlacements;
            scene.instances.push_back(std::move(report));
            continue;
        }

        // 2. Resolve model reference strictly against enumerated scratch SSM corpus (+ optional Catalog).
        const std::optional<std::string> lowerModelBase =
            detail::placed_models::extractSafeLowerBasename(p.model);
        const bool isExplicitSsmRef =
            lowerModelBase.has_value() &&
            detail::placed_models::isExplicitSsmBasenameLower(*lowerModelBase);
        detail::placed_models::ModelLookupResult modelRes =
            detail::placed_models::resolveSsmInCorpus(modelCorpus, p.model);
        if (modelRes.status == detail::placed_models::CandidateStatus::NotFound &&
            !isExplicitSsmRef &&
            catModels.has_value()) {
            modelRes = catModels->resolve(p.model);
        }
        if (modelRes.status == detail::placed_models::CandidateStatus::Ambiguous) {
            report.status = PlacedModelStatus::SkippedModelAmbiguous;
            report.detail = "ambiguous SSM model reference in scratch corpus";
            if (options.invalidPlacement == InvalidPlacementPolicy::Reject) {
                require(false, "ambiguous SSM model reference");
            }
            ++scene.stats.skippedAmbiguousModels;
            scene.instances.push_back(std::move(report));
            continue;
        }
        if (modelRes.status != detail::placed_models::CandidateStatus::Resolved ||
            !modelRes.modelId.has_value()) {
            report.status = PlacedModelStatus::SkippedModelNotFound;
            report.detail = "SSM model not found in scratch model directory";
            if (options.invalidPlacement == InvalidPlacementPolicy::Reject) {
                require(false, "SSM model not found");
            }
            ++scene.stats.skippedMissingModels;
            scene.instances.push_back(std::move(report));
            continue;
        }

        const std::uint32_t modelId = *modelRes.modelId;
        const auto entryIt = modelCorpus.idToEntry.find(modelId);
        require(entryIt != modelCorpus.idToEntry.end(), "SSM corpus internal ID mismatch");
        const SsmCorpusEntry& ssmEntry = modelCorpus.entries[entryIt->second];
        report.matchedSsmFilename = ssmEntry.filename;

        // 3. Load and cache parsed Model (frame 0 bounds + core/materials direct resolution).
        auto cacheIt = modelCache.find(modelId);
        if (cacheIt == modelCache.end()) {
            CachedModel loaded{};
            try {
                Reader reader(ssmEntry.filePath);
                Model parsed(reader);
                require(!parsed.frames.empty() && !parsed.frames[0].empty(),
                        "SSM model has no frame 0 vertices");
                const detail::placed_models::SsmGroupAndWaterTagInfo ssmMetaInfo =
                    detail::placed_models::readSsmGroupFlags0AndWaterTag(reader.bytes);
                loaded.ssmGroupFlags0 = ssmMetaInfo.groupFlags0;
                loaded.hasExplicitClipToWaterTag = ssmMetaInfo.hasExplicitClipToWaterTag;
                loaded.groupFaceCounts.assign(parsed.groupskins.size(), 0u);
                for (const Face& f : parsed.faces) {
                    if (static_cast<std::size_t>(f.group) < loaded.groupFaceCounts.size()) {
                        ++loaded.groupFaceCounts[static_cast<std::size_t>(f.group)];
                    }
                }
                if (options.transform.applyNormalAnchorTransform) {
                    loaded.normalAnchor = extractFrame0NormalAnchor(
                        parsed, options.transform.axisConvention, &loaded.ssmGroupFlags0);
                }
                loaded.frame0OrientedBounds = computeFrame0OrientedBounds(
                    parsed,
                    options.transform.axisConvention,
                    loaded.normalAnchor.has_value() ? &(*loaded.normalAnchor) : nullptr);
                if (loaded.hasExplicitClipToWaterTag) {
                    const ResolvedGroupVisibilityPlan defaultVisPlan = resolveModelGroupVisibility(
                        parsed, loaded.ssmGroupFlags0, options.groupVisibility);
                    loaded.visibleFrame0OrientedMinY = computeVisibleFrame0OrientedMinY(
                        parsed,
                        options.transform.axisConvention,
                        loaded.normalAnchor.has_value() ? &(*loaded.normalAnchor) : nullptr,
                        defaultVisPlan.groupVisible);
                }

                MaterialResolveOptions matOpts{};
                matOpts.allowUniqueBasename = true;
                matOpts.allowUnqualifiedStxExtension = true;
                // Omit defaultState so resolveModelMaterials reports candidate asset IDs
                // while STEX tags derive the exact per-material DrawState below.
                loaded.directMaterials = resolveModelMaterials(stxCorpus.index, parsed, matOpts);
                loaded.model = std::move(parsed);
                loaded.ok = true;
                ++scene.stats.uniqueModelsLoaded;
            } catch (const std::exception& ex) {
                loaded.ok = false;
                loaded.error = ex.what();
            }
            cacheIt = modelCache.emplace(modelId, std::move(loaded)).first;
        }

        const CachedModel& cached = cacheIt->second;
        if (!cached.ok || !cached.model.has_value()) {
            report.status = PlacedModelStatus::SkippedModelLoadFailed;
            report.detail = cached.error;
            if (options.invalidPlacement == InvalidPlacementPolicy::Reject) {
                require(false, "failed to load SSM model");
            }
            ++scene.stats.skippedModelLoadFailed;
            scene.instances.push_back(std::move(report));
            continue;
        }
        const Model& model = *cached.model;
        // Existing floating-vegetation classification: explicit "ClipToWater" SSM model tag
        // (Lilly_pad.SSM, Lilly_Blossom.SSM) on vegetation/unclassified placements (excludes
        // props and dinosaurs).
        const bool isFloatingVegetationPlacement =
            cached.hasExplicitClipToWaterTag &&
            (p.kind.empty() ||
             detail::placed_models::equalsIgnoreCaseAscii(p.kind, "tree") ||
             detail::placed_models::equalsIgnoreCaseAscii(p.kind, "vegetation") ||
             detail::placed_models::equalsIgnoreCaseAscii(p.kind, "foliage") ||
             detail::placed_models::equalsIgnoreCaseAscii(p.kind, "plants"));

        // 4. Determine group visibility (flags0 bit 0x02 + frame0 groupBytes + optional
        //    per-group visibility toggles) and resolve multi-group skin overrides plus
        //    legacy placement.skin against model.groupskins / STX / Dino.cat / external JPEGs.
        const std::size_t groupCount = model.groupskins.size();
        const ResolvedGroupVisibilityPlan visPlan = resolveModelGroupVisibility(
            model,
            cached.ssmGroupFlags0,
            options.groupVisibility,
            p.groupVisibilityOverrides);
        std::vector<bool> groupVisible = visPlan.groupVisible;
        report.hiddenGroups = groupCount - visPlan.visibleGroupCount;
        report.groupVisibilityOverridesApplied = visPlan.visibilityOverridesApplied;
        report.groupVisibilityOverridesMissedGroup = visPlan.visibilityOverridesMissedGroup;

        // 4a. Collect explicit per-group skin overrides (e.g. Dinosaurs.sss SkinGroup00..02
        //     paired with FemaleSkin/CorpseSkin/HoloSkin kind-24 catalog keys or STX refs).
        const bool resolveStockSkinDiscrepancies =
            (options.explicitGroupSkinPolicy ==
             ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies);
        std::vector<std::vector<std::string_view>> pendingGroupOverrides(groupCount);
        std::vector<std::string_view> absentGroupOverrides;
        for (const PlacedModelGroupSkinOverride& ov : p.groupSkinOverrides) {
            if (ov.group.empty()) {
                continue;
            }
            if (!detail::placed_models::isSafeMetadataText(ov.group)) {
                ++report.explicitGroupSkinOverridesMissedGroup;
                ++scene.stats.explicitGroupSkinOverridesMissedGroup;
                continue;
            }
            const std::string_view grpTrim = detail::placed_models::trimAsciiSpaces(ov.group);
            if (grpTrim.empty() || detail::placed_models::equalsIgnoreCaseAscii(grpTrim, "none")) {
                continue;
            }
            if (ov.texture.empty()) {
                continue;
            }
            if (!detail::placed_models::isSafeMetadataText(ov.texture)) {
                ++report.explicitGroupSkinOverridesUnresolvedTexture;
                ++scene.stats.explicitGroupSkinOverridesUnresolvedTexture;
                continue;
            }
            const std::string_view texTrim = detail::placed_models::trimAsciiSpaces(ov.texture);
            if (texTrim.empty() || detail::placed_models::equalsIgnoreCaseAscii(texTrim, "none")) {
                continue;
            }
            const std::optional<std::size_t> matchedGroup = findSsmGroupByName(model, grpTrim);
            if (!matchedGroup.has_value() || *matchedGroup >= groupCount) {
                if (resolveStockSkinDiscrepancies) {
                    absentGroupOverrides.push_back(texTrim);
                } else {
                    ++report.explicitGroupSkinOverridesMissedGroup;
                    ++scene.stats.explicitGroupSkinOverridesMissedGroup;
                }
                continue;
            }
            const std::size_t g = *matchedGroup;
            const bool isVis = (g < groupVisible.size()) ? groupVisible[g] : true;
            const bool hasFaces =
                (g < cached.groupFaceCounts.size()) && (cached.groupFaceCounts[g] > 0u);
            if (!isVis || !hasFaces) {
                ++report.explicitGroupSkinOverridesHiddenOrEmptyGroup;
                ++scene.stats.explicitGroupSkinOverridesHiddenOrEmptyGroup;
                continue;
            }
            pendingGroupOverrides[g].push_back(texTrim);
        }

        // 4b. Resolve explicit per-group overrides in reverse order per group so the last
        //     resolvable override wins (matching 1.0.0.1 loop 00449994..00449A24 -> 00449A84
        //     where later valid 00517BD0 calls overwrite earlier ones while failed lookups
        //     leave prior/default skins intact) without queuing superseded texture requests.
        std::vector<ResolvedTextureBinding> explicitGroupOverrideBindings(groupCount);
        std::vector<detail::placed_models::ResolvedTextureTarget> explicitGroupOverrideTargets(groupCount);
        std::vector<bool> hasExplicitGroupOverride(groupCount, false);
        std::size_t explicitGroupExternalOverridesCount = 0u;
        for (std::size_t g = 0u; g < groupCount; ++g) {
            const auto& cands = pendingGroupOverrides[g];
            if (cands.empty()) {
                continue;
            }
            auto tryBindEmbeddedMaterial = [&](unsigned matId) -> bool {
                if (matId >= model.textures.size()) {
                    return false;
                }
                const MaterialResolution* pre =
                    (matId < cached.directMaterials.entries.size())
                        ? &cached.directMaterials.entries[matId]
                        : nullptr;
                const detail::placed_models::ResolvedTextureTarget embTarget =
                    resolveTextureTarget(model.textures[matId], pre);
                ResolvedTextureBinding embResolved =
                    bindResolvedTextureTarget(embTarget, model.textures[matId], isFloatingVegetationPlacement);
                if (!embResolved.bound) {
                    return false;
                }
                explicitGroupOverrideBindings[g] = std::move(embResolved);
                explicitGroupOverrideTargets[g] = embTarget;
                hasExplicitGroupOverride[g] = true;
                ++report.explicitGroupSkinOverridesApplied;
                ++report.explicitGroupSkinOverridesEmbeddedMatched;
                ++scene.stats.explicitGroupSkinOverridesApplied;
                ++scene.stats.explicitGroupSkinOverridesEmbeddedMatched;
                return true;
            };

            for (std::size_t ci = cands.size(); ci > 0u; --ci) {
                const std::string_view texRef = cands[ci - 1u];
                const detail::placed_models::ResolvedTextureTarget target =
                    resolveTextureTarget(texRef, nullptr);
                ResolvedTextureBinding resolved =
                    bindResolvedTextureTarget(target, texRef, isFloatingVegetationPlacement);
                if (resolved.bound) {
                    explicitGroupOverrideBindings[g] = std::move(resolved);
                    explicitGroupOverrideTargets[g] = target;
                    hasExplicitGroupOverride[g] = true;
                    ++explicitGroupExternalOverridesCount;
                    ++report.explicitGroupSkinOverridesApplied;
                    ++scene.stats.explicitGroupSkinOverridesApplied;
                    break;
                }
                // Secondary fallback: exact case-insensitive match against an embedded SSM
                // group skin label (e.g. "female", "corpse", "holo") on this specific group.
                const auto& skins = model.groupskins[g];
                bool matchedEmbedded = false;
                for (std::size_t k = 0u; k < skins.size(); ++k) {
                    if (!skins[k].second.empty() &&
                        detail::placed_models::equalsIgnoreCaseAscii(skins[k].second, texRef)) {
                        matchedEmbedded = tryBindEmbeddedMaterial(skins[k].first);
                        break;
                    }
                }
                // Optional corroborated kind-24 embedded-stem fallback (e.g. Troodon
                // FemaleSkin01 "FemaleDinos-uta_m_head_a--24-0" -> troodon.SSM G1 embedded
                // "file;uta_m_head_a.stx"). Only runs when lookup returned NotFound (never
                // on Ambiguous catalog/STX entries or corrupt STEX files).
                if (!matchedEmbedded &&
                    resolveStockSkinDiscrepancies &&
                    target.kind == detail::placed_models::ResolvedTextureTargetKind::NotFound) {
                    const std::optional<unsigned> corroboratedMatId =
                        findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(model, g, texRef);
                    if (corroboratedMatId.has_value()) {
                        matchedEmbedded = tryBindEmbeddedMaterial(*corroboratedMatId);
                    }
                }
                if (matchedEmbedded) {
                    break;
                }
                ++report.explicitGroupSkinOverridesUnresolvedTexture;
                ++scene.stats.explicitGroupSkinOverridesUnresolvedTexture;
            }
        }

        // 4b-post. Classify deferred absent-group overrides under
        // ResolveCorroboratedStockDiscrepancies: e.g. Styracosaurus SkinGroup01="frills" ->
        // "FemaleDinos-sty_f--24-0" on styrachosaurus.SSM ({"body", "Normal", "frills_alpha"}),
        // where all visible non-empty groups ("body", "frills_alpha") are already explicitly
        // overridden and "FemaleDinos-sty_f--24-0" resolves to the exact same texture already
        // bound to "body" (never aliasing "frills" onto alpha group "frills_alpha").
        if (!absentGroupOverrides.empty()) {
            std::size_t visibleNonEmptyGroups = 0u;
            bool allVisibleNonEmptyCovered = true;
            for (std::size_t g = 0u; g < groupCount; ++g) {
                const bool isVis = (g < groupVisible.size()) ? groupVisible[g] : true;
                const bool hasFaces =
                    (g < cached.groupFaceCounts.size()) && (cached.groupFaceCounts[g] > 0u);
                if (!isVis || !hasFaces) {
                    continue;
                }
                ++visibleNonEmptyGroups;
                if (!hasExplicitGroupOverride[g]) {
                    allVisibleNonEmptyCovered = false;
                }
            }
            if (visibleNonEmptyGroups == 0u) {
                allVisibleNonEmptyCovered = false;
            }

            for (const std::string_view texTrim : absentGroupOverrides) {
                bool redundantCovered = false;
                if (allVisibleNonEmptyCovered) {
                    const detail::placed_models::ResolvedTextureTarget absentTarget =
                        resolveTextureTarget(texTrim, nullptr);
                    if (absentTarget.kind == detail::placed_models::ResolvedTextureTargetKind::StexAsset ||
                        absentTarget.kind == detail::placed_models::ResolvedTextureTargetKind::SolidColor) {
                        for (std::size_t g = 0u; g < groupCount; ++g) {
                            const bool isVis = (g < groupVisible.size()) ? groupVisible[g] : true;
                            const bool hasFaces =
                                (g < cached.groupFaceCounts.size()) &&
                                (cached.groupFaceCounts[g] > 0u);
                            if (isVis && hasFaces && hasExplicitGroupOverride[g] &&
                                explicitGroupOverrideTargets[g].sameResolvedResource(absentTarget)) {
                                redundantCovered = true;
                                break;
                            }
                        }
                    }
                }
                if (redundantCovered) {
                    ++report.explicitGroupSkinOverridesRedundantAbsentGroup;
                    ++scene.stats.explicitGroupSkinOverridesRedundantAbsentGroup;
                } else {
                    ++report.explicitGroupSkinOverridesMissedGroup;
                    ++scene.stats.explicitGroupSkinOverridesMissedGroup;
                }
            }
        }

        // 4c. Resolve legacy single-string placement.skin for groups not covered by an
        //     explicit per-group override (preserves props, vegetation, and trophies 100%).
        ResolvedTextureBinding externalSkinBinding{};
        const std::string_view skinTrimmed = detail::placed_models::trimAsciiSpaces(p.skin);
        const bool hasRequestedSkin =
            !skinTrimmed.empty() &&
            detail::placed_models::isSafeMetadataText(skinTrimmed) &&
            !detail::placed_models::equalsIgnoreCaseAscii(skinTrimmed, "none");

        ResolvedGroupSkinPlan skinPlan = resolveModelGroupSkins(
            model,
            p.skin,
            hasRequestedSkin && options.externalSkinPolicy != ExternalSkinOverridePolicy::NeverOverride,
            options.externalSkinPolicy);
        for (std::size_t g = 0u; g < groupCount; ++g) {
            if (hasExplicitGroupOverride[g] && g < skinPlan.useExternalOverride.size() &&
                skinPlan.useExternalOverride[g]) {
                skinPlan.useExternalOverride[g] = false;
                if (skinPlan.externalSkinOverrides > 0u) {
                    --skinPlan.externalSkinOverrides;
                }
            }
        }
        bool anyVisibleExternalOverride = false;
        for (std::size_t g = 0u; g < skinPlan.useExternalOverride.size(); ++g) {
            const bool isVis = (g < groupVisible.size()) ? groupVisible[g] : true;
            const bool hasFaces =
                (g < cached.groupFaceCounts.size()) && (cached.groupFaceCounts[g] > 0u);
            if (skinPlan.useExternalOverride[g] && !hasExplicitGroupOverride[g] &&
                isVis && hasFaces) {
                anyVisibleExternalOverride = true;
                break;
            }
        }
        if (anyVisibleExternalOverride) {
            externalSkinBinding = resolveTextureReference(skinTrimmed, nullptr, isFloatingVegetationPlacement);
            if (!externalSkinBinding.bound) {
                skinPlan = resolveModelGroupSkins(
                    model,
                    p.skin,
                    false,
                    options.externalSkinPolicy);
            }
        } else if (skinPlan.externalSkinOverrides > 0u) {
            // Only hidden, empty, or explicitly overridden groups would have used a legacy
            // external override; recompute without legacy external override.
            skinPlan = resolveModelGroupSkins(
                model,
                p.skin,
                false,
                options.externalSkinPolicy);
        }
        report.matchedGroupSkins =
            skinPlan.matchedGroupSkins + report.explicitGroupSkinOverridesEmbeddedMatched;
        report.externalSkinOverrides =
            skinPlan.externalSkinOverrides + explicitGroupExternalOverridesCount;
        report.fallbackFirstSkins = skinPlan.fallbackFirstSkins;

        // 5. Resolve only the model.textures slots referenced by visible, non-empty,
        //    non-overridden groups so unused alternate skins (and empty 0-face groups such as
        //    lambeosaurus.SSM G3 'frill') are neither decoded nor queued for GPU upload.
        std::vector<bool> materialNeeded(model.textures.size(), false);
        for (std::size_t g = 0u; g < groupCount; ++g) {
            if (!groupVisible.empty() && !groupVisible[g]) {
                continue;
            }
            if (g < cached.groupFaceCounts.size() && cached.groupFaceCounts[g] == 0u) {
                continue;
            }
            if (hasExplicitGroupOverride[g]) {
                continue;
            }
            if (g < skinPlan.useExternalOverride.size() && skinPlan.useExternalOverride[g]) {
                continue;
            }
            const auto& skins = model.groupskins[g];
            if (skins.empty()) {
                continue;
            }
            const std::size_t skinIdx =
                (g < skinPlan.groupSkinIndex.size()) ? skinPlan.groupSkinIndex[g] : 0u;
            if (skinIdx < skins.size()) {
                const unsigned matId = skins[skinIdx].first;
                if (matId < model.textures.size()) {
                    materialNeeded[matId] = true;
                }
            }
        }

        std::vector<ResolvedTextureBinding> resolvedMaterials(model.textures.size());
        for (std::size_t m = 0u; m < model.textures.size(); ++m) {
            if (!materialNeeded[m]) {
                continue;
            }
            const MaterialResolution* pre =
                (m < cached.directMaterials.entries.size()) ? &cached.directMaterials.entries[m] : nullptr;
            resolvedMaterials[m] =
                resolveTextureReference(model.textures[m], pre, isFloatingVegetationPlacement);
            if (!resolvedMaterials[m].bound &&
                options.missingMaterial == MissingMaterialPolicy::AllowUnbound &&
                options.useDiagnosticWhiteForUnbound) {
                resolvedMaterials[m] = bindDiagnosticWhite(model.textures[m]);
            }
        }

        // 6. Build frame 0 world matrix and invoke pp::buildModelScene(..., frameIndex = 0).
        const SsmNormalAnchorFrame* activeNormalAnchor =
            (options.transform.applyNormalAnchorTransform &&
             cached.normalAnchor.has_value() &&
             cached.normalAnchor->valid)
                ? &(*cached.normalAnchor)
                : nullptr;
        report.appliedNormalAnchor = (activeNormalAnchor != nullptr);
        report.normalAnchorLength = activeNormalAnchor ? activeNormalAnchor->length : 1.f;

        // Floating water plants (explicit "ClipToWater" SSM tag: Lilly_pad.SSM, Lilly_Blossom.SSM)
        // must not dip visible geometry below placement.y into the water plane. Lift only sub-anchor
        // visible vertices (visibleMinY < 0) while preserving authored positive elevation above anchor.
        PlacedModelSpec effectivePlacement = p;
        if (!options.transform.groundBaseToPlacementY && cached.hasExplicitClipToWaterTag) {
            const std::optional<float> visibleMinY = p.groupVisibilityOverrides.empty()
                ? cached.visibleFrame0OrientedMinY
                : computeVisibleFrame0OrientedMinY(
                      model, options.transform.axisConvention, activeNormalAnchor, groupVisible);
            if (visibleMinY.has_value() && *visibleMinY < 0.f) {
                const double baseScale =
                    static_cast<double>(p.scale) * static_cast<double>(options.transform.modelUnitScale);
                const double anchorLength =
                    (activeNormalAnchor != nullptr)
                        ? static_cast<double>(activeNormalAnchor->length)
                        : 1.0;
                const double effectiveScale = baseScale / anchorLength;
                const double subAnchorLift = -static_cast<double>(*visibleMinY) * effectiveScale;
                if (std::isfinite(subAnchorLift) && subAnchorLift > 0.0) {
                    effectivePlacement.y = detail::placed_models::narrowToFloat(
                        static_cast<double>(p.y) + subAnchorLift,
                        "floating water placement y lift overflow");
                }
            }
        }

        const Matrix world = makePlacementWorldMatrix(
            effectivePlacement,
            options.transform,
            options.transform.groundBaseToPlacementY ? &cached.frame0OrientedBounds : nullptr,
            activeNormalAnchor);

        ModelSceneOptions modelSceneOpts{};
        modelSceneOpts.frameIndex = 0u;
        modelSceneOpts.world = world;
        modelSceneOpts.viewProjection = options.viewProjection;
        modelSceneOpts.fog = options.fog;
        modelSceneOpts.defaultState = options.defaultState;
        modelSceneOpts.groupVisible = std::move(groupVisible);
        modelSceneOpts.groupSkinIndex = skinPlan.groupSkinIndex;

        modelSceneOpts.materialBindings.resize(model.textures.size());
        for (std::size_t m = 0u; m < model.textures.size(); ++m) {
            if (resolvedMaterials[m].bound) {
                modelSceneOpts.materialBindings[m] = resolvedMaterials[m].binding;
            }
        }

        // If any group uses an explicit or legacy external skin override (which may cover a
        // skinless group or a group whose original material was unbound), build with
        // AllowUnbound and apply the exact group binding / missing-material policy cleanly per
        // emitted batch.
        const bool anyExternalOverride =
            (skinPlan.externalSkinOverrides > 0u) || (report.explicitGroupSkinOverridesApplied > 0u);
        modelSceneOpts.missingMaterial = anyExternalOverride
            ? MissingMaterialPolicy::AllowUnbound
            : options.missingMaterial;

        SceneBatchList built = buildModelScene(model, modelSceneOpts);
        scene.stats.skippedInvisibleFaces += built.stats.skippedInvisibleFaces;
        scene.stats.skippedUnboundPrimitives += built.stats.skippedUnboundPrimitives;

        // When no external or explicit per-group override forced AllowUnbound,
        // buildModelScene() dropped unbound visible groups internally under
        // MissingMaterialPolicy::Skip without emitting them into built.batches.
        // Count those skipped groups here so report.skippedUnboundGroups is accurate
        // for both overridden and non-overridden placements (e.g. male dinosaurs).
        if (!anyExternalOverride && options.missingMaterial == MissingMaterialPolicy::Skip) {
            for (std::size_t g = 0u; g < groupCount; ++g) {
                const bool isVis =
                    modelSceneOpts.groupVisible.empty() || modelSceneOpts.groupVisible[g];
                const std::size_t faceCount =
                    (g < cached.groupFaceCounts.size()) ? cached.groupFaceCounts[g] : 0u;
                if (!isVis || faceCount == 0u) {
                    continue;
                }
                const auto& skins = model.groupskins[g];
                bool groupBound = false;
                if (!skins.empty()) {
                    const std::size_t skinIdx =
                        (g < skinPlan.groupSkinIndex.size()) ? skinPlan.groupSkinIndex[g] : 0u;
                    if (skinIdx < skins.size()) {
                        const unsigned matId = skins[skinIdx].first;
                        if (matId < resolvedMaterials.size() && resolvedMaterials[matId].bound) {
                            groupBound = true;
                        }
                    }
                }
                if (!groupBound) {
                    ++report.skippedUnboundGroups;
                    ++scene.stats.skippedUnboundGroups;
                }
            }
        }

        for (DrawBatch& batch : built.batches) {
            const std::size_t g = static_cast<std::size_t>(batch.materialGroup);
            const bool explicitOverridden =
                (g < hasExplicitGroupOverride.size()) && hasExplicitGroupOverride[g] &&
                explicitGroupOverrideBindings[g].bound;
            const bool legacyOverridden =
                !explicitOverridden &&
                (g < skinPlan.useExternalOverride.size()) && skinPlan.useExternalOverride[g] &&
                externalSkinBinding.bound;

            ResolvedTextureBinding metaBinding{};
            if (explicitOverridden) {
                batch.texture = explicitGroupOverrideBindings[g].binding.texture;
                batch.state = explicitGroupOverrideBindings[g].binding.state;
                metaBinding = explicitGroupOverrideBindings[g];
            } else if (legacyOverridden) {
                batch.texture = externalSkinBinding.binding.texture;
                batch.state = externalSkinBinding.binding.state;
                metaBinding = externalSkinBinding;
            } else if (batch.sourceMaterialId.has_value() &&
                       *batch.sourceMaterialId < resolvedMaterials.size() &&
                       resolvedMaterials[*batch.sourceMaterialId].bound) {
                metaBinding = resolvedMaterials[*batch.sourceMaterialId];
            } else {
                if (options.missingMaterial == MissingMaterialPolicy::Reject) {
                    require(false, "missing model material binding");
                }
                if (options.missingMaterial == MissingMaterialPolicy::Skip) {
                    ++report.skippedUnboundGroups;
                    ++scene.stats.skippedUnboundGroups;
                    scene.stats.skippedUnboundPrimitives += batch.indices.size() / 3u;
                    continue;
                }
                if (options.useDiagnosticWhiteForUnbound) {
                    metaBinding = bindDiagnosticWhite(batch.texture.name);
                    batch.texture = metaBinding.binding.texture;
                    batch.state = metaBinding.binding.state;
                } else {
                    metaBinding.bound = false;
                    metaBinding.materialFogEnabled = true;
                    metaBinding.materialLit = (batch.state.vertexColor != VertexColorMode::Ignore);
                }
            }

            // Preserve front/back culling polarity under improper (det < 0) swap-YZ convention.
            // ZUpToYUpRemap120NegYZX (0051DE40) intentionally does NOT invert frontCounterClockwise:
            // post-0051DE40 .ssm triangles are already D3D LH CW front-facing.
            if (options.transform.axisConvention == ModelAxisConvention::ZUpToYUpSwapYZ &&
                batch.state.cull != CullMode::None) {
                batch.state.frontCounterClockwise = !batch.state.frontCounterClockwise;
            }

            if (options.respectStexFogTag && !metaBinding.materialFogEnabled) {
                if (batch.fog.enabled && batch.fog.start >= 0.f) {
                    StockMaterialFogTag disabledTag{};
                    disabledTag.status = StockMaterialFogTagStatus::ExplicitDisabled;
                    disabledTag.fogEnabled = false;
                    batch.fog = applyMaterialFogToggle(batch.fog, disabledTag);
                } else {
                    batch.fog.enabled = false;
                }
            }

            validateDrawBatch(batch, batch.texture.bound);

            const ModelRenderPass pass = detail::placed_models::classifyRenderPass(batch.state.alpha);
            const std::size_t triCount = batch.indices.size() / 3u;
            const std::size_t vertCount = batch.vertices.size();

            ++report.emittedBatches;
            report.emittedTriangles += triCount;

            ++scene.stats.batchesTotal;
            scene.stats.emittedTriangles += triCount;
            scene.stats.emittedVertices += vertCount;
            if (pass == ModelRenderPass::Opaque) {
                ++scene.stats.batchesOpaque;
            } else if (pass == ModelRenderPass::AlphaTest) {
                ++scene.stats.batchesAlphaTest;
            } else {
                ++scene.stats.batchesAlphaBlend;
            }
            if (metaBinding.usesAdditiveBlend) {
                ++scene.stats.batchesAdditiveBlend;
            }

            PlacedModelBatch pmb{};
            pmb.placementIndex = pi;
            pmb.modelAssetId = modelId;
            pmb.pass = pass;
            pmb.worldOrigin = Point{effectivePlacement.x, effectivePlacement.y, effectivePlacement.z};
            pmb.materialFogEnabled = metaBinding.materialFogEnabled;
            pmb.materialLit = metaBinding.materialLit;
            pmb.usesColorKey = metaBinding.usesColorKey;
            pmb.usesNonStandardBlendFactors = metaBinding.usesNonStandardBlendFactors;
            pmb.usesAdditiveBlend = metaBinding.usesAdditiveBlend;
            pmb.batch = std::move(batch);
            scene.batches.push_back(std::move(pmb));
        }

        if (report.emittedBatches > 0u) {
            report.status = PlacedModelStatus::Assembled;
            ++scene.stats.assembledPlacements;
            if (options.transform.applyNormalAnchorTransform) {
                if (report.appliedNormalAnchor) {
                    ++scene.stats.normalAnchorAppliedPlacements;
                } else {
                    ++scene.stats.normalAnchorMissingPlacements;
                }
            }
        } else {
            report.status = PlacedModelStatus::SkippedNoEmittedBatches;
            report.detail = "model produced zero drawable batches";
        }
        scene.instances.push_back(std::move(report));
    }

    return scene;
}

// Templated overload accepting std::vector<pp::ZonePlacement> or any placement struct with
// fields (model, skin, kind, x, y, z, yawRadians, scale).
template <class PlacementT>
inline PlacedModelScene assemblePlacedModels(const std::vector<PlacementT>& placements,
                                             const SsmModelCorpus& modelCorpus,
                                             const StxTextureCorpus& stxCorpus,
                                             const PlacedModelAssemblyOptions& options = {},
                                             const Catalog* catalog = nullptr,
                                             const ScopedStxSubset* scopedStx = nullptr) {
    std::vector<PlacedModelSpec> specs;
    specs.reserve(placements.size());
    for (const auto& item : placements) {
        specs.push_back(toPlacedModelSpec(item));
    }
    return assemblePlacedModels(specs, modelCorpus, stxCorpus, options, catalog, scopedStx);
}

#if defined(PP_PLACED_MODELS_HAS_ZONE_PLACEMENTS)
// Convenience overload enabled automatically once core/zone_placements.hpp is present.
// Note: zonePlacements(zoneMap) omits Section 5 tail29[0..3] uniform scale; prefer
// decodeVerifiedSection5Placements / assembleZonePlacedModels(zoneMap, zoneBytes, ...)
// when the raw .zon buffer is available.
inline PlacedModelScene assembleZonePlacedModels(const ZoneMap& zoneMap,
                                                 const SsmModelCorpus& modelCorpus,
                                                 const StxTextureCorpus& stxCorpus,
                                                 const PlacedModelAssemblyOptions& options = {},
                                                 const Catalog* catalog = nullptr,
                                                 const ScopedStxSubset* scopedStx = nullptr) {
    const std::vector<ZonePlacement> placements = zonePlacements(zoneMap);
    return assemblePlacedModels(placements, modelCorpus, stxCorpus, options, catalog, scopedStx);
}
#endif

#if defined(PP_PLACED_MODELS_HAS_VEGETATION)
struct VerifiedSection5PlacementsResult {
    std::vector<ZonePlacement> placements;
    std::size_t section5PropCount = 0u;
    std::size_t section5DinosaurCount = 0u;
    std::size_t tail29ScaledCount = 0u;
    std::size_t tail29NonUnitScaleCount = 0u;
    bool usedTail29Scale = false;
    bool usedDinoPlacements = false;
};

// Decodes authored Section 5 placements in a single pass over zoneMap.actors + tail29
// (matched 1:1 by Section 5 actorIndex), applying verified actor+0x1C uniform scale from
// tail29[0..3] (ZonLoad_Sec05_Actors 00531DB5..00531E09, SEggs 00478586 -> SetScale 0040E986)
// and classifying authored Section 5 dinosaur placements via core/dino_placements.hpp
// (18 mounted trophies on trophy_gallery.ZON, 0 on hunt zones; no invented positions, no
// duplicates, exact Section 5 actor ordering preserved). When resolveModelToSsmBasename is
// false, placement.model preserves the exact authored actor.name (e.g. Dino.cat kind-19 key)
// for both props and dinosaurs; when true, placement.model is rewritten to its safe lowercased
// .ssm basename only when resolved unambiguously.
inline VerifiedSection5PlacementsResult decodeVerifiedSection5Placements(
    const ZoneMap& zoneMap,
    const std::vector<char>& zoneBytes,
    const Catalog* catalog = nullptr,
    bool resolveModelToSsmBasename = false) {
    VerifiedSection5PlacementsResult result{};
    const std::vector<ZoneActorTail> tails = decodeZoneActorTails(zoneMap, zoneBytes);
    require(tails.size() == zoneMap.actors.size(), "section 5 actor tail count mismatch");
    result.usedTail29Scale = true;
#if defined(PP_PLACED_MODELS_HAS_DINO_PLACEMENTS)
    result.usedDinoPlacements = true;
#endif

    result.placements.reserve(zoneMap.actors.size());

    for (std::size_t i = 0u; i < zoneMap.actors.size(); ++i) {
        const auto& actor = zoneMap.actors[i];
        require(tails[i].actorIndex == i, "section 5 actor tail index mismatch");
        require(actor.name.find('\0') == std::string::npos, "embedded NUL in zone actor name");
        require(std::isfinite(actor.position.x) &&
                    std::isfinite(actor.position.y) &&
                    std::isfinite(actor.position.z),
                "non-finite zone actor position");
        require(std::isfinite(actor.fields[0]) &&
                    std::isfinite(actor.fields[1]) &&
                    std::isfinite(actor.fields[2]),
                "non-finite zone actor fields");

        if (actor.name.empty()) {
            continue;
        }
        if (actor.name.find("PlayerStart") != std::string::npos) {
            continue;
        }

        std::string kind;
        bool isCatalogKind19 = false;
        if (const auto parsed = detail::zone_placements::parseCatalogCompositeKey(actor.name);
            parsed.has_value()) {
            if (parsed->catalogKind != detail::zone_placements::kCatalogModelKind) {
                continue;
            }
            kind = detail::zone_placements::classifyCatalogKind19(parsed->category);
            isCatalogKind19 = true;
        } else if (const auto ssmKind = detail::zone_placements::classifyDirectSsmReference(actor.name);
                   ssmKind.has_value()) {
            kind = *ssmKind;
        } else {
            continue;
        }

#if defined(PP_PLACED_MODELS_HAS_DINO_PLACEMENTS)
        if (parseDinosaurActorIdentity(actor.name).has_value()) {
            kind = "dinosaur";
        }
#endif

        require(tails[i].scale > 0.f && std::isfinite(tails[i].scale),
                "non-positive section 5 actor scale");

        ZonePlacement placement{};
        placement.model = actor.name;
        if (resolveModelToSsmBasename) {
            if (isCatalogKind19 && catalog != nullptr) {
                if (const auto link = resolveCatalogKind19SsmLink(*catalog, actor.name);
                    link.has_value()) {
                    placement.model = link->ssmBasename;
                }
            } else if (!isCatalogKind19) {
                if (const auto ssm = detail::vegetation::extractSafeLowerSsmBasename(actor.name);
                    ssm.has_value()) {
                    placement.model = *ssm;
                }
            }
        }
        placement.skin.clear();
        placement.kind = std::move(kind);
        placement.x = actor.position.x;
        placement.y = actor.position.y;
        placement.z = actor.position.z;
        placement.yawRadians = (actor.fields[2] == 0.f) ? 0.f : actor.fields[2];
        placement.scale = tails[i].scale;

        ++result.tail29ScaledCount;
        if (std::abs(placement.scale - 1.f) > 1e-5f) {
            ++result.tail29NonUnitScaleCount;
        }
        if (placement.kind == "dinosaur") {
            ++result.section5DinosaurCount;
        } else {
            ++result.section5PropCount;
        }
        result.placements.push_back(std::move(placement));
    }

    return result;
}

inline VerifiedSection5PlacementsResult decodeVerifiedSection5Placements(
    const ZoneMap& zoneMap,
    const Reader& zoneReader,
    const Catalog* catalog = nullptr,
    bool resolveModelToSsmBasename = false) {
    return decodeVerifiedSection5Placements(
        zoneMap, zoneReader.bytes, catalog, resolveModelToSsmBasename);
}

// Verified Section 5 zone-model assembly using tail29[0..3] uniform scale and authored
// dinosaur trophy classification when the raw .zon buffer is available.
inline PlacedModelScene assembleZonePlacedModels(const ZoneMap& zoneMap,
                                                 const std::vector<char>& zoneBytes,
                                                 const SsmModelCorpus& modelCorpus,
                                                 const StxTextureCorpus& stxCorpus,
                                                 const PlacedModelAssemblyOptions& options = {},
                                                 const Catalog* catalog = nullptr,
                                                 const ScopedStxSubset* scopedStx = nullptr) {
    const VerifiedSection5PlacementsResult decoded =
        decodeVerifiedSection5Placements(zoneMap, zoneBytes, catalog, false);
    return assemblePlacedModels(
        decoded.placements, modelCorpus, stxCorpus, options, catalog, scopedStx);
}

inline PlacedModelScene assembleZonePlacedModels(const ZoneMap& zoneMap,
                                                 const Reader& zoneReader,
                                                 const SsmModelCorpus& modelCorpus,
                                                 const StxTextureCorpus& stxCorpus,
                                                 const PlacedModelAssemblyOptions& options = {},
                                                 const Catalog* catalog = nullptr,
                                                 const ScopedStxSubset* scopedStx = nullptr) {
    return assembleZonePlacedModels(
        zoneMap, zoneReader.bytes, modelCorpus, stxCorpus, options, catalog, scopedStx);
}
#endif

// ---------------------------------------------------------------------------
// 5. Optional Lighting & Alpha-Blend Back-to-Front Sorting Helpers
// ---------------------------------------------------------------------------

// Sorts AlphaBlend batches back-to-front by squared distance from cameraEye while keeping
// Opaque and AlphaTest batches ahead of AlphaBlend in deterministic order.
inline void sortPlacedModelBatchesForDraw(PlacedModelScene& scene, Point cameraEye) {
    require(std::isfinite(cameraEye.x) && std::isfinite(cameraEye.y) && std::isfinite(cameraEye.z),
            "non-finite cameraEye for placed model sorting");

    auto distSq = [&](const PlacedModelBatch& b) noexcept -> double {
        const double dx = static_cast<double>(b.worldOrigin.x) - static_cast<double>(cameraEye.x);
        const double dy = static_cast<double>(b.worldOrigin.y) - static_cast<double>(cameraEye.y);
        const double dz = static_cast<double>(b.worldOrigin.z) - static_cast<double>(cameraEye.z);
        return dx * dx + dy * dy + dz * dz;
    };

    std::stable_sort(
        scene.batches.begin(),
        scene.batches.end(),
        [&](const PlacedModelBatch& a, const PlacedModelBatch& b) noexcept {
            if (a.pass != b.pass) {
                return static_cast<std::uint8_t>(a.pass) < static_cast<std::uint8_t>(b.pass);
            }
            if (a.pass == ModelRenderPass::AlphaBlend) {
                return distSq(a) > distSq(b);
            }
            if (a.batch.texture.id != b.batch.texture.id) {
                return a.batch.texture.id < b.batch.texture.id;
            }
            return a.placementIndex < b.placementIndex;
        });
}

// Optional CPU directional + hemisphere-ambient shading for lit placed model batches.
// Leaves unlit batches (materialLit == false or VertexColorMode::Ignore) untouched, and
// preserves per-vertex alpha bytes unchanged.
inline void shadePlacedModelScene(PlacedModelScene& scene,
                                  Point toLightDirection,
                                  const std::array<float, 3>& lightDiffuseRgb,
                                  const std::array<float, 3>& ambientRgb = {0.58f, 0.60f, 0.63f},
                                  float diffuseWeight = 0.42f) {
    const detail::placed_models::Vec3d sun = detail::placed_models::normalize3d(
        detail::placed_models::Vec3d{
            static_cast<double>(toLightDirection.x),
            static_cast<double>(toLightDirection.y),
            static_cast<double>(toLightDirection.z),
        },
        detail::placed_models::Vec3d{0.0, 1.0, 0.0});
    const float wDiff = detail::placed_models::clamp01(diffuseWeight);

    for (PlacedModelBatch& pmb : scene.batches) {
        if (!pmb.materialLit || pmb.batch.state.vertexColor == VertexColorMode::Ignore) {
            continue;
        }
        DrawBatch& batch = pmb.batch;
        const std::size_t vCount = batch.vertices.size();
        const std::size_t triCount = batch.indices.size() / 3u;
        if (vCount == 0u || triCount == 0u) {
            continue;
        }

        // Accumulate smooth world-space normals per original source vertex ID when available
        // so UV seams share smooth shading.
        const bool hasSrcIds = (batch.sourceVertexIndices.size() == vCount);
        std::size_t accumSize = vCount;
        if (hasSrcIds) {
            std::uint32_t maxSrc = 0u;
            for (std::uint32_t id : batch.sourceVertexIndices) {
                if (id > maxSrc) {
                    maxSrc = id;
                }
            }
            accumSize = static_cast<std::size_t>(maxSrc) + 1u;
        }

        std::vector<detail::placed_models::Vec3d> worldPos(vCount);
        for (std::size_t i = 0u; i < vCount; ++i) {
            const Point wp = transformPoint(batch.vertices[i].position, batch.world);
            worldPos[i] = {static_cast<double>(wp.x), static_cast<double>(wp.y), static_cast<double>(wp.z)};
        }

        // In D3D LH world space, cross3d(p1 - p0, p2 - p0) is the outward normal of a CW
        // triangle (frontCounterClockwise == false, including post-ZUpToYUpRemap120NegYZX
        // .ssm meshes) and points inward for a CCW triangle (frontCounterClockwise == true,
        // e.g. ZUpToYUpSwapYZ). CullMode::Front draws the opposite winding side (TXT-RSCull="CW").
        const bool visibleIsCCW =
            batch.state.frontCounterClockwise != (batch.state.cull == CullMode::Front);
        const double windingSign = visibleIsCCW ? -1.0 : 1.0;

        std::vector<detail::placed_models::Vec3d> accum(accumSize, {0.0, 0.0, 0.0});
        for (std::size_t t = 0u; t < triCount; ++t) {
            const std::uint32_t i0 = batch.indices[t * 3u + 0u];
            const std::uint32_t i1 = batch.indices[t * 3u + 1u];
            const std::uint32_t i2 = batch.indices[t * 3u + 2u];
            const auto& p0 = worldPos[i0];
            const auto& p1 = worldPos[i1];
            const auto& p2 = worldPos[i2];
            const detail::placed_models::Vec3d e1{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
            const detail::placed_models::Vec3d e2{p2.x - p0.x, p2.y - p0.y, p2.z - p0.z};
            const detail::placed_models::Vec3d fn = detail::placed_models::cross3d(e1, e2);
            for (std::uint32_t vi : {i0, i1, i2}) {
                const std::size_t slot = hasSrcIds ? static_cast<std::size_t>(batch.sourceVertexIndices[vi]) : vi;
                accum[slot].x += fn.x * windingSign;
                accum[slot].y += fn.y * windingSign;
                accum[slot].z += fn.z * windingSign;
            }
        }

        const bool twoSided = (batch.state.cull == CullMode::None);
        for (std::size_t i = 0u; i < vCount; ++i) {
            const std::size_t slot = hasSrcIds ? static_cast<std::size_t>(batch.sourceVertexIndices[i]) : i;
            const detail::placed_models::Vec3d n =
                detail::placed_models::normalize3d(accum[slot], {0.0, 1.0, 0.0});
            const double rawDot = detail::placed_models::dot3d(n, sun);
            const float ndotl = detail::placed_models::clamp01(
                static_cast<float>(twoSided ? std::abs(rawDot) : rawDot));
            const float upLift = 0.85f + 0.15f * detail::placed_models::clamp01(
                static_cast<float>(twoSided ? std::abs(n.y) : (0.5 * (n.y + 1.0))));
            const float r = detail::placed_models::clamp01(
                ambientRgb[0] * upLift + wDiff * ndotl * lightDiffuseRgb[0]);
            const float g = detail::placed_models::clamp01(
                ambientRgb[1] * upLift + wDiff * ndotl * lightDiffuseRgb[1]);
            const float b = detail::placed_models::clamp01(
                ambientRgb[2] * upLift + wDiff * ndotl * lightDiffuseRgb[2]);
            batch.vertices[i].color = {
                detail::placed_models::floatToByte(r),
                detail::placed_models::floatToByte(g),
                detail::placed_models::floatToByte(b),
            };
        }
    }
}

// Merges Opaque and AlphaTest placed model batches in world space (world = identityMatrix())
// grouped by (pass, texture.id, DrawState, FogParams, viewProjection) to collapse thousands of
// static tree/prop batches into ~tens of D3D11 draw calls with identical depth, alpha-test,
// shading, and fog. AlphaBlend batches (and any unbound/non-affine batches) are preserved
// unmerged in their existing back-to-front draw order. Call AFTER shadePlacedModelScene() and
// sortPlacedModelBatchesForDraw().
inline PlacedModelScene mergeStaticPlacedModelBatches(const PlacedModelScene& scene,
                                                      std::size_t maxVerticesPerBatch = 500000u) {
    require(maxVerticesPerBatch >= 3u &&
                maxVerticesPerBatch <= static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()),
            "invalid maxVerticesPerBatch for static batch merge");

    PlacedModelScene out{};
    out.textureRequests = scene.textureRequests;
    out.stats = scene.stats;
    out.stats.batchesTotal = 0u;
    out.stats.batchesOpaque = 0u;
    out.stats.batchesAlphaTest = 0u;
    out.stats.batchesAlphaBlend = 0u;
    out.stats.batchesAdditiveBlend = 0u;

    struct Bucket {
        std::size_t outBatchIndex = 0u;
    };
    std::map<detail::placed_models::StaticBatchMergeKey, Bucket> activeBuckets;
    std::vector<PlacedModelBatch> unmergedOpaque;
    std::vector<PlacedModelBatch> unmergedAlphaTest;
    std::vector<PlacedModelBatch> unmergedAlphaBlend;
    std::vector<SceneVertex> transformedScratch;

    auto startMergedBatch = [&](const PlacedModelBatch& src) -> std::size_t {
        PlacedModelBatch dst{};
        dst.placementIndex = src.placementIndex;
        dst.modelAssetId = src.modelAssetId;
        dst.pass = src.pass;
        dst.worldOrigin = src.worldOrigin;
        dst.materialFogEnabled = src.materialFogEnabled;
        dst.materialLit = src.materialLit;
        dst.usesColorKey = src.usesColorKey;
        dst.usesNonStandardBlendFactors = src.usesNonStandardBlendFactors;
        dst.usesAdditiveBlend = src.usesAdditiveBlend;

        dst.batch.source = src.batch.source;
        dst.batch.materialGroup = src.batch.materialGroup;
        dst.batch.layerOrdinal = src.batch.layerOrdinal;
        dst.batch.sourceMaterialId = src.batch.sourceMaterialId;
        dst.batch.texture = src.batch.texture;
        dst.batch.world = identityMatrix();
        dst.batch.viewProjection = src.batch.viewProjection;
        dst.batch.fog = src.batch.fog;
        dst.batch.state = src.batch.state;
        const std::size_t idx = out.batches.size();
        out.batches.push_back(std::move(dst));
        return idx;
    };

    auto appendIntoMerged = [](PlacedModelBatch& dst,
                               const std::vector<SceneVertex>& worldVerts,
                               const std::vector<std::uint32_t>& srcIdx) {
        const std::uint32_t baseVertex = static_cast<std::uint32_t>(dst.batch.vertices.size());
        dst.batch.vertices.reserve(dst.batch.vertices.size() + worldVerts.size());
        dst.batch.indices.reserve(dst.batch.indices.size() + srcIdx.size());
        dst.batch.vertices.insert(dst.batch.vertices.end(), worldVerts.begin(), worldVerts.end());
        for (std::uint32_t idx : srcIdx) {
            dst.batch.indices.push_back(baseVertex + idx);
        }
    };

    auto pushUnmerged = [&](const PlacedModelBatch& pmb) {
        if (pmb.pass == ModelRenderPass::AlphaBlend) {
            unmergedAlphaBlend.push_back(pmb);
        } else if (pmb.pass == ModelRenderPass::AlphaTest) {
            unmergedAlphaTest.push_back(pmb);
        } else {
            unmergedOpaque.push_back(pmb);
        }
    };

    for (const PlacedModelBatch& pmb : scene.batches) {
        bool canMerge =
            (pmb.pass == ModelRenderPass::Opaque || pmb.pass == ModelRenderPass::AlphaTest) &&
            !pmb.usesAdditiveBlend &&
            pmb.batch.texture.bound &&
            !pmb.batch.vertices.empty() &&
            !pmb.batch.indices.empty() &&
            detail::placed_models::isAffineRowMajor4x4(pmb.batch.world) &&
            pmb.batch.vertices.size() <= maxVerticesPerBatch;
        if (canMerge) {
            transformedScratch.clear();
            transformedScratch.reserve(pmb.batch.vertices.size());
            for (const SceneVertex& sv : pmb.batch.vertices) {
                SceneVertex wv = sv;
                wv.position = transformPoint(sv.position, pmb.batch.world);
                if (!std::isfinite(wv.position.x) ||
                    !std::isfinite(wv.position.y) ||
                    !std::isfinite(wv.position.z)) {
                    canMerge = false;
                    break;
                }
                transformedScratch.push_back(wv);
            }
        }
        if (!canMerge) {
            pushUnmerged(pmb);
            continue;
        }

        const detail::placed_models::StaticBatchMergeKey key =
            detail::placed_models::StaticBatchMergeKey::fromBatch(pmb);
        auto it = activeBuckets.find(key);
        if (it == activeBuckets.end()) {
            const std::size_t idx = startMergedBatch(pmb);
            appendIntoMerged(out.batches[idx], transformedScratch, pmb.batch.indices);
            activeBuckets.emplace(key, Bucket{idx});
        } else {
            PlacedModelBatch& existing = out.batches[it->second.outBatchIndex];
            if (existing.batch.vertices.size() + transformedScratch.size() > maxVerticesPerBatch) {
                const std::size_t idx = startMergedBatch(pmb);
                appendIntoMerged(out.batches[idx], transformedScratch, pmb.batch.indices);
                it->second.outBatchIndex = idx;
            } else {
                appendIntoMerged(existing, transformedScratch, pmb.batch.indices);
            }
        }
    }

    // Keep strict pass order: Opaque (merged -> unmerged), then AlphaTest (merged -> unmerged),
    // then AlphaBlend in its existing back-to-front order.
    std::stable_sort(
        out.batches.begin(),
        out.batches.end(),
        [](const PlacedModelBatch& a, const PlacedModelBatch& b) noexcept {
            if (a.pass != b.pass) {
                return static_cast<std::uint8_t>(a.pass) < static_cast<std::uint8_t>(b.pass);
            }
            return a.batch.texture.id < b.batch.texture.id;
        });

    std::vector<PlacedModelBatch> orderedBatches;
    orderedBatches.reserve(out.batches.size() + unmergedOpaque.size() +
                           unmergedAlphaTest.size() + unmergedAlphaBlend.size());
    std::size_t mergedIdx = 0u;
    while (mergedIdx < out.batches.size() && out.batches[mergedIdx].pass == ModelRenderPass::Opaque) {
        orderedBatches.push_back(std::move(out.batches[mergedIdx++]));
    }
    for (auto& ub : unmergedOpaque) {
        orderedBatches.push_back(std::move(ub));
    }
    while (mergedIdx < out.batches.size()) {
        orderedBatches.push_back(std::move(out.batches[mergedIdx++]));
    }
    for (auto& ub : unmergedAlphaTest) {
        orderedBatches.push_back(std::move(ub));
    }
    for (auto& ub : unmergedAlphaBlend) {
        orderedBatches.push_back(std::move(ub));
    }
    out.batches = std::move(orderedBatches);

    for (const PlacedModelBatch& pmb : out.batches) {
        validateDrawBatch(pmb.batch, pmb.batch.texture.bound);
        ++out.stats.batchesTotal;
        if (pmb.pass == ModelRenderPass::Opaque) {
            ++out.stats.batchesOpaque;
        } else if (pmb.pass == ModelRenderPass::AlphaTest) {
            ++out.stats.batchesAlphaTest;
        } else {
            ++out.stats.batchesAlphaBlend;
        }
        if (pmb.usesAdditiveBlend) {
            ++out.stats.batchesAdditiveBlend;
        }
    }

    return out;
}

// ---------------------------------------------------------------------------
// 5b. Frustum Culling & Real-Time Placed-Model Visibility Cache (M2 Free-Fly)
// ---------------------------------------------------------------------------

enum class FrustumRelation : std::uint8_t {
    Outside = 0,
    Intersecting = 1,
    Inside = 2,
};

struct FrustumPlane {
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    double d = 0.0;
    bool valid = false;
};

// Six normalized inward-facing clip planes (Left, Right, Bottom, Top, Near, Far)
// extracted from a row-major D3DLeftHandedZeroToOne view-projection matrix.
struct FrustumPlanes {
    std::array<FrustumPlane, 6> planes{};
};

// Extracts normalized D3D11 [0, 1] clip-space frustum planes for row-vector
// transforms [x, y, z, 1] * viewProjection. Any degenerate plane (near-zero normal)
// is marked invalid so classification conservatively never culls against it.
inline FrustumPlanes extractD3DFrustumPlanes(const Matrix& viewProjection) {
    validateMatrix(viewProjection, "non-finite viewProjection for frustum extraction");

    auto makePlane = [](double a, double b, double c, double d) noexcept -> FrustumPlane {
        FrustumPlane out{};
        const double lenSq = a * a + b * b + c * c;
        if (!std::isfinite(lenSq) || !(lenSq > 0.0)) {
            return out;
        }
        const double len = std::sqrt(lenSq);
        if (!std::isfinite(len) || len <= 1e-12) {
            return out;
        }
        const double invLen = 1.0 / len;
        const double na = a * invLen;
        const double nb = b * invLen;
        const double nc = c * invLen;
        const double nd = d * invLen;
        if (!std::isfinite(na) || !std::isfinite(nb) ||
            !std::isfinite(nc) || !std::isfinite(nd)) {
            return out;
        }
        out.a = na;
        out.b = nb;
        out.c = nc;
        out.d = nd;
        out.valid = true;
        return out;
    };

    const auto vp = [&](std::size_t r, std::size_t c) noexcept -> double {
        return static_cast<double>(viewProjection[r][c]);
    };

    FrustumPlanes out{};
    // Left:   x + w >= 0
    out.planes[0] = makePlane(
        vp(0u, 3u) + vp(0u, 0u),
        vp(1u, 3u) + vp(1u, 0u),
        vp(2u, 3u) + vp(2u, 0u),
        vp(3u, 3u) + vp(3u, 0u));
    // Right:  w - x >= 0
    out.planes[1] = makePlane(
        vp(0u, 3u) - vp(0u, 0u),
        vp(1u, 3u) - vp(1u, 0u),
        vp(2u, 3u) - vp(2u, 0u),
        vp(3u, 3u) - vp(3u, 0u));
    // Bottom: y + w >= 0
    out.planes[2] = makePlane(
        vp(0u, 3u) + vp(0u, 1u),
        vp(1u, 3u) + vp(1u, 1u),
        vp(2u, 3u) + vp(2u, 1u),
        vp(3u, 3u) + vp(3u, 1u));
    // Top:    w - y >= 0
    out.planes[3] = makePlane(
        vp(0u, 3u) - vp(0u, 1u),
        vp(1u, 3u) - vp(1u, 1u),
        vp(2u, 3u) - vp(2u, 1u),
        vp(3u, 3u) - vp(3u, 1u));
    // Near:   z >= 0 (D3D zero-to-one depth)
    out.planes[4] = makePlane(
        vp(0u, 2u),
        vp(1u, 2u),
        vp(2u, 2u),
        vp(3u, 2u));
    // Far:    w - z >= 0
    out.planes[5] = makePlane(
        vp(0u, 3u) - vp(0u, 2u),
        vp(1u, 3u) - vp(1u, 2u),
        vp(2u, 3u) - vp(2u, 2u),
        vp(3u, 3u) - vp(3u, 2u));
    return out;
}

// Conservative world-space AABB classification against normalized D3D frustum planes.
// Returns Outside only when the AABB's positive vertex lies strictly beyond -conservativeEpsilon
// on at least one valid plane, guaranteeing zero false culls for triangles contained in bounds.
inline FrustumRelation classifyBoundsAgainstFrustum(const FrustumPlanes& frustum,
                                                    const Bounds& bounds,
                                                    double conservativeEpsilon = 1e-4) noexcept {
    if (!std::isfinite(bounds.min.x) || !std::isfinite(bounds.min.y) || !std::isfinite(bounds.min.z) ||
        !std::isfinite(bounds.max.x) || !std::isfinite(bounds.max.y) || !std::isfinite(bounds.max.z) ||
        bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z) {
        return FrustumRelation::Intersecting;
    }

    const double eps =
        (std::isfinite(conservativeEpsilon) && conservativeEpsilon >= 0.0)
            ? conservativeEpsilon
            : 1e-4;
    const double minX = static_cast<double>(bounds.min.x);
    const double minY = static_cast<double>(bounds.min.y);
    const double minZ = static_cast<double>(bounds.min.z);
    const double maxX = static_cast<double>(bounds.max.x);
    const double maxY = static_cast<double>(bounds.max.y);
    const double maxZ = static_cast<double>(bounds.max.z);

    bool allInside = true;
    for (const FrustumPlane& plane : frustum.planes) {
        if (!plane.valid) {
            allInside = false;
            continue;
        }
        const double px = (plane.a >= 0.0) ? maxX : minX;
        const double py = (plane.b >= 0.0) ? maxY : minY;
        const double pz = (plane.c >= 0.0) ? maxZ : minZ;
        const double pDist = plane.a * px + plane.b * py + plane.c * pz + plane.d;
        if (!std::isfinite(pDist)) {
            allInside = false;
            continue;
        }
        if (pDist < -eps) {
            return FrustumRelation::Outside;
        }
        if (allInside) {
            const double nx = (plane.a >= 0.0) ? minX : maxX;
            const double ny = (plane.b >= 0.0) ? minY : maxY;
            const double nz = (plane.c >= 0.0) ? minZ : maxZ;
            const double nDist = plane.a * nx + plane.b * ny + plane.c * nz + plane.d;
            if (!std::isfinite(nDist) || nDist < eps) {
                allInside = false;
            }
        }
    }
    return allInside ? FrustumRelation::Inside : FrustumRelation::Intersecting;
}

struct PlacedModelFrameCullStats {
    std::size_t totalStaticChunks = 0u;
    std::size_t visibleStaticChunks = 0u;
    std::size_t culledStaticChunks = 0u;
    std::size_t spatialCellsTotal = 0u;
    std::size_t spatialCellsOutside = 0u;
    std::size_t spatialCellsInside = 0u;
    std::size_t spatialCellsIntersecting = 0u;
    std::size_t totalStaticBuckets = 0u;
    std::size_t activeStaticBuckets = 0u;
    std::size_t activeStaticDrawBatches = 0u;
    std::size_t reusedStaticBuckets = 0u;
    std::size_t rebuiltStaticBuckets = 0u;
    std::size_t totalStaticVertices = 0u;
    std::size_t visibleStaticVertices = 0u;
    std::size_t totalStaticTriangles = 0u;
    std::size_t visibleStaticTriangles = 0u;
    std::size_t copiedStaticVerticesThisFrame = 0u;
    std::size_t copiedStaticIndicesThisFrame = 0u;
    std::size_t totalUnmergedBatches = 0u;
    std::size_t visibleUnmergedOpaqueOrAlphaTestBatches = 0u;
    std::size_t visibleAlphaBlendBatches = 0u;
    std::size_t culledUnmergedBatches = 0u;
};

// Real-time visibility-culled placed-model draw cache for interactive free-fly rendering:
//   - Pre-transforms static Opaque/AlphaTest chunks into contiguous world-space vertex/index
//     arenas once at startup with tight world-space AABBs and a coarse 2D XZ spatial grid
//     whose cell bounds strictly enclose every assigned chunk's full 3D world AABB.
//   - Each frame, culls both static Opaque/AlphaTest chunks and unmerged (AlphaBlend /
//     additive / non-affine) batches against the exact D3D view-projection frustum planes.
//   - Compacts only visible static chunks per (pass, texture, DrawState, fog) bucket in exact
//     original order into pre-allocated reusable DrawBatches, retaining each bucket's last
//     compacted geometry across fully culled frames so returning to the exact same ordered
//     visible chunk set skips CPU vertex/index copying while hidden buckets stay inactive
//     and unsubmitted.
//   - Back-to-front sorts only visible AlphaBlend batch indices via a reused POD scratch array
//     without moving PlacedModelBatch vectors or sorting Opaque/AlphaTest batches.
class PlacedModelVisibilityCache {
public:
    static PlacedModelVisibilityCache build(const PlacedModelScene& scene,
                                            std::size_t maxVerticesPerBatch = 500000u) {
        require(maxVerticesPerBatch >= 3u &&
                    maxVerticesPerBatch <=
                        static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()),
                "invalid maxVerticesPerBatch for placed model visibility cache");

        PlacedModelVisibilityCache cache{};
        cache.maxVerticesPerBatch_ = maxVerticesPerBatch;

        std::size_t totalStaticVerts = 0u;
        std::size_t totalStaticIndices = 0u;
        std::size_t staticChunkCount = 0u;
        std::size_t unmergedCount = 0u;

        auto canMergeBatch = [&](const PlacedModelBatch& pmb) noexcept -> bool {
            return (pmb.pass == ModelRenderPass::Opaque || pmb.pass == ModelRenderPass::AlphaTest) &&
                   !pmb.usesAdditiveBlend &&
                   pmb.batch.texture.bound &&
                   !pmb.batch.vertices.empty() &&
                   !pmb.batch.indices.empty() &&
                   detail::placed_models::isAffineRowMajor4x4(pmb.batch.world) &&
                   pmb.batch.vertices.size() <= maxVerticesPerBatch;
        };

        for (const PlacedModelBatch& pmb : scene.batches) {
            validateDrawBatch(pmb.batch, pmb.batch.texture.bound);
            if (canMergeBatch(pmb)) {
                ++staticChunkCount;
                totalStaticVerts += pmb.batch.vertices.size();
                totalStaticIndices += pmb.batch.indices.size();
            } else {
                ++unmergedCount;
            }
        }

        cache.worldVertices_.reserve(totalStaticVerts);
        cache.localIndices_.reserve(totalStaticIndices);
        cache.chunks_.reserve(staticChunkCount);
        cache.unmergedBatches_.reserve(unmergedCount);

        std::map<detail::placed_models::StaticBatchMergeKey, std::size_t> keyToBucket;
        std::vector<SceneVertex> transformedScratch;

        auto pushUnmergedEntry = [&](const PlacedModelBatch& pmb, bool forceUncullable) {
            UnmergedEntry entry{};
            entry.batch = pmb;
            entry.initialFog = pmb.batch.fog;
            entry.acceptsFrameFog = pmb.materialFogEnabled || pmb.batch.fog.enabled;
            entry.cullable = forceUncullable ? false : computeWorldBounds(pmb.batch, entry.worldBounds);
            const std::uint32_t uIdx = static_cast<std::uint32_t>(cache.unmergedBatches_.size());
            cache.unmergedBatches_.push_back(std::move(entry));
            if (pmb.pass == ModelRenderPass::AlphaBlend) {
                cache.unmergedAlphaBlendIndices_.push_back(uIdx);
            } else if (pmb.pass == ModelRenderPass::AlphaTest) {
                cache.unmergedAlphaTestIndices_.push_back(uIdx);
            } else {
                cache.unmergedOpaqueIndices_.push_back(uIdx);
            }
        };

        for (const PlacedModelBatch& pmb : scene.batches) {
            if (!canMergeBatch(pmb)) {
                pushUnmergedEntry(pmb, false);
                continue;
            }

            transformedScratch.clear();
            transformedScratch.reserve(pmb.batch.vertices.size());
            Bounds worldBounds{};
            bool hasBounds = false;
            bool allTransformedFinite = true;
            for (const SceneVertex& sv : pmb.batch.vertices) {
                SceneVertex wv = sv;
                wv.position = transformPoint(sv.position, pmb.batch.world);
                if (!std::isfinite(wv.position.x) ||
                    !std::isfinite(wv.position.y) ||
                    !std::isfinite(wv.position.z)) {
                    allTransformedFinite = false;
                    break;
                }
                expandBounds(worldBounds, hasBounds, wv.position);
                transformedScratch.push_back(wv);
            }
            if (!allTransformedFinite || !hasBounds) {
                pushUnmergedEntry(pmb, true);
                continue;
            }

            const detail::placed_models::StaticBatchMergeKey key =
                detail::placed_models::StaticBatchMergeKey::fromBatch(pmb);
            auto it = keyToBucket.find(key);
            std::size_t bucketIndex = 0u;
            if (it == keyToBucket.end()) {
                bucketIndex = cache.buckets_.size();
                keyToBucket.emplace(key, bucketIndex);
                StaticBucket bucket{};
                bucket.pass = pmb.pass;
                bucket.textureId = pmb.batch.texture.id;
                bucket.acceptsFrameFog = pmb.materialFogEnabled || pmb.batch.fog.enabled;
                bucket.templateBatch.placementIndex = pmb.placementIndex;
                bucket.templateBatch.modelAssetId = pmb.modelAssetId;
                bucket.templateBatch.pass = pmb.pass;
                bucket.templateBatch.worldOrigin = pmb.worldOrigin;
                bucket.templateBatch.materialFogEnabled = pmb.materialFogEnabled;
                bucket.templateBatch.materialLit = pmb.materialLit;
                bucket.templateBatch.usesColorKey = pmb.usesColorKey;
                bucket.templateBatch.usesNonStandardBlendFactors = pmb.usesNonStandardBlendFactors;
                bucket.templateBatch.usesAdditiveBlend = pmb.usesAdditiveBlend;
                bucket.templateBatch.batch.source = pmb.batch.source;
                bucket.templateBatch.batch.materialGroup = pmb.batch.materialGroup;
                bucket.templateBatch.batch.layerOrdinal = pmb.batch.layerOrdinal;
                bucket.templateBatch.batch.sourceMaterialId = pmb.batch.sourceMaterialId;
                bucket.templateBatch.batch.texture = pmb.batch.texture;
                bucket.templateBatch.batch.world = identityMatrix();
                bucket.templateBatch.batch.viewProjection = pmb.batch.viewProjection;
                bucket.templateBatch.batch.fog = pmb.batch.fog;
                bucket.templateBatch.batch.state = pmb.batch.state;
                cache.buckets_.push_back(std::move(bucket));
            } else {
                bucketIndex = it->second;
            }

            const std::size_t vOffset = cache.worldVertices_.size();
            const std::size_t iOffset = cache.localIndices_.size();
            cache.worldVertices_.insert(
                cache.worldVertices_.end(), transformedScratch.begin(), transformedScratch.end());
            cache.localIndices_.insert(
                cache.localIndices_.end(), pmb.batch.indices.begin(), pmb.batch.indices.end());

            StaticChunk chunk{};
            chunk.worldBounds = worldBounds;
            chunk.placementIndex = pmb.placementIndex;
            chunk.modelAssetId = pmb.modelAssetId;
            chunk.worldOrigin = pmb.worldOrigin;
            chunk.bucketIndex = static_cast<std::uint32_t>(bucketIndex);
            chunk.vertexOffset = vOffset;
            chunk.vertexCount = transformedScratch.size();
            chunk.indexOffset = iOffset;
            chunk.indexCount = pmb.batch.indices.size();
            cache.chunks_.push_back(chunk);
            ++cache.buckets_[bucketIndex].totalChunkCount;
        }

        // Match mergeStaticPlacedModelBatches() deterministic draw order: Opaque before
        // AlphaTest, then ascending texture.id, preserving first-seen relative order on ties.
        if (cache.buckets_.size() > 1u) {
            std::vector<std::size_t> order(cache.buckets_.size());
            for (std::size_t i = 0u; i < order.size(); ++i) {
                order[i] = i;
            }
            std::stable_sort(
                order.begin(),
                order.end(),
                [&](std::size_t lhs, std::size_t rhs) noexcept {
                    const StaticBucket& a = cache.buckets_[lhs];
                    const StaticBucket& b = cache.buckets_[rhs];
                    if (a.pass != b.pass) {
                        return static_cast<std::uint8_t>(a.pass) < static_cast<std::uint8_t>(b.pass);
                    }
                    return a.textureId < b.textureId;
                });

            std::vector<std::uint32_t> oldToNew(cache.buckets_.size(), 0u);
            std::vector<StaticBucket> sortedBuckets;
            sortedBuckets.reserve(cache.buckets_.size());
            for (std::size_t newIdx = 0u; newIdx < order.size(); ++newIdx) {
                oldToNew[order[newIdx]] = static_cast<std::uint32_t>(newIdx);
                sortedBuckets.push_back(std::move(cache.buckets_[order[newIdx]]));
            }
            cache.buckets_ = std::move(sortedBuckets);
            for (StaticChunk& chunk : cache.chunks_) {
                chunk.bucketIndex = oldToNew[chunk.bucketIndex];
            }
        }

        for (StaticBucket& bucket : cache.buckets_) {
            bucket.pendingVisibleChunks.reserve(bucket.totalChunkCount);
            bucket.cachedVisibleChunks.reserve(bucket.totalChunkCount);
        }

        cache.visibleChunkFlags_.assign(cache.chunks_.size(), 0u);
        cache.visibleUnmergedOpaqueIndices_.reserve(cache.unmergedOpaqueIndices_.size());
        cache.visibleUnmergedAlphaTestIndices_.reserve(cache.unmergedAlphaTestIndices_.size());
        cache.visibleAlphaBlendSortScratch_.reserve(cache.unmergedAlphaBlendIndices_.size());
        cache.visibleAlphaBlendIndices_.reserve(cache.unmergedAlphaBlendIndices_.size());
        cache.totalStaticTriangles_ = cache.localIndices_.size() / 3u;
        cache.buildSpatialCells();
        return cache;
    }

    void updateFrame(const Matrix& viewProjection,
                     Point cameraEye,
                     const FogParams* frameFog = nullptr) {
        validateMatrix(viewProjection, "non-finite viewProjection for placed model visibility update");
        require(std::isfinite(cameraEye.x) && std::isfinite(cameraEye.y) && std::isfinite(cameraEye.z),
                "non-finite cameraEye for placed model visibility update");
        if (frameFog != nullptr) {
            validateFog(*frameFog);
        }

        const FrustumPlanes frustum = extractD3DFrustumPlanes(viewProjection);

        struct UpdateRollbackGuard {
            PlacedModelVisibilityCache* self = nullptr;
            bool committed = false;

            ~UpdateRollbackGuard() noexcept {
                if (!committed && self != nullptr) {
                    self->clearDrawableFrameState();
                }
            }
        };
        UpdateRollbackGuard rollbackGuard{this, false};

        PlacedModelFrameCullStats stats{};
        stats.totalStaticChunks = chunks_.size();
        stats.spatialCellsTotal = spatialCells_.size();
        stats.totalStaticBuckets = buckets_.size();
        stats.totalStaticVertices = worldVertices_.size();
        stats.totalStaticTriangles = totalStaticTriangles_;
        stats.totalUnmergedBatches = unmergedBatches_.size();

        // 1. Hierarchical coarse-cell + per-chunk frustum culling for static Opaque/AlphaTest.
        if (!chunks_.empty()) {
            std::fill(visibleChunkFlags_.begin(), visibleChunkFlags_.end(), static_cast<std::uint8_t>(0u));
            for (StaticBucket& bucket : buckets_) {
                bucket.pendingVisibleChunks.clear();
            }

            for (const SpatialCell& cell : spatialCells_) {
                const FrustumRelation rel = classifyBoundsAgainstFrustum(frustum, cell.worldBounds);
                if (rel == FrustumRelation::Outside) {
                    ++stats.spatialCellsOutside;
                    continue;
                }
                const std::size_t endIdx = cell.firstChunkIndex + cell.chunkCount;
                if (rel == FrustumRelation::Inside) {
                    ++stats.spatialCellsInside;
                    for (std::size_t k = cell.firstChunkIndex; k < endIdx; ++k) {
                        visibleChunkFlags_[cellChunkIndices_[k]] = 1u;
                    }
                } else {
                    ++stats.spatialCellsIntersecting;
                    for (std::size_t k = cell.firstChunkIndex; k < endIdx; ++k) {
                        const std::uint32_t ci = cellChunkIndices_[k];
                        if (classifyBoundsAgainstFrustum(frustum, chunks_[ci].worldBounds) !=
                            FrustumRelation::Outside) {
                            visibleChunkFlags_[ci] = 1u;
                        }
                    }
                }
            }

            // Collect visible chunks in exact original scene.batches order for every bucket.
            for (std::size_t ci = 0u; ci < chunks_.size(); ++ci) {
                if (visibleChunkFlags_[ci] == 0u) {
                    continue;
                }
                const StaticChunk& chunk = chunks_[ci];
                buckets_[chunk.bucketIndex].pendingVisibleChunks.push_back(
                    static_cast<std::uint32_t>(ci));
                ++stats.visibleStaticChunks;
                stats.visibleStaticVertices += chunk.vertexCount;
                stats.visibleStaticTriangles += chunk.indexCount / 3u;
            }
            stats.culledStaticChunks = chunks_.size() - stats.visibleStaticChunks;

            // 2. Per-bucket dirty check & zero-allocation compaction into reusable DrawBatches.
            for (StaticBucket& bucket : buckets_) {
                if (bucket.pendingVisibleChunks.empty()) {
                    // Retain last compacted geometry and chunk signature across culled frames
                    // while keeping this hidden bucket inactive and unsubmitted.
                    bucket.activeBatchCount = 0u;
                    continue;
                }

                ++stats.activeStaticBuckets;
                const bool unchanged =
                    (bucket.cachedBatchCount > 0u) &&
                    (bucket.cachedBatchCount <= bucket.activeBatches.size()) &&
                    (bucket.pendingVisibleChunks == bucket.cachedVisibleChunks);
                if (unchanged) {
                    bucket.activeBatchCount = bucket.cachedBatchCount;
                    ++stats.reusedStaticBuckets;
                } else {
                    ++stats.rebuiltStaticBuckets;
                    bucket.activeBatchCount = 0u;
                    bucket.cachedBatchCount = 0u;
                    bucket.cachedVisibleChunks.clear();

                    std::size_t builtBatchCount = 0u;
                    auto beginActiveSlot = [&](const StaticChunk& firstChunk) -> PlacedModelBatch& {
                        const std::size_t slot = builtBatchCount;
                        if (slot >= bucket.activeBatches.size()) {
                            bucket.activeBatches.push_back(bucket.templateBatch);
                        }
                        ++builtBatchCount;
                        PlacedModelBatch& dst = bucket.activeBatches[slot];
                        dst.placementIndex = firstChunk.placementIndex;
                        dst.modelAssetId = firstChunk.modelAssetId;
                        dst.worldOrigin = firstChunk.worldOrigin;
                        dst.batch.fog = bucket.templateBatch.batch.fog;
                        dst.batch.vertices.clear();
                        dst.batch.indices.clear();
                        return dst;
                    };

                    for (std::uint32_t ci : bucket.pendingVisibleChunks) {
                        const StaticChunk& chunk = chunks_[ci];
                        if (builtBatchCount == 0u ||
                            bucket.activeBatches[builtBatchCount - 1u].batch.vertices.size() +
                                    chunk.vertexCount >
                                maxVerticesPerBatch_) {
                            (void)beginActiveSlot(chunk);
                        }
                        DrawBatch& dst = bucket.activeBatches[builtBatchCount - 1u].batch;
                        const std::size_t baseVertexSz = dst.vertices.size();
                        const std::uint32_t baseVertex = static_cast<std::uint32_t>(baseVertexSz);

                        if (chunk.vertexCount > 0u) {
                            dst.vertices.resize(baseVertexSz + chunk.vertexCount);
                            static_assert(std::is_trivially_copyable_v<SceneVertex>,
                                          "SceneVertex must be trivially copyable");
                            std::memcpy(dst.vertices.data() + baseVertexSz,
                                        worldVertices_.data() + chunk.vertexOffset,
                                        chunk.vertexCount * sizeof(SceneVertex));
                            stats.copiedStaticVerticesThisFrame += chunk.vertexCount;
                        }
                        if (chunk.indexCount > 0u) {
                            const std::size_t oldIdxSz = dst.indices.size();
                            dst.indices.resize(oldIdxSz + chunk.indexCount);
                            const std::uint32_t* srcIdx = localIndices_.data() + chunk.indexOffset;
                            std::uint32_t* dstIdx = dst.indices.data() + oldIdxSz;
                            for (std::size_t k = 0u; k < chunk.indexCount; ++k) {
                                dstIdx[k] = baseVertex + srcIdx[k];
                            }
                            stats.copiedStaticIndicesThisFrame += chunk.indexCount;
                        }
                    }

                    bucket.cachedVisibleChunks.swap(bucket.pendingVisibleChunks);
                    bucket.cachedBatchCount = builtBatchCount;
                    bucket.activeBatchCount = builtBatchCount;
                }

                for (std::size_t s = 0u; s < bucket.activeBatchCount; ++s) {
                    DrawBatch& db = bucket.activeBatches[s].batch;
                    db.viewProjection = viewProjection;
                    db.fog = (frameFog != nullptr && bucket.acceptsFrameFog)
                                 ? *frameFog
                                 : bucket.templateBatch.batch.fog;
                }
                stats.activeStaticDrawBatches += bucket.activeBatchCount;
            }
        }

        // 3. Frustum-cull unmerged Opaque and AlphaTest batches (if any).
        auto cullUnmergedList = [&](const std::vector<std::uint32_t>& srcIndices,
                                    std::vector<std::uint32_t>& dstVisible) {
            dstVisible.clear();
            for (std::uint32_t uIdx : srcIndices) {
                UnmergedEntry& entry = unmergedBatches_[uIdx];
                if (entry.cullable &&
                    classifyBoundsAgainstFrustum(frustum, entry.worldBounds) ==
                        FrustumRelation::Outside) {
                    ++stats.culledUnmergedBatches;
                    continue;
                }
                entry.batch.batch.viewProjection = viewProjection;
                entry.batch.batch.fog =
                    (frameFog != nullptr && entry.acceptsFrameFog) ? *frameFog : entry.initialFog;
                dstVisible.push_back(uIdx);
            }
        };
        cullUnmergedList(unmergedOpaqueIndices_, visibleUnmergedOpaqueIndices_);
        cullUnmergedList(unmergedAlphaTestIndices_, visibleUnmergedAlphaTestIndices_);
        stats.visibleUnmergedOpaqueOrAlphaTestBatches =
            visibleUnmergedOpaqueIndices_.size() + visibleUnmergedAlphaTestIndices_.size();

        // 4. Frustum-cull and back-to-front index-sort visible AlphaBlend batches without
        //    moving PlacedModelBatch objects or touching Opaque/AlphaTest batches.
        visibleAlphaBlendSortScratch_.clear();
        visibleAlphaBlendIndices_.clear();
        auto alphaOrderBefore = [](const AlphaSortEntry& a, const AlphaSortEntry& b) noexcept -> bool {
            const bool aFin = std::isfinite(a.distSq);
            const bool bFin = std::isfinite(b.distSq);
            if (aFin != bFin) {
                return aFin;
            }
            return aFin && (a.distSq > b.distSq);
        };
        bool alphaAlreadySorted = true;
        for (std::uint32_t uIdx : unmergedAlphaBlendIndices_) {
            UnmergedEntry& entry = unmergedBatches_[uIdx];
            if (entry.cullable &&
                classifyBoundsAgainstFrustum(frustum, entry.worldBounds) == FrustumRelation::Outside) {
                ++stats.culledUnmergedBatches;
                continue;
            }
            entry.batch.batch.viewProjection = viewProjection;
            entry.batch.batch.fog =
                (frameFog != nullptr && entry.acceptsFrameFog) ? *frameFog : entry.initialFog;
            const double dx =
                static_cast<double>(entry.batch.worldOrigin.x) - static_cast<double>(cameraEye.x);
            const double dy =
                static_cast<double>(entry.batch.worldOrigin.y) - static_cast<double>(cameraEye.y);
            const double dz =
                static_cast<double>(entry.batch.worldOrigin.z) - static_cast<double>(cameraEye.z);
            const double distSq = dx * dx + dy * dy + dz * dz;
            const AlphaSortEntry nextEntry{distSq, uIdx};
            if (!visibleAlphaBlendSortScratch_.empty() &&
                alphaOrderBefore(nextEntry, visibleAlphaBlendSortScratch_.back())) {
                alphaAlreadySorted = false;
            }
            visibleAlphaBlendSortScratch_.push_back(nextEntry);
        }
        if (!alphaAlreadySorted && visibleAlphaBlendSortScratch_.size() > 1u) {
            std::stable_sort(
                visibleAlphaBlendSortScratch_.begin(),
                visibleAlphaBlendSortScratch_.end(),
                alphaOrderBefore);
        }
        for (const AlphaSortEntry& entry : visibleAlphaBlendSortScratch_) {
            visibleAlphaBlendIndices_.push_back(entry.unmergedIndex);
        }
        stats.visibleAlphaBlendBatches = visibleAlphaBlendIndices_.size();

        lastFrameStats_ = stats;
        rollbackGuard.committed = true;
    }

    bool empty() const noexcept {
        return chunks_.empty() && unmergedBatches_.empty();
    }

    bool hasOpaqueOrAlphaTest() const noexcept {
        return !buckets_.empty() ||
               !unmergedOpaqueIndices_.empty() ||
               !unmergedAlphaTestIndices_.empty();
    }

    bool hasAlphaBlend() const noexcept {
        return !unmergedAlphaBlendIndices_.empty();
    }

    std::size_t staticBucketCount() const noexcept {
        return buckets_.size();
    }

    std::size_t unmergedBatchCount() const noexcept {
        return unmergedBatches_.size();
    }

    std::size_t potentialDrawBatchCount() const noexcept {
        return buckets_.size() + unmergedBatches_.size();
    }

    const PlacedModelFrameCullStats& lastFrameStats() const noexcept {
        return lastFrameStats_;
    }

    // Visits every currently visible PlacedModelBatch matching filter in deterministic draw
    // order (Opaque static buckets -> visible unmerged Opaque -> AlphaTest static buckets ->
    // visible unmerged AlphaTest -> back-to-front visible AlphaBlend). Stops early if fn returns false.
    template <class Fn>
    void forEachVisibleBatchWhile(ModelPassFilter filter, Fn&& fn) const {
        if (!detail::placed_models::isValidPassFilter(filter)) {
            return;
        }
        if (detail::placed_models::matchesPassFilter(ModelRenderPass::Opaque, filter)) {
            for (const StaticBucket& bucket : buckets_) {
                if (bucket.pass != ModelRenderPass::Opaque) {
                    continue;
                }
                for (std::size_t s = 0u; s < bucket.activeBatchCount; ++s) {
                    if (!fn(bucket.activeBatches[s])) {
                        return;
                    }
                }
            }
            for (std::uint32_t uIdx : visibleUnmergedOpaqueIndices_) {
                if (!fn(unmergedBatches_[uIdx].batch)) {
                    return;
                }
            }
        }
        if (detail::placed_models::matchesPassFilter(ModelRenderPass::AlphaTest, filter)) {
            for (const StaticBucket& bucket : buckets_) {
                if (bucket.pass != ModelRenderPass::AlphaTest) {
                    continue;
                }
                for (std::size_t s = 0u; s < bucket.activeBatchCount; ++s) {
                    if (!fn(bucket.activeBatches[s])) {
                        return;
                    }
                }
            }
            for (std::uint32_t uIdx : visibleUnmergedAlphaTestIndices_) {
                if (!fn(unmergedBatches_[uIdx].batch)) {
                    return;
                }
            }
        }
        if (detail::placed_models::matchesPassFilter(ModelRenderPass::AlphaBlend, filter)) {
            for (std::uint32_t uIdx : visibleAlphaBlendIndices_) {
                if (!fn(unmergedBatches_[uIdx].batch)) {
                    return;
                }
            }
        }
    }

    template <class Fn>
    void forEachVisibleBatch(ModelPassFilter filter, Fn&& fn) const {
        require(detail::placed_models::isValidPassFilter(filter),
                "invalid ModelPassFilter for visible placed model iteration");
        forEachVisibleBatchWhile(filter, [&](const PlacedModelBatch& pmb) -> bool {
            fn(pmb);
            return true;
        });
    }

private:
    struct StaticChunk {
        Bounds worldBounds{};
        std::size_t placementIndex = 0u;
        std::uint32_t modelAssetId = 0u;
        Point worldOrigin{};
        std::uint32_t bucketIndex = 0u;
        std::size_t vertexOffset = 0u;
        std::size_t vertexCount = 0u;
        std::size_t indexOffset = 0u;
        std::size_t indexCount = 0u;
    };

    struct StaticBucket {
        ModelRenderPass pass = ModelRenderPass::Opaque;
        std::uint32_t textureId = 0u;
        bool acceptsFrameFog = false;
        std::size_t totalChunkCount = 0u;
        PlacedModelBatch templateBatch{};
        std::vector<std::uint32_t> pendingVisibleChunks;
        std::vector<std::uint32_t> cachedVisibleChunks;
        std::vector<PlacedModelBatch> activeBatches;
        std::size_t cachedBatchCount = 0u;
        std::size_t activeBatchCount = 0u;
    };

    struct SpatialCell {
        Bounds worldBounds{};
        std::size_t firstChunkIndex = 0u;
        std::size_t chunkCount = 0u;
    };

    struct UnmergedEntry {
        PlacedModelBatch batch{};
        FogParams initialFog{};
        Bounds worldBounds{};
        bool cullable = false;
        bool acceptsFrameFog = false;
    };

    struct AlphaSortEntry {
        double distSq = 0.0;
        std::uint32_t unmergedIndex = 0u;
    };

    static void expandBounds(Bounds& bounds, bool& hasBounds, Point p) noexcept {
        if (!hasBounds) {
            bounds.min = p;
            bounds.max = p;
            hasBounds = true;
            return;
        }
        bounds.min.x = detail::placed_models::minVal(bounds.min.x, p.x);
        bounds.min.y = detail::placed_models::minVal(bounds.min.y, p.y);
        bounds.min.z = detail::placed_models::minVal(bounds.min.z, p.z);
        bounds.max.x = detail::placed_models::maxVal(bounds.max.x, p.x);
        bounds.max.y = detail::placed_models::maxVal(bounds.max.y, p.y);
        bounds.max.z = detail::placed_models::maxVal(bounds.max.z, p.z);
    }

    static void unionBounds(Bounds& dst, bool& hasDst, const Bounds& src) noexcept {
        if (!hasDst) {
            dst = src;
            hasDst = true;
            return;
        }
        dst.min.x = detail::placed_models::minVal(dst.min.x, src.min.x);
        dst.min.y = detail::placed_models::minVal(dst.min.y, src.min.y);
        dst.min.z = detail::placed_models::minVal(dst.min.z, src.min.z);
        dst.max.x = detail::placed_models::maxVal(dst.max.x, src.max.x);
        dst.max.y = detail::placed_models::maxVal(dst.max.y, src.max.y);
        dst.max.z = detail::placed_models::maxVal(dst.max.z, src.max.z);
    }

    static bool computeWorldBounds(const DrawBatch& batch, Bounds& outBounds) noexcept {
        if (batch.vertices.empty() || !detail::placed_models::isAffineRowMajor4x4(batch.world)) {
            return false;
        }
        Bounds b{};
        bool hasB = false;
        for (const SceneVertex& sv : batch.vertices) {
            const Point wp = transformPoint(sv.position, batch.world);
            if (!std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) {
                return false;
            }
            expandBounds(b, hasB, wp);
        }
        if (!hasB) {
            return false;
        }
        outBounds = b;
        return true;
    }

    void clearDrawableFrameState() noexcept {
        for (StaticBucket& bucket : buckets_) {
            bucket.activeBatchCount = 0u;
            bucket.pendingVisibleChunks.clear();
            if (bucket.cachedBatchCount == 0u) {
                bucket.cachedVisibleChunks.clear();
                for (PlacedModelBatch& slot : bucket.activeBatches) {
                    slot.batch.vertices.clear();
                    slot.batch.indices.clear();
                }
            }
        }
        visibleUnmergedOpaqueIndices_.clear();
        visibleUnmergedAlphaTestIndices_.clear();
        visibleAlphaBlendSortScratch_.clear();
        visibleAlphaBlendIndices_.clear();
        lastFrameStats_ = PlacedModelFrameCullStats{};
    }

    void buildSpatialCells() {
        spatialCells_.clear();
        cellChunkIndices_.clear();
        if (chunks_.empty()) {
            return;
        }

        constexpr std::size_t kGridDim = 8u;
        constexpr std::size_t kTotalGridCells = kGridDim * kGridDim;

        double minCenterX =
            0.5 * (static_cast<double>(chunks_[0].worldBounds.min.x) +
                   static_cast<double>(chunks_[0].worldBounds.max.x));
        double maxCenterX = minCenterX;
        double minCenterZ =
            0.5 * (static_cast<double>(chunks_[0].worldBounds.min.z) +
                   static_cast<double>(chunks_[0].worldBounds.max.z));
        double maxCenterZ = minCenterZ;

        for (std::size_t i = 1u; i < chunks_.size(); ++i) {
            const double cx =
                0.5 * (static_cast<double>(chunks_[i].worldBounds.min.x) +
                       static_cast<double>(chunks_[i].worldBounds.max.x));
            const double cz =
                0.5 * (static_cast<double>(chunks_[i].worldBounds.min.z) +
                       static_cast<double>(chunks_[i].worldBounds.max.z));
            minCenterX = detail::placed_models::minVal(minCenterX, cx);
            maxCenterX = detail::placed_models::maxVal(maxCenterX, cx);
            minCenterZ = detail::placed_models::minVal(minCenterZ, cz);
            maxCenterZ = detail::placed_models::maxVal(maxCenterZ, cz);
        }

        const double spanX = maxCenterX - minCenterX;
        const double spanZ = maxCenterZ - minCenterZ;
        if (chunks_.size() <= 16u ||
            (!std::isfinite(spanX) || !std::isfinite(spanZ) ||
             (spanX <= 1e-3 && spanZ <= 1e-3))) {
            SpatialCell single{};
            bool hasB = false;
            cellChunkIndices_.reserve(chunks_.size());
            for (std::size_t i = 0u; i < chunks_.size(); ++i) {
                unionBounds(single.worldBounds, hasB, chunks_[i].worldBounds);
                cellChunkIndices_.push_back(static_cast<std::uint32_t>(i));
            }
            single.firstChunkIndex = 0u;
            single.chunkCount = chunks_.size();
            spatialCells_.push_back(single);
            return;
        }

        std::array<std::vector<std::uint32_t>, kTotalGridCells> gridLists;
        std::array<Bounds, kTotalGridCells> gridBounds{};
        std::array<bool, kTotalGridCells> gridHasBounds{};

        const double invSpanX = (spanX > 1e-3) ? (static_cast<double>(kGridDim) / spanX) : 0.0;
        const double invSpanZ = (spanZ > 1e-3) ? (static_cast<double>(kGridDim) / spanZ) : 0.0;

        for (std::size_t i = 0u; i < chunks_.size(); ++i) {
            const double cx =
                0.5 * (static_cast<double>(chunks_[i].worldBounds.min.x) +
                       static_cast<double>(chunks_[i].worldBounds.max.x));
            const double cz =
                0.5 * (static_cast<double>(chunks_[i].worldBounds.min.z) +
                       static_cast<double>(chunks_[i].worldBounds.max.z));
            std::size_t gx = 0u;
            std::size_t gz = 0u;
            if (invSpanX > 0.0) {
                const double scaledX = (cx - minCenterX) * invSpanX;
                if (std::isfinite(scaledX) && scaledX > 0.0) {
                    gx = (scaledX >= static_cast<double>(kGridDim))
                             ? (kGridDim - 1u)
                             : static_cast<std::size_t>(scaledX);
                }
            }
            if (invSpanZ > 0.0) {
                const double scaledZ = (cz - minCenterZ) * invSpanZ;
                if (std::isfinite(scaledZ) && scaledZ > 0.0) {
                    gz = (scaledZ >= static_cast<double>(kGridDim))
                             ? (kGridDim - 1u)
                             : static_cast<std::size_t>(scaledZ);
                }
            }
            const std::size_t cellSlot = gz * kGridDim + gx;
            gridLists[cellSlot].push_back(static_cast<std::uint32_t>(i));
            unionBounds(gridBounds[cellSlot], gridHasBounds[cellSlot], chunks_[i].worldBounds);
        }

        cellChunkIndices_.reserve(chunks_.size());
        spatialCells_.reserve(kTotalGridCells);
        for (std::size_t slot = 0u; slot < kTotalGridCells; ++slot) {
            if (gridLists[slot].empty()) {
                continue;
            }
            SpatialCell cell{};
            cell.worldBounds = gridBounds[slot];
            cell.firstChunkIndex = cellChunkIndices_.size();
            cell.chunkCount = gridLists[slot].size();
            cellChunkIndices_.insert(
                cellChunkIndices_.end(), gridLists[slot].begin(), gridLists[slot].end());
            spatialCells_.push_back(cell);
        }
    }

    std::size_t maxVerticesPerBatch_ = 500000u;
    std::vector<SceneVertex> worldVertices_;
    std::vector<std::uint32_t> localIndices_;
    std::size_t totalStaticTriangles_ = 0u;
    std::vector<StaticChunk> chunks_;
    std::vector<StaticBucket> buckets_;
    std::vector<SpatialCell> spatialCells_;
    std::vector<std::uint32_t> cellChunkIndices_;
    std::vector<std::uint8_t> visibleChunkFlags_;

    std::vector<UnmergedEntry> unmergedBatches_;
    std::vector<std::uint32_t> unmergedOpaqueIndices_;
    std::vector<std::uint32_t> unmergedAlphaTestIndices_;
    std::vector<std::uint32_t> unmergedAlphaBlendIndices_;
    std::vector<std::uint32_t> visibleUnmergedOpaqueIndices_;
    std::vector<std::uint32_t> visibleUnmergedAlphaTestIndices_;
    std::vector<AlphaSortEntry> visibleAlphaBlendSortScratch_;
    std::vector<std::uint32_t> visibleAlphaBlendIndices_;

    PlacedModelFrameCullStats lastFrameStats_{};
};

// ---------------------------------------------------------------------------
// 6. 64-Bit Windows D3D11 Upload Cache & Renderer Submission Helpers
// ---------------------------------------------------------------------------
#if defined(PP_PLACED_MODELS_HAS_D3D11)
namespace d3d11 {

struct UploadedModelTexture {
    bool ok = false;
    ComRef<ID3D11ShaderResourceView> srv;
    bool usedBaseOnlyFallback = false;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::uint32_t mipCount = 0u;
    bool usedExternalImage = false;
    bool usedExternalAlpha = false;
    bool externalDecodeFallbackToStex = false;
    std::string externalDetail;
    ColorKeyApplyStats colorKeyStats{};
    std::string errorDetail;
};

struct PlacedModelUploadStats {
    std::size_t requested = 0u;
    std::size_t uploadedDeclaredMips = 0u;
    std::size_t uploadedBaseOnly = 0u;
    std::size_t failed = 0u;
    std::size_t colorKeyedTextures = 0u;
    std::size_t totalKeyedOutPixels = 0u;
    std::size_t uploadedExternalRgbOnly = 0u;
    std::size_t uploadedExternalRgbAndAlpha = 0u;
    std::size_t externalDecodeFallbacks = 0u;
};

struct PlacedModelSubmitStats {
    std::size_t batchesSubmitted = 0u;
    std::size_t batchesSubmittedAdditive = 0u;
    std::size_t batchesSkippedMissingSrv = 0u;
    std::size_t batchesSkippedUnbound = 0u;
    std::size_t trianglesSubmitted = 0u;
};

class PlacedModelGpuCache {
public:
    void reset() noexcept {
        textures_.clear();
        device_.reset();
    }

    std::size_t size() const noexcept {
        return textures_.size();
    }

    const UploadedModelTexture* find(std::uint32_t textureId) const noexcept {
        const auto it = textures_.find(textureId);
        return (it == textures_.end()) ? nullptr : &it->second.uploaded;
    }

    ID3D11ShaderResourceView* findSrv(std::uint32_t textureId) const noexcept {
        const UploadedModelTexture* entry = find(textureId);
        return (entry && entry->ok && entry->srv) ? entry->srv.get() : nullptr;
    }

    // Uploads all unique ModelTextureRequests in scene using caller-owned D3D11 device.
    // Reuses previously uploaded texture IDs on the same device when request parameters and
    // source file contents are unchanged; invalidates and re-uploads across devices or when
    // same-key texture contents change (including in-place edits).
    PlacedModelUploadStats uploadSceneTextures(ID3D11Device* device,
                                               const PlacedModelScene& scene) {
        PlacedModelUploadStats stats{};
        if (!device) {
            stats.requested = scene.textureRequests.size();
            stats.failed = scene.textureRequests.size();
            return stats;
        }

        if (device_ && !isSameDevice(device_.get(), device)) {
            reset();
        }
        if (!device_ && !scene.textureRequests.empty()) {
            device_ = ComRef<ID3D11Device>::fromBorrowed(device);
        }

#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
        std::optional<WicImageDecoderSession> wicSession;
        void* sharedWicFactoryPtr = nullptr;
        auto getSharedWicFactory = [&]() -> void* {
            if (!wicSession.has_value()) {
                wicSession.emplace();
                sharedWicFactoryPtr =
                    wicSession->ok() ? static_cast<void*>(wicSession->factory()) : nullptr;
            }
            return sharedWicFactoryPtr;
        };
#else
        auto getSharedWicFactory = []() noexcept -> void* {
            return nullptr;
        };
#endif

        auto accumulateStats = [&](const UploadedModelTexture& entry,
                                   const ModelTextureRequest& req) noexcept {
            if (entry.ok) {
                if (entry.usedBaseOnlyFallback) {
                    ++stats.uploadedBaseOnly;
                } else {
                    ++stats.uploadedDeclaredMips;
                }
                if (entry.usedExternalImage) {
                    if (entry.usedExternalAlpha) {
                        ++stats.uploadedExternalRgbAndAlpha;
                    } else {
                        ++stats.uploadedExternalRgbOnly;
                    }
                }
                if (entry.externalDecodeFallbackToStex) {
                    ++stats.externalDecodeFallbacks;
                }
                if (req.colorKey.enabled) {
                    ++stats.colorKeyedTextures;
                    stats.totalKeyedOutPixels += entry.colorKeyStats.pixelsKeyedOut;
                }
            } else {
                ++stats.failed;
            }
        };

        for (const ModelTextureRequest& req : scene.textureRequests) {
            ++stats.requested;
            TextureUploadSignature signature = makeSignature(req);

            if (const auto it = textures_.find(req.textureId); it != textures_.end()) {
                const UploadedModelTexture& existing = it->second.uploaded;
                const bool deviceMatches =
                    !existing.ok || srvBelongsToDevice(existing.srv.get(), device);
                if (deviceMatches && it->second.signature == signature) {
                    accumulateStats(existing, req);
                    continue;
                }
                // Evict stale same-key entry before rebuild so any failure or exception
                // cannot leave a stale SRV behind under req.textureId.
                textures_.erase(it);
            }

            void* wicFactoryPtr =
                (req.hasExternalImage && !req.externalRgbPath.empty())
                    ? getSharedWicFactory()
                    : nullptr;

            UploadedModelTexture uploaded{};
            TextureUploadPlan plan{};
            BuiltModelTextureInfo builtInfo{};
            const bool built = detail::placed_models::buildPlacedModelTextureUploadPlanImpl(
                req,
                plan,
                uploaded.usedBaseOnlyFallback,
                &uploaded.colorKeyStats,
                &uploaded.errorDetail,
                &builtInfo,
                wicFactoryPtr);
            uploaded.usedExternalImage = builtInfo.usedExternalImage;
            uploaded.usedExternalAlpha = builtInfo.usedExternalAlpha;
            uploaded.externalDecodeFallbackToStex = builtInfo.externalDecodeFallbackToStex;
            uploaded.externalDetail = std::move(builtInfo.externalDetail);
            if (built) {
                const HRESULT hr = createTexture2DSrv(device, plan, uploaded.srv);
                if (SUCCEEDED(hr) && uploaded.srv) {
                    uploaded.ok = true;
                    uploaded.width = plan.width;
                    uploaded.height = plan.height;
                    uploaded.mipCount = static_cast<std::uint32_t>(plan.levels.size());
                } else {
                    uploaded.errorDetail = "D3D11 CreateTexture2D/SRV failed";
                }
            }

            accumulateStats(uploaded, req);
            textures_.insert_or_assign(
                req.textureId,
                CachedEntry{std::move(uploaded), std::move(signature)});
        }
        return stats;
    }

private:
    struct FileContentFingerprint {
        bool hasPath = false;
        bool readable = false;
        std::uint64_t byteSize = 0u;
        std::uint64_t hashLo = 0u;
        std::uint64_t hashHi = 0u;

        bool operator==(const FileContentFingerprint& rhs) const noexcept {
            return hasPath == rhs.hasPath &&
                   readable == rhs.readable &&
                   byteSize == rhs.byteSize &&
                   hashLo == rhs.hashLo &&
                   hashHi == rhs.hashHi;
        }
    };

    struct TextureUploadSignature {
        ModelTextureKind kind = ModelTextureKind::StexFile;
        std::array<std::uint8_t, 4> solidRgba{255u, 255u, 255u, 255u};
        fs::path stxPath;
        FileContentFingerprint stxFile{};
        ColorKeySpec colorKey{};
        bool expand5551BinaryAlpha = true;
        bool applyFogViewLift = false;
        std::uint32_t fogLiftGainBits = 0u;
        bool useExternalImage = false;
        fs::path externalRgbPath;
        FileContentFingerprint externalRgbFile{};
        bool useExternalAlpha = false;
        fs::path externalAlphaPath;
        FileContentFingerprint externalAlphaFile{};
        bool preserveCutoutMipCoverage = false;
        std::uint32_t cutoutAlphaRefBits = 0u;

        bool operator==(const TextureUploadSignature& rhs) const {
            return kind == rhs.kind &&
                   solidRgba == rhs.solidRgba &&
                   stxPath == rhs.stxPath &&
                   stxFile == rhs.stxFile &&
                   colorKey == rhs.colorKey &&
                   expand5551BinaryAlpha == rhs.expand5551BinaryAlpha &&
                   applyFogViewLift == rhs.applyFogViewLift &&
                   fogLiftGainBits == rhs.fogLiftGainBits &&
                   useExternalImage == rhs.useExternalImage &&
                   externalRgbPath == rhs.externalRgbPath &&
                   externalRgbFile == rhs.externalRgbFile &&
                   useExternalAlpha == rhs.useExternalAlpha &&
                   externalAlphaPath == rhs.externalAlphaPath &&
                   externalAlphaFile == rhs.externalAlphaFile &&
                   preserveCutoutMipCoverage == rhs.preserveCutoutMipCoverage &&
                   cutoutAlphaRefBits == rhs.cutoutAlphaRefBits;
        }
    };

    struct CachedEntry {
        UploadedModelTexture uploaded{};
        TextureUploadSignature signature{};
    };

    static bool isSameDevice(ID3D11Device* a, ID3D11Device* b) noexcept {
        if (a == b) {
            return true;
        }
        if (!a || !b) {
            return false;
        }
        static constexpr GUID kIidIUnknown = {
            0x00000000u,
            0x0000u,
            0x0000u,
            {0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u},
        };
        ComRef<IUnknown> unkA;
        ComRef<IUnknown> unkB;
        if (SUCCEEDED(a->QueryInterface(kIidIUnknown, reinterpret_cast<void**>(unkA.put()))) &&
            SUCCEEDED(b->QueryInterface(kIidIUnknown, reinterpret_cast<void**>(unkB.put())))) {
            return unkA.get() == unkB.get();
        }
        return false;
    }

    static bool srvBelongsToDevice(ID3D11ShaderResourceView* srv,
                                   ID3D11Device* expectedDevice) noexcept {
        if (!srv || !expectedDevice) {
            return false;
        }
        ComRef<ID3D11Device> owner;
        srv->GetDevice(owner.put());
        return isSameDevice(owner.get(), expectedDevice);
    }

    static std::uint32_t canonicalFloatBits(float v) noexcept {
        if (std::isnan(v)) {
            return 0x7FC00000u;
        }
        if (v == 0.f) {
            return 0u;
        }
        return detail::placed_models::floatBits(v);
    }

    static FileContentFingerprint fingerprintFile(const fs::path& path) noexcept {
        FileContentFingerprint fp{};
        if (path.empty()) {
            return fp;
        }
        fp.hasPath = true;
        try {
            std::error_code ec;
            const fs::file_status st = fs::status(path, ec);
            if (ec || !fs::is_regular_file(st)) {
                return fp;
            }
            const std::uintmax_t reportedSize = fs::file_size(path, ec);
            if (ec || reportedSize > kMaxExternalImageFileBytes) {
                return fp;
            }
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                return fp;
            }
            std::uint64_t h1 = 14695981039346656037ULL;
            std::uint64_t h2 = 0x9E3779B97F4A7C15ULL;
            std::uint64_t totalBytes = 0u;
            std::array<char, 8192> buf{};
            while (true) {
                in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
                const std::streamsize got = in.gcount();
                if (got > 0) {
                    const std::uint64_t chunkBytes = static_cast<std::uint64_t>(got);
                    if (chunkBytes > kMaxExternalImageFileBytes - totalBytes) {
                        return fp;
                    }
                    totalBytes += chunkBytes;
                    for (std::streamsize i = 0; i < got; ++i) {
                        const std::uint64_t ub =
                            static_cast<std::uint8_t>(buf[static_cast<std::size_t>(i)]);
                        h1 ^= ub;
                        h1 *= 1099511628211ULL;
                        h2 ^= ub + 0x9E3779B97F4A7C15ULL + (h2 << 6u) + (h2 >> 2u);
                        h2 *= 0xBF58476D1CE4E5B9ULL;
                        h2 ^= (h2 >> 31u);
                    }
                }
                if (in.bad()) {
                    return fp;
                }
                if (in.eof()) {
                    break;
                }
                if (!in) {
                    return fp;
                }
            }
            h1 ^= totalBytes;
            h1 *= 1099511628211ULL;
            h2 ^= totalBytes;
            h2 *= 0x94D049BB133111EBULL;
            h2 ^= (h2 >> 31u);
            fp.readable = true;
            fp.byteSize = totalBytes;
            fp.hashLo = h1;
            fp.hashHi = h2;
            return fp;
        } catch (...) {
            fp.readable = false;
            fp.byteSize = 0u;
            fp.hashLo = 0u;
            fp.hashHi = 0u;
            return fp;
        }
    }

    static TextureUploadSignature makeSignature(const ModelTextureRequest& req) {
        TextureUploadSignature sig{};
        sig.kind = req.kind;
        if (req.kind == ModelTextureKind::SolidColorRgba8) {
            sig.solidRgba = req.solidRgba;
            return sig;
        }
        if (req.kind == ModelTextureKind::DiagnosticWhite) {
            return sig;
        }

        sig.stxPath = req.stxPath;
        sig.stxFile = fingerprintFile(req.stxPath);
        if (req.colorKey.enabled) {
            sig.colorKey = req.colorKey;
        }
        sig.expand5551BinaryAlpha = req.expand5551BinaryAlpha;
        sig.applyFogViewLift = req.applyFogViewLift;
        if (req.applyFogViewLift) {
            sig.fogLiftGainBits = canonicalFloatBits(req.fogViewLiftGain);
        }
        if (req.hasExternalImage && !req.externalRgbPath.empty()) {
            sig.useExternalImage = true;
            sig.externalRgbPath = req.externalRgbPath;
            sig.externalRgbFile = fingerprintFile(req.externalRgbPath);
            if (req.hasExternalAlpha && !req.externalAlphaPath.empty()) {
                sig.useExternalAlpha = true;
                sig.externalAlphaPath = req.externalAlphaPath;
                sig.externalAlphaFile = fingerprintFile(req.externalAlphaPath);
            }
            sig.preserveCutoutMipCoverage =
                (sig.useExternalAlpha || req.colorKey.enabled) && req.preserveCutoutMipCoverage;
            if (sig.preserveCutoutMipCoverage) {
                sig.cutoutAlphaRefBits = canonicalFloatBits(req.cutoutAlphaReference);
            }
        }
        return sig;
    }

    ComRef<ID3D11Device> device_;
    std::unordered_map<std::uint32_t, CachedEntry> textures_;
};

// Submits all placed model batches matching filter through either D3D11Renderer or
// ProductionD3D11Submitter. Skips unbound/missing-SRV batches only when allowSkipMissingSrv
// is true; otherwise returns E_INVALIDARG before drawing the offending batch.
template <class SubmitterT>
inline HRESULT submitPlacedModelPass(SubmitterT& submitter,
                                     const OffscreenPassTarget& target,
                                     const PlacedModelScene& scene,
                                     const PlacedModelGpuCache& gpuCache,
                                     ModelPassFilter filter = ModelPassFilter::All,
                                     PlacedModelSubmitStats* outStats = nullptr,
                                     bool allowSkipMissingSrv = true) noexcept {
    if (outStats) {
        *outStats = PlacedModelSubmitStats{};
    }
    if (!detail::placed_models::isValidPassFilter(filter)) {
        return E_INVALIDARG;
    }

    for (const PlacedModelBatch& pmb : scene.batches) {
        if (!detail::placed_models::matchesPassFilter(pmb.pass, filter)) {
            continue;
        }
        if (!pmb.batch.texture.bound) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedUnbound;
                continue;
            }
            return E_INVALIDARG;
        }
        ID3D11ShaderResourceView* srv = gpuCache.findSrv(pmb.batch.texture.id);
        if (!srv) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedMissingSrv;
                continue;
            }
            return E_INVALIDARG;
        }
        const BlendMode blendMode =
            pmb.usesAdditiveBlend ? BlendMode::Additive : BlendMode::Standard;
        const HRESULT hr = submitter.submitBatch(target, pmb.batch, srv, blendMode);
        if (FAILED(hr)) {
            return hr;
        }
        if (outStats) {
            ++outStats->batchesSubmitted;
            if (pmb.usesAdditiveBlend) {
                ++outStats->batchesSubmittedAdditive;
            }
            outStats->trianglesSubmitted += pmb.batch.indices.size() / 3u;
        }
    }
    return S_OK;
}

// Submits only the frustum-visible placed model batches matching filter from an updated
// PlacedModelVisibilityCache through either D3D11Renderer or ProductionD3D11Submitter.
template <class SubmitterT>
inline HRESULT submitCulledPlacedModelPass(SubmitterT& submitter,
                                           const OffscreenPassTarget& target,
                                           const PlacedModelVisibilityCache& cache,
                                           const PlacedModelGpuCache& gpuCache,
                                           ModelPassFilter filter = ModelPassFilter::All,
                                           PlacedModelSubmitStats* outStats = nullptr,
                                           bool allowSkipMissingSrv = true) noexcept {
    if (outStats) {
        *outStats = PlacedModelSubmitStats{};
    }
    if (!detail::placed_models::isValidPassFilter(filter)) {
        return E_INVALIDARG;
    }

    HRESULT resultHr = S_OK;
    cache.forEachVisibleBatchWhile(filter, [&](const PlacedModelBatch& pmb) noexcept -> bool {
        if (!pmb.batch.texture.bound) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedUnbound;
                return true;
            }
            resultHr = E_INVALIDARG;
            return false;
        }
        ID3D11ShaderResourceView* srv = gpuCache.findSrv(pmb.batch.texture.id);
        if (!srv) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedMissingSrv;
                return true;
            }
            resultHr = E_INVALIDARG;
            return false;
        }
        const BlendMode blendMode =
            pmb.usesAdditiveBlend ? BlendMode::Additive : BlendMode::Standard;
        const HRESULT hr = submitter.submitBatch(target, pmb.batch, srv, blendMode);
        if (FAILED(hr)) {
            resultHr = hr;
            return false;
        }
        if (outStats) {
            ++outStats->batchesSubmitted;
            if (pmb.usesAdditiveBlend) {
                ++outStats->batchesSubmittedAdditive;
            }
            outStats->trianglesSubmitted += pmb.batch.indices.size() / 3u;
        }
        return true;
    });
    return resultHr;
}

} // namespace d3d11
#endif // PP_PLACED_MODELS_HAS_D3D11

} // namespace pp
