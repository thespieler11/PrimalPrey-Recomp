#if !defined(_WIN32) || !defined(_WIN64)
#error "PreyZoneCapture requires 64-bit Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <objbase.h>
#include <wincodec.h>

// <winuser.h> (via <windows.h>) defines DrawState as DrawStateA/DrawStateW,
// which collides with pp::DrawState in core/scene.hpp and mangles
// pp::validateDrawState(const pp::DrawState&) into an unresolved symbol.
#ifdef DrawState
#undef DrawState
#endif

#include "assets.hpp"
#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/catalog.hpp"
#include "core/materials.hpp"
#include "core/scene.hpp"
#include "core/stex.hpp"
#include "core/stock_fog.hpp"
#include "core/texture_upload.hpp"
#include "core/dino_placements.hpp"
#include "core/hunt.hpp"
#include "core/sss.hpp"
#include "core/vegetation.hpp"
#include "core/zone.hpp"
#include "core/zone_placements.hpp"
#include "core/zone_walk.hpp"
#include "input/walk_controller.hpp"
#include "renderer/d3d11.hpp"
#include "renderer/external_images.hpp"
#include "renderer/mesh_boundary.hpp"
#include "renderer/open_wall.hpp"
#include "renderer/placed_models.hpp"
#include "renderer/actor_playback.hpp"
#include "renderer/sky_faces.hpp"
#include "renderer/still_boundary.hpp"
#include "renderer/terrain_tint.hpp"
#include "renderer/texture_upload.hpp"
#include "fly_window.hpp"
#include "renderer/walk_device.hpp"
#include "renderer/walk_runtime.hpp"
#include "renderer/field_bridge.hpp"
#include "renderer/xaudio2_backend.hpp"
#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <new>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using pp::d3d11::ComRef;

constexpr std::uint32_t kDefaultWidth = 1280u;
constexpr std::uint32_t kDefaultHeight = 720u;
constexpr std::uint32_t kMinDimension = 64u;
constexpr std::uint32_t kMaxDimension = 4096u;
constexpr std::uint32_t kDiagnosticTextureId = 0xFFFFFFFFu;
constexpr double kPi = 3.14159265358979323846;

// Explicitly illustrative, scale-relative daylight fog and sky palette for offline static
// PNG composition in --fog-view modes (approximations only; not authentic game fog or walls).
constexpr std::array<float, 3> kIllustrativeFogColor{0.80f, 0.86f, 0.92f};
constexpr std::array<float, 3> kIllustrativeSkyZenith{0.34f, 0.58f, 0.88f};
// Narrow near-distance perimeter fade floor for both --fog-view modes so inward foreground
// stays visible while PSBoundaryScene widens the perimeter fade continuously with camera depth
// on distant hills, preserving the opaque boundary perimeter, camera, and distance fog ranges.
constexpr double kIllustrativeWallFadeRatio = 0.01;
// Preserve the wider framing fade ratio for offline camera placement/scoring so narrowing
// kIllustrativeWallFadeRatio for still rendering keeps original camera framing unchanged.
constexpr double kIllustrativeFramingWallFadeRatio = 0.20;
constexpr double kIllustrativeViewBlendRatio = 0.55;
constexpr double kIllustrativeOrigStartRatio = 0.08;
constexpr double kIllustrativeOrigEndRatio = 0.42;
constexpr double kIllustrativeOrigFarRatio = 0.68;
// PLACEHOLDER: pending PrimalPrey.exe parity
// Offline/live camera FOV and framing constants below are temporary native
// parameters (Docs/native/CAMERA.md). Verified 1.0.0.1 optics cover Hunt
// far-clip formula (Hunt_SizeBuffers 0x004F34BC..0x004F3533) and STEX TOD fog
// ranges (0x004F8890, 0x0050CE70), not player FOV or pitch limits.
constexpr double kFogViewFovYDeg = 55.0;
constexpr double kInteriorPitchDownDeg = 4.0;
constexpr double kEdgePitchDownDeg = 10.0;
constexpr double kMaxCliPitchDeg = 89.0;
constexpr double kEdgeObliqueYawDeg = 78.0;
constexpr double kMinUsableHorizonY = 0.15;
constexpr double kMaxUsableHorizonY = 0.85;
// Modest soft-shoulder daylight lift applied to STX albedo in --fog-view modes only
// (preserves black/white endpoints, fog policy, sky, and ordinary overview rendering).
constexpr float kFogViewTextureLiftGain = 1.85f;

// Evidence-backed Primal Prey 1.0.0.1 stock Hunt fog / far-clip inputs wired via
// core/stock_fog.hpp (Docs/native/RENDER-SPEC.md, 2165/2168-70/2172/2181/2184-86/2189-90-x64-trace.out):
//   - Verified: pp::kStockWorldScale (16.0f, 0x005C2A18), Hunt_SizeBuffers far-clip formula
//     (0x004F34BC..0x004F3533: span = 20 + trunc((30 * gfx_landpop) / 255), far = _ftol(mid *
//     0x3F666666); 0 clamp/branch insns across config atoi 0x0052407C -> SGraphicsData[+0x2C] ->
//     SGameConfig 0x005263B0 -> SGraphicsData::vtbl+0x14 0x00525F81 -> HuntSetup[+0x04] ->
//     InitSession 0x004DC36F -> Hunt_SizeBuffers 0x004F34BC..0x004F3687),
//     pp::kStockUiHighLandpop (18, 0x004475F0 via 0x0044759D(1) for UI 0x942 HIGH -> span = 22,
//     far = 1267 scaled = 79.1875 raw), pp::kStockUiLowLandpop (8, 0x004475D0 via 0x0044759D(0)
//     for UI 0x943 LOW -> span = 20, far = 1151 scaled = 71.9375 raw),
//     pp::kStockConfigDefaultLandpop (25, 0x004803A9 -> span = 22, far = 1267 scaled = 79.1875 raw),
//     pp::kStockHuntFullByteLandpop (255 full-byte formula endpoint -> span = 50, far = 2879 scaled
//     = 179.9375 raw), pp::kStockConfigDefaultTodGate (2, 0x004803DB -> +0x422C),
//     pp::kStockConfigDefaultFogGate (true, 0x00480453 -> +0x425C),
//     pp::kStockCluster5DefaultColorScale ({1, 1, 1}, Hunt_Init 0x004F587C..0x004F58B9 /
//     SSMV_Init 0x0050D3F2..0x0050D409 -> +0x268..+0x270), Cluster 2 initial FogColorMult
//     (Hunt_Init 0x004F372C/0x004F3782 -> 0x004F3856..0x004F3875: +0x4840 = 0, +0x4844..+0x484C =
//     {1, 1, 1}), and kStockParserCtorFogStartScale (1.0f, SD3D6Parser ctor 0x004DB886
//     edi=0x3F800000 -> 0x004DBBE0 +0x4850; 0x004E0930 has 0 direct or 1-arg vtable callers).
//   - Explicitly UNVERIFIED inputs (logged on stdout, never silently claimed verified):
//     * kStockOfflineCaptureTodSeconds = 43200 (12:00:00 noon, matching Missions.sss "12:00"
//       and zone daytime slot 00 [390..1050] min; no live mission clock).
//     * TXT-RSFog exact enable dword ebx load upstream of 0x0052DE00 ([mat+0x4CC]; 2189 began
//       mid-function at 0x0052DE00 where ebx is already live; nonzero-vs-0 semantics verified).
//     * Interior custom_range derivation: default/high and low derive directly from verified
//       1.0.0.1 SLayoutOptions UI View Distance HIGH (0x942, 0x0044759D(1) -> 0x004475F0:
//       gfx_landpop=18 -> span=22, far=1267 scaled = 79.1875 raw; also SGraphicsData ctor
//       0x0052427D=20 and HuntSetup ctor 0x004803A9=25) and LOW (0x943, 0x0044759D(0) ->
//       0x004475D0: gfx_landpop=8 -> span=20, far=1151 scaled = 71.9375 raw) combined with
//       verified STEX TOD FOG-RangeNear/FOG-RangeFar (0x004F8890, 0x0050CE70), clamped via
//       pp::clampBoundaryFogRange (core/boundary_fog.hpp) so fogEnd <= farClip. Explicit user
//       custom distance (plus half/double of UI HIGH far) is a non-stock production interior
//       extension (1.0.0.1 UI has only binary High/Low, though config gfx_landpop transfer
//       0x0052407C..0x004F3687 is unclamped) scaling the clamped UI HIGH baseline proportionally
//       while preserving the mandatory clamped UI HIGH wall range at boundary contact.
//     * blend_width, wall_fade_width, and sky_zenith_rgb (illustrative offline parameters;
//       interior and wall both use verified STEX TOD for fog_rgb).
//     * Offline camera eye_offset (scale-relative heuristic + forward slope-clearance lift),
//       zero-radius mesh wall contact (horizontal code=0x02 collision enforcement and player
//       standoff radius unverified in 1.0.0.1), and offline camera optics (kFogViewFovYDeg=55,
//       heuristic nearPlane, pitch_down_deg).
constexpr std::int32_t kStockOfflineCaptureTodSeconds = 12 * 3600;
constexpr std::int32_t kStockOfflineDawnTargetSeconds = 6 * 3600;
constexpr std::int32_t kMaxCliFogSeconds = pp::kStockSecondsPerDay - 1;
constexpr float kStockParserCtorFogStartScale = 1.0f;
// Opt-in additive far-clip seam guard parameters for --fog-view guarded only (non-stock;
// activates strictly when stock farClip < fogEnd while keeping stock STEX linear fog parameters,
// stock UI HIGH farClip, open-wall camera pose, and custom interior range unchanged).
constexpr float kGuardedFarClipFadeBandFraction = 0.20f;
constexpr float kGuardedFarClipMarginFraction = 0.02f;

enum class FogViewMode : std::uint8_t {
    None = 0,
    Interior = 1,
    Edge = 2,
    Open = 3,
    Dawn = 4,
    DawnInside = 5,
    Guarded = 6,
    Matched = 7,
};

enum class StockTodPolicy : std::uint8_t {
    OfflineNoon = 0,
    OfflineDawn = 1,
};

enum class CustomFogRangePreset : std::uint8_t {
    High = 0,
    Low = 1,
    Half = 2,
    Double = 3,
    UserDistance = 4,
};

struct CustomFogRangeSpec {
    CustomFogRangePreset preset = CustomFogRangePreset::High;
    std::optional<float> userDistanceRaw;
};

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct Color3f {
    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
};

struct CliOptions {
    fs::path zonePath;
    fs::path stxDir;
    fs::path catalogPath;
    fs::path outputPngPath;
    std::optional<fs::path> scopePath;
    std::optional<fs::path> modelsDir;
    std::optional<fs::path> imagesDir;
    std::optional<fs::path> scriptsDir;
    std::optional<std::string> missionName;
    std::optional<std::uint32_t> huntSeed;
    std::optional<int> huntNeedIndex;
    FogViewMode fogView = FogViewMode::None;
    std::optional<std::int32_t> fogSeconds;
    std::optional<CustomFogRangeSpec> fogRange;
    std::optional<std::uint32_t> fogInsetPercent;
    std::optional<double> pitchDeg;
    std::uint32_t width = kDefaultWidth;
    std::uint32_t height = kDefaultHeight;
    bool flyMode = false;
    bool walkMode = false;
    bool audioDistanceCull = false;
    bool footstepAudio = false;
    bool binoculars = false;
    bool nightVision = false;
    std::optional<double> walkSeconds;
    std::optional<double> animationTime;
};

struct StxCorpusEntry {
    std::uint32_t assetId = 0;
    fs::path filePath;
    std::string filename;
    std::string indexLabel;
    bool hadNumericPrefix = false;
};

struct StxCorpus {
    pp::MaterialIndex index;
    std::vector<StxCorpusEntry> entries;
    std::unordered_map<std::uint32_t, std::size_t> idToEntry;
    std::size_t prefixedCount = 0;
    std::size_t skippedInvalidLabel = 0;
};

struct ScopedStxCorpus {
    bool active = false;
    pp::MaterialIndex index;
    std::set<std::uint32_t> assetIds;
    std::size_t fileCount = 0;
};

enum class StxCandidateStatus : std::uint8_t {
    Resolved,
    Ambiguous,
    NotFound,
};

struct StxCandidateResult {
    StxCandidateStatus status = StxCandidateStatus::NotFound;
    std::optional<std::uint32_t> assetId;
    bool swappedImageExtension = false;
    std::string matchedQuery;
};

struct Kind24Item {
    pp::CatalogId catalogId = 0;
    bool isGroundTexture = false;
    std::vector<std::string> childStrings;
    std::optional<std::string> compositeFullKey;
    std::optional<std::string> compositeTwoPartKey;
    std::optional<std::uint32_t> resolvedAssetId;
    bool ambiguousStx = false;
    std::optional<std::uint32_t> scopedAssetId;
};

enum class SlotResolutionKind : std::uint8_t {
    DirectMaterial,
    CatalogCompositeFull,
    CatalogCompositeTwoPart,
    UnresolvedNotInCatalog,
    UnresolvedAmbiguousCatalog,
    UnresolvedCatalogStxMissing,
    UnresolvedCatalogStxAmbiguous,
    UnresolvedStxUploadFailed,
};

struct SlotResolution {
    std::size_t zoneIndex = 0;
    std::string zoneName;
    SlotResolutionKind kind = SlotResolutionKind::UnresolvedNotInCatalog;
    std::optional<pp::CatalogId> matchedCatalogId;
    std::optional<std::uint32_t> assetId;
    std::string matchedStxFilename;
    std::string detail;
    bool resolvedViaScope = false;
    bool gpuBound = false;
    bool usedBaseOnlyFallback = false;
    std::uint32_t uploadedMipCount = 0;
    std::string stexFormat;
};

struct UploadedStxGpu {
    bool ok = false;
    ComRef<ID3D11ShaderResourceView> srv;
    bool usedBaseOnlyFallback = false;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::uint32_t mipCount = 0;
    std::string formatString;
    std::string errorDetail;
};

struct TerrainBounds {
    bool valid = false;
    Vec3d minP{};
    Vec3d maxP{};
    std::size_t usedVertexCount = 0;
    std::vector<pp::Point> usedPoints;
};

struct RenderMetrics {
    std::uint64_t totalPixels = 0;
    std::uint64_t coveredPixels = 0;
    bool usedDepthCoverage = false;
    double coveragePercent = 0.0;
    bool hasFogVisibilityMetrics = false;
    bool hasDepthFogMetrics = false;
    std::uint64_t nonOpaqueCoveredPixels = 0;
    std::uint64_t visibleVis10Pixels = 0;
    std::uint64_t opaqueFogCoveredPixels = 0;
    std::uint64_t colorDistinctPixels = 0;
    double nonOpaqueCoveragePercent = 0.0;
    double visibleVis10CoveragePercent = 0.0;
    double opaqueFogCoveragePercent = 0.0;
    double colorDistinctCoveragePercent = 0.0;
    double meanLumaAll = 0.0;
    double meanLumaTerrain = 0.0;
    double minLumaTerrain = 0.0;
    double maxLumaTerrain = 0.0;
};

struct ComScope {
    bool active = false;

    HRESULT initialize() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            active = true;
        }
        return hr;
    }

    ~ComScope() noexcept {
        if (active) {
            CoUninitialize();
        }
    }
};

class MappedSurfaceGuard {
public:
    MappedSurfaceGuard() noexcept = default;
    MappedSurfaceGuard(ID3D11DeviceContext* context,
                       ID3D11Resource* resource,
                       UINT subresource) noexcept
        : context_(context), resource_(resource), subresource_(subresource),
          mapped_(context != nullptr && resource != nullptr) {}
    ~MappedSurfaceGuard() noexcept { unmap(); }

    MappedSurfaceGuard(const MappedSurfaceGuard&) = delete;
    MappedSurfaceGuard& operator=(const MappedSurfaceGuard&) = delete;
    MappedSurfaceGuard(MappedSurfaceGuard&&) = delete;
    MappedSurfaceGuard& operator=(MappedSurfaceGuard&&) = delete;

    void attach(ID3D11DeviceContext* context,
                ID3D11Resource* resource,
                UINT subresource) noexcept {
        unmap();
        context_ = context;
        resource_ = resource;
        subresource_ = subresource;
        mapped_ = (context_ != nullptr && resource_ != nullptr);
    }

    void unmap() noexcept {
        if (mapped_ && context_ && resource_) {
            context_->Unmap(resource_, subresource_);
        }
        mapped_ = false;
        context_ = nullptr;
        resource_ = nullptr;
        subresource_ = 0u;
    }

private:
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11Resource* resource_ = nullptr;
    UINT subresource_ = 0u;
    bool mapped_ = false;
};

char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool isAsciiControl(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return u < 0x20u || u == 0x7Fu;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(asciiLower(c));
    }
    return out;
}

bool endsWithAscii(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.substr(s.size() - suffix.size()) == suffix;
}

bool hasFourDigitPrefix(std::string_view name) noexcept {
    return name.size() > 5u &&
           isAsciiDigit(name[0]) &&
           isAsciiDigit(name[1]) &&
           isAsciiDigit(name[2]) &&
           isAsciiDigit(name[3]) &&
           name[4] == '-';
}

bool isValidCatalogText(std::string_view s) noexcept {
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

std::optional<std::string> normalizeExactCasefold(std::string_view raw) {
    if (raw.empty() || !isValidCatalogText(raw)) {
        return std::nullopt;
    }
    bool allSpaces = true;
    for (char c : raw) {
        if (c != ' ') {
            allSpaces = false;
            break;
        }
    }
    if (allSpaces) {
        return std::nullopt;
    }
    return toLowerAscii(raw);
}

float clamp01(float v) noexcept {
    if (v < 0.f) return 0.f;
    if (v > 1.f) return 1.f;
    return v;
}

float smoothstep(float edge0, float edge1, float x) noexcept {
    if (edge1 <= edge0) {
        return x >= edge1 ? 1.f : 0.f;
    }
    const float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.f - 2.f * t);
}

Color3f lerpColor(Color3f a, Color3f b, float t) noexcept {
    const float u = clamp01(t);
    return Color3f{
        a.r + (b.r - a.r) * u,
        a.g + (b.g - a.g) * u,
        a.b + (b.b - a.b) * u,
    };
}

std::uint8_t floatToByte(float v) noexcept {
    const float clamped = clamp01(v);
    const int iv = static_cast<int>(std::lround(clamped * 255.f));
    if (iv < 0) return 0u;
    if (iv > 255) return 255u;
    return static_cast<std::uint8_t>(iv);
}

double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

Vec3d normalize3(Vec3d v, Vec3d fallback) noexcept {
    const double lenSq = dot3(v, v);
    if (!std::isfinite(lenSq) || lenSq <= 1e-24) {
        return fallback;
    }
    const double len = std::sqrt(lenSq);
    if (!std::isfinite(len) || len <= 1e-12) {
        return fallback;
    }
    return Vec3d{v.x / len, v.y / len, v.z / len};
}

const char* slotKindLabel(SlotResolutionKind kind) noexcept {
    switch (kind) {
        case SlotResolutionKind::DirectMaterial:
            return "direct_stx";
        case SlotResolutionKind::CatalogCompositeFull:
            return "catalog_composite_full";
        case SlotResolutionKind::CatalogCompositeTwoPart:
            return "catalog_composite_two_part";
        case SlotResolutionKind::UnresolvedNotInCatalog:
            return "unresolved_not_in_catalog";
        case SlotResolutionKind::UnresolvedAmbiguousCatalog:
            return "unresolved_ambiguous_catalog";
        case SlotResolutionKind::UnresolvedCatalogStxMissing:
            return "unresolved_stx_missing";
        case SlotResolutionKind::UnresolvedCatalogStxAmbiguous:
            return "unresolved_stx_ambiguous";
        case SlotResolutionKind::UnresolvedStxUploadFailed:
            return "unresolved_stx_upload_failed";
    }
    return "unresolved";
}

bool isResolvedKind(SlotResolutionKind kind) noexcept {
    return kind == SlotResolutionKind::DirectMaterial ||
           kind == SlotResolutionKind::CatalogCompositeFull ||
           kind == SlotResolutionKind::CatalogCompositeTwoPart;
}

const char* featureLevelLabel(D3D_FEATURE_LEVEL level) noexcept {
    switch (level) {
        case D3D_FEATURE_LEVEL_11_1: return "11.1";
        case D3D_FEATURE_LEVEL_11_0: return "11.0";
        default: return "other";
    }
}

const char* fogViewModeLabel(FogViewMode mode) noexcept {
    switch (mode) {
        case FogViewMode::Interior: return "interior";
        case FogViewMode::Edge: return "edge";
        case FogViewMode::Open: return "open";
        case FogViewMode::Dawn: return "dawn";
        case FogViewMode::DawnInside: return "dawninside";
        case FogViewMode::Guarded: return "guarded";
        case FogViewMode::Matched: return "matched";
        case FogViewMode::None: return "overview";
    }
    return "overview";
}

bool isInteriorFogView(FogViewMode mode) noexcept {
    return mode == FogViewMode::Interior ||
           mode == FogViewMode::DawnInside ||
           mode == FogViewMode::Matched;
}

bool isOpenFogView(FogViewMode mode) noexcept {
    return mode == FogViewMode::Open || mode == FogViewMode::Dawn || mode == FogViewMode::Guarded;
}

bool usesOpenWallSelection(FogViewMode mode) noexcept {
    return isOpenFogView(mode) || mode == FogViewMode::Matched;
}

bool isWallContactFogView(FogViewMode mode) noexcept {
    return mode == FogViewMode::Edge || isOpenFogView(mode);
}

bool isDawnFogView(FogViewMode mode) noexcept {
    return mode == FogViewMode::Dawn || mode == FogViewMode::DawnInside;
}

bool isGuardedFogView(FogViewMode mode) noexcept {
    return mode == FogViewMode::Guarded;
}

const char* customFogRangePresetLabel(CustomFogRangePreset preset) noexcept {
    switch (preset) {
        case CustomFogRangePreset::High: return "high";
        case CustomFogRangePreset::Low: return "low";
        case CustomFogRangePreset::Half: return "half";
        case CustomFogRangePreset::Double: return "double";
        case CustomFogRangePreset::UserDistance: return "custom_distance";
    }
    return "high";
}

std::string formatTodSeconds(std::int32_t todSeconds) {
    const std::int32_t clamped = std::max(0, std::min(pp::kStockSecondsPerDay, todSeconds));
    const std::int32_t hh = clamped / 3600;
    const std::int32_t mm = (clamped % 3600) / 60;
    const std::int32_t ss = clamped % 60;
    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(2) << hh << ":"
        << std::setw(2) << mm << ":"
        << std::setw(2) << ss;
    return oss.str();
}

const char* boundaryRegionLabel(pp::BoundaryRegion region) noexcept {
    switch (region) {
        case pp::BoundaryRegion::Exterior: return "exterior";
        case pp::BoundaryRegion::Boundary: return "boundary";
        case pp::BoundaryRegion::Interior: return "interior";
    }
    return "exterior";
}

void printUsage(const char* prog) {
    std::cerr << "Usage: " << (prog ? prog : "PreyZoneCapture")
              << " <zone_file> <stx_folder> <dino_cat> [<output_png>]"
              << " [--fly | --walk | --walk-seconds <seconds>]"
              << " [--audio-cull] [--footstep-audio] [--binoculars] [--night-vision]"
              << " [--width <64..4096>] [--height <64..4096>] [--scope <file>]"
              << " [--models <dir>] [--images <root>]"
              << " [--scripts <dir> --mission <MissionNN> --seed <uint32> [--need <1..N>]]"
              << " [--animation-time <seconds>]"
              << " [--fog-view interior|edge|open|matched|guarded|dawn|dawninside]"
              << " [--fog-seconds <0..86399>]"
              << " [--fog-range high|low|half|double|<raw_distance>]"
              << " [--fog-inset 1|25|50|75]"
              << " [--pitch-deg <-89..89>]\n";
}

bool parseUint32Arg(const char* text, std::uint32_t& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    const std::string_view sv(text);
    std::uint64_t val = 0u;
    if (sv.size() > 2u && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
        for (std::size_t i = 2u; i < sv.size(); ++i) {
            const char c = sv[i];
            std::uint64_t digit = 0u;
            if (c >= '0' && c <= '9') {
                digit = static_cast<std::uint64_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<std::uint64_t>(10 + (c - 'a'));
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<std::uint64_t>(10 + (c - 'A'));
            } else {
                return false;
            }
            if (val > (0xFFFFFFFFull - digit) / 16ull) {
                return false;
            }
            val = val * 16ull + digit;
        }
        out = static_cast<std::uint32_t>(val);
        return true;
    }
    for (char c : sv) {
        if (!isAsciiDigit(c)) {
            return false;
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (val > (0xFFFFFFFFull - digit) / 10ull) {
            return false;
        }
        val = val * 10ull + digit;
    }
    out = static_cast<std::uint32_t>(val);
    return true;
}

bool parseHuntNeedArg(const char* text, int& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    std::uint32_t val = 0u;
    for (const char* p = text; *p != '\0'; ++p) {
        if (!isAsciiDigit(*p)) {
            return false;
        }
        const std::uint32_t digit = static_cast<std::uint32_t>(*p - '0');
        if (val > (1000u - digit) / 10u) {
            return false;
        }
        val = val * 10u + digit;
    }
    if (val < 1u || val > 1000u) {
        return false;
    }
    out = static_cast<int>(val);
    return true;
}

bool parseDimensionArg(const char* text, std::uint32_t& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    const unsigned long val = std::strtoul(text, &end, 10);
    if (!end || *end != '\0' || val < kMinDimension || val > kMaxDimension) {
        return false;
    }
    out = static_cast<std::uint32_t>(val);
    return true;
}

bool parseFogSecondsArg(const char* text, std::int32_t& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    constexpr std::uint32_t kMaxVal = static_cast<std::uint32_t>(kMaxCliFogSeconds);
    std::uint32_t val = 0u;
    for (const char* p = text; *p != '\0'; ++p) {
        if (!isAsciiDigit(*p)) {
            return false;
        }
        const std::uint32_t digit = static_cast<std::uint32_t>(*p - '0');
        if (val > (kMaxVal - digit) / 10u) {
            return false;
        }
        val = val * 10u + digit;
    }
    out = static_cast<std::int32_t>(val);
    return true;
}

bool parsePositiveFloat32Arg(const char* text, float& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    const std::string_view sv(text);
    bool sawDigit = false;
    bool sawDot = false;
    for (char ch : sv) {
        if (isAsciiDigit(ch)) {
            sawDigit = true;
        } else if (ch == '.' && !sawDot) {
            sawDot = true;
        } else {
            return false;
        }
    }
    if (!sawDigit) {
        return false;
    }
    try {
        std::istringstream iss(std::string(sv.data(), sv.size()));
        iss.imbue(std::locale::classic());
        double parsed = 0.0;
        iss >> parsed;
        if (!iss || !iss.eof() || !std::isfinite(parsed) || !(parsed > 0.0)) {
            return false;
        }
        const float value = static_cast<float>(parsed);
        if (!std::isfinite(value) || !(value > 0.f)) {
            return false;
        }
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

bool parseNonNegativeDoubleArg(const char* text, double& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    const std::string_view sv(text);
    bool sawDigit = false;
    bool sawDot = false;
    for (char ch : sv) {
        if (isAsciiDigit(ch)) {
            sawDigit = true;
        } else if (ch == '.' && !sawDot) {
            sawDot = true;
        } else {
            return false;
        }
    }
    if (!sawDigit) {
        return false;
    }
    try {
        std::istringstream iss(std::string(sv.data(), sv.size()));
        iss.imbue(std::locale::classic());
        double parsed = 0.0;
        iss >> parsed;
        if (!iss || !iss.eof() || !std::isfinite(parsed) || parsed < 0.0) {
            return false;
        }
        out = (parsed == 0.0) ? 0.0 : parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool parseWalkSecondsArg(const char* text, double& out) noexcept {
    double parsed = 0.0;
    if (!parseNonNegativeDoubleArg(text, parsed)) {
        return false;
    }
    if (!std::isfinite(parsed) || parsed < 0.0 || parsed > pp::kWalkMaxDeterministicSeconds) {
        return false;
    }
    out = (parsed == 0.0) ? 0.0 : parsed;
    return true;
}

bool parsePitchDegArg(const char* text, double& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    const std::string_view sv(text);
    std::size_t idx = 0u;
    if (sv[0] == '+' || sv[0] == '-') {
        idx = 1u;
    }
    if (idx >= sv.size()) {
        return false;
    }
    bool sawDigit = false;
    bool sawDot = false;
    for (std::size_t i = idx; i < sv.size(); ++i) {
        const char ch = sv[i];
        if (isAsciiDigit(ch)) {
            sawDigit = true;
        } else if (ch == '.' && !sawDot) {
            sawDot = true;
        } else {
            return false;
        }
    }
    if (!sawDigit) {
        return false;
    }
    try {
        const std::string_view parseView = (sv[0] == '+') ? sv.substr(1u) : sv;
        std::istringstream iss(std::string(parseView.data(), parseView.size()));
        iss.imbue(std::locale::classic());
        double parsed = 0.0;
        iss >> parsed;
        if (!iss || !iss.eof() || !std::isfinite(parsed) ||
            parsed < -kMaxCliPitchDeg || parsed > kMaxCliPitchDeg) {
            return false;
        }
        const double pitchRad = parsed * kPi / 180.0;
        const float pitchRadF = static_cast<float>(pitchRad);
        if (!std::isfinite(pitchRad) || !std::isfinite(pitchRadF) ||
            !(std::abs(static_cast<double>(pitchRadF)) < 0.5 * kPi)) {
            return false;
        }
        out = (parsed == 0.0) ? 0.0 : parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool parseFogRangeArg(const char* text, CustomFogRangeSpec& out) noexcept {
    if (!text || text[0] == '\0') {
        return false;
    }
    const std::string_view val(text);
    if (val == "high") {
        out = CustomFogRangeSpec{CustomFogRangePreset::High, std::nullopt};
        return true;
    }
    if (val == "low") {
        out = CustomFogRangeSpec{CustomFogRangePreset::Low, std::nullopt};
        return true;
    }
    if (val == "half") {
        out = CustomFogRangeSpec{CustomFogRangePreset::Half, std::nullopt};
        return true;
    }
    if (val == "double") {
        out = CustomFogRangeSpec{CustomFogRangePreset::Double, std::nullopt};
        return true;
    }
    float distRaw = 0.f;
    if (parsePositiveFloat32Arg(text, distRaw)) {
        out = CustomFogRangeSpec{CustomFogRangePreset::UserDistance, distRaw};
        return true;
    }
    return false;
}

bool parseCli(int argc, char** argv, CliOptions& opts) {
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--width") {
            if (i + 1 >= argc || !parseDimensionArg(argv[++i], opts.width)) {
                return false;
            }
        } else if (arg == "--height") {
            if (i + 1 >= argc || !parseDimensionArg(argv[++i], opts.height)) {
                return false;
            }
        } else if (arg == "--scope") {
            if (i + 1 >= argc || opts.scopePath.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val.empty()) {
                return false;
            }
            opts.scopePath = fs::path(std::string(val));
        } else if (arg == "--models") {
            if (i + 1 >= argc || opts.modelsDir.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val.empty()) {
                return false;
            }
            opts.modelsDir = fs::path(std::string(val));
        } else if (arg == "--images") {
            if (i + 1 >= argc || opts.imagesDir.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val.empty()) {
                return false;
            }
            opts.imagesDir = fs::path(std::string(val));
        } else if (arg == "--scripts") {
            if (i + 1 >= argc || opts.scriptsDir.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val.empty()) {
                return false;
            }
            opts.scriptsDir = fs::path(std::string(val));
        } else if (arg == "--mission") {
            if (i + 1 >= argc || opts.missionName.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val.empty() || !isValidCatalogText(val)) {
                return false;
            }
            opts.missionName = std::string(val);
        } else if (arg == "--seed") {
            if (i + 1 >= argc || opts.huntSeed.has_value()) {
                return false;
            }
            std::uint32_t parsedSeed = 0u;
            if (!parseUint32Arg(argv[++i], parsedSeed)) {
                return false;
            }
            opts.huntSeed = parsedSeed;
        } else if (arg == "--need") {
            if (i + 1 >= argc || opts.huntNeedIndex.has_value()) {
                return false;
            }
            int parsedNeed = 0;
            if (!parseHuntNeedArg(argv[++i], parsedNeed)) {
                return false;
            }
            opts.huntNeedIndex = parsedNeed;
        } else if (arg == "--fog-view") {
            if (i + 1 >= argc || opts.fogView != FogViewMode::None) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val == "interior") {
                opts.fogView = FogViewMode::Interior;
            } else if (val == "edge") {
                opts.fogView = FogViewMode::Edge;
            } else if (val == "open") {
                opts.fogView = FogViewMode::Open;
            } else if (val == "matched") {
                opts.fogView = FogViewMode::Matched;
            } else if (val == "guarded") {
                opts.fogView = FogViewMode::Guarded;
            } else if (val == "dawn") {
                opts.fogView = FogViewMode::Dawn;
            } else if (val == "dawninside") {
                opts.fogView = FogViewMode::DawnInside;
            } else {
                return false;
            }
        } else if (arg == "--fog-seconds") {
            if (i + 1 >= argc || opts.fogSeconds.has_value()) {
                return false;
            }
            std::int32_t parsedSeconds = 0;
            if (!parseFogSecondsArg(argv[++i], parsedSeconds)) {
                return false;
            }
            opts.fogSeconds = parsedSeconds;
        } else if (arg == "--fog-range") {
            if (i + 1 >= argc || opts.fogRange.has_value()) {
                return false;
            }
            CustomFogRangeSpec parsedRange{};
            if (!parseFogRangeArg(argv[++i], parsedRange)) {
                return false;
            }
            opts.fogRange = parsedRange;
        } else if (arg == "--fog-inset") {
            if (i + 1 >= argc || opts.fogInsetPercent.has_value()) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val == "1") {
                opts.fogInsetPercent = 1u;
            } else if (val == "25") {
                opts.fogInsetPercent = 25u;
            } else if (val == "50") {
                opts.fogInsetPercent = 50u;
            } else if (val == "75") {
                opts.fogInsetPercent = 75u;
            } else {
                return false;
            }
        } else if (arg == "--pitch-deg") {
            if (i + 1 >= argc || opts.pitchDeg.has_value()) {
                return false;
            }
            double parsedPitchDeg = 0.0;
            if (!parsePitchDegArg(argv[++i], parsedPitchDeg)) {
                return false;
            }
            opts.pitchDeg = parsedPitchDeg;
        } else if (arg == "--fly") {
            if (opts.flyMode) {
                return false;
            }
            opts.flyMode = true;
        } else if (arg == "--walk") {
            if (opts.walkMode) {
                return false;
            }
            opts.walkMode = true;
        } else if (arg == "--audio-cull") {
            opts.audioDistanceCull = true;
        } else if (arg == "--footstep-audio") {
            opts.footstepAudio = true;
        } else if (arg == "--binoculars") {
            opts.binoculars = true;
        } else if (arg == "--night-vision") {
            opts.nightVision = true;
        } else if (arg == "--walk-seconds") {
            if (i + 1 >= argc || opts.walkSeconds.has_value()) {
                return false;
            }
            double parsedWalkSeconds = 0.0;
            if (!parseWalkSecondsArg(argv[++i], parsedWalkSeconds)) {
                return false;
            }
            opts.walkSeconds = parsedWalkSeconds;
        } else if (arg == "--animation-time") {
            if (i + 1 >= argc || opts.animationTime.has_value()) {
                return false;
            }
            double parsedSeconds = 0.0;
            if (!parseNonNegativeDoubleArg(argv[++i], parsedSeconds)) {
                return false;
            }
            opts.animationTime = parsedSeconds;
        } else if (arg == "--help" || arg == "-h") {
            return false;
        } else if (!arg.empty() && arg[0] == '-') {
            return false;
        } else {
            positional.emplace_back(arg);
        }
    }
    const int cameraModeCount =
        (opts.flyMode ? 1 : 0) +
        (opts.walkMode ? 1 : 0) +
        (opts.walkSeconds.has_value() ? 1 : 0);
    if (cameraModeCount > 1) {
        return false;
    }
    const bool allowDynamicFogOptions =
        opts.flyMode || opts.walkMode || opts.walkSeconds.has_value();
    if (opts.fogSeconds.has_value() &&
        !allowDynamicFogOptions &&
        opts.fogView != FogViewMode::Open &&
        opts.fogView != FogViewMode::Matched) {
        return false;
    }
    if (opts.fogRange.has_value() &&
        !allowDynamicFogOptions &&
        opts.fogView == FogViewMode::None) {
        return false;
    }
    if (opts.fogInsetPercent.has_value() &&
        (opts.walkMode || opts.walkSeconds.has_value() || opts.fogView != FogViewMode::Matched)) {
        return false;
    }
    if (opts.pitchDeg.has_value()) {
        const bool pitchAllowedInWalkOffscreen =
            opts.walkSeconds.has_value() &&
            (opts.fogView == FogViewMode::None || opts.fogView == FogViewMode::Interior);
        const bool pitchAllowedInInteriorStill =
            !opts.flyMode && !opts.walkMode && !opts.walkSeconds.has_value() &&
            opts.fogView == FogViewMode::Interior;
        if (!pitchAllowedInWalkOffscreen && !pitchAllowedInInteriorStill) {
            return false;
        }
    }
    const bool anyHuntArg =
        opts.scriptsDir.has_value() ||
        opts.missionName.has_value() ||
        opts.huntSeed.has_value() ||
        opts.huntNeedIndex.has_value();
    if (anyHuntArg) {
        if (!opts.scriptsDir.has_value() ||
            !opts.missionName.has_value() ||
            !opts.huntSeed.has_value() ||
            !opts.modelsDir.has_value()) {
            std::cerr << "PreyZoneCapture error: hunt spawning requires --models <dir> "
                      << "--scripts <dir> --mission <MissionNN> --seed <uint32> together\n";
            return false;
        }
    }
    if (opts.flyMode || opts.walkMode) {
        if (positional.size() != 3u && positional.size() != 4u) {
            return false;
        }
    } else if (positional.size() != 4u) {
        return false;
    }
    opts.zonePath = fs::path(positional[0]);
    opts.stxDir = fs::path(positional[1]);
    opts.catalogPath = fs::path(positional[2]);
    if (positional.size() == 4u) {
        opts.outputPngPath = fs::path(positional[3]);
    }
    return true;
}

StxCorpus scanFlatStxFolder(const fs::path& stxDir) {
    std::error_code ec;
    pp::require(fs::exists(stxDir, ec) && !ec && fs::is_directory(stxDir, ec) && !ec,
                "STX directory does not exist or is not a directory");

    struct DiscoveredFile {
        fs::path path;
        std::string filename;
        std::string lowerFilename;
    };
    std::vector<DiscoveredFile> files;

    for (const auto& entry : fs::directory_iterator(stxDir, ec)) {
        if (ec) {
            throw std::runtime_error("failed while enumerating STX directory");
        }
        std::error_code fileEc;
        if (!entry.is_regular_file(fileEc) || fileEc) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string lower = toLowerAscii(filename);
        if (!endsWithAscii(lower, ".stx")) {
            continue;
        }
        files.push_back(DiscoveredFile{entry.path(), filename, lower});
    }
    if (ec) {
        throw std::runtime_error("failed to read STX directory");
    }

    std::sort(files.begin(), files.end(), [](const DiscoveredFile& a, const DiscoveredFile& b) {
        if (a.lowerFilename != b.lowerFilename) {
            return a.lowerFilename < b.lowerFilename;
        }
        return a.filename < b.filename;
    });

    StxCorpus corpus{};
    corpus.entries.reserve(files.size());

    for (std::size_t i = 0u; i < files.size(); ++i) {
        const auto& file = files[i];
        const bool prefixed = hasFourDigitPrefix(file.filename);
        const std::string label = prefixed ? file.filename.substr(5u) : file.filename;
        const std::uint32_t assetId = static_cast<std::uint32_t>(i + 1u);
        try {
            corpus.index.add(assetId, label);
        } catch (const std::exception&) {
            ++corpus.skippedInvalidLabel;
            continue;
        }
        if (prefixed) {
            ++corpus.prefixedCount;
        }
        const std::size_t entryIdx = corpus.entries.size();
        corpus.idToEntry.emplace(assetId, entryIdx);
        corpus.entries.push_back(StxCorpusEntry{
            assetId,
            file.path,
            file.filename,
            label,
            prefixed,
        });
    }
    return corpus;
}

ScopedStxCorpus loadScopedStxCorpus(const fs::path& scopePath, const StxCorpus& corpus) {
    std::error_code ec;
    pp::require(fs::exists(scopePath, ec) && !ec &&
                fs::is_regular_file(scopePath, ec) && !ec,
                "scope file not found");

    std::ifstream in(scopePath, std::ios::binary);
    pp::require(static_cast<bool>(in), "failed to open scope file");

    std::unordered_map<std::string, std::size_t> filenameToEntry;
    filenameToEntry.reserve(corpus.entries.size());
    for (std::size_t i = 0u; i < corpus.entries.size(); ++i) {
        filenameToEntry.emplace(corpus.entries[i].filename, i);
    }

    ScopedStxCorpus scoped{};
    scoped.active = true;
    std::set<std::string> seenFilenames;

    std::string line;
    std::size_t lineNumber = 0u;
    while (std::getline(in, line, '\n')) {
        ++lineNumber;
        const bool hadLf = !in.eof();
        if (hadLf && !line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            throw std::runtime_error("empty line in scope file at line " +
                                     std::to_string(lineNumber));
        }

        for (char c : line) {
            const auto u = static_cast<unsigned char>(c);
            if (u < 0x20u || u > 0x7Eu) {
                throw std::runtime_error("non-ASCII or control character in scope file at line " +
                                         std::to_string(lineNumber));
            }
            if (c == '/' || c == '\\' || c == ':') {
                throw std::runtime_error("path syntax is not allowed in scope file at line " +
                                         std::to_string(lineNumber));
            }
        }
        if (line == "." || line == "..") {
            throw std::runtime_error("relative path entry is not allowed in scope file at line " +
                                     std::to_string(lineNumber));
        }
        if (!endsWithAscii(toLowerAscii(line), ".stx")) {
            throw std::runtime_error("scope file entry must end with .stx at line " +
                                     std::to_string(lineNumber));
        }

        const auto entryIt = filenameToEntry.find(line);
        if (entryIt == filenameToEntry.end()) {
            throw std::runtime_error("scope filename not present in enumerated STX folder at line " +
                                     std::to_string(lineNumber));
        }
        if (!seenFilenames.insert(line).second) {
            throw std::runtime_error("duplicate filename in scope file at line " +
                                     std::to_string(lineNumber));
        }

        const StxCorpusEntry& entry = corpus.entries[entryIt->second];
        scoped.index.add(entry.assetId, entry.indexLabel);
        scoped.assetIds.insert(entry.assetId);
        ++scoped.fileCount;
    }

    pp::require(!in.bad(), "failed while reading scope file");
    return scoped;
}

StxCandidateResult resolveStxCandidate(const pp::MaterialIndex& index, std::string_view rawRef) {
    pp::MaterialResolveOptions opts{};
    opts.allowUniqueBasename = true;
    opts.allowUnqualifiedStxExtension = true;

    const pp::MaterialResolution first = index.resolve(rawRef, opts);
    if (first.resolved()) {
        return StxCandidateResult{StxCandidateStatus::Resolved, first.textureId, false, std::string(rawRef)};
    }
    if (first.status == pp::MaterialResolutionStatus::AmbiguousExactLabel ||
        first.status == pp::MaterialResolutionStatus::AmbiguousBasename) {
        return StxCandidateResult{StxCandidateStatus::Ambiguous, std::nullopt, false, std::string(rawRef)};
    }
    if (first.status != pp::MaterialResolutionStatus::NotFound || first.normalizedBasename.empty()) {
        return StxCandidateResult{StxCandidateStatus::NotFound, std::nullopt, false, {}};
    }

    const std::string& base = first.normalizedBasename;
    if (!endsWithAscii(base, ".stx")) {
        if (base.find('.') == std::string::npos) {
            const pp::MaterialResolution byStem = index.resolve(base, opts);
            if (byStem.resolved()) {
                return StxCandidateResult{StxCandidateStatus::Resolved, byStem.textureId, false, base};
            }
            if (byStem.status == pp::MaterialResolutionStatus::AmbiguousExactLabel ||
                byStem.status == pp::MaterialResolutionStatus::AmbiguousBasename) {
                return StxCandidateResult{StxCandidateStatus::Ambiguous, std::nullopt, false, base};
            }
        } else {
            static constexpr std::array<std::string_view, 8> kSourceImageExts = {
                ".tga", ".bmp", ".pcx", ".dds", ".tif", ".tiff", ".png", ".jpg",
            };
            for (std::string_view ext : kSourceImageExts) {
                if (endsWithAscii(base, ext) && base.size() > ext.size()) {
                    const std::string swapped = base.substr(0u, base.size() - ext.size()) + ".stx";
                    const pp::MaterialResolution bySwap = index.resolve(swapped, opts);
                    if (bySwap.resolved()) {
                        return StxCandidateResult{StxCandidateStatus::Resolved, bySwap.textureId, true, swapped};
                    }
                    if (bySwap.status == pp::MaterialResolutionStatus::AmbiguousExactLabel ||
                        bySwap.status == pp::MaterialResolutionStatus::AmbiguousBasename) {
                        return StxCandidateResult{StxCandidateStatus::Ambiguous, std::nullopt, true, swapped};
                    }
                    break;
                }
            }
        }
    }

    return StxCandidateResult{StxCandidateStatus::NotFound, std::nullopt, false, {}};
}

std::vector<Kind24Item> extractKind24Items(const pp::Catalog& catalog,
                                           const pp::MaterialIndex& materialIndex,
                                           const ScopedStxCorpus& scopedCorpus,
                                           std::size_t& outTextureDataChildren) {
    outTextureDataChildren = 0u;
    std::vector<Kind24Item> items;

    for (const auto& kv : catalog.records) {
        const pp::CatalogId id = kv.first;
        const pp::CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 24u) {
            continue;
        }

        Kind24Item item{};
        item.catalogId = id;

        if (rec.strings.size() >= 2u &&
            !rec.strings[0].empty() &&
            !rec.strings[1].empty() &&
            isValidCatalogText(rec.strings[0]) &&
            isValidCatalogText(rec.strings[1])) {
            item.isGroundTexture = (toLowerAscii(rec.strings[0]) == "groundtexture");
            const std::string kindSuffix = "-" + std::to_string(rec.kind) + "-0";
            if (rec.strings.size() >= 3u && isValidCatalogText(rec.strings[2])) {
                item.compositeFullKey = toLowerAscii(
                    rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + kindSuffix);
                if (!rec.strings[2].empty()) {
                    item.compositeTwoPartKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + kindSuffix);
                }
            } else if (rec.strings.size() == 2u) {
                item.compositeFullKey = toLowerAscii(
                    rec.strings[0] + "-" + rec.strings[1] + "-" + kindSuffix);
            }
        }

        for (pp::CatalogId childId : rec.children) {
            const auto childIt = catalog.records.find(childId);
            if (childIt == catalog.records.end()) {
                continue;
            }
            const pp::CatalogRecord& child = childIt->second;
            if (child.className != "STextureData") {
                continue;
            }
            ++outTextureDataChildren;
            for (const std::string& s : child.strings) {
                item.childStrings.push_back(s);
            }
        }

        std::set<std::uint32_t> childIds;
        std::vector<StxCandidateResult> childResults;
        childResults.reserve(item.childStrings.size());
        bool anyChildAmbiguous = false;

        for (const std::string& childStr : item.childStrings) {
            const StxCandidateResult res = resolveStxCandidate(materialIndex, childStr);
            if (res.status == StxCandidateStatus::Resolved && res.assetId.has_value()) {
                childIds.insert(*res.assetId);
            } else if (res.status == StxCandidateStatus::Ambiguous) {
                anyChildAmbiguous = true;
            }
            childResults.push_back(res);
        }

        if (childIds.size() == 1u && !anyChildAmbiguous) {
            item.resolvedAssetId = *childIds.begin();
        } else if (anyChildAmbiguous || childIds.size() > 1u) {
            item.ambiguousStx = true;
            if (scopedCorpus.active && item.isGroundTexture) {
                pp::MaterialResolveOptions scopedOpts{};
                scopedOpts.allowUniqueBasename = true;
                scopedOpts.allowUnqualifiedStxExtension = true;

                std::set<std::uint32_t> scopedIds;
                bool anyScopedAmbiguous = false;
                for (const StxCandidateResult& res : childResults) {
                    if (res.status == StxCandidateStatus::Resolved && res.assetId.has_value()) {
                        if (scopedCorpus.assetIds.find(*res.assetId) != scopedCorpus.assetIds.end()) {
                            scopedIds.insert(*res.assetId);
                        }
                    } else if (res.status == StxCandidateStatus::Ambiguous && !res.matchedQuery.empty()) {
                        const pp::MaterialResolution scopedRes =
                            scopedCorpus.index.resolve(res.matchedQuery, scopedOpts);
                        if (scopedRes.resolved()) {
                            scopedIds.insert(*scopedRes.textureId);
                        } else if (scopedRes.status == pp::MaterialResolutionStatus::AmbiguousExactLabel ||
                                   scopedRes.status == pp::MaterialResolutionStatus::AmbiguousBasename) {
                            anyScopedAmbiguous = true;
                        }
                    }
                }
                if (scopedIds.size() == 1u && !anyScopedAmbiguous) {
                    item.scopedAssetId = *scopedIds.begin();
                }
            }
        }

        items.push_back(std::move(item));
    }

    return items;
}

std::vector<SlotResolution> resolveZoneTextures(const pp::ZoneMap& zoneMap,
                                                const StxCorpus& corpus,
                                                const std::vector<Kind24Item>& kind24Items) {
    std::map<std::string, std::vector<std::size_t>> compositeFullMap;
    std::map<std::string, std::vector<std::size_t>> compositeTwoPartMap;

    auto appendUnique = [](std::vector<std::size_t>& dst, std::size_t idx) {
        if (std::find(dst.begin(), dst.end(), idx) == dst.end()) {
            dst.push_back(idx);
        }
    };

    for (std::size_t i = 0u; i < kind24Items.size(); ++i) {
        const auto& item = kind24Items[i];
        if (item.compositeFullKey.has_value()) {
            appendUnique(compositeFullMap[*item.compositeFullKey], i);
        }
        if (item.compositeTwoPartKey.has_value()) {
            appendUnique(compositeTwoPartMap[*item.compositeTwoPartKey], i);
        }
    }

    auto evaluateUniqueCandidate = [&](const std::vector<std::size_t>& candidates,
                                       SlotResolutionKind successKind,
                                       SlotResolution& slot) -> bool {
        if (candidates.empty()) {
            return false;
        }
        if (candidates.size() != 1u) {
            slot.matchedCatalogId = kind24Items[candidates[0]].catalogId;
            slot.kind = SlotResolutionKind::UnresolvedAmbiguousCatalog;
            slot.detail = "multiple kind24 catalog items matched composite key";
            return true;
        }

        const auto& item = kind24Items[candidates[0]];
        slot.matchedCatalogId = item.catalogId;
        if (item.resolvedAssetId.has_value()) {
            const std::uint32_t id = *item.resolvedAssetId;
            slot.kind = successKind;
            slot.assetId = id;
            const auto entryIt = corpus.idToEntry.find(id);
            if (entryIt != corpus.idToEntry.end()) {
                slot.matchedStxFilename = corpus.entries[entryIt->second].filename;
            }
            return true;
        }
        if (item.ambiguousStx && item.isGroundTexture && item.scopedAssetId.has_value()) {
            const std::uint32_t id = *item.scopedAssetId;
            slot.kind = successKind;
            slot.assetId = id;
            slot.resolvedViaScope = true;
            const auto entryIt = corpus.idToEntry.find(id);
            if (entryIt != corpus.idToEntry.end()) {
                slot.matchedStxFilename = corpus.entries[entryIt->second].filename;
            }
            return true;
        }
        if (item.ambiguousStx) {
            slot.kind = SlotResolutionKind::UnresolvedCatalogStxAmbiguous;
            slot.detail = "STextureData child matched multiple flat STX files";
            return true;
        }
        slot.kind = SlotResolutionKind::UnresolvedCatalogStxMissing;
        slot.detail = "unique kind24 matched without resolving flat STX child file";
        return true;
    };

    std::vector<SlotResolution> results;
    results.reserve(zoneMap.textures.size());

    for (std::size_t t = 0u; t < zoneMap.textures.size(); ++t) {
        SlotResolution slot{};
        slot.zoneIndex = t;
        slot.zoneName = zoneMap.textures[t];

        // Tier 0: direct unique match in flat STX MaterialIndex.
        const StxCandidateResult direct = resolveStxCandidate(corpus.index, slot.zoneName);
        if (direct.status == StxCandidateStatus::Resolved && direct.assetId.has_value()) {
            slot.kind = SlotResolutionKind::DirectMaterial;
            slot.assetId = *direct.assetId;
            const auto entryIt = corpus.idToEntry.find(*direct.assetId);
            if (entryIt != corpus.idToEntry.end()) {
                slot.matchedStxFilename = corpus.entries[entryIt->second].filename;
            }
            results.push_back(std::move(slot));
            continue;
        }

        const std::optional<std::string> exactKey = normalizeExactCasefold(slot.zoneName);
        if (!exactKey.has_value()) {
            slot.kind = SlotResolutionKind::UnresolvedNotInCatalog;
            slot.detail = "invalid or empty texture reference";
            results.push_back(std::move(slot));
            continue;
        }

        bool decided = false;
        if (const auto it = compositeFullMap.find(*exactKey); it != compositeFullMap.end()) {
            decided = evaluateUniqueCandidate(
                it->second, SlotResolutionKind::CatalogCompositeFull, slot);
        }
        if (!decided) {
            if (const auto it = compositeTwoPartMap.find(*exactKey); it != compositeTwoPartMap.end()) {
                decided = evaluateUniqueCandidate(
                    it->second, SlotResolutionKind::CatalogCompositeTwoPart, slot);
            }
        }
        if (!decided) {
            slot.kind = SlotResolutionKind::UnresolvedNotInCatalog;
            slot.detail = "no exact kind24 composite match in catalog";
        }

        results.push_back(std::move(slot));
    }

    return results;
}

struct ResolvedStockZoneFog {
    bool resolved = false;
    std::string fallbackReason;
    std::size_t todSlotCount = 0u;
    std::int32_t timeOfDaySeconds = kStockOfflineCaptureTodSeconds;
    std::string todHhMmSs = "12:00:00";
    std::string todSelectionMode = "offline_noon_slot00";
    std::int32_t todGateValue = pp::kStockConfigDefaultTodGate;
    bool fogGateEnabled = pp::kStockConfigDefaultFogGate;
    float worldScale = pp::kStockWorldScale;
    std::int32_t gfxLandpop = pp::kStockUiHighLandpop;
    std::int32_t gfxLandpopUiHigh = pp::kStockUiHighLandpop;
    std::int32_t gfxLandpopUiLow = pp::kStockUiLowLandpop;
    std::int32_t gfxLandpopCtorDefault = pp::kStockConfigDefaultLandpop;
    std::int32_t gfxLandpopFullByte = pp::kStockHuntFullByteLandpop;
    pp::StockFogRuntimeMultipliers multipliers{
        pp::kStockCluster5DefaultColorScale,
        kStockParserCtorFogStartScale,
    };
    std::string primarySkyboxStem;
    std::string primaryTopStxFilename;
    std::string secondarySkyboxStem;
    pp::StockTodFogEvaluation evaluation{};
    pp::StockFarClipResult uiHighHuntFarClip{};
    pp::StockFarClipResult uiLowHuntFarClip{};
    pp::StockFarClipResult defaultHuntFarClip{};
    pp::StockFarClipResult fullByteHuntFarClip{};
    pp::StockFarClipResult selectedHuntFarClip{};
    pp::BoundaryFogRange originalRange{};
    bool farClipBelowFogEnd = false;
    bool farClipClampedToFogEnd = false;
};

std::string extractLowerBasename(std::string_view raw) {
    const std::size_t slash = raw.find_last_of("/\\");
    const std::string_view base =
        (slash == std::string_view::npos) ? raw : raw.substr(slash + 1u);
    return toLowerAscii(base);
}

// Resolves 1.0.0.1 stock fog and Hunt far clip via core/stock_fog.hpp strictly from zone
// MapBackground* TOD tags, Dino.cat SkyTextures records, and enumerated flat STX files in
// opts.stxDir (never constructing filesystem paths from metadata strings).
ResolvedStockZoneFog resolveStockZoneFog(const pp::ZoneMap& zoneMap,
                                         const pp::Catalog& catalog,
                                         const StxCorpus& corpus,
                                         StockTodPolicy todPolicy = StockTodPolicy::OfflineNoon,
                                         std::optional<std::int32_t> explicitTodSeconds = std::nullopt) {
    ResolvedStockZoneFog out{};
    if (explicitTodSeconds.has_value()) {
        out.timeOfDaySeconds = *explicitTodSeconds;
        out.todHhMmSs = formatTodSeconds(*explicitTodSeconds);
        out.todSelectionMode = "cli_fog_seconds";
    }
    try {
        const std::vector<pp::StockTodSlotSpec> todSlots = pp::parseZoneTodSlots(zoneMap);
        out.todSlotCount = todSlots.size();
        if (todSlots.empty()) {
            out.fallbackReason = "zone header has no MapBackground TOD slots";
            return out;
        }

        std::unordered_map<std::string, std::vector<std::string>> skyCatChildren;
        for (const auto& kv : catalog.records) {
            const pp::CatalogRecord& rec = kv.second;
            if (rec.className != "SCatalogItem" || rec.kind != 24u || rec.strings.size() < 2u ||
                !isValidCatalogText(rec.strings[0]) || !isValidCatalogText(rec.strings[1]) ||
                toLowerAscii(rec.strings[0]) != "skytextures") {
                continue;
            }
            auto& childList = skyCatChildren[toLowerAscii(rec.strings[1])];
            for (pp::CatalogId childId : rec.children) {
                const auto childIt = catalog.records.find(childId);
                if (childIt == catalog.records.end() ||
                    childIt->second.className != "STextureData") {
                    continue;
                }
                for (const std::string& s : childIt->second.strings) {
                    if (!s.empty() && isValidCatalogText(s)) {
                        childList.push_back(s);
                    }
                }
            }
        }

        std::unordered_map<std::uint32_t, pp::StexTexture> loadedFaces;
        std::vector<pp::StockTodFogEntry> todEntries;
        todEntries.reserve(todSlots.size());
        std::vector<std::string> slotTopFilenames(todSlots.size());

        for (std::size_t slotIdx = 0u; slotIdx < todSlots.size(); ++slotIdx) {
            const pp::StockTodSlotSpec& slot = todSlots[slotIdx];
            const std::array<std::string, 5> faceFilenames =
                pp::makeStockSkyboxFaceFilenames(slot.skyboxStem);
            const auto catIt = skyCatChildren.find(toLowerAscii(slot.skyboxStem));

            std::vector<const pp::StexTexture*> facePtrs;
            facePtrs.reserve(faceFilenames.size());

            for (std::size_t faceIdx = 0u; faceIdx < faceFilenames.size(); ++faceIdx) {
                const std::string& expectedFace = faceFilenames[faceIdx];
                const std::string expectedLower = toLowerAscii(expectedFace);

                StxCandidateResult resolvedFace{};
                if (catIt != skyCatChildren.end()) {
                    for (const std::string& childStr : catIt->second) {
                        if (extractLowerBasename(childStr) == expectedLower) {
                            resolvedFace = resolveStxCandidate(corpus.index, childStr);
                            break;
                        }
                    }
                }
                if (resolvedFace.status != StxCandidateStatus::Resolved ||
                    !resolvedFace.assetId.has_value()) {
                    resolvedFace = resolveStxCandidate(corpus.index, expectedFace);
                }
                if (resolvedFace.status != StxCandidateStatus::Resolved ||
                    !resolvedFace.assetId.has_value()) {
                    out.fallbackReason = "missing or ambiguous skybox face STX: " + expectedFace;
                    return out;
                }

                const std::uint32_t assetId = *resolvedFace.assetId;
                const auto entryIt = corpus.idToEntry.find(assetId);
                if (entryIt == corpus.idToEntry.end()) {
                    out.fallbackReason = "resolved skybox face missing from STX corpus: " + expectedFace;
                    return out;
                }
                if (faceIdx == 4u) {
                    slotTopFilenames[slotIdx] = corpus.entries[entryIt->second].filename;
                }

                auto stexIt = loadedFaces.find(assetId);
                if (stexIt == loadedFaces.end()) {
                    pp::Reader faceReader(corpus.entries[entryIt->second].filePath);
                    pp::StexTexture faceStex(faceReader);
                    stexIt = loadedFaces.emplace(assetId, std::move(faceStex)).first;
                }
                facePtrs.push_back(&stexIt->second);
            }

            const pp::StockSkyboxFogData fogData =
                pp::parseSkyboxFaceFogTags(facePtrs, out.fogGateEnabled);
            todEntries.push_back(pp::StockTodFogEntry{slot, fogData});
        }

        out.multipliers = pp::makeStockCluster5RuntimeMultipliers(kStockParserCtorFogStartScale);
        out.uiHighHuntFarClip = pp::computeHuntFarClip(out.gfxLandpopUiHigh, out.worldScale);
        out.uiLowHuntFarClip = pp::computeHuntFarClip(out.gfxLandpopUiLow, out.worldScale);
        out.defaultHuntFarClip = pp::computeHuntFarClip(out.gfxLandpopCtorDefault, out.worldScale);
        out.fullByteHuntFarClip = pp::computeHuntFarClip(out.gfxLandpopFullByte, out.worldScale);
        out.selectedHuntFarClip = pp::computeHuntFarClip(out.gfxLandpop, out.worldScale);

        if (explicitTodSeconds.has_value()) {
            pp::require(*explicitTodSeconds >= 0 &&
                            *explicitTodSeconds <= kMaxCliFogSeconds,
                        "explicit --fog-seconds must be within [0, 86399]");
            out.timeOfDaySeconds = *explicitTodSeconds;
            out.todHhMmSs = formatTodSeconds(out.timeOfDaySeconds);
            out.todSelectionMode = "cli_fog_seconds";
            out.evaluation = pp::evaluateStockTodFog(
                todEntries,
                out.timeOfDaySeconds,
                out.multipliers,
                pp::StockDistanceUnit::RawMap,
                out.worldScale);
        } else if (todPolicy == StockTodPolicy::OfflineDawn) {
            auto stemStartsWithCi = [](std::string_view stem, std::string_view prefix) noexcept -> bool {
                if (stem.size() < prefix.size()) {
                    return false;
                }
                for (std::size_t i = 0u; i < prefix.size(); ++i) {
                    if (asciiLower(stem[i]) != asciiLower(prefix[i])) {
                        return false;
                    }
                }
                return true;
            };

            // Directly evaluate authentic stock dawn (canonical 06:00:00 = 21600s when it lands
            // in a configured dawn* slot; otherwise the first configured dawn* slot midpoint).
            // No below-far night->dawn workaround is needed because mandatory playable wall fog
            // clamps fogEnd <= farClip at production config construction for every TOD.
            std::optional<std::int32_t> chosenDawnSec;
            const char* dawnModeLabel = "offline_dawn_0600";
            {
                const pp::StockTodSelection atSix =
                    pp::selectStockTodSlots(todSlots, kStockOfflineDawnTargetSeconds);
                if (atSix.matchedPrimarySlot && !atSix.hasOverlapBlend &&
                    todEntries[atSix.primarySlot].fog.hasFog &&
                    stemStartsWithCi(todSlots[atSix.primarySlot].skyboxStem, "dawn")) {
                    chosenDawnSec = kStockOfflineDawnTargetSeconds;
                }
            }
            if (!chosenDawnSec.has_value()) {
                for (std::size_t si = 0u; si < todEntries.size(); ++si) {
                    if (!todEntries[si].fog.hasFog ||
                        !stemStartsWithCi(todSlots[si].skyboxStem, "dawn")) {
                        continue;
                    }
                    const std::int32_t midSec = std::max(
                        0, std::min(pp::kStockSecondsPerDay,
                                    (todSlots[si].startMinute + todSlots[si].endMinute) * 30));
                    const pp::StockTodFogEvaluation ev = pp::evaluateStockTodFog(
                        todEntries, midSec, out.multipliers,
                        pp::StockDistanceUnit::RawMap, out.worldScale);
                    if (ev.fogConfigured && ev.fog.enabled) {
                        chosenDawnSec = midSec;
                        dawnModeLabel = "offline_dawn_slot_mid";
                        break;
                    }
                }
            }
            out.timeOfDaySeconds = chosenDawnSec.value_or(kStockOfflineCaptureTodSeconds);
            out.todHhMmSs = formatTodSeconds(out.timeOfDaySeconds);
            out.todSelectionMode = chosenDawnSec.has_value() ? dawnModeLabel : "offline_noon_slot00";
            out.evaluation = pp::evaluateStockTodFog(
                todEntries, out.timeOfDaySeconds, out.multipliers,
                pp::StockDistanceUnit::RawMap, out.worldScale);
        } else {
            out.timeOfDaySeconds = kStockOfflineCaptureTodSeconds;
            out.todHhMmSs = formatTodSeconds(out.timeOfDaySeconds);
            out.todSelectionMode = "offline_noon_slot00";
            out.evaluation = pp::evaluateStockTodFog(
                todEntries,
                out.timeOfDaySeconds,
                out.multipliers,
                pp::StockDistanceUnit::RawMap,
                out.worldScale);
        }

        if (!out.evaluation.fogConfigured || !out.evaluation.fog.enabled) {
            out.fallbackReason = "selected stock TOD slot has no enabled FOG-* tags";
            return out;
        }

        out.primarySkyboxStem = todSlots[out.evaluation.selection.primarySlot].skyboxStem;
        out.primaryTopStxFilename = slotTopFilenames[out.evaluation.selection.primarySlot];
        out.secondarySkyboxStem = todSlots[out.evaluation.selection.secondarySlot].skyboxStem;

        out.originalRange.fogStart = out.evaluation.fog.start;
        out.originalRange.fogEnd = out.evaluation.fog.end;
        // Select exact stock UI HIGH far clip (gfx_landpop=18 -> span=22 -> far=1267 scaled =
        // 79.1875 raw; 0x004475F0 via 0x0044759D(1)) at the wall while preserving measured STEX
        // fogStart/fogEnd verbatim without clamping farClip up to fogEnd (e.g., cretaceous13
        // day_top FOG-RangeFar=2000 scaled = 125.0 raw > 79.1875 raw).
        out.originalRange.farClip = out.selectedHuntFarClip.rawMapDistance;
        out.farClipBelowFogEnd = (out.originalRange.farClip < out.originalRange.fogEnd);
        out.farClipClampedToFogEnd = false;
        pp::validateBoundaryFogRange(
            out.originalRange,
            "stock original boundary fog range",
            pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd);
        out.resolved = true;
    } catch (const std::exception& ex) {
        out.resolved = false;
        out.fallbackReason = ex.what();
    }
    return out;
}

struct OuterGroundCutoffResult {
    bool separated = false;
    const char* sourceLabel = "same_as_playable";
    std::vector<pp::BoundaryPoint2D> polygon;
};

// Extracts the outer physical perimeter of rendered dry terrain faces so terrain shading masks
// the physical map edge instead of blanking exterior scenery beyond the inner playable wall.
OuterGroundCutoffResult extractOuterGroundCutoffPolygon(
    const pp::ZoneMap& zoneMap,
    const std::vector<bool>& visibleFaceMask,
    const pp::BoundaryZonePolygon& playablePolygon,
    pp::BoundaryPoint2D interiorAnchor) {
    namespace mb = pp::detail::mesh_boundary;
    namespace sb = pp::detail::still_boundary;

    const std::size_t triN = zoneMap.triangles.size();
    const std::size_t vertN = zoneMap.vertices.size();
    if (triN == 0u || vertN < 3u) {
        return OuterGroundCutoffResult{};
    }

    const mb::ZoneMaterialMetadata matMeta = mb::classifyZoneMaterials(zoneMap);
    double minX = std::numeric_limits<double>::infinity();
    double maxX = -minX;
    double minZ = minX;
    double maxZ = -minX;
    std::vector<bool> usedV(vertN, false);
    std::vector<std::size_t> terrainFaces;
    terrainFaces.reserve(triN);

    for (std::size_t f = 0u; f < triN; ++f) {
        const auto& tri = zoneMap.triangles[f];
        for (unsigned v : tri.vertices) {
            if (v >= vertN) {
                return OuterGroundCutoffResult{};
            }
            const pp::Point& p = zoneMap.vertices[v].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return OuterGroundCutoffResult{};
            }
            minX = mb::minVal(minX, sb::asD(p.x));
            maxX = mb::maxVal(maxX, sb::asD(p.x));
            minZ = mb::minVal(minZ, sb::asD(p.z));
            maxZ = mb::maxVal(maxZ, sb::asD(p.z));
        }
        if (f >= visibleFaceMask.size() || !visibleFaceMask[f]) {
            continue;
        }
        const mb::FaceMaterialInfo fm = mb::classifyFaceMaterial(tri, matMeta);
        const pp::Point& a = zoneMap.vertices[tri.vertices[0]].position;
        const pp::Point& b = zoneMap.vertices[tri.vertices[1]].position;
        const pp::Point& c = zoneMap.vertices[tri.vertices[2]].position;
        const double ux = sb::asD(b.x) - sb::asD(a.x);
        const double uy = sb::asD(b.y) - sb::asD(a.y);
        const double uz = sb::asD(b.z) - sb::asD(a.z);
        const double vx = sb::asD(c.x) - sb::asD(a.x);
        const double vy = sb::asD(c.y) - sb::asD(a.y);
        const double vz = sb::asD(c.z) - sb::asD(a.z);
        const double nx = uy * vz - uz * vy;
        const double ny = uz * vx - ux * vz;
        const double nz = ux * vy - uy * vx;
        const double nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
        const double absNy = (std::isfinite(nLen) && nLen > 0.0) ? (std::abs(ny) / nLen) : 0.0;
        const bool exclNonRend =
            fm.isNonRenderedCode || fm.allTransparentTex ||
            (fm.anyTransparentTex && !(absNy >= sb::kHorizMinNy));
        if (!exclNonRend && !fm.isWaterSurface && !fm.anyTransparentTex &&
            !fm.anyLiquidTex && absNy > sb::kVertMaxNy) {
            terrainFaces.push_back(f);
            for (unsigned v : tri.vertices) {
                usedV[v] = true;
            }
        }
    }

    const double xzSpan = std::hypot(maxX - minX, maxZ - minZ);
    if (terrainFaces.empty() || !std::isfinite(xzSpan) || !(xzSpan > 0.0)) {
        return OuterGroundCutoffResult{};
    }

    std::vector<std::size_t> gVerts;
    gVerts.reserve(vertN);
    for (std::size_t v = 0u; v < vertN; ++v) {
        if (usedV[v]) {
            gVerts.push_back(v);
        }
    }
    std::sort(gVerts.begin(), gVerts.end(), [&](std::size_t a, std::size_t b) noexcept {
        const auto pa = mb::toXZ(zoneMap.vertices[a].position);
        const auto pb = mb::toXZ(zoneMap.vertices[b].position);
        return mb::Point2DLess{}(pa, pb) || (pa.x == pb.x && pa.y == pb.y && a < b);
    });

    const double weldTol = mb::maxVal(
        1e-5 * xzSpan,
        32.0 * mb::maxVal(mb::maxVal(std::abs(minX), std::abs(maxX)),
                          mb::maxVal(std::abs(minZ), std::abs(maxZ))) *
            sb::asD(std::numeric_limits<float>::epsilon()));
    const double weldTolSq = weldTol * weldTol;

    std::vector<pp::BoundaryPoint2D> anchors;
    std::vector<std::size_t> vertToW(vertN, static_cast<std::size_t>(-1));
    for (std::size_t v : gVerts) {
        const pp::BoundaryPoint2D pt = mb::toXZ(zoneMap.vertices[v].position);
        std::size_t best = static_cast<std::size_t>(-1);
        double bestD2 = std::numeric_limits<double>::infinity();
        for (std::size_t c = anchors.size();
             c-- > 0u && sb::asD(pt.x) - sb::asD(anchors[c].x) <= weldTol;) {
            const double dx = sb::asD(pt.x) - sb::asD(anchors[c].x);
            const double dy = sb::asD(pt.y) - sb::asD(anchors[c].y);
            const double d2 = dx * dx + dy * dy;
            if (d2 <= weldTolSq && (d2 < bestD2 || (d2 == bestD2 && c < best))) {
                bestD2 = d2;
                best = c;
            }
        }
        if (best == static_cast<std::size_t>(-1)) {
            best = anchors.size();
            anchors.push_back(pt);
        }
        vertToW[v] = best;
    }

    std::vector<std::array<std::size_t, 3>> pTris;
    pTris.reserve(terrainFaces.size());
    for (std::size_t f : terrainFaces) {
        const auto& tv = zoneMap.triangles[f].vertices;
        std::array<std::size_t, 3> w{vertToW[tv[0]], vertToW[tv[1]], vertToW[tv[2]]};
        if (w[0] != w[1] && w[1] != w[2] && w[2] != w[0]) {
            std::sort(w.begin(), w.end());
            pTris.push_back(w);
        }
    }
    std::sort(pTris.begin(), pTris.end());
    pTris.erase(std::unique(pTris.begin(), pTris.end()), pTris.end());
    if (pTris.empty()) {
        return OuterGroundCutoffResult{};
    }

    std::vector<std::pair<std::pair<std::size_t, std::size_t>, std::size_t>> eTris;
    eTris.reserve(pTris.size() * 3u);
    for (std::size_t t = 0u; t < pTris.size(); ++t) {
        for (std::size_t k = 0u; k < 3u; ++k) {
            eTris.emplace_back(mb::canonicalEdge(pTris[t][k], pTris[t][(k + 1u) % 3u]), t);
        }
    }
    std::sort(eTris.begin(), eTris.end());

    std::vector<std::size_t> par(pTris.size());
    std::vector<std::size_t> cTris(pTris.size(), 0u);
    std::iota(par.begin(), par.end(), 0u);
    auto findR = [&](std::size_t x) {
        while (par[x] != x) {
            x = par[x] = par[par[x]];
        }
        return x;
    };
    for (std::size_t i = 1u; i < eTris.size(); ++i) {
        if (eTris[i].first == eTris[i - 1u].first) {
            par[findR(eTris[i].second)] = findR(eTris[i - 1u].second);
        }
    }

    std::vector<double> cArea(pTris.size(), 0.0);
    std::size_t domR = findR(0u);
    for (std::size_t t = 0u; t < pTris.size(); ++t) {
        const std::size_t r = findR(t);
        const auto& a = anchors[pTris[t][0]];
        const auto& b = anchors[pTris[t][1]];
        const auto& c = anchors[pTris[t][2]];
        cArea[r] += 0.5 * std::abs(pp::detail::boundary_fog::orient2d(
                              sb::asD(a.x), sb::asD(a.y),
                              sb::asD(b.x), sb::asD(b.y),
                              sb::asD(c.x), sb::asD(c.y)));
        ++cTris[r];
        if (cArea[r] > cArea[domR] || (cArea[r] == cArea[domR] && cTris[r] > cTris[domR])) {
            domR = r;
        }
    }

    std::vector<std::pair<std::size_t, std::size_t>> outerEdges;
    for (std::size_t i = 0u, j = 0u; i < eTris.size(); i = j) {
        for (j = i + 1u; j < eTris.size() && eTris[j].first == eTris[i].first; ++j) {
        }
        if (j - i == 1u && findR(eTris[i].second) == domR) {
            outerEdges.push_back(eTris[i].first);
        }
    }

    const char* sourceLabel = "terrain_outer_edges";
    std::vector<pp::BoundaryPoint2D> poly =
        sb::traceOuterPolygon(anchors, outerEdges, cArea[domR]);
    if (poly.empty()) {
        std::vector<pp::BoundaryPoint2D> domPts;
        domPts.reserve(pTris.size() * 3u);
        for (std::size_t t = 0u; t < pTris.size(); ++t) {
            if (findR(t) == domR) {
                for (std::size_t w : pTris[t]) {
                    domPts.push_back(anchors[w]);
                }
            }
        }
        poly = sb::convexHullCCW(std::move(domPts));
        sourceLabel = "terrain_convex_hull";
    }
    if (poly.size() < 3u || poly.size() > pp::d3d11::kMaxBoundaryPolygonVertices) {
        return OuterGroundCutoffResult{};
    }

    try {
        const pp::BoundaryZonePolygon candidate(poly);
        const double playableArea = std::abs(playablePolygon.signedArea());
        const double outerArea = std::abs(candidate.signedArea());
        if (!std::isfinite(outerArea) || !(outerArea > playableArea * 1.001)) {
            return OuterGroundCutoffResult{};
        }
        if (candidate.measureDistance(interiorAnchor).region != pp::BoundaryRegion::Interior) {
            return OuterGroundCutoffResult{};
        }
        return OuterGroundCutoffResult{true, sourceLabel, std::move(poly)};
    } catch (const std::exception&) {
        return OuterGroundCutoffResult{};
    }
}

HRESULT createWhiteDiagnosticSrv(ID3D11Device* device, ComRef<ID3D11ShaderResourceView>& outSrv) {
    pp::TextureUploadPlan plan{};
    plan.width = 1u;
    plan.height = 1u;
    plan.sourceFormat = pp::StexFormat::Rgb888;
    plan.alphaSemantics = pp::StexAlphaSemantics::Opaque;
    plan.mipPolicy = pp::TextureMipPolicy::BaseOnly;

    pp::TextureUploadLevel level{};
    level.level = 0u;
    level.width = 1u;
    level.height = 1u;
    level.rowPitch = 4u;
    level.slicePitch = 4u;
    level.rgba = {255u, 255u, 255u, 255u};
    plan.levels.push_back(std::move(level));

    return pp::d3d11::createTexture2DSrv(device, plan, outSrv);
}

void applyFogViewTextureLift(pp::TextureUploadPlan& plan) noexcept {
    std::array<std::uint8_t, 256> lut{};
    constexpr float kGain = kFogViewTextureLiftGain;
    constexpr float kGainMinusOne = kGain - 1.f;
    for (std::size_t i = 0u; i < lut.size(); ++i) {
        const float x = static_cast<float>(i) / 255.f;
        const float lifted = (kGain * x) / (1.f + kGainMinusOne * x);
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

UploadedStxGpu uploadParsedStxGpu(ID3D11Device* device,
                                  const pp::StexTexture& stex,
                                  bool applyFogLightingLift = false) {
    UploadedStxGpu out{};
    out.formatString = stex.formatString;
    try {
        pp::TextureUploadPlan plan{};
        const pp::TextureUploadValidation fullCheck =
            pp::tryBuildTextureUploadPlan(stex, pp::TextureMipPolicy::DeclaredLevels, plan);
        if (!fullCheck.ok()) {
            const pp::TextureUploadValidation baseCheck =
                pp::tryBuildTextureUploadPlan(stex, pp::TextureMipPolicy::BaseOnly, plan);
            if (!baseCheck.ok()) {
                out.errorDetail = pp::textureUploadErrorMessage(baseCheck.error);
                return out;
            }
            out.usedBaseOnlyFallback = true;
        }
        if (applyFogLightingLift) {
            applyFogViewTextureLift(plan);
        }

        const HRESULT hr = pp::d3d11::createTexture2DSrv(device, plan, out.srv);
        if (FAILED(hr) || !out.srv) {
            out.errorDetail = "D3D11 texture creation failed";
            return out;
        }

        out.width = plan.width;
        out.height = plan.height;
        out.mipCount = static_cast<std::uint32_t>(plan.levels.size());
        out.ok = true;
        return out;
    } catch (const std::exception& ex) {
        out.errorDetail = ex.what();
        return out;
    }
}

UploadedStxGpu loadAndUploadStx(ID3D11Device* device,
                                const fs::path& stxPath,
                                bool applyFogLightingLift = false) {
    UploadedStxGpu out{};
    try {
        pp::Reader reader(stxPath);
        pp::StexTexture stex(reader);
        return uploadParsedStxGpu(device, stex, applyFogLightingLift);
    } catch (const std::exception& ex) {
        out.errorDetail = ex.what();
        return out;
    }
}

TerrainBounds computeTerrainBounds(const pp::ZoneMap& zoneMap,
                                   const std::vector<bool>* visibleFaceMask = nullptr) {
    TerrainBounds bounds{};
    std::vector<bool> used(zoneMap.vertices.size(), false);
    bounds.usedPoints.reserve(zoneMap.vertices.size());

    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double minZ = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    double maxZ = -std::numeric_limits<double>::infinity();

    auto includeFaceVertices = [&](const pp::ZoneMap::Triangle& tri) {
        for (unsigned vIdx : tri.vertices) {
            if (vIdx >= zoneMap.vertices.size()) {
                continue;
            }
            if (!used[vIdx]) {
                used[vIdx] = true;
                ++bounds.usedVertexCount;
                const pp::Point& p = zoneMap.vertices[vIdx].position;
                bounds.usedPoints.push_back(p);
                minX = std::min(minX, static_cast<double>(p.x));
                minY = std::min(minY, static_cast<double>(p.y));
                minZ = std::min(minZ, static_cast<double>(p.z));
                maxX = std::max(maxX, static_cast<double>(p.x));
                maxY = std::max(maxY, static_cast<double>(p.y));
                maxZ = std::max(maxZ, static_cast<double>(p.z));
            }
        }
    };

    for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
        if (visibleFaceMask && !(*visibleFaceMask)[f]) {
            continue;
        }
        const auto& tri = zoneMap.triangles[f];
        if (tri.layers.empty()) {
            continue;
        }
        includeFaceVertices(tri);
    }

    if (bounds.usedVertexCount == 0u && visibleFaceMask != nullptr) {
        for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
            if (!(*visibleFaceMask)[f]) {
                continue;
            }
            includeFaceVertices(zoneMap.triangles[f]);
        }
    }

    if (bounds.usedVertexCount == 0u) {
        for (const auto& v : zoneMap.vertices) {
            ++bounds.usedVertexCount;
            bounds.usedPoints.push_back(v.position);
            minX = std::min(minX, static_cast<double>(v.position.x));
            minY = std::min(minY, static_cast<double>(v.position.y));
            minZ = std::min(minZ, static_cast<double>(v.position.z));
            maxX = std::max(maxX, static_cast<double>(v.position.x));
            maxY = std::max(maxY, static_cast<double>(v.position.y));
            maxZ = std::max(maxZ, static_cast<double>(v.position.z));
        }
    }

    if (bounds.usedVertexCount > 0u &&
        std::isfinite(minX) && std::isfinite(minY) && std::isfinite(minZ) &&
        std::isfinite(maxX) && std::isfinite(maxY) && std::isfinite(maxZ)) {
        bounds.valid = true;
        bounds.minP = Vec3d{minX, minY, minZ};
        bounds.maxP = Vec3d{maxX, maxY, maxZ};
    }
    return bounds;
}

std::vector<Vec3d> computeSmoothUpwardNormals(const pp::ZoneMap& zoneMap,
                                              const std::vector<bool>* visibleFaceMask = nullptr) {
    std::vector<Vec3d> accum(zoneMap.vertices.size(), Vec3d{0.0, 0.0, 0.0});
    bool anyLayered = false;
    for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
        if (visibleFaceMask && !(*visibleFaceMask)[f]) {
            continue;
        }
        if (!zoneMap.triangles[f].layers.empty()) {
            anyLayered = true;
            break;
        }
    }

    for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
        if (visibleFaceMask && !(*visibleFaceMask)[f]) {
            continue;
        }
        const auto& tri = zoneMap.triangles[f];
        if (anyLayered && tri.layers.empty()) {
            continue;
        }
        if (tri.vertices[0] >= zoneMap.vertices.size() ||
            tri.vertices[1] >= zoneMap.vertices.size() ||
            tri.vertices[2] >= zoneMap.vertices.size()) {
            continue;
        }
        const pp::Point& a = zoneMap.vertices[tri.vertices[0]].position;
        const pp::Point& b = zoneMap.vertices[tri.vertices[1]].position;
        const pp::Point& c = zoneMap.vertices[tri.vertices[2]].position;

        const Vec3d e1{
            static_cast<double>(b.x) - static_cast<double>(a.x),
            static_cast<double>(b.y) - static_cast<double>(a.y),
            static_cast<double>(b.z) - static_cast<double>(a.z),
        };
        const Vec3d e2{
            static_cast<double>(c.x) - static_cast<double>(a.x),
            static_cast<double>(c.y) - static_cast<double>(a.y),
            static_cast<double>(c.z) - static_cast<double>(a.z),
        };
        Vec3d n = cross3(e1, e2);
        if (n.y < 0.0) {
            n.x = -n.x;
            n.y = -n.y;
            n.z = -n.z;
        }
        for (unsigned vIdx : tri.vertices) {
            accum[vIdx].x += n.x;
            accum[vIdx].y += n.y;
            accum[vIdx].z += n.z;
        }
    }

    for (Vec3d& n : accum) {
        n = normalize3(n, Vec3d{0.0, 1.0, 0.0});
    }
    return accum;
}

struct OverviewCamera {
    pp::CameraPose pose{};
    pp::PerspectiveParams perspective{};
    pp::CameraMatrices matrices{};
    Vec3d target{};
    Vec3d basisRight{};
    Vec3d basisUp{};
    Vec3d basisForward{};
    double distance = 0.0;
    double elevationDeg = 0.0;
    double azimuthDeg = 0.0;
    double fovYDeg = 0.0;
    double projMinNdcX = 0.0;
    double projMaxNdcX = 0.0;
    double projMinNdcY = 0.0;
    double projMaxNdcY = 0.0;
};

OverviewCamera buildOverviewCamera(const TerrainBounds& bounds,
                                   std::uint32_t width,
                                   std::uint32_t height) {
    constexpr double kElevationDeg = 56.0;
    // PLACEHOLDER: pending PrimalPrey.exe parity
    // Overview capture framing FOV (native offline utility choice, not game FOV).
    constexpr double kFovYDeg = 42.0;
    constexpr double kEdgeMargin = 0.06;
    constexpr double kNdcLimit = 1.0 - 2.0 * kEdgeMargin; // 6% margin on each edge -> [-0.88, +0.88]

    const Vec3d boxCenter{
        0.5 * (bounds.minP.x + bounds.maxP.x),
        0.5 * (bounds.minP.y + bounds.maxP.y),
        0.5 * (bounds.minP.z + bounds.maxP.z),
    };
    const double dx = bounds.maxP.x - bounds.minP.x;
    const double dy = bounds.maxP.y - bounds.minP.y;
    const double dz = bounds.maxP.z - bounds.minP.z;
    const double radius = std::max(1.0, 0.5 * std::sqrt(dx * dx + dy * dy + dz * dz));

    double meanX = boxCenter.x;
    double meanY = boxCenter.y;
    double meanZ = boxCenter.z;
    if (!bounds.usedPoints.empty()) {
        double sumX = 0.0;
        double sumY = 0.0;
        double sumZ = 0.0;
        for (const pp::Point& p : bounds.usedPoints) {
            sumX += static_cast<double>(p.x);
            sumY += static_cast<double>(p.y);
            sumZ += static_cast<double>(p.z);
        }
        const double invN = 1.0 / static_cast<double>(bounds.usedPoints.size());
        meanX = sumX * invN;
        meanY = sumY * invN;
        meanZ = sumZ * invN;
    }

    // Align the wider horizontal terrain span across the widescreen viewport,
    // and prefer viewing from lower ground toward higher ridges so terrain rises into the frame.
    struct HorizCandidate {
        double x = 0.0;
        double z = 1.0;
        double azimDeg = 0.0;
    };
    std::vector<HorizCandidate> candidates;
    if (dx > dz * 1.05) {
        candidates = {{0.0, 1.0, 0.0}, {0.0, -1.0, 180.0}};
    } else if (dz > dx * 1.05) {
        candidates = {{1.0, 0.0, 90.0}, {-1.0, 0.0, 270.0}};
    } else {
        candidates = {
            {0.0, 1.0, 0.0},
            {0.0, -1.0, 180.0},
            {1.0, 0.0, 90.0},
            {-1.0, 0.0, 270.0},
        };
    }

    HorizCandidate chosen = candidates[0];
    double bestRise = -std::numeric_limits<double>::infinity();
    for (const HorizCandidate& cand : candidates) {
        double rise = 0.0;
        for (const pp::Point& p : bounds.usedPoints) {
            const double hy = static_cast<double>(p.y) - meanY;
            const double along =
                (static_cast<double>(p.x) - meanX) * cand.x +
                (static_cast<double>(p.z) - meanZ) * cand.z;
            rise += hy * along;
        }
        if (rise > bestRise) {
            bestRise = rise;
            chosen = cand;
        }
    }

    const double elevRad = kElevationDeg * kPi / 180.0;
    const double cosElev = std::cos(elevRad);
    const double sinElev = std::sin(elevRad);
    const Vec3d lookDir = normalize3(
        Vec3d{chosen.x * cosElev, -sinElev, chosen.z * cosElev},
        Vec3d{0.0, -0.83, 0.56});

    pp::CameraPose basisPose{};
    basisPose.eye = pp::Point{0.f, 0.f, 0.f};
    basisPose.lookDirection = pp::Point{
        static_cast<float>(lookDir.x),
        static_cast<float>(lookDir.y),
        static_cast<float>(lookDir.z),
    };
    basisPose.up = pp::Point{0.f, 1.f, 0.f};
    basisPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    const pp::CameraBasis basis = pp::computeCameraBasis(basisPose);
    const Vec3d rightV{basis.right.x, basis.right.y, basis.right.z};
    const Vec3d upV{basis.up.x, basis.up.y, basis.up.z};
    const Vec3d fwdV{basis.forward.x, basis.forward.y, basis.forward.z};

    const double fovY = kFovYDeg * kPi / 180.0;
    const double aspect = static_cast<double>(width) / static_cast<double>(height);
    const double tanHalfY = std::tan(0.5 * fovY);
    const double tanHalfX = tanHalfY * aspect;
    const double minFrontGap = std::max(1.0, 0.05 * radius);

    auto solveTightDistance = [&](const Vec3d& tgt) -> double {
        double neededDist = minFrontGap;
        for (const pp::Point& p : bounds.usedPoints) {
            const Vec3d rel{
                static_cast<double>(p.x) - tgt.x,
                static_cast<double>(p.y) - tgt.y,
                static_cast<double>(p.z) - tgt.z,
            };
            const double rx = std::abs(dot3(rel, rightV));
            const double ry = std::abs(dot3(rel, upV));
            const double rz = dot3(rel, fwdV);
            const double distX = rx / (kNdcLimit * tanHalfX) - rz;
            const double distY = ry / (kNdcLimit * tanHalfY) - rz;
            const double distFront = minFrontGap - rz;
            neededDist = std::max(neededDist, std::max(distX, std::max(distY, distFront)));
        }
        return neededDist;
    };

    // Iteratively center the actual projected vertex bounds in NDC and tighten distance.
    Vec3d target = boxCenter;
    double requiredDist = solveTightDistance(target);
    for (int iter = 0; iter < 24; ++iter) {
        double minNdcX = std::numeric_limits<double>::infinity();
        double maxNdcX = -std::numeric_limits<double>::infinity();
        double minNdcY = std::numeric_limits<double>::infinity();
        double maxNdcY = -std::numeric_limits<double>::infinity();
        double vzAtMinX = requiredDist;
        double vzAtMaxX = requiredDist;
        double vzAtMinY = requiredDist;
        double vzAtMaxY = requiredDist;

        for (const pp::Point& p : bounds.usedPoints) {
            const Vec3d rel{
                static_cast<double>(p.x) - target.x,
                static_cast<double>(p.y) - target.y,
                static_cast<double>(p.z) - target.z,
            };
            const double rx = dot3(rel, rightV);
            const double ry = dot3(rel, upV);
            const double vz = requiredDist + dot3(rel, fwdV);
            const double ndcX = rx / (vz * tanHalfX);
            const double ndcY = ry / (vz * tanHalfY);
            if (ndcX < minNdcX) {
                minNdcX = ndcX;
                vzAtMinX = vz;
            }
            if (ndcX > maxNdcX) {
                maxNdcX = ndcX;
                vzAtMaxX = vz;
            }
            if (ndcY < minNdcY) {
                minNdcY = ndcY;
                vzAtMinY = vz;
            }
            if (ndcY > maxNdcY) {
                maxNdcY = ndcY;
                vzAtMaxY = vz;
            }
        }

        const double sumX = minNdcX + maxNdcX;
        const double sumY = minNdcY + maxNdcY;
        const double invSumX = (1.0 / vzAtMinX) + (1.0 / vzAtMaxX);
        const double invSumY = (1.0 / vzAtMinY) + (1.0 / vzAtMaxY);
        const double shiftX = (invSumX > 1e-12) ? (0.85 * sumX * tanHalfX / invSumX) : 0.0;
        const double shiftY = (invSumY > 1e-12) ? (0.85 * sumY * tanHalfY / invSumY) : 0.0;

        target.x += rightV.x * shiftX + upV.x * shiftY;
        target.y += rightV.y * shiftX + upV.y * shiftY;
        target.z += rightV.z * shiftX + upV.z * shiftY;

        requiredDist = solveTightDistance(target);

        if (std::abs(sumX) < 1e-6 && std::abs(sumY) < 1e-6) {
            break;
        }
    }

    auto assembleAndVerify = [&](double useDist, OverviewCamera& outCam) -> double {
        double minVz = std::numeric_limits<double>::infinity();
        double maxVz = 0.0;
        for (const pp::Point& p : bounds.usedPoints) {
            const Vec3d rel{
                static_cast<double>(p.x) - target.x,
                static_cast<double>(p.y) - target.y,
                static_cast<double>(p.z) - target.z,
            };
            const double vz = useDist + dot3(rel, fwdV);
            minVz = std::min(minVz, vz);
            maxVz = std::max(maxVz, vz);
        }
        if (!std::isfinite(minVz) || minVz <= 0.0) {
            minVz = minFrontGap;
        }
        if (maxVz <= minVz) {
            maxVz = minVz + 10.0;
        }

        const double farPlane = std::max(maxVz * 1.15, minVz + 10.0);
        const double nearPlane = std::max(0.05, std::min(minVz * 0.75, farPlane * 0.25));

        outCam.target = target;
        outCam.basisRight = rightV;
        outCam.basisUp = upV;
        outCam.basisForward = fwdV;
        outCam.distance = useDist;
        outCam.elevationDeg = kElevationDeg;
        outCam.azimuthDeg = chosen.azimDeg;
        outCam.fovYDeg = kFovYDeg;

        outCam.pose.eye = pp::Point{
            static_cast<float>(target.x - fwdV.x * useDist),
            static_cast<float>(target.y - fwdV.y * useDist),
            static_cast<float>(target.z - fwdV.z * useDist),
        };
        outCam.pose.lookDirection = basisPose.lookDirection;
        outCam.pose.up = basisPose.up;
        outCam.pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        outCam.perspective.verticalFovRadians = static_cast<float>(fovY);
        outCam.perspective.aspectRatio = static_cast<float>(aspect);
        outCam.perspective.nearPlane = static_cast<float>(nearPlane);
        outCam.perspective.farPlane = static_cast<float>(farPlane);
        outCam.perspective.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        outCam.matrices = pp::buildCameraMatrices(outCam.pose, outCam.perspective);

        double minX = std::numeric_limits<double>::infinity();
        double maxX = -std::numeric_limits<double>::infinity();
        double minY = std::numeric_limits<double>::infinity();
        double maxY = -std::numeric_limits<double>::infinity();
        bool anyBehind = false;

        for (const pp::Point& p : bounds.usedPoints) {
            const pp::ClipPoint clip = pp::transformToClip(p, outCam.matrices.viewProjection);
            if (clip.w <= 0.f) {
                anyBehind = true;
                continue;
            }
            const pp::Point ndc = pp::perspectiveDivide(clip);
            minX = std::min(minX, static_cast<double>(ndc.x));
            maxX = std::max(maxX, static_cast<double>(ndc.x));
            minY = std::min(minY, static_cast<double>(ndc.y));
            maxY = std::max(maxY, static_cast<double>(ndc.y));
        }

        if (anyBehind || !std::isfinite(minX) || !std::isfinite(minY)) {
            return std::numeric_limits<double>::infinity();
        }
        outCam.projMinNdcX = minX;
        outCam.projMaxNdcX = maxX;
        outCam.projMinNdcY = minY;
        outCam.projMaxNdcY = maxY;
        return std::max(std::max(std::abs(minX), std::abs(maxX)),
                        std::max(std::abs(minY), std::abs(maxY)));
    };

    OverviewCamera cam{};
    double verifiedDist = requiredDist;
    for (int guard = 0; guard < 4; ++guard) {
        const double maxAbsNdc = assembleAndVerify(verifiedDist, cam);
        if (std::isfinite(maxAbsNdc) && maxAbsNdc <= kNdcLimit) {
            break;
        }
        const double scale =
            std::isfinite(maxAbsNdc) ? ((maxAbsNdc / kNdcLimit) * 1.003) : 1.15;
        verifiedDist *= std::max(1.003, scale);
    }
    return cam;
}

bool isValidFogRangePair(float start, float end) noexcept {
    if (!std::isfinite(start) || !std::isfinite(end) || start < 0.f || !(end > start)) {
        return false;
    }
    const float range = end - start;
    if (!std::isfinite(range) || !(range > 0.f)) {
        return false;
    }
    const float invRange = 1.f / range;
    return std::isfinite(invRange) && invRange > 0.f;
}

pp::BoundaryFogRange makeIllustrativeFogRange(double baseScale,
                                              double startRatio,
                                              double endRatio,
                                              double farRatio) {
    float fogStart = static_cast<float>(baseScale * startRatio);
    if (!std::isfinite(fogStart) || fogStart < 0.f) {
        fogStart = 0.f;
    }
    float fogEnd = static_cast<float>(baseScale * endRatio);
    if (!std::isfinite(fogEnd) || !(fogEnd > fogStart)) {
        fogEnd = std::nextafter(fogStart, std::numeric_limits<float>::infinity());
    }
    while (std::isfinite(fogEnd) && !isValidFogRangePair(fogStart, fogEnd)) {
        fogEnd = std::nextafter(fogEnd, std::numeric_limits<float>::infinity());
    }
    float farClip = static_cast<float>(baseScale * farRatio);
    if (!std::isfinite(farClip) || farClip < fogEnd) {
        farClip = fogEnd;
    }
    return pp::BoundaryFogRange{fogStart, fogEnd, farClip};
}

float makePositiveWidth(double baseScale, double ratio) {
    float width = static_cast<float>(baseScale * ratio);
    if (!std::isfinite(width) || !(width > 0.f)) {
        width = (std::numeric_limits<float>::min)();
    }
    return width;
}

struct DerivedCustomFogRange {
    pp::BoundaryFogRange range{};
    bool clamped = false;
    double scaleRelativeToHigh = 1.0;
    const char* sourceLabel = "stock_stex_tod_and_hunt_ui_high_far";
};

// Scales a validated production BoundaryFogRange (0 <= fogStart < fogEnd <= farClip)
// proportionally to a positive far-clip distance targetFarD while preserving the baseline
// fogStart/farClip and fogEnd/farClip ratios and enforcing fogEnd <= farClip plus finite
// projection far clip (pp::boundaryProjectionFar).
pp::BoundaryFogRange scaleBoundaryFogRangeToFar(const pp::BoundaryFogRange& baseRange,
                                                double targetFarD) {
    pp::validateBoundaryFogRange(
        baseRange,
        "base boundary fog range",
        pp::BoundaryFarClipConstraint::AtLeastFogEnd);
    pp::require(std::isfinite(targetFarD) && targetFarD > 0.0,
                "custom fog distance must be finite and strictly positive");

    const double baseFarD = static_cast<double>(baseRange.farClip);
    pp::require(std::isfinite(baseFarD) && baseFarD > 0.0,
                "base boundary farClip must be finite and strictly positive");

    const double scale = targetFarD / baseFarD;
    pp::require(std::isfinite(scale) && scale > 0.0,
                "custom fog distance scale is non-finite or non-positive");

    const float farF = static_cast<float>(targetFarD);
    pp::require(std::isfinite(farF) && farF > 0.f,
                "custom fog distance is out of finite float32 range");

    const double startD = static_cast<double>(baseRange.fogStart) * scale;
    const double endD = (baseRange.fogEnd == baseRange.farClip)
        ? targetFarD
        : (static_cast<double>(baseRange.fogEnd) * scale);
    pp::require(std::isfinite(startD) && startD >= 0.0 && std::isfinite(endD) && endD > 0.0,
                "scaled custom fog range is non-finite");

    const float startF = pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(startD));
    float endF = static_cast<float>(endD);
    if (!std::isfinite(startF) || startF < 0.f || !std::isfinite(endF) || !(endF > 0.f)) {
        throw std::invalid_argument("scaled custom fog range overflows or underflows float32");
    }
    if (endF > farF) {
        endF = farF;
    }
    pp::require(isValidFogRangePair(startF, endF),
                "custom fog distance is too small or too large to form a valid float32 fog span");

    const pp::BoundaryFogRange scaled =
        pp::clampBoundaryFogRange(pp::BoundaryFogRange{startF, endF, farF});
    const float kMinNormalFloat = (std::numeric_limits<float>::min)();
    const float spanF = scaled.fogEnd - scaled.fogStart;
    const float invSpanF = 1.f / spanF;
    const double projFar = pp::boundaryProjectionFar(scaled.farClip, 1.f);
    const float projFarF = static_cast<float>(projFar);
    const float minProjNearF = static_cast<float>(projFar * 1e-4);
    pp::require(std::isfinite(projFar) &&
                    std::isfinite(projFarF) &&
                    projFarF >= kMinNormalFloat,
                "custom fog distance overflows projection far clip");
    pp::require(scaled.farClip >= kMinNormalFloat &&
                    scaled.fogEnd >= kMinNormalFloat &&
                    (scaled.fogStart == 0.f || scaled.fogStart >= kMinNormalFloat) &&
                    std::isfinite(spanF) && spanF >= kMinNormalFloat &&
                    std::isfinite(invSpanF) && invSpanF >= kMinNormalFloat &&
                    std::isfinite(minProjNearF) && minProjNearF >= kMinNormalFloat,
                "custom fog distance produces subnormal float32 shader fog or projection parameters");
    return scaled;
}

// Derives interior viewConfig.custom from verified Primal Prey 1.0.0.1 stock View Distance
// presets and STEX TOD fog tags (Docs/native/RENDER-SPEC.md, core/stock_fog.hpp,
// core/boundary_fog.hpp), replacing the former illustrative inradius ratios:
//   - High (default): SLayoutOptions 0x942 UI HIGH (0x0044759D(1) -> 0x004475F0: gfx_landpop=18,
//     Hunt_SizeBuffers 0x004F34BC..0x004F3533 -> span=22, far=1267 scaled = 79.1875 raw at
//     worldScale=16.0f 0x005C2A18; also SGraphicsData ctor 0x0052427D=20 and HuntSetup ctor
//     0x004803A9=25) + STEX TOD FOG-RangeNear/FOG-RangeFar (0x004F8890, 0x0050CE70), clamped via
//     pp::clampBoundaryFogRange so fogEnd <= farClip.
//   - Low: SLayoutOptions 0x943 UI LOW (0x0044759D(0) -> 0x004475D0: gfx_landpop=8 -> span=20,
//     far=1151 scaled = 71.9375 raw) + STEX TOD FOG-RangeNear/FOG-RangeFar, clamped via
//     pp::clampBoundaryFogRange.
//   - User custom distance (explicit positive raw map distance, or half/double of UI HIGH far):
//     non-stock user interior draw distance (1.0.0.1 UI exposes only binary High/Low, while
//     config gfx_landpop transfer 0x0052407C..0x004F3687 is unclamped), scaling the clamped UI
//     HIGH baseline proportionally to targetFar while keeping orig_range at the mandatory stock
//     UI HIGH wall clamp.
DerivedCustomFogRange buildDerivedCustomFogRange(const ResolvedStockZoneFog& stockFog,
                                                 const pp::BoundaryFogRange& clampedOrigRange,
                                                 const CustomFogRangeSpec& spec) {
    DerivedCustomFogRange out{};
    if (stockFog.resolved) {
        const float stexStart = stockFog.evaluation.fog.start;
        const float stexEnd = stockFog.evaluation.fog.end;
        const float uiHighFar = stockFog.uiHighHuntFarClip.rawMapDistance;
        const float uiLowFar = stockFog.uiLowHuntFarClip.rawMapDistance;

        const pp::BoundaryFogRange rawHigh{stexStart, stexEnd, uiHighFar};
        const pp::BoundaryFogRange clampedHigh = pp::clampBoundaryFogRange(rawHigh);

        switch (spec.preset) {
            case CustomFogRangePreset::High: {
                out.range = clampedHigh;
                out.clamped = (clampedHigh.fogStart != rawHigh.fogStart ||
                               clampedHigh.fogEnd != rawHigh.fogEnd);
                out.scaleRelativeToHigh = 1.0;
                out.sourceLabel = out.clamped
                    ? "stock_stex_tod_clamped_to_hunt_ui_high_far"
                    : "stock_stex_tod_and_hunt_ui_high_far";
                return out;
            }
            case CustomFogRangePreset::Low: {
                const pp::BoundaryFogRange rawLow{stexStart, stexEnd, uiLowFar};
                const pp::BoundaryFogRange clampedLow = pp::clampBoundaryFogRange(rawLow);
                out.range = clampedLow;
                out.clamped = (clampedLow.fogStart != rawLow.fogStart ||
                               clampedLow.fogEnd != rawLow.fogEnd);
                out.scaleRelativeToHigh =
                    static_cast<double>(uiLowFar) / static_cast<double>(uiHighFar);
                out.sourceLabel = out.clamped
                    ? "stock_stex_tod_clamped_to_hunt_ui_low_far"
                    : "stock_stex_tod_and_hunt_ui_low_far";
                return out;
            }
            case CustomFogRangePreset::Half: {
                const double targetFarD = 0.5 * static_cast<double>(uiHighFar);
                out.range = scaleBoundaryFogRangeToFar(clampedHigh, targetFarD);
                out.clamped = false;
                out.scaleRelativeToHigh = 0.5;
                out.sourceLabel = "user_scaled_half_of_stock_ui_high";
                return out;
            }
            case CustomFogRangePreset::Double: {
                const double targetFarD = 2.0 * static_cast<double>(uiHighFar);
                out.range = scaleBoundaryFogRangeToFar(clampedHigh, targetFarD);
                out.clamped = false;
                out.scaleRelativeToHigh = 2.0;
                out.sourceLabel = "user_scaled_double_of_stock_ui_high";
                return out;
            }
            case CustomFogRangePreset::UserDistance: {
                pp::require(spec.userDistanceRaw.has_value(),
                            "custom fog distance value is missing");
                const double targetFarD = static_cast<double>(*spec.userDistanceRaw);
                out.range = scaleBoundaryFogRangeToFar(clampedHigh, targetFarD);
                out.clamped = false;
                out.scaleRelativeToHigh = targetFarD / static_cast<double>(uiHighFar);
                out.sourceLabel = "user_custom_distance_from_stock_ui_high";
                return out;
            }
        }
    }

    // Fallback when zone lacks resolvable stock STEX/TOD skybox fog: derive High/Low/user
    // custom distances from clampedOrigRange using verified stock UI Low/High far-clip ratio
    // (1151 / 1267 from pp::computeHuntFarClip) instead of separate arbitrary inradius ratios.
    const double baseFarD = static_cast<double>(clampedOrigRange.farClip);
    switch (spec.preset) {
        case CustomFogRangePreset::High: {
            out.range = clampedOrigRange;
            out.clamped = false;
            out.scaleRelativeToHigh = 1.0;
            out.sourceLabel = "illustrative_fallback_high";
            return out;
        }
        case CustomFogRangePreset::Low: {
            const pp::StockFarClipResult uiHigh =
                pp::computeHuntFarClip(pp::kStockUiHighLandpop, pp::kStockWorldScale);
            const pp::StockFarClipResult uiLow =
                pp::computeHuntFarClip(pp::kStockUiLowLandpop, pp::kStockWorldScale);
            const double lowRatio =
                static_cast<double>(uiLow.scaledInt) / static_cast<double>(uiHigh.scaledInt);
            out.range = scaleBoundaryFogRangeToFar(clampedOrigRange, baseFarD * lowRatio);
            out.clamped = false;
            out.scaleRelativeToHigh = lowRatio;
            out.sourceLabel = "illustrative_fallback_low_ratio";
            return out;
        }
        case CustomFogRangePreset::Half: {
            out.range = scaleBoundaryFogRangeToFar(clampedOrigRange, baseFarD * 0.5);
            out.clamped = false;
            out.scaleRelativeToHigh = 0.5;
            out.sourceLabel = "illustrative_fallback_half";
            return out;
        }
        case CustomFogRangePreset::Double: {
            out.range = scaleBoundaryFogRangeToFar(clampedOrigRange, baseFarD * 2.0);
            out.clamped = false;
            out.scaleRelativeToHigh = 2.0;
            out.sourceLabel = "illustrative_fallback_double";
            return out;
        }
        case CustomFogRangePreset::UserDistance: {
            pp::require(spec.userDistanceRaw.has_value(),
                        "custom fog distance value is missing");
            const double targetFarD = static_cast<double>(*spec.userDistanceRaw);
            out.range = scaleBoundaryFogRangeToFar(clampedOrigRange, targetFarD);
            out.clamped = false;
            out.scaleRelativeToHigh = targetFarD / baseFarD;
            out.sourceLabel = "user_custom_distance_from_fallback";
            return out;
        }
    }
    return out;
}

struct InteriorAnchor {
    pp::BoundaryPoint2D deepestPoint{};
    double inradius = 0.0;
    pp::BoundaryPoint2D closestBoundary{};
    double outwardDirX = 0.0;
    double outwardDirZ = 1.0;
};

InteriorAnchor locateInteriorAnchor(const pp::BoundaryZonePolygon& polygon,
                                    const pp::ZoneMap& zoneMap,
                                    const std::vector<std::uint32_t>& visibleFaces) {
    const auto& verts = polygon.vertices();
    pp::require(verts.size() >= 3u, "boundary polygon requires at least 3 vertices");

    double minX = static_cast<double>(verts[0].x);
    double maxX = minX;
    double minZ = static_cast<double>(verts[0].y);
    double maxZ = minZ;
    for (std::size_t i = 1u; i < verts.size(); ++i) {
        const double x = static_cast<double>(verts[i].x);
        const double z = static_cast<double>(verts[i].y);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minZ = std::min(minZ, z);
        maxZ = std::max(maxZ, z);
    }

    const double spanX = maxX - minX;
    const double spanZ = maxZ - minZ;
    const double diagXZ = std::hypot(spanX, spanZ);
    pp::require(std::isfinite(diagXZ) && diagXZ > 0.0, "degenerate mesh boundary bounding box");

    bool found = false;
    pp::BoundaryPoint2D bestPoint{};
    double bestDist = 0.0;

    auto testCandidate = [&](double x, double z) {
        const float fx = static_cast<float>(x);
        const float fz = static_cast<float>(z);
        if (!std::isfinite(fx) || !std::isfinite(fz)) {
            return;
        }
        const pp::BoundaryPoint2D cand{fx, fz};
        const pp::BoundaryDistanceSample sample = polygon.measureDistance(cand);
        if (sample.region == pp::BoundaryRegion::Interior &&
            static_cast<double>(sample.boundaryDistance) > bestDist) {
            bestDist = static_cast<double>(sample.boundaryDistance);
            bestPoint = cand;
            found = true;
        }
    };

    // 1. Test bounding-box center and offset-shifted polygon area centroid.
    testCandidate(0.5 * (minX + maxX), 0.5 * (minZ + maxZ));
    {
        double area2 = 0.0;
        double cx = 0.0;
        double cz = 0.0;
        for (std::size_t i = 0u; i < verts.size(); ++i) {
            const std::size_t j = (i + 1u == verts.size()) ? 0u : (i + 1u);
            const double x0 = static_cast<double>(verts[i].x) - minX;
            const double z0 = static_cast<double>(verts[i].y) - minZ;
            const double x1 = static_cast<double>(verts[j].x) - minX;
            const double z1 = static_cast<double>(verts[j].y) - minZ;
            const double cross = x0 * z1 - x1 * z0;
            area2 += cross;
            cx += (x0 + x1) * cross;
            cz += (z0 + z1) * cross;
        }
        if (std::isfinite(area2) && std::abs(area2) > 1e-12) {
            testCandidate(minX + cx / (3.0 * area2), minZ + cz / (3.0 * area2));
        }
    }

    // 2. Coarse interior grid over polygon bounding box.
    constexpr int kCoarseGrid = 17;
    for (int iz = 0; iz < kCoarseGrid; ++iz) {
        const double tz = (static_cast<double>(iz) + 0.5) / static_cast<double>(kCoarseGrid);
        const double z = minZ + tz * spanZ;
        for (int ix = 0; ix < kCoarseGrid; ++ix) {
            const double tx = (static_cast<double>(ix) + 0.5) / static_cast<double>(kCoarseGrid);
            const double x = minX + tx * spanX;
            testCandidate(x, z);
        }
    }

    // 3. Sample centroids of visible terrain faces (handles narrow or non-convex polygons).
    if (!visibleFaces.empty()) {
        constexpr std::size_t kMaxFaceSamples = 64u;
        const std::size_t stride = std::max<std::size_t>(1u, visibleFaces.size() / kMaxFaceSamples);
        for (std::size_t idx = 0u; idx < visibleFaces.size(); idx += stride) {
            const std::uint32_t f = visibleFaces[idx];
            if (f >= zoneMap.triangles.size()) {
                continue;
            }
            const auto& tri = zoneMap.triangles[f];
            if (tri.vertices[0] >= zoneMap.vertices.size() ||
                tri.vertices[1] >= zoneMap.vertices.size() ||
                tri.vertices[2] >= zoneMap.vertices.size()) {
                continue;
            }
            const pp::Point& a = zoneMap.vertices[tri.vertices[0]].position;
            const pp::Point& b = zoneMap.vertices[tri.vertices[1]].position;
            const pp::Point& c = zoneMap.vertices[tri.vertices[2]].position;
            testCandidate(
                (static_cast<double>(a.x) + static_cast<double>(b.x) + static_cast<double>(c.x)) / 3.0,
                (static_cast<double>(a.z) + static_cast<double>(b.z) + static_cast<double>(c.z)) / 3.0);
        }
    }

    // 4. Sliver fallback: nudge edge midpoints along both edge normals if still unfound.
    if (!found) {
        static constexpr std::array<double, 4> kEdgeNudges = {1e-4, 1e-3, 1e-2, 5e-2};
        for (std::size_t i = 0u; i < verts.size(); ++i) {
            const std::size_t j = (i + 1u == verts.size()) ? 0u : (i + 1u);
            const double ax = static_cast<double>(verts[i].x);
            const double az = static_cast<double>(verts[i].y);
            const double bx = static_cast<double>(verts[j].x);
            const double bz = static_cast<double>(verts[j].y);
            const double ex = bx - ax;
            const double ez = bz - az;
            const double edgeLen = std::hypot(ex, ez);
            if (!(edgeLen > 0.0) || !std::isfinite(edgeLen)) {
                continue;
            }
            const double mx = 0.5 * (ax + bx);
            const double mz = 0.5 * (az + bz);
            const double nx = -ez / edgeLen;
            const double nz = ex / edgeLen;
            for (double frac : kEdgeNudges) {
                const double step = std::min(edgeLen, diagXZ) * frac;
                testCandidate(mx + nx * step, mz + nz * step);
                testCandidate(mx - nx * step, mz - nz * step);
            }
        }
    }

    pp::require(found && bestDist > 0.0,
                "failed to locate strictly interior camera position inside mesh boundary");

    // 5. Multi-scale local refinement to approximate the pole of inaccessibility.
    double stepX = std::max(spanX / static_cast<double>(kCoarseGrid), bestDist * 0.25);
    double stepZ = std::max(spanZ / static_cast<double>(kCoarseGrid), bestDist * 0.25);
    for (int round = 0; round < 5; ++round) {
        const double centerX = static_cast<double>(bestPoint.x);
        const double centerZ = static_cast<double>(bestPoint.y);
        for (int dz = -2; dz <= 2; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (dx == 0 && dz == 0) {
                    continue;
                }
                testCandidate(centerX + 0.5 * static_cast<double>(dx) * stepX,
                              centerZ + 0.5 * static_cast<double>(dz) * stepZ);
            }
        }
        stepX *= 0.5;
        stepZ *= 0.5;
    }

    // 6. Find the closest point on the boundary perimeter from deepestPoint.
    // The open segment (deepestPoint, closestBoundary) lies strictly inside the open disk
    // of radius inradius, and therefore strictly inside even non-convex simple polygons.
    const double px = static_cast<double>(bestPoint.x);
    const double pz = static_cast<double>(bestPoint.y);
    double closestDist = std::numeric_limits<double>::infinity();
    double closestX = px;
    double closestZ = pz + bestDist;
    for (std::size_t i = 0u; i < verts.size(); ++i) {
        const std::size_t j = (i + 1u == verts.size()) ? 0u : (i + 1u);
        const double ax = static_cast<double>(verts[i].x);
        const double az = static_cast<double>(verts[i].y);
        const double bx = static_cast<double>(verts[j].x);
        const double bz = static_cast<double>(verts[j].y);
        const double abx = bx - ax;
        const double abz = bz - az;
        const double lenSq = abx * abx + abz * abz;
        if (!(lenSq > 0.0) || !std::isfinite(lenSq)) {
            continue;
        }
        double t = ((px - ax) * abx + (pz - az) * abz) / lenSq;
        t = std::max(0.0, std::min(1.0, t));
        const double qx = ax + t * abx;
        const double qz = az + t * abz;
        const double d = std::hypot(px - qx, pz - qz);
        if (d < closestDist) {
            closestDist = d;
            closestX = qx;
            closestZ = qz;
        }
    }

    const double outX = closestX - px;
    const double outZ = closestZ - pz;
    const double outLen = std::hypot(outX, outZ);
    pp::require(std::isfinite(outLen) && outLen > 0.0,
                "failed to derive outward view direction toward mesh boundary");

    InteriorAnchor anchor{};
    anchor.deepestPoint = bestPoint;
    anchor.inradius = bestDist;
    anchor.closestBoundary = pp::BoundaryPoint2D{
        static_cast<float>(closestX),
        static_cast<float>(closestZ),
    };
    anchor.outwardDirX = outX / outLen;
    anchor.outwardDirZ = outZ / outLen;
    return anchor;
}

struct TerrainSurfaceSample {
    double y = 0.0;
    std::uint32_t face = 0u;
    bool hasFace = false;
};

struct VisibleFaceXzBounds {
    bool valid = false;
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    double margin = 1e-6;
};

VisibleFaceXzBounds computeVisibleFaceXzBounds(const pp::ZoneMap& zoneMap,
                                               const std::vector<std::uint32_t>& visibleFaces) {
    VisibleFaceXzBounds out{};
    double minX = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double minZ = std::numeric_limits<double>::infinity();
    double maxZ = -std::numeric_limits<double>::infinity();
    for (std::uint32_t faceIdx : visibleFaces) {
        if (faceIdx >= zoneMap.triangles.size()) {
            continue;
        }
        const auto& tri = zoneMap.triangles[faceIdx];
        for (unsigned vIdx : tri.vertices) {
            if (vIdx >= zoneMap.vertices.size()) {
                continue;
            }
            const pp::Point& p = zoneMap.vertices[vIdx].position;
            const double px = static_cast<double>(p.x);
            const double pz = static_cast<double>(p.z);
            if (std::isfinite(px) && std::isfinite(pz)) {
                minX = std::min(minX, px);
                maxX = std::max(maxX, px);
                minZ = std::min(minZ, pz);
                maxZ = std::max(maxZ, pz);
                out.valid = true;
            }
        }
    }
    if (out.valid) {
        out.minX = minX;
        out.maxX = maxX;
        out.minZ = minZ;
        out.maxZ = maxZ;
        out.margin = std::max(1e-6, 1e-6 * std::max(maxX - minX, maxZ - minZ));
    }
    return out;
}

TerrainSurfaceSample sampleTerrainSurface(const pp::ZoneMap& zoneMap,
                                          const std::vector<bool>& visibleFaceMask,
                                          const std::vector<std::uint32_t>& visibleFaces,
                                          const TerrainBounds& bounds,
                                          double x,
                                          double z,
                                          const VisibleFaceXzBounds* visibleXzBounds = nullptr,
                                          bool allowNearestVertexFallback = true) {
    bool found = false;
    double highestY = -std::numeric_limits<double>::infinity();
    std::uint32_t bestFace = 0u;

    // 1. Prefer grid-accelerated ZoneMap::surfaces filtered to visible terrain faces.
    const std::vector<pp::ZoneMap::Crossing> crossings = zoneMap.surfaces(x, z);
    for (const auto& crossing : crossings) {
        if (crossing.face < visibleFaceMask.size() &&
            visibleFaceMask[crossing.face] &&
            std::isfinite(crossing.y)) {
            if (!found || crossing.y > highestY) {
                highestY = crossing.y;
                bestFace = static_cast<std::uint32_t>(crossing.face);
                found = true;
            }
        }
    }
    if (found) {
        return TerrainSurfaceSample{highestY, bestFace, true};
    }

    // 2. Fallback: direct barycentric XZ check over visible faces (handles arbitrary coordinates).
    const bool maybeInsideVisibleBounds =
        !visibleXzBounds || !visibleXzBounds->valid ||
        (x >= visibleXzBounds->minX - visibleXzBounds->margin &&
         x <= visibleXzBounds->maxX + visibleXzBounds->margin &&
         z >= visibleXzBounds->minZ - visibleXzBounds->margin &&
         z <= visibleXzBounds->maxZ + visibleXzBounds->margin);
    if (maybeInsideVisibleBounds) {
        for (std::uint32_t faceIdx : visibleFaces) {
            if (faceIdx >= zoneMap.triangles.size()) {
                continue;
            }
            const auto& tri = zoneMap.triangles[faceIdx];
            if (tri.vertices[0] >= zoneMap.vertices.size() ||
                tri.vertices[1] >= zoneMap.vertices.size() ||
                tri.vertices[2] >= zoneMap.vertices.size()) {
                continue;
            }
            const pp::Point& a = zoneMap.vertices[tri.vertices[0]].position;
            const pp::Point& b = zoneMap.vertices[tri.vertices[1]].position;
            const pp::Point& c = zoneMap.vertices[tri.vertices[2]].position;
            const double bx = static_cast<double>(b.x) - static_cast<double>(a.x);
            const double bz = static_cast<double>(b.z) - static_cast<double>(a.z);
            const double cx = static_cast<double>(c.x) - static_cast<double>(a.x);
            const double cz = static_cast<double>(c.z) - static_cast<double>(a.z);
            const double det = bx * cz - cx * bz;
            if (std::abs(det) < 1e-12) {
                continue;
            }
            const double u = ((x - static_cast<double>(a.x)) * cz -
                              (z - static_cast<double>(a.z)) * cx) / det;
            const double v = ((z - static_cast<double>(a.z)) * bx -
                              (x - static_cast<double>(a.x)) * bz) / det;
            if (u < -1e-9 || v < -1e-9 || u + v > 1.000000001) {
                continue;
            }
            const double y = static_cast<double>(a.y) +
                             u * (static_cast<double>(b.y) - static_cast<double>(a.y)) +
                             v * (static_cast<double>(c.y) - static_cast<double>(a.y));
            if (std::isfinite(y) && (!found || y > highestY)) {
                highestY = y;
                bestFace = faceIdx;
                found = true;
            }
        }
        if (found) {
            return TerrainSurfaceSample{highestY, bestFace, true};
        }
    }

    if (!allowNearestVertexFallback) {
        return TerrainSurfaceSample{0.0, 0u, false};
    }

    // 3. Final fallback: nearest visible vertex in XZ.
    double bestDistSq = std::numeric_limits<double>::infinity();
    double nearestY = bounds.minP.y;
    for (const pp::Point& p : bounds.usedPoints) {
        const double dx = static_cast<double>(p.x) - x;
        const double dz = static_cast<double>(p.z) - z;
        const double dSq = dx * dx + dz * dz;
        if (dSq < bestDistSq && std::isfinite(static_cast<double>(p.y))) {
            bestDistSq = dSq;
            nearestY = static_cast<double>(p.y);
        }
    }
    return TerrainSurfaceSample{nearestY, 0u, false};
}

double sampleTerrainHeight(const pp::ZoneMap& zoneMap,
                           const std::vector<bool>& visibleFaceMask,
                           const std::vector<std::uint32_t>& visibleFaces,
                           const TerrainBounds& bounds,
                           double x,
                           double z,
                           const VisibleFaceXzBounds* visibleXzBounds = nullptr) {
    return sampleTerrainSurface(
               zoneMap, visibleFaceMask, visibleFaces, bounds, x, z, visibleXzBounds)
        .y;
}

// Offline static-PNG edge-camera backing classification (mesh geometry check at the camera
// midpoint and eye height only; never implies authentic game wall or collision verification).
enum class EdgeWallBackingKind : std::uint8_t {
    MeshVerticalLoop = 0,
    PartialMeshWall = 1,
    MeasuredOpenStrip = 2,
    MeshVerticalLoopUnbackedAtEye = 3,
    GroundOutlineApproximation = 4,
};

const char* edgeWallBackingLabel(EdgeWallBackingKind kind) noexcept {
    switch (kind) {
        case EdgeWallBackingKind::MeshVerticalLoop:
            return "mesh_vertical_loop";
        case EdgeWallBackingKind::PartialMeshWall:
            return "partial_wall_geometry";
        case EdgeWallBackingKind::MeasuredOpenStrip:
            return "measured_open_strip";
        case EdgeWallBackingKind::MeshVerticalLoopUnbackedAtEye:
            return "mesh_vertical_loop_unbacked_at_eye";
        case EdgeWallBackingKind::GroundOutlineApproximation:
            return "ground_outline_approximation";
    }
    return "ground_outline_approximation";
}

// Offline static-PNG edge-camera framing classification (straight outward normal preferred,
// with clearly logged oblique outward fallback when no straight-outward candidate sees terrain).
enum class EdgeFramingKind : std::uint8_t {
    ConcavePeripheralOpenCenter = 0,
    ConcavePeripheralNarrowExit = 1,
    ConcavePeripheralFogCleared = 2,
    ObliqueOutwardFallback = 3,
    OpenOutwardFallback = 4,
    OpenWallStraightOutward = 5,
};

const char* edgeFramingLabel(EdgeFramingKind kind) noexcept {
    switch (kind) {
        case EdgeFramingKind::ConcavePeripheralOpenCenter:
            return "concave_peripheral_open_center";
        case EdgeFramingKind::ConcavePeripheralNarrowExit:
            return "concave_peripheral_narrow_exit";
        case EdgeFramingKind::ConcavePeripheralFogCleared:
            return "concave_peripheral_fog_cleared";
        case EdgeFramingKind::ObliqueOutwardFallback:
            return "oblique_outward_fallback";
        case EdgeFramingKind::OpenOutwardFallback:
            return "open_outward_fallback";
        case EdgeFramingKind::OpenWallStraightOutward:
            return "open_wall_straight_outward";
    }
    return "open_outward_fallback";
}

int edgeFramingRank(EdgeFramingKind kind) noexcept {
    switch (kind) {
        case EdgeFramingKind::ConcavePeripheralOpenCenter:
            return 4;
        case EdgeFramingKind::ConcavePeripheralNarrowExit:
            return 3;
        case EdgeFramingKind::ConcavePeripheralFogCleared:
            return 2;
        case EdgeFramingKind::ObliqueOutwardFallback:
            return 1;
        case EdgeFramingKind::OpenOutwardFallback:
        case EdgeFramingKind::OpenWallStraightOutward:
            return 0;
    }
    return 0;
}

const char* edgePeripheralSideLabel(bool hasLeft, bool hasRight) noexcept {
    if (hasLeft && hasRight) {
        return "both";
    }
    if (hasLeft) {
        return "left";
    }
    if (hasRight) {
        return "right";
    }
    return "none";
}

// Mirrors PSBoundaryScene::evaluateEffectiveWallFadeWidth (Native/renderer/scene_shaders.hpp)
// so offline edge camera scoring predicts rendered visibility without modifying fog policy.
double evaluateShaderEffectiveWallFadeWidth(double wallFadeWidth, double fogDepth) noexcept {
    if (!(wallFadeWidth > 0.0) || !std::isfinite(wallFadeWidth)) {
        return wallFadeWidth;
    }
    const double depth = (fogDepth > 0.0 && std::isfinite(fogDepth)) ? fogDepth : 0.0;
    const double distanceFadeWidth = depth * 0.16;
    const double blendRadius = wallFadeWidth * 0.14;
    const double gap = std::abs(wallFadeWidth - distanceFadeWidth);
    if (!(blendRadius > 0.0) || gap >= blendRadius) {
        return std::max(wallFadeWidth, distanceFadeWidth);
    }
    const double h = (blendRadius - gap) / blendRadius;
    return std::max(wallFadeWidth, distanceFadeWidth) + 0.25 * blendRadius * h * h;
}

struct VerticalWallSegment {
    double ax = 0.0;
    double az = 0.0;
    double bx = 0.0;
    double bz = 0.0;
    double p0x = 0.0;
    double p0y = 0.0;
    double p0z = 0.0;
    double p1x = 0.0;
    double p1y = 0.0;
    double p1z = 0.0;
    double p2x = 0.0;
    double p2y = 0.0;
    double p2z = 0.0;
    double minX = 0.0;
    double maxX = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    std::uint32_t faceIndex = 0u;
    double panelPerpExtent = 0.0;
};

struct MeshVerticalWallGeometry {
    double weldTol = 0.0;
    double maxPanelPerpExtent = 0.0;
    std::vector<VerticalWallSegment> segments;
    std::vector<double> prefixMaxX;
};

struct EdgeWallBacking {
    std::size_t wallFaceCount = 0u;
    double wallCoverageRatio = 0.0;
    bool eyeBackedByWall = false;
};

MeshVerticalWallGeometry buildMeshWallGeometryFromReconstructed(
    const pp::ZoneMap& zoneMap,
    const std::vector<pp::detail::mesh_boundary::ReconstructedWallFace>& wallFaces,
    double weldTol) {
    MeshVerticalWallGeometry geom{};
    geom.weldTol = (std::isfinite(weldTol) && weldTol > 0.0) ? weldTol : 1e-12;
    geom.segments.reserve(wallFaces.size());

    for (const auto& wf : wallFaces) {
        if (wf.faceIndex >= zoneMap.triangles.size()) {
            continue;
        }
        const auto& tri = zoneMap.triangles[wf.faceIndex];
        if (tri.vertices[0] >= zoneMap.vertices.size() ||
            tri.vertices[1] >= zoneMap.vertices.size() ||
            tri.vertices[2] >= zoneMap.vertices.size()) {
            continue;
        }
        const pp::Point& p0 = zoneMap.vertices[tri.vertices[0]].position;
        const pp::Point& p1 = zoneMap.vertices[tri.vertices[1]].position;
        const pp::Point& p2 = zoneMap.vertices[tri.vertices[2]].position;

        const double p0x = static_cast<double>(p0.x);
        const double p0y = static_cast<double>(p0.y);
        const double p0z = static_cast<double>(p0.z);
        const double p1x = static_cast<double>(p1.x);
        const double p1y = static_cast<double>(p1.y);
        const double p1z = static_cast<double>(p1.z);
        const double p2x = static_cast<double>(p2.x);
        const double p2y = static_cast<double>(p2.y);
        const double p2z = static_cast<double>(p2.z);

        const double perpExtent =
            (std::isfinite(wf.panelPerpExtent) && wf.panelPerpExtent > 0.0) ? wf.panelPerpExtent : 0.0;
        geom.maxPanelPerpExtent = std::max(geom.maxPanelPerpExtent, perpExtent);

        geom.segments.push_back(VerticalWallSegment{
            static_cast<double>(wf.rimA.x),
            static_cast<double>(wf.rimA.y),
            static_cast<double>(wf.rimB.x),
            static_cast<double>(wf.rimB.y),
            p0x,
            p0y,
            p0z,
            p1x,
            p1y,
            p1z,
            p2x,
            p2y,
            p2z,
            std::min(p0x, std::min(p1x, p2x)),
            std::max(p0x, std::max(p1x, p2x)),
            std::min(p0y, std::min(p1y, p2y)),
            std::max(p0y, std::max(p1y, p2y)),
            std::min(p0z, std::min(p1z, p2z)),
            std::max(p0z, std::max(p1z, p2z)),
            wf.faceIndex,
            perpExtent,
        });
    }

    std::sort(geom.segments.begin(), geom.segments.end(),
              [](const VerticalWallSegment& lhs, const VerticalWallSegment& rhs) noexcept {
                  if (lhs.minX != rhs.minX) {
                      return lhs.minX < rhs.minX;
                  }
                  if (lhs.minZ != rhs.minZ) {
                      return lhs.minZ < rhs.minZ;
                  }
                  return lhs.faceIndex < rhs.faceIndex;
              });

    geom.prefixMaxX.resize(geom.segments.size());
    double runningMaxX = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0u; i < geom.segments.size(); ++i) {
        runningMaxX = std::max(runningMaxX, geom.segments[i].maxX);
        geom.prefixMaxX[i] = runningMaxX;
    }
    return geom;
}

// Reuse mesh_boundary's exact upright vertical wall detector when no closed wall loop was
// reconstructed so offline static-PNG edge backing shares one canonical geometry definition.
MeshVerticalWallGeometry extractMeshVerticalWallSegments(const pp::ZoneMap& zoneMap) {
    double weldTol = 0.0;
    const auto uprightFaces = pp::detail::mesh_boundary::collectUprightWallFaces(zoneMap, weldTol);
    return buildMeshWallGeometryFromReconstructed(zoneMap, uprightFaces, weldTol);
}

// Conservative superset pre-filter: checks whether any wall triangles aligned with the edge
// could cover the camera midpoint itself in XZ (without bridging weldTol-sized gaps) and
// overlap the optional possible eye-height window [yWinMin, yWinMax]. Exact eye-height slice
// verification is always performed afterward by measureEdgeWallBackingAtEyeHeight.
bool hasPotentialEyeWallBacking(const std::vector<pp::BoundaryPoint2D>& polygon,
                                std::size_t edgeIndex,
                                pp::BoundaryPoint2D eye,
                                double edgeLen,
                                const MeshVerticalWallGeometry& geom,
                                bool usedStillBoundaryFallback,
                                bool hasYWindow,
                                double yWinMin,
                                double yWinMax) {
    const std::size_t n = polygon.size();
    if (geom.segments.empty() || n < 3u || edgeIndex >= n ||
        !(edgeLen > 0.0) || !std::isfinite(edgeLen)) {
        return false;
    }

    const pp::BoundaryPoint2D& pA = polygon[edgeIndex];
    const pp::BoundaryPoint2D& pB = polygon[(edgeIndex + 1u == n) ? 0u : (edgeIndex + 1u)];
    const double ax = static_cast<double>(pA.x);
    const double az = static_cast<double>(pA.y);
    const double bx = static_cast<double>(pB.x);
    const double bz = static_cast<double>(pB.y);
    const double ux = (bx - ax) / edgeLen;
    const double uz = (bz - az) / edgeLen;
    const double nx = uz;
    const double nz = -ux;

    const double weldTol = std::max(geom.weldTol, 1e-12);
    const double basePerpTol = usedStillBoundaryFallback ? weldTol : (2.0 * weldTol);
    const double perpTol = std::min(basePerpTol, 0.25 * edgeLen);
    constexpr double kMaxWallEdgeSinAngle = 0.01; // ~0.57 deg parallel alignment tolerance

    const double coordScale = std::max(
        1.0,
        std::max(std::max(std::abs(ax), std::abs(bx)),
                 std::max(std::abs(az), std::abs(bz))));
    const double seamEps =
        std::max(1e-9, 64.0 * coordScale * std::numeric_limits<double>::epsilon());
    const double tEye = (static_cast<double>(eye.x) - ax) * ux + (static_cast<double>(eye.y) - az) * uz;
    if (!(tEye > seamEps && tEye < edgeLen - seamEps)) {
        return false;
    }

    const double queryPad = perpTol + geom.maxPanelPerpExtent;
    const double edgeMinX = std::min(ax, bx) - queryPad;
    const double edgeMaxX = std::max(ax, bx) + queryPad;
    const double edgeMinZ = std::min(az, bz) - queryPad;
    const double edgeMaxZ = std::max(az, bz) + queryPad;

    const auto startIt = std::lower_bound(geom.prefixMaxX.begin(), geom.prefixMaxX.end(), edgeMinX);
    if (startIt == geom.prefixMaxX.end()) {
        return false;
    }

    std::vector<std::pair<double, double>> intervals;
    const std::size_t startIdx = static_cast<std::size_t>(startIt - geom.prefixMaxX.begin());
    for (std::size_t i = startIdx; i < geom.segments.size(); ++i) {
        const VerticalWallSegment& seg = geom.segments[i];
        if (seg.minX > edgeMaxX) {
            break;
        }
        if (seg.maxX < edgeMinX || seg.maxZ < edgeMinZ || seg.minZ > edgeMaxZ) {
            continue;
        }
        if (hasYWindow) {
            const double yEps =
                1e-9 * std::max(1.0, std::max(std::max(std::abs(yWinMin), std::abs(yWinMax)),
                                              seg.maxY - seg.minY));
            if (seg.maxY < yWinMin - yEps || seg.minY > yWinMax + yEps) {
                continue;
            }
        }

        const double wdx = seg.bx - seg.ax;
        const double wdz = seg.bz - seg.az;
        const double wLen = std::hypot(wdx, wdz);
        if (!std::isfinite(wLen) || !(wLen > weldTol)) {
            continue;
        }
        const double sinAngle = std::abs(ux * (wdz / wLen) - uz * (wdx / wLen));
        if (sinAngle > kMaxWallEdgeSinAngle) {
            continue;
        }

        if (seg.panelPerpExtent > 0.0) {
            double tRimA = (seg.ax - ax) * ux + (seg.az - az) * uz;
            double dRimA = (seg.ax - ax) * nx + (seg.az - az) * nz;
            double tRimB = (seg.bx - ax) * ux + (seg.bz - az) * uz;
            double dRimB = (seg.bx - ax) * nx + (seg.bz - az) * nz;
            if (tRimA > tRimB) {
                std::swap(tRimA, tRimB);
                std::swap(dRimA, dRimB);
            }
            const double rimSpanT = tRimB - tRimA;
            if (!(rimSpanT > seamEps)) {
                continue;
            }
            const double rimOv0 = std::max(0.0, tRimA);
            const double rimOv1 = std::min(edgeLen, tRimB);
            if (!(rimOv1 - rimOv0 > seamEps)) {
                continue;
            }
            const double dRimAt0 = dRimA + ((rimOv0 - tRimA) / rimSpanT) * (dRimB - dRimA);
            const double dRimAt1 = dRimA + ((rimOv1 - tRimA) / rimSpanT) * (dRimB - dRimA);
            if (std::max(std::abs(dRimAt0), std::abs(dRimAt1)) > perpTol) {
                continue;
            }
        }

        const double tP0 = (seg.p0x - ax) * ux + (seg.p0z - az) * uz;
        const double tP1 = (seg.p1x - ax) * ux + (seg.p1z - az) * uz;
        const double tP2 = (seg.p2x - ax) * ux + (seg.p2z - az) * uz;
        const double dP0 = (seg.p0x - ax) * nx + (seg.p0z - az) * nz;
        const double dP1 = (seg.p1x - ax) * nx + (seg.p1z - az) * nz;
        const double dP2 = (seg.p2x - ax) * nx + (seg.p2z - az) * nz;

        const double dMin = std::min(dP0, std::min(dP1, dP2));
        const double dMax = std::max(dP0, std::max(dP1, dP2));
        const double triPerpTol = perpTol + seg.panelPerpExtent;
        if (dMax < -triPerpTol || dMin > triPerpTol) {
            continue;
        }

        const double ov0 = std::max(0.0, std::min(tP0, std::min(tP1, tP2)));
        const double ov1 = std::min(edgeLen, std::max(tP0, std::max(tP1, tP2)));
        if (ov1 - ov0 > seamEps) {
            intervals.emplace_back(ov0, ov1);
        }
    }

    if (intervals.empty()) {
        return false;
    }

    std::sort(intervals.begin(), intervals.end(),
              [](const auto& lhs, const auto& rhs) noexcept {
                  if (lhs.first != rhs.first) {
                      return lhs.first < rhs.first;
                  }
                  return lhs.second < rhs.second;
              });

    double curStart = intervals[0].first;
    double curEnd = intervals[0].second;
    for (std::size_t i = 1u; i < intervals.size(); ++i) {
        if (intervals[i].first <= curEnd + seamEps) {
            curEnd = std::max(curEnd, intervals[i].second);
        } else {
            if (curStart < tEye - seamEps && tEye + seamEps < curEnd) {
                return true;
            }
            curStart = intervals[i].first;
            curEnd = intervals[i].second;
        }
    }
    return curStart < tEye - seamEps && tEye + seamEps < curEnd;
}

// Exact horizontal-plane slice check at y = eyeY: requires upright vertical wall triangles
// aligned with the boundary edge to actually intersect y = eyeY within perpTol and form a
// contiguous eye-height wall span strictly containing the camera midpoint (without bridging
// weldTol-sized gaps). Only the contiguous span covering the camera midpoint is reported.
EdgeWallBacking measureEdgeWallBackingAtEyeHeight(const std::vector<pp::BoundaryPoint2D>& polygon,
                                                  std::size_t edgeIndex,
                                                  pp::BoundaryPoint2D eye,
                                                  double eyeY,
                                                  double edgeLen,
                                                  const MeshVerticalWallGeometry& geom,
                                                  bool usedStillBoundaryFallback) {
    EdgeWallBacking result{};
    const std::size_t n = polygon.size();
    if (geom.segments.empty() || n < 3u || edgeIndex >= n ||
        !(edgeLen > 0.0) || !std::isfinite(edgeLen) || !std::isfinite(eyeY)) {
        return result;
    }

    const pp::BoundaryPoint2D& pA = polygon[edgeIndex];
    const pp::BoundaryPoint2D& pB = polygon[(edgeIndex + 1u == n) ? 0u : (edgeIndex + 1u)];
    const double ax = static_cast<double>(pA.x);
    const double az = static_cast<double>(pA.y);
    const double bx = static_cast<double>(pB.x);
    const double bz = static_cast<double>(pB.y);
    const double ux = (bx - ax) / edgeLen;
    const double uz = (bz - az) / edgeLen;
    const double nx = uz;
    const double nz = -ux;

    const double weldTol = std::max(geom.weldTol, 1e-12);
    const double basePerpTol = usedStillBoundaryFallback ? weldTol : (2.0 * weldTol);
    const double perpTol = std::min(basePerpTol, 0.25 * edgeLen);
    constexpr double kMaxWallEdgeSinAngle = 0.01; // ~0.57 deg parallel alignment tolerance

    const double coordScale = std::max(
        1.0,
        std::max(std::max(std::abs(ax), std::abs(bx)),
                 std::max(std::abs(az), std::abs(bz))));
    const double seamEps =
        std::max(1e-9, 64.0 * coordScale * std::numeric_limits<double>::epsilon());
    const double tEye = (static_cast<double>(eye.x) - ax) * ux + (static_cast<double>(eye.y) - az) * uz;
    if (!(tEye > seamEps && tEye < edgeLen - seamEps)) {
        return result;
    }

    const double queryPad = perpTol + geom.maxPanelPerpExtent;
    const double edgeMinX = std::min(ax, bx) - queryPad;
    const double edgeMaxX = std::max(ax, bx) + queryPad;
    const double edgeMinZ = std::min(az, bz) - queryPad;
    const double edgeMaxZ = std::max(az, bz) + queryPad;

    const auto startIt = std::lower_bound(geom.prefixMaxX.begin(), geom.prefixMaxX.end(), edgeMinX);
    if (startIt == geom.prefixMaxX.end()) {
        return result;
    }

    std::vector<std::pair<double, double>> intervals;
    const std::size_t startIdx = static_cast<std::size_t>(startIt - geom.prefixMaxX.begin());
    for (std::size_t i = startIdx; i < geom.segments.size(); ++i) {
        const VerticalWallSegment& seg = geom.segments[i];
        if (seg.minX > edgeMaxX) {
            break;
        }
        if (seg.maxX < edgeMinX || seg.maxZ < edgeMinZ || seg.minZ > edgeMaxZ) {
            continue;
        }

        const double yEps = 1e-9 * std::max(1.0, std::max(std::abs(eyeY), seg.maxY - seg.minY));
        if (eyeY < seg.minY - yEps || eyeY > seg.maxY + yEps) {
            continue;
        }

        const double wdx = seg.bx - seg.ax;
        const double wdz = seg.bz - seg.az;
        const double wLen = std::hypot(wdx, wdz);
        if (!std::isfinite(wLen) || !(wLen > weldTol)) {
            continue;
        }
        const double sinAngle = std::abs(ux * (wdz / wLen) - uz * (wdx / wLen));
        if (sinAngle > kMaxWallEdgeSinAngle) {
            continue;
        }

        if (seg.panelPerpExtent > 0.0) {
            double tRimA = (seg.ax - ax) * ux + (seg.az - az) * uz;
            double dRimA = (seg.ax - ax) * nx + (seg.az - az) * nz;
            double tRimB = (seg.bx - ax) * ux + (seg.bz - az) * uz;
            double dRimB = (seg.bx - ax) * nx + (seg.bz - az) * nz;
            if (tRimA > tRimB) {
                std::swap(tRimA, tRimB);
                std::swap(dRimA, dRimB);
            }
            const double rimSpanT = tRimB - tRimA;
            if (!(rimSpanT > seamEps)) {
                continue;
            }
            const double rimOv0 = std::max(0.0, tRimA);
            const double rimOv1 = std::min(edgeLen, tRimB);
            if (!(rimOv1 - rimOv0 > seamEps)) {
                continue;
            }
            const double dRimAt0 = dRimA + ((rimOv0 - tRimA) / rimSpanT) * (dRimB - dRimA);
            const double dRimAt1 = dRimA + ((rimOv1 - tRimA) / rimSpanT) * (dRimB - dRimA);
            if (std::max(std::abs(dRimAt0), std::abs(dRimAt1)) > perpTol) {
                continue;
            }
        }

        const double vx[3] = {seg.p0x, seg.p1x, seg.p2x};
        const double vy[3] = {seg.p0y, seg.p1y, seg.p2y};
        const double vz[3] = {seg.p0z, seg.p1z, seg.p2z};

        bool haveSlice = false;
        double t0 = 0.0;
        double d0 = 0.0;
        double t1 = 0.0;
        double d1 = 0.0;
        auto addSlicePoint = [&](double px, double pz) noexcept {
            const double t = (px - ax) * ux + (pz - az) * uz;
            const double d = (px - ax) * nx + (pz - az) * nz;
            if (!std::isfinite(t) || !std::isfinite(d)) {
                return;
            }
            if (!haveSlice) {
                t0 = t1 = t;
                d0 = d1 = d;
                haveSlice = true;
            } else {
                if (t < t0) {
                    t0 = t;
                    d0 = d;
                }
                if (t > t1) {
                    t1 = t;
                    d1 = d;
                }
            }
        };

        for (int e = 0; e < 3; ++e) {
            const int eNext = (e + 1) % 3;
            const double du = vy[e] - eyeY;
            const double dv = vy[eNext] - eyeY;
            if (std::abs(du) <= yEps && std::abs(dv) <= yEps) {
                addSlicePoint(vx[e], vz[e]);
                addSlicePoint(vx[eNext], vz[eNext]);
            } else if ((du <= yEps && dv >= -yEps) || (du >= -yEps && dv <= yEps)) {
                const double denom = vy[eNext] - vy[e];
                if (std::abs(denom) > 1e-15) {
                    const double alpha = std::max(0.0, std::min(1.0, (eyeY - vy[e]) / denom));
                    addSlicePoint(vx[e] + alpha * (vx[eNext] - vx[e]),
                                  vz[e] + alpha * (vz[eNext] - vz[e]));
                }
            }
        }

        if (!haveSlice) {
            continue;
        }
        const double spanT = t1 - t0;
        if (!(spanT > seamEps)) {
            continue;
        }
        const double ov0 = std::max(0.0, t0);
        const double ov1 = std::min(edgeLen, t1);
        if (!(ov1 - ov0 > seamEps)) {
            continue;
        }

        const double dAtOv0 = d0 + ((ov0 - t0) / spanT) * (d1 - d0);
        const double dAtOv1 = d0 + ((ov1 - t0) / spanT) * (d1 - d0);
        const double slicePerpTol = perpTol + seg.panelPerpExtent;
        if (std::max(std::abs(dAtOv0), std::abs(dAtOv1)) > slicePerpTol) {
            continue;
        }

        intervals.emplace_back(ov0, ov1);
    }

    if (intervals.empty()) {
        return result;
    }

    std::sort(intervals.begin(), intervals.end(),
              [](const auto& lhs, const auto& rhs) noexcept {
                  if (lhs.first != rhs.first) {
                      return lhs.first < rhs.first;
                  }
                  return lhs.second < rhs.second;
              });

    double curStart = intervals[0].first;
    double curEnd = intervals[0].second;
    std::size_t curFaceCount = 1u;
    for (std::size_t i = 1u; i < intervals.size(); ++i) {
        if (intervals[i].first <= curEnd + seamEps) {
            curEnd = std::max(curEnd, intervals[i].second);
            ++curFaceCount;
        } else {
            if (curStart < tEye - seamEps && tEye + seamEps < curEnd) {
                result.eyeBackedByWall = true;
                result.wallFaceCount = curFaceCount;
                result.wallCoverageRatio = std::min(1.0, std::max(0.0, (curEnd - curStart) / edgeLen));
                return result;
            }
            curStart = intervals[i].first;
            curEnd = intervals[i].second;
            curFaceCount = 1u;
        }
    }
    if (curStart < tEye - seamEps && tEye + seamEps < curEnd) {
        result.eyeBackedByWall = true;
        result.wallFaceCount = curFaceCount;
        result.wallCoverageRatio = std::min(1.0, std::max(0.0, (curEnd - curStart) / edgeLen));
    }
    return result;
}

bool sliceWallSegmentAtY(const VerticalWallSegment& seg,
                         double sliceY,
                         double& outX0,
                         double& outZ0,
                         double& outX1,
                         double& outZ1) noexcept {
    if (!std::isfinite(sliceY)) {
        return false;
    }
    const double yEps = 1e-9 * std::max(1.0, std::max(std::abs(sliceY), seg.maxY - seg.minY));
    if (sliceY < seg.minY - yEps || sliceY > seg.maxY + yEps) {
        return false;
    }
    const double vx[3] = {seg.p0x, seg.p1x, seg.p2x};
    const double vy[3] = {seg.p0y, seg.p1y, seg.p2y};
    const double vz[3] = {seg.p0z, seg.p1z, seg.p2z};

    std::array<std::pair<double, double>, 6> pts{};
    std::size_t ptCount = 0u;
    auto addPt = [&](double px, double pz) noexcept {
        if (!std::isfinite(px) || !std::isfinite(pz) || ptCount >= pts.size()) {
            return;
        }
        pts[ptCount++] = {px, pz};
    };

    for (int e = 0; e < 3; ++e) {
        const int eNext = (e + 1) % 3;
        const double du = vy[e] - sliceY;
        const double dv = vy[eNext] - sliceY;
        if (std::abs(du) <= yEps && std::abs(dv) <= yEps) {
            addPt(vx[e], vz[e]);
            addPt(vx[eNext], vz[eNext]);
        } else if ((du <= yEps && dv >= -yEps) || (du >= -yEps && dv <= yEps)) {
            const double denom = vy[eNext] - vy[e];
            if (std::abs(denom) > 1e-15) {
                const double alpha = std::max(0.0, std::min(1.0, (sliceY - vy[e]) / denom));
                addPt(vx[e] + alpha * (vx[eNext] - vx[e]),
                      vz[e] + alpha * (vz[eNext] - vz[e]));
            }
        }
    }
    if (ptCount < 2u) {
        return false;
    }
    double bestDistSq = -1.0;
    std::size_t bestI = 0u;
    std::size_t bestJ = 1u;
    for (std::size_t i = 0u; i < ptCount; ++i) {
        for (std::size_t j = i + 1u; j < ptCount; ++j) {
            const double dx = pts[j].first - pts[i].first;
            const double dz = pts[j].second - pts[i].second;
            const double dSq = dx * dx + dz * dz;
            if (std::isfinite(dSq) && dSq > bestDistSq) {
                bestDistSq = dSq;
                bestI = i;
                bestJ = j;
            }
        }
    }
    if (!(bestDistSq > 0.0)) {
        return false;
    }
    outX0 = pts[bestI].first;
    outZ0 = pts[bestI].second;
    outX1 = pts[bestJ].first;
    outZ1 = pts[bestJ].second;
    return true;
}

struct StripEyeBacking {
    bool eyeBackedByStrip = false;
    std::size_t wallFaceCount = 0u;
    double spanLength = 0.0;
};

// Exact horizontal-plane slice check against a single validated open strip at y = eyeY:
// requires real strip triangles intersecting y = eyeY within perpTol of eye to form a
// contiguous eye-height wall span strictly containing eye (never bridging gaps).
StripEyeBacking measureStripEyeBacking(const MeshVerticalWallGeometry& stripGeom,
                                       pp::BoundaryPoint2D eye,
                                       double eyeY,
                                       double ux,
                                       double uz,
                                       double nx,
                                       double nz) {
    StripEyeBacking result{};
    if (stripGeom.segments.empty() || !std::isfinite(eyeY) ||
        !std::isfinite(static_cast<double>(eye.x)) ||
        !std::isfinite(static_cast<double>(eye.y))) {
        return result;
    }

    const double ex = static_cast<double>(eye.x);
    const double ez = static_cast<double>(eye.y);
    const double weldTol = std::max(stripGeom.weldTol, 1e-12);
    const double coordScale = std::max(1.0, std::max(std::abs(ex), std::abs(ez)));
    const double seamEps =
        std::max(1e-9, 64.0 * coordScale * std::numeric_limits<double>::epsilon());
    const double perpTol = std::max(
        2.0 * weldTol,
        4.0 * coordScale * static_cast<double>(std::numeric_limits<float>::epsilon()));

    std::vector<std::pair<double, double>> intervals;
    for (const VerticalWallSegment& seg : stripGeom.segments) {
        double q0x = 0.0, q0z = 0.0, q1x = 0.0, q1z = 0.0;
        if (!sliceWallSegmentAtY(seg, eyeY, q0x, q0z, q1x, q1z)) {
            continue;
        }
        double t0 = (q0x - ex) * ux + (q0z - ez) * uz;
        double d0 = (q0x - ex) * nx + (q0z - ez) * nz;
        double t1 = (q1x - ex) * ux + (q1z - ez) * uz;
        double d1 = (q1x - ex) * nx + (q1z - ez) * nz;
        if (!std::isfinite(t0) || !std::isfinite(d0) ||
            !std::isfinite(t1) || !std::isfinite(d1)) {
            continue;
        }
        if (t0 > t1) {
            std::swap(t0, t1);
            std::swap(d0, d1);
        }
        const double spanT = t1 - t0;
        if (!(spanT > seamEps)) {
            continue;
        }

        double aLo = 0.0;
        double aHi = 1.0;
        const double dd = d1 - d0;
        if (std::abs(dd) <= 1e-15) {
            if (std::abs(d0) > perpTol) {
                continue;
            }
        } else {
            const double r0 = (-perpTol - d0) / dd;
            const double r1 = (perpTol - d0) / dd;
            aLo = std::max(0.0, std::min(r0, r1));
            aHi = std::min(1.0, std::max(r0, r1));
            if (!(aHi > aLo)) {
                continue;
            }
        }
        const double ov0 = t0 + aLo * spanT;
        const double ov1 = t0 + aHi * spanT;
        if (ov1 - ov0 > seamEps) {
            intervals.emplace_back(ov0, ov1);
        }
    }

    if (intervals.empty()) {
        return result;
    }
    std::sort(intervals.begin(), intervals.end(),
              [](const auto& lhs, const auto& rhs) noexcept {
                  if (lhs.first != rhs.first) {
                      return lhs.first < rhs.first;
                  }
                  return lhs.second < rhs.second;
              });

    double curStart = intervals[0].first;
    double curEnd = intervals[0].second;
    std::size_t curFaces = 1u;
    auto tryAccept = [&](double lo, double hi, std::size_t faces) noexcept -> bool {
        if (lo < -seamEps && hi > seamEps && (hi - lo) > weldTol) {
            result.eyeBackedByStrip = true;
            result.wallFaceCount = faces;
            result.spanLength = hi - lo;
            return true;
        }
        return false;
    };
    for (std::size_t i = 1u; i < intervals.size(); ++i) {
        if (intervals[i].first <= curEnd + seamEps) {
            curEnd = std::max(curEnd, intervals[i].second);
            ++curFaces;
        } else {
            if (tryAccept(curStart, curEnd, curFaces)) {
                return result;
            }
            curStart = intervals[i].first;
            curEnd = intervals[i].second;
            curFaces = 1u;
        }
    }
    (void)tryAccept(curStart, curEnd, curFaces);
    return result;
}

struct BoundaryWallEdgeInfo {
    std::size_t edgeIndex = 0u;
    bool usesMeasuredOpenStripContact = false;
    std::size_t measuredStripIndex = 0u;
    std::size_t measuredStripCount = 0u;
    std::size_t measuredStripCandidates = 0u;
    pp::BoundaryWallCamera wallCamera{};
    double edgeLength = 0.0;
    bool outwardOpenToInfinity = false;
    double outwardPolygonClearance = 0.0;
    bool outerFrustumOpenToInfinity = false;
    double outerFrustumClearance = 0.0;
    double inwardPolygonDepth = 0.0;
    double verifiedInwardProbeX = 0.0;
    double verifiedInwardProbeZ = 0.0;
    double groundY = 0.0;
    double eyeY = 0.0;
    double headingX = 0.0;
    double headingZ = 1.0;
    double headingYawOffNormalDeg = 0.0;
    double headingOutwardDot = 1.0;
    double pitchDownDeg = kEdgePitchDownDeg;
    EdgeWallBackingKind backingKind = EdgeWallBackingKind::GroundOutlineApproximation;
    EdgeFramingKind framingKind = EdgeFramingKind::OpenOutwardFallback;
    bool realWallBacked = false;
    std::size_t peripheralLeftClearRays = 0u;
    std::size_t peripheralRightClearRays = 0u;
    std::size_t peripheralClearSamples = 0u;
    double peripheralVisibilityScore = 0.0;
    double obliqueEstCoverage = 0.0;
    std::optional<double> peripheralMinClearDist;
    std::size_t meshVerticalWallFaces = 0u;
    std::size_t representableWallBackedEdges = 0u;
    std::size_t validOutwardWallBackedEdges = 0u;
    std::size_t edgeWallFaceCount = 0u;
    double edgeWallCoverage = 0.0;
    std::size_t totalEdges = 0u;
    std::size_t representableEdges = 0u;
    std::size_t validOutwardEdges = 0u;
};

struct MatchedInteriorProof {
    std::size_t openEdgeIndex = 0u;
    std::size_t openSampleIndex = 0u;
    double openEdgeFrac = 0.5;
    pp::BoundaryPoint2D openEyeXZ{};
    double openHeadingX = 0.0;
    double openHeadingZ = 1.0;
    pp::Point openLookDir{};
    double openAzimDeg = 0.0;
    double openPitchDownDeg = 0.0;
    double openFovYDeg = 0.0;
    float openFovYRad = 0.f;
    double openHorizonY = 0.5;
    double matchedHeadingX = 0.0;
    double matchedHeadingZ = 1.0;
    double headingDot = 1.0;
    bool lookDirExact = false;
    bool azimExact = false;
    bool pitchExact = false;
    bool fovExact = false;
    bool horizonExact = false;
    bool fullCustomInterior = false;
    bool intermediateBlendValid = false;
    std::optional<std::uint32_t> insetPercent;
    double requestedInsetDist = 0.0;
    double actualStepFromOpenContact = 0.0;
    double distToBoundaryAlongHeading = 0.0;
};

struct FogViewState {
    pp::BoundaryFogPolicy policy;
    pp::BoundaryFogPolicy outerGroundPolicy;
    bool outerCutoffSeparated = false;
    const char* outerCutoffSource = "same_as_playable";
    pp::BoundaryDistanceSample outerCameraDist{};
    float outerWallOpacityAtCam = 0.f;
    ResolvedStockZoneFog stockFog{};
    bool wallFogClamped = false;
    pp::BoundaryPoint2D cameraXZ{};
    pp::BoundaryViewFogResult viewFog{};
    float cameraWallOpacity = 0.f;
    float pitchRadians = 0.f;
    double horizonY = 0.5;
    double inradius = 0.0;
    double groundY = 0.0;
    double eyeOffset = 0.0;
    std::size_t visibleFaceCount = 0u;
    std::size_t excludedFaceCount = 0u;
    std::optional<BoundaryWallEdgeInfo> wallEdge;
    std::optional<pp::detail::open_wall::OpenWallSelection> openWall;
    std::optional<MatchedInteriorProof> matchedProof;
    bool farClipGuardRequested = false;
    bool farClipGuardActive = false;
    pp::d3d11::BoundaryFarClipGuard farClipGuard{};
    float farClipGuardStart = 0.f;
    float farClipGuardEnd = 0.f;
    CustomFogRangeSpec customFogRange{};
    double customFogRangeScale = 1.0;
    const char* customRangeSource = "stock_stex_tod_and_hunt_ui_high_far";
    bool customRangeClamped = false;
    std::optional<std::uint32_t> fogInsetPercent;
    std::optional<double> pitchDegOverride;
};

std::optional<double> computeRayPolygonHitDistanceFromEdge(
    const std::vector<pp::BoundaryPoint2D>& verts,
    std::size_t skipEdgeIndex,
    double ox,
    double oz,
    double dirX,
    double dirZ,
    double minT = 1e-9) noexcept {
    double bestT = std::numeric_limits<double>::infinity();
    const std::size_t n = verts.size();
    for (std::size_t i = 0u; i < n; ++i) {
        if (i == skipEdgeIndex) {
            continue;
        }
        const std::size_t j = (i + 1u == n) ? 0u : (i + 1u);
        const double ax = static_cast<double>(verts[i].x);
        const double az = static_cast<double>(verts[i].y);
        const double bx = static_cast<double>(verts[j].x);
        const double bz = static_cast<double>(verts[j].y);
        const double ex = bx - ax;
        const double ez = bz - az;
        const double wx = ax - ox;
        const double wz = az - oz;
        const double denom = dirX * ez - dirZ * ex;
        if (std::abs(denom) > 1e-12) {
            const double t = (wx * ez - wz * ex) / denom;
            const double u = (wx * dirZ - wz * dirX) / denom;
            if (std::isfinite(t) && std::isfinite(u) &&
                t > minT && u >= -1e-9 && u <= 1.0 + 1e-9 && t < bestT) {
                bestT = t;
            }
        } else {
            const double crossWD = wx * dirZ - wz * dirX;
            if (std::abs(crossWD) <= 1e-9) {
                const double tA = wx * dirX + wz * dirZ;
                const double tB = (bx - ox) * dirX + (bz - oz) * dirZ;
                if (std::isfinite(tA) && tA > minT && tA < bestT) {
                    bestT = tA;
                }
                if (std::isfinite(tB) && tB > minT && tB < bestT) {
                    bestT = tB;
                }
            }
        }
    }
    if (!std::isfinite(bestT)) {
        return std::nullopt;
    }
    return bestT;
}

// Fast O(1) pre-filter mirroring pp::boundaryWallCamera midpoint representability and outward
// normal derivation so edge selection avoids O(n^3) repeated full polygon validations.
bool tryPredictBoundaryWallCamera(const std::vector<pp::BoundaryPoint2D>& vertices,
                                  double signedArea,
                                  std::size_t edgeIndex,
                                  pp::BoundaryWallCamera& outCam,
                                  double& outEdgeLen) noexcept {
    const std::size_t n = vertices.size();
    if (n < 3u || edgeIndex >= n || !std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
        return false;
    }

    const pp::BoundaryPoint2D& a = vertices[edgeIndex];
    const pp::BoundaryPoint2D& b = vertices[(edgeIndex + 1u == n) ? 0u : (edgeIndex + 1u)];
    const double ax = static_cast<double>(a.x);
    const double ay = static_cast<double>(a.y);
    const double bx = static_cast<double>(b.x);
    const double by = static_cast<double>(b.y);
    const double dx = bx - ax;
    const double dy = by - ay;
    const double edgeLen = std::hypot(dx, dy);
    if (!(edgeLen > 0.0) || !std::isfinite(edgeLen)) {
        return false;
    }

    const double midX = 0.5 * (ax + bx);
    const double midY = 0.5 * (ay + by);
    pp::BoundaryPoint2D eye{
        pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(midX)),
        pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(midY)),
    };

    if (!pp::detail::boundary_fog::pointOnSegmentExact(
            ax, ay, bx, by, static_cast<double>(eye.x), static_cast<double>(eye.y))) {
        float loX = 0.f;
        float hiX = 0.f;
        float loY = 0.f;
        float hiY = 0.f;
        pp::detail::boundary_fog::floatBracket(midX, loX, hiX);
        pp::detail::boundary_fog::floatBracket(midY, loY, hiY);
        const float xs[2] = {loX, hiX};
        const float ys[2] = {loY, hiY};

        bool found = false;
        double bestErr = std::numeric_limits<double>::infinity();
        pp::BoundaryPoint2D bestEye{};
        for (int ix = 0; ix < 2; ++ix) {
            if (ix == 1 && xs[1] == xs[0]) {
                continue;
            }
            for (int iy = 0; iy < 2; ++iy) {
                if (iy == 1 && ys[1] == ys[0]) {
                    continue;
                }
                const double cx = static_cast<double>(xs[ix]);
                const double cy = static_cast<double>(ys[iy]);
                if (!pp::detail::boundary_fog::pointOnSegmentExact(ax, ay, bx, by, cx, cy)) {
                    continue;
                }
                const double err = std::hypot(cx - midX, cy - midY);
                if (!found || err < bestErr) {
                    found = true;
                    bestErr = err;
                    bestEye = pp::BoundaryPoint2D{
                        pp::detail::boundary_fog::normalizeZeroFloat(xs[ix]),
                        pp::detail::boundary_fog::normalizeZeroFloat(ys[iy]),
                    };
                }
            }
        }
        if (!found) {
            return false;
        }
        eye = bestEye;
    }

    const double outwardXD = pp::detail::boundary_fog::clampVal(
        (signedArea > 0.0) ? (dy / edgeLen) : (-dy / edgeLen), -1.0, 1.0);
    const double outwardYD = pp::detail::boundary_fog::clampVal(
        (signedArea > 0.0) ? (-dx / edgeLen) : (dx / edgeLen), -1.0, 1.0);
    const pp::BoundaryPoint2D outward{
        pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outwardXD)),
        pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outwardYD)),
    };
    if (!std::isfinite(outward.x) || !std::isfinite(outward.y) ||
        !(std::hypot(static_cast<double>(outward.x), static_cast<double>(outward.y)) > 0.0)) {
        return false;
    }

    outCam = pp::BoundaryWallCamera{eye, outward};
    outEdgeLen = edgeLen;
    return true;
}

bool verifyOutwardFacingStep(const pp::BoundaryFogPolicy& policy,
                             const pp::BoundaryWallCamera& wallCam,
                             double edgeLen,
                             double inradius,
                             const std::optional<double>& outwardHit,
                             const std::optional<double>& inwardHit,
                             double& outInwardProbeX,
                             double& outInwardProbeZ) {
    const double eyeX = static_cast<double>(wallCam.eye.x);
    const double eyeZ = static_cast<double>(wallCam.eye.y);
    const double rawNx = static_cast<double>(wallCam.outward.x);
    const double rawNz = static_cast<double>(wallCam.outward.y);
    const double nLen = std::hypot(rawNx, rawNz);
    if (!std::isfinite(eyeX) || !std::isfinite(eyeZ) || !std::isfinite(nLen) || !(nLen > 0.0)) {
        return false;
    }
    const double nx = rawNx / nLen;
    const double nz = rawNz / nLen;

    const double coordScale = std::max(1.0, std::max(std::abs(eyeX), std::abs(eyeZ)));
    const double ulpStep = 32.0 * coordScale * static_cast<double>(std::numeric_limits<float>::epsilon());
    const double baseStep = std::min(0.25 * edgeLen, 0.02 * inradius);

    double outStep = baseStep;
    if (outwardHit.has_value() && *outwardHit > 0.0) {
        outStep = std::min(outStep, 0.25 * (*outwardHit));
    }
    outStep = std::max(outStep, ulpStep);

    double inStep = baseStep;
    if (inwardHit.has_value() && *inwardHit > 0.0) {
        inStep = std::min(inStep, 0.25 * (*inwardHit));
    }
    inStep = std::max(inStep, ulpStep);

    const pp::BoundaryPoint2D outPt{
        static_cast<float>(eyeX + outStep * nx),
        static_cast<float>(eyeZ + outStep * nz),
    };
    const pp::BoundaryPoint2D inPt{
        static_cast<float>(eyeX - inStep * nx),
        static_cast<float>(eyeZ - inStep * nz),
    };
    if (!std::isfinite(outPt.x) || !std::isfinite(outPt.y) ||
        !std::isfinite(inPt.x) || !std::isfinite(inPt.y)) {
        return false;
    }

    const pp::BoundaryDistanceSample outSample = policy.measureDistance(outPt);
    const pp::BoundaryDistanceSample inSample = policy.measureDistance(inPt);
    if (outSample.region != pp::BoundaryRegion::Exterior || !(outSample.signedDistance < 0.f) ||
        outSample.boundaryDistance != 0.f) {
        return false;
    }
    if (inSample.region != pp::BoundaryRegion::Interior || !(inSample.signedDistance > 0.f)) {
        return false;
    }

    outInwardProbeX = static_cast<double>(inPt.x);
    outInwardProbeZ = static_cast<double>(inPt.y);
    return true;
}

void computeFogViewEyeHeight(FogViewMode mode,
                             const pp::BoundaryFogPolicy& policy,
                             const pp::ZoneMap& zoneMap,
                             const std::vector<bool>& visibleFaceMask,
                             const std::vector<std::uint32_t>& visibleFaces,
                             const TerrainBounds& bounds,
                             double inradius,
                             double camX,
                             double camZ,
                             double viewDirX,
                             double viewDirZ,
                             const std::optional<pp::BoundaryPoint2D>& inwardGroundProbe,
                             double& outGroundY,
                             double& outEyeY,
                             const VisibleFaceXzBounds* visibleXzBounds = nullptr) {
    TerrainSurfaceSample groundSurf = sampleTerrainSurface(
        zoneMap, visibleFaceMask, visibleFaces, bounds, camX, camZ, visibleXzBounds);
    // On an edge boundary camera, the exact boundary midpoint can sit outside the grid max-edge
    // or welded triangle boundary; sample strictly inward before falling back to nearest vertex.
    if (mode == FogViewMode::Edge && !groundSurf.hasFace) {
        auto tryInteriorGroundProbe = [&](double px, double pz) -> bool {
            const pp::BoundaryPoint2D pt{static_cast<float>(px), static_cast<float>(pz)};
            if (!std::isfinite(pt.x) || !std::isfinite(pt.y)) {
                return false;
            }
            if (policy.measureDistance(pt).region != pp::BoundaryRegion::Interior) {
                return false;
            }
            const TerrainSurfaceSample probe = sampleTerrainSurface(
                zoneMap, visibleFaceMask, visibleFaces, bounds, px, pz, visibleXzBounds, false);
            if (probe.hasFace && std::isfinite(probe.y)) {
                groundSurf = probe;
                return true;
            }
            return false;
        };

        bool foundInterior = false;
        if (inwardGroundProbe.has_value()) {
            foundInterior = tryInteriorGroundProbe(
                static_cast<double>(inwardGroundProbe->x),
                static_cast<double>(inwardGroundProbe->y));
        }
        if (!foundInterior) {
            static constexpr std::array<double, 3> kInwardFracs = {0.005, 0.02, 0.05};
            for (double frac : kInwardFracs) {
                const double step = frac * inradius;
                if (tryInteriorGroundProbe(camX - viewDirX * step, camZ - viewDirZ * step)) {
                    break;
                }
            }
        }
    }
    const double groundY = groundSurf.y;
    const double ySpan = std::max(0.0, bounds.maxP.y - bounds.minP.y);
    const double wallFadeWidth = static_cast<double>(policy.wallFadeWidth());
    // Unverified offline scale-relative eye-height heuristic (+ forward slope-clearance lift
    // below); not a verified Primal Prey 1.0.0.1 live player camera eye offset.
    const double baseEyeOffset = (mode == FogViewMode::Edge)
        ? std::min(0.14 * wallFadeWidth, std::max(0.08 * wallFadeWidth, 0.07 * ySpan))
        : std::min(0.110 * inradius, std::max(0.055 * inradius, 0.18 * ySpan));

    double eyeY = groundY + baseEyeOffset;
    const double maxEyeOffsetMult = (mode == FogViewMode::Edge) ? 1.8 : 2.5;
    if (isInteriorFogView(mode)) {
        const std::array<double, 2> aheadSteps = {0.04 * inradius, 0.08 * inradius};
        for (double step : aheadSteps) {
            const double ax = camX + viewDirX * step;
            const double az = camZ + viewDirZ * step;
            const pp::BoundaryPoint2D aheadPt{static_cast<float>(ax), static_cast<float>(az)};
            if (!std::isfinite(aheadPt.x) || !std::isfinite(aheadPt.y)) {
                continue;
            }
            if (policy.measureDistance(aheadPt).region != pp::BoundaryRegion::Interior) {
                continue;
            }
            const double aheadY = sampleTerrainHeight(
                zoneMap, visibleFaceMask, visibleFaces, bounds, ax, az, visibleXzBounds);
            const double clearanceY = aheadY + 0.35 * baseEyeOffset;
            if (clearanceY > eyeY) {
                eyeY = std::min(clearanceY, groundY + maxEyeOffsetMult * baseEyeOffset);
            }
        }
    } else {
        const std::array<double, 3> aheadSteps = {
            0.05 * wallFadeWidth,
            0.15 * wallFadeWidth,
            0.30 * wallFadeWidth,
        };
        for (double step : aheadSteps) {
            const double ax = camX + viewDirX * step;
            const double az = camZ + viewDirZ * step;
            const pp::BoundaryPoint2D aheadPt{static_cast<float>(ax), static_cast<float>(az)};
            if (!std::isfinite(aheadPt.x) || !std::isfinite(aheadPt.y)) {
                continue;
            }
            const TerrainSurfaceSample aheadSurf = sampleTerrainSurface(
                zoneMap, visibleFaceMask, visibleFaces, bounds, ax, az, visibleXzBounds, false);
            if (!aheadSurf.hasFace || !std::isfinite(aheadSurf.y)) {
                continue;
            }
            const double clearanceY = aheadSurf.y + 0.35 * baseEyeOffset;
            if (clearanceY > eyeY) {
                eyeY = std::min(clearanceY, groundY + maxEyeOffsetMult * baseEyeOffset);
            }
        }
    }
    outGroundY = groundY;
    outEyeY = eyeY;
}

BoundaryWallEdgeInfo selectBoundaryWallEdge(
    const std::vector<pp::BoundaryPoint2D>& polygon,
    const pp::BoundaryFogPolicy& framingPolicy,
    const pp::BoundaryFogPolicy& renderPolicy,
    const pp::ZoneMap& zoneMap,
    const std::vector<bool>& visibleFaceMask,
    const std::vector<std::uint32_t>& visibleFaces,
    const TerrainBounds& bounds,
    const VisibleFaceXzBounds& visibleXzBounds,
    double inradius,
    double aspect,
    bool usedStillBoundaryFallback,
    const std::vector<pp::detail::mesh_boundary::ReconstructedWallFace>* reconstructedWallFaces,
    double reconstructedWeldTol,
    const std::vector<pp::detail::mesh_boundary::MeasuredOpenStrip>* measuredOpenStrips) {
    const std::size_t n = polygon.size();
    pp::require(n >= 3u, "boundary polygon requires at least 3 vertices for edge camera");

    const double signedArea = renderPolicy.polygon().signedArea();
    const auto& cfg = renderPolicy.viewConfig();
    const double origFogEnd = std::max(1e-6, static_cast<double>(cfg.original.fogEnd));
    const double origFar = std::max(1e-6, static_cast<double>(cfg.original.farClip));
    const double framingWallFadeWidth =
        std::max(1e-6, static_cast<double>(framingPolicy.wallFadeWidth()));
    const double renderWallFadeWidth =
        std::max(1e-6, static_cast<double>(renderPolicy.wallFadeWidth()));
    const double ySpan = std::max(0.0, bounds.maxP.y - bounds.minP.y);
    const double edgeBaseEyeOffset =
        std::min(0.14 * framingWallFadeWidth, std::max(0.08 * framingWallFadeWidth, 0.07 * ySpan));
    constexpr double kEdgeMaxEyeOffsetMult = 1.8;
    const MeshVerticalWallGeometry meshWalls =
        (reconstructedWallFaces && !reconstructedWallFaces->empty())
            ? buildMeshWallGeometryFromReconstructed(zoneMap, *reconstructedWallFaces, reconstructedWeldTol)
            : extractMeshVerticalWallSegments(zoneMap);

    pp::FogParams origFog{};
    origFog.enabled = true;
    origFog.start = cfg.original.fogStart;
    origFog.end = cfg.original.fogEnd;
    origFog.color = cfg.color;

    // Classify surfaces from real zone metadata (Section 15 names + Section 23 face codes)
    // so dry perimeter edges are preferred over liquid/water surfaces on ties.
    const pp::detail::mesh_boundary::ZoneMaterialMetadata matMeta =
        pp::detail::mesh_boundary::classifyZoneMaterials(zoneMap);
    auto faceIsDry = [&](std::uint32_t faceIdx) -> bool {
        if (faceIdx >= zoneMap.triangles.size()) {
            return false;
        }
        const auto& tri = zoneMap.triangles[faceIdx];
        const auto fm = pp::detail::mesh_boundary::classifyFaceMaterial(tri, matMeta);
        if (fm.isWaterSurface || fm.isNonRenderedCode) {
            return false;
        }
        if (!tri.layers.empty() && tri.layers[0] < matMeta.textureFlags.size() &&
            (matMeta.textureFlags[tri.layers[0]] & pp::detail::mesh_boundary::kTexLiquid) != 0u) {
            return false;
        }
        return !(fm.anyLiquidTex && !fm.hasSolidTex);
    };

    // Index any visible faces outside or absent from ZoneMap::cells so peripheral terrain probes
    // stay O(1) on real zone grids while remaining exact on overhang or synthetic meshes.
    const double gridScale = static_cast<double>(zoneMap.header.scale);
    const std::size_t gridWidth = static_cast<std::size_t>(zoneMap.header.width);
    const std::size_t gridHeight = static_cast<std::size_t>(zoneMap.header.height);
    bool hasSpatialGrid =
        gridWidth > 0u &&
        gridHeight > 0u &&
        gridWidth <= static_cast<std::size_t>(std::numeric_limits<unsigned>::max()) / gridHeight &&
        std::isfinite(gridScale) && gridScale > 0.0 &&
        zoneMap.cells.size() == gridWidth * gridHeight;
    const double gridMaxX =
        hasSpatialGrid ? (static_cast<double>(zoneMap.header.width) * gridScale) : 0.0;
    const double gridMaxZ =
        hasSpatialGrid ? (static_cast<double>(zoneMap.header.height) * gridScale) : 0.0;
    if (hasSpatialGrid && (!std::isfinite(gridMaxX) || !std::isfinite(gridMaxZ))) {
        hasSpatialGrid = false;
    }

    std::vector<std::uint32_t> offGridVisibleFaces;
    if (hasSpatialGrid) {
        std::vector<bool> indexedInGrid(zoneMap.triangles.size(), false);
        for (const auto& cell : zoneMap.cells) {
            for (unsigned faceId : cell) {
                if (faceId >= zoneMap.triangles.size()) {
                    hasSpatialGrid = false;
                    break;
                }
                const auto& tri = zoneMap.triangles[faceId];
                if (tri.vertices[0] >= zoneMap.vertices.size() ||
                    tri.vertices[1] >= zoneMap.vertices.size() ||
                    tri.vertices[2] >= zoneMap.vertices.size()) {
                    hasSpatialGrid = false;
                    break;
                }
                indexedInGrid[faceId] = true;
            }
            if (!hasSpatialGrid) {
                break;
            }
        }
        if (hasSpatialGrid) {
            for (std::uint32_t faceIdx : visibleFaces) {
                if (faceIdx >= zoneMap.triangles.size()) {
                    continue;
                }
                if (!indexedInGrid[faceIdx]) {
                    offGridVisibleFaces.push_back(faceIdx);
                    continue;
                }
                const auto& tri = zoneMap.triangles[faceIdx];
                bool overhangsGrid = false;
                for (unsigned vIdx : tri.vertices) {
                    if (vIdx >= zoneMap.vertices.size()) {
                        continue;
                    }
                    const pp::Point& p = zoneMap.vertices[vIdx].position;
                    const double px = static_cast<double>(p.x);
                    const double pz = static_cast<double>(p.z);
                    if (!(px >= 0.0 && px < gridMaxX && pz >= 0.0 && pz < gridMaxZ)) {
                        overhangsGrid = true;
                        break;
                    }
                }
                if (overhangsGrid) {
                    offGridVisibleFaces.push_back(faceIdx);
                }
            }
        }
    }
    if (!hasSpatialGrid) {
        offGridVisibleFaces = visibleFaces;
    }

    auto probeVisibleSurfaceFast = [&](double x, double z) -> TerrainSurfaceSample {
        if (!std::isfinite(x) || !std::isfinite(z)) {
            return TerrainSurfaceSample{0.0, 0u, false};
        }

        bool found = false;
        double highestY = -std::numeric_limits<double>::infinity();
        std::uint32_t bestFace = 0u;

        if (hasSpatialGrid) {
            const std::vector<pp::ZoneMap::Crossing> crossings = zoneMap.surfaces(x, z);
            for (const auto& crossing : crossings) {
                if (crossing.face < zoneMap.triangles.size() &&
                    crossing.face < visibleFaceMask.size() &&
                    visibleFaceMask[crossing.face] &&
                    std::isfinite(crossing.y)) {
                    if (!found || crossing.y > highestY) {
                        highestY = crossing.y;
                        bestFace = static_cast<std::uint32_t>(crossing.face);
                        found = true;
                    }
                }
            }
        }

        const bool maybeInsideVisibleBounds =
            !visibleXzBounds.valid ||
            (x >= visibleXzBounds.minX - visibleXzBounds.margin &&
             x <= visibleXzBounds.maxX + visibleXzBounds.margin &&
             z >= visibleXzBounds.minZ - visibleXzBounds.margin &&
             z <= visibleXzBounds.maxZ + visibleXzBounds.margin);
        if (!offGridVisibleFaces.empty() && maybeInsideVisibleBounds) {
            for (std::uint32_t faceIdx : offGridVisibleFaces) {
                if (faceIdx >= zoneMap.triangles.size() ||
                    faceIdx >= visibleFaceMask.size() ||
                    !visibleFaceMask[faceIdx]) {
                    continue;
                }
                const auto& tri = zoneMap.triangles[faceIdx];
                if (tri.vertices[0] >= zoneMap.vertices.size() ||
                    tri.vertices[1] >= zoneMap.vertices.size() ||
                    tri.vertices[2] >= zoneMap.vertices.size()) {
                    continue;
                }
                const pp::Point& a = zoneMap.vertices[tri.vertices[0]].position;
                const pp::Point& b = zoneMap.vertices[tri.vertices[1]].position;
                const pp::Point& c = zoneMap.vertices[tri.vertices[2]].position;
                const double bx = static_cast<double>(b.x) - static_cast<double>(a.x);
                const double bz = static_cast<double>(b.z) - static_cast<double>(a.z);
                const double cx = static_cast<double>(c.x) - static_cast<double>(a.x);
                const double cz = static_cast<double>(c.z) - static_cast<double>(a.z);
                const double det = bx * cz - cx * bz;
                if (std::abs(det) < 1e-12) {
                    continue;
                }
                const double u = ((x - static_cast<double>(a.x)) * cz -
                                  (z - static_cast<double>(a.z)) * cx) / det;
                const double v = ((z - static_cast<double>(a.z)) * bx -
                                  (x - static_cast<double>(a.x)) * bz) / det;
                if (u < -1e-9 || v < -1e-9 || u + v > 1.000000001) {
                    continue;
                }
                const double y = static_cast<double>(a.y) +
                                 u * (static_cast<double>(b.y) - static_cast<double>(a.y)) +
                                 v * (static_cast<double>(c.y) - static_cast<double>(a.y));
                if (std::isfinite(y) && (!found || y > highestY)) {
                    highestY = y;
                    bestFace = faceIdx;
                    found = true;
                }
            }
        }
        return found ? TerrainSurfaceSample{highestY, bestFace, true}
                     : TerrainSurfaceSample{0.0, 0u, false};
    };

    auto probeVisibleSurfaceGridHeight = [&](double x, double z, double& outY) -> bool {
        const TerrainSurfaceSample surf = probeVisibleSurfaceFast(x, z);
        if (surf.hasFace && std::isfinite(surf.y)) {
            outY = surf.y;
            return true;
        }
        return false;
    };

    auto isLocallyConcaveEdge = [&](std::size_t edgeIndex) noexcept -> bool {
        if (n < 4u || edgeIndex >= n || !std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
            return false;
        }
        const std::size_t prevIdx = (edgeIndex == 0u) ? (n - 1u) : (edgeIndex - 1u);
        const std::size_t nextIdx = (edgeIndex + 1u == n) ? 0u : (edgeIndex + 1u);
        const std::size_t nextNextIdx = (nextIdx + 1u == n) ? 0u : (nextIdx + 1u);
        const auto& pPrev = polygon[prevIdx];
        const auto& pA = polygon[edgeIndex];
        const auto& pB = polygon[nextIdx];
        const auto& pNext = polygon[nextNextIdx];
        const int turnA = pp::detail::boundary_fog::orient2dSign(
            static_cast<double>(pPrev.x), static_cast<double>(pPrev.y),
            static_cast<double>(pA.x), static_cast<double>(pA.y),
            static_cast<double>(pB.x), static_cast<double>(pB.y));
        const int turnB = pp::detail::boundary_fog::orient2dSign(
            static_cast<double>(pA.x), static_cast<double>(pA.y),
            static_cast<double>(pB.x), static_cast<double>(pB.y),
            static_cast<double>(pNext.x), static_cast<double>(pNext.y));
        const int reflexSign = (signedArea > 0.0) ? -1 : 1;
        return turnA == reflexSign || turnB == reflexSign;
    };

    struct PreCandidate {
        std::size_t edgeIndex = 0u;
        pp::BoundaryWallCamera predicted{};
        double edgeLen = 0.0;
        bool locallyConcave = false;
    };

    std::vector<PreCandidate> preCandidates;
    preCandidates.reserve(n);
    std::vector<std::size_t> potentialWallBackedPool;
    std::vector<std::size_t> unbackedPool;
    for (std::size_t i = 0u; i < n; ++i) {
        pp::BoundaryWallCamera predicted{};
        double edgeLen = 0.0;
        if (tryPredictBoundaryWallCamera(polygon, signedArea, i, predicted, edgeLen)) {
            double quickGroundY = 0.0;
            const bool hasQuickGround = probeVisibleSurfaceGridHeight(
                static_cast<double>(predicted.eye.x),
                static_cast<double>(predicted.eye.y),
                quickGroundY);
            double yWinMin = 0.0;
            double yWinMax = 0.0;
            if (hasQuickGround) {
                const double yLoBound = quickGroundY + edgeBaseEyeOffset;
                const double yHiBound = quickGroundY + kEdgeMaxEyeOffsetMult * edgeBaseEyeOffset;
                const double yFloatPad =
                    4.0 * std::max(1.0, std::max(std::abs(yLoBound), std::abs(yHiBound))) *
                    static_cast<double>(std::numeric_limits<float>::epsilon());
                yWinMin = yLoBound - yFloatPad;
                yWinMax = yHiBound + yFloatPad;
            }
            const bool potentialEyeBacked = hasPotentialEyeWallBacking(
                polygon, i, predicted.eye, edgeLen, meshWalls,
                usedStillBoundaryFallback, hasQuickGround, yWinMin, yWinMax);
            const std::size_t candIdx = preCandidates.size();
            preCandidates.push_back(PreCandidate{i, predicted, edgeLen, isLocallyConcaveEdge(i)});
            if (potentialEyeBacked) {
                potentialWallBackedPool.push_back(candIdx);
            } else {
                unbackedPool.push_back(candIdx);
            }
        }
    }
    const std::size_t representableCount = preCandidates.size();

    if (preCandidates.empty()) {
        std::ostringstream oss;
        oss << "no edge in supplied boundary polygon (" << n
            << " edges) has a float32-representable midpoint accepted by pp::boundaryWallCamera";
        throw std::runtime_error(oss.str());
    }

    constexpr double kFanAngleRad = 20.0 * kPi / 180.0;
    const double cosFan = std::cos(kFanAngleRad);
    const double sinFan = std::sin(kFanAngleRad);

    const double fovYRad = kFogViewFovYDeg * kPi / 180.0;
    const double safeAspect = (std::isfinite(aspect) && aspect > 0.1) ? aspect : (16.0 / 9.0);
    const double halfFovXRad = std::atan(std::tan(0.5 * fovYRad) * safeAspect);
    const double outerFanRad = std::min(48.0 * kPi / 180.0,
                                        std::max(25.0 * kPi / 180.0, 0.90 * halfFovXRad));
    const double cosOuterFan = std::cos(outerFanRad);
    const double sinOuterFan = std::sin(outerFanRad);

    const double centerGuardRad = std::min(6.0 * kPi / 180.0, 0.14 * halfFovXRad);
    const double cosCenterGuard = std::cos(centerGuardRad);
    const double sinCenterGuard = std::sin(centerGuardRad);

    static constexpr std::size_t kPeriphRaysPerSide = 8u;
    using PeriphHitArray = std::array<std::optional<double>, kPeriphRaysPerSide>;
    const double periphMinRad = 0.22 * halfFovXRad;
    const double periphMaxRad = 0.94 * halfFovXRad;
    std::array<double, kPeriphRaysPerSide> periphCos{};
    std::array<double, kPeriphRaysPerSide> periphSin{};
    for (std::size_t ia = 0u; ia < kPeriphRaysPerSide; ++ia) {
        const double frac = (kPeriphRaysPerSide > 1u)
            ? (static_cast<double>(ia) / static_cast<double>(kPeriphRaysPerSide - 1u))
            : 0.5;
        const double theta = periphMinRad + frac * (periphMaxRad - periphMinRad);
        periphCos[ia] = std::cos(theta);
        periphSin[ia] = std::sin(theta);
    }

    const double edgePitchRad = kEdgePitchDownDeg * kPi / 180.0;
    const double cosEdgePitch = std::cos(edgePitchRad);
    const double sinEdgePitch = std::sin(edgePitchRad);

    struct ScoredCandidate {
        std::size_t candIdx = 0u;
        std::size_t edgeIndex = 0u;
        double edgeLen = 0.0;
        EdgeFramingKind framingKind = EdgeFramingKind::OpenOutwardFallback;
        double score = 0.0;
        bool outwardOpen = false;
        double outwardClearance = 0.0;
        bool outerFrustumOpen = false;
        double outerFrustumClearance = 0.0;
        double inwardDepth = 0.0;
        std::size_t peripheralLeftClearRays = 0u;
        std::size_t peripheralRightClearRays = 0u;
        std::size_t peripheralClearSamples = 0u;
        double peripheralVisScore = 0.0;
        std::optional<double> peripheralMinClearDist;
        EdgeWallBacking backing{};
        std::optional<double> outwardHit;
        std::optional<double> inwardHit;
        double obliqueYawDeg = 0.0;
        double obliqueEstCoverage = 0.0;
        double verifiedInProbeX = 0.0;
        double verifiedInProbeZ = 0.0;
        double baseGroundY = 0.0;
        double baseEyeY = 0.0;
        bool hasBaseHeight = false;
        bool hasSurface = false;
        bool surfaceDry = false;
        bool obliqueCenterClearsFog = false;
    };

    auto probeVisibleSurfaceDry = [&](double x, double z, bool& outDry) -> bool {
        const TerrainSurfaceSample surf = probeVisibleSurfaceFast(x, z);
        if (surf.hasFace && std::isfinite(surf.y)) {
            outDry = faceIsDry(surf.face);
            return true;
        }
        return false;
    };

    // When no closed vertical perimeter wall loop exists, revert edge selection to the 2051
    // (a906cda) open-outward fallback ranking + fixed-yaw oblique framing while preserving real
    // closed-loop selection and Stage-2 measured open-strip validation.
    const bool useLegacyStillFallbackSelection = usedStillBoundaryFallback;

    // Keep evaluation bounded on high-vertex pools by testing all candidates up to 512,
    // or prioritizing locally concave edges alongside longest and strided edges within the pool
    // (or 256 longest + 256 strided in still-boundary fallback mode).
    // Because potentialWallBackedPool is evaluated separately before unbacked fallback, the cap
    // never crowds out eye-backed wall edges on high-vertex ground-outline polygons.
    auto buildBoundedEvalIndices = [&](const std::vector<std::size_t>& pool) -> std::vector<std::size_t> {
        std::vector<std::size_t> evalIndices;
        constexpr std::size_t kMaxFullEval = 512u;
        if (pool.size() <= kMaxFullEval) {
            return pool;
        }
        if (useLegacyStillFallbackSelection) {
            std::vector<std::size_t> byLen = pool;
            constexpr std::size_t kTopByLen = 256u;
            std::partial_sort(
                byLen.begin(),
                byLen.begin() + static_cast<std::ptrdiff_t>(kTopByLen),
                byLen.end(),
                [&](std::size_t lhs, std::size_t rhs) noexcept {
                    if (preCandidates[lhs].edgeLen != preCandidates[rhs].edgeLen) {
                        return preCandidates[lhs].edgeLen > preCandidates[rhs].edgeLen;
                    }
                    return preCandidates[lhs].edgeIndex < preCandidates[rhs].edgeIndex;
                });
            std::vector<bool> picked(preCandidates.size(), false);
            evalIndices.reserve(kMaxFullEval);
            for (std::size_t i = 0u; i < kTopByLen; ++i) {
                picked[byLen[i]] = true;
                evalIndices.push_back(byLen[i]);
            }
            constexpr std::size_t kStridedCount = 256u;
            for (std::size_t s = 0u; s < kStridedCount; ++s) {
                const std::size_t candIdx = pool[(s * pool.size()) / kStridedCount];
                if (!picked[candIdx]) {
                    picked[candIdx] = true;
                    evalIndices.push_back(candIdx);
                }
            }
            return evalIndices;
        }
        std::vector<bool> picked(preCandidates.size(), false);
        evalIndices.reserve(kMaxFullEval);

        std::vector<std::size_t> concaveCandidates;
        for (std::size_t candIdx : pool) {
            if (preCandidates[candIdx].locallyConcave) {
                concaveCandidates.push_back(candIdx);
            }
        }
        constexpr std::size_t kMaxConcaveReserve = 256u;
        if (concaveCandidates.size() <= kMaxConcaveReserve) {
            for (std::size_t candIdx : concaveCandidates) {
                picked[candIdx] = true;
                evalIndices.push_back(candIdx);
            }
        } else {
            for (std::size_t s = 0u; s < kMaxConcaveReserve; ++s) {
                const std::size_t candIdx =
                    concaveCandidates[(s * concaveCandidates.size()) / kMaxConcaveReserve];
                if (!picked[candIdx]) {
                    picked[candIdx] = true;
                    evalIndices.push_back(candIdx);
                }
            }
        }

        std::vector<std::size_t> byLen = pool;
        constexpr std::size_t kTopByLen = 128u;
        const std::size_t topCount = std::min(kTopByLen, byLen.size());
        std::partial_sort(
            byLen.begin(),
            byLen.begin() + static_cast<std::ptrdiff_t>(topCount),
            byLen.end(),
            [&](std::size_t lhs, std::size_t rhs) noexcept {
                if (preCandidates[lhs].edgeLen != preCandidates[rhs].edgeLen) {
                    return preCandidates[lhs].edgeLen > preCandidates[rhs].edgeLen;
                }
                return preCandidates[lhs].edgeIndex < preCandidates[rhs].edgeIndex;
            });
        for (std::size_t i = 0u; i < topCount && evalIndices.size() < kMaxFullEval; ++i) {
            if (!picked[byLen[i]]) {
                picked[byLen[i]] = true;
                evalIndices.push_back(byLen[i]);
            }
        }

        const std::size_t remainingBudget =
            (evalIndices.size() < kMaxFullEval) ? (kMaxFullEval - evalIndices.size()) : 0u;
        if (remainingBudget > 0u) {
            for (std::size_t s = 0u; s < remainingBudget; ++s) {
                const std::size_t candIdx = pool[(s * pool.size()) / remainingBudget];
                if (!picked[candIdx]) {
                    picked[candIdx] = true;
                    evalIndices.push_back(candIdx);
                }
            }
        }
        return evalIndices;
    };

    auto evaluatePool = [&](const std::vector<std::size_t>& pool,
                            EdgeWallBackingKind backingKind,
                            bool requireEyeWallBacking,
                            std::size_t& outValidOutwardCount,
                            std::vector<std::size_t>* outDemotedUnbacked) -> std::optional<BoundaryWallEdgeInfo> {
        outValidOutwardCount = 0u;
        if (pool.empty()) {
            return std::nullopt;
        }

        const std::vector<std::size_t> evalIndices = buildBoundedEvalIndices(pool);
        std::vector<ScoredCandidate> scored;
        scored.reserve(evalIndices.size());

        for (std::size_t candIdx : evalIndices) {
            const PreCandidate& cand = preCandidates[candIdx];
            const pp::BoundaryDistanceSample contact = renderPolicy.measureDistance(cand.predicted.eye);
            if (contact.region != pp::BoundaryRegion::Boundary ||
                contact.signedDistance != 0.f ||
                contact.boundaryDistance != 0.f) {
                continue;
            }

            const double eyeX = static_cast<double>(cand.predicted.eye.x);
            const double eyeZ = static_cast<double>(cand.predicted.eye.y);
            const double rawNx = static_cast<double>(cand.predicted.outward.x);
            const double rawNz = static_cast<double>(cand.predicted.outward.y);
            const double nLen = std::hypot(rawNx, rawNz);
            if (!std::isfinite(nLen) || !(nLen > 0.0)) {
                continue;
            }
            const double nx = rawNx / nLen;
            const double nz = rawNz / nLen;
            const double rx = nz;
            const double rz = -nx;

            const std::optional<double> outwardHit =
                computeRayPolygonHitDistanceFromEdge(polygon, cand.edgeIndex, eyeX, eyeZ, nx, nz);
            const std::optional<double> inwardHit =
                computeRayPolygonHitDistanceFromEdge(polygon, cand.edgeIndex, eyeX, eyeZ, -nx, -nz);

            double inProbeX = eyeX;
            double inProbeZ = eyeZ;
            if (!verifyOutwardFacingStep(
                    renderPolicy, cand.predicted, cand.edgeLen, inradius,
                    outwardHit, inwardHit, inProbeX, inProbeZ)) {
                continue;
            }

            const pp::BoundaryPoint2D inProbePt{
                static_cast<float>(inProbeX),
                static_cast<float>(inProbeZ),
            };
            bool haveCandHeight = false;
            double candGroundY = 0.0;
            double candEyeY = 0.0;
            EdgeWallBacking exactBacking{};
            if (requireEyeWallBacking) {
                computeFogViewEyeHeight(
                    FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                    inradius, eyeX, eyeZ, nx, nz, inProbePt, candGroundY, candEyeY,
                    &visibleXzBounds);
                if (!std::isfinite(candGroundY) || !std::isfinite(candEyeY) ||
                    !std::isfinite(static_cast<float>(candEyeY))) {
                    continue;
                }
                haveCandHeight = true;
                const double camEyeY = static_cast<double>(static_cast<float>(candEyeY));
                exactBacking = measureEdgeWallBackingAtEyeHeight(
                    polygon, cand.edgeIndex, cand.predicted.eye, camEyeY,
                    cand.edgeLen, meshWalls, usedStillBoundaryFallback);
                if (!exactBacking.eyeBackedByWall) {
                    if (outDemotedUnbacked) {
                        outDemotedUnbacked->push_back(candIdx);
                    }
                    continue;
                }
            }

            std::optional<double> centerLeftHit;
            std::optional<double> centerRightHit;
            PeriphHitArray leftPeriphHits{};
            PeriphHitArray rightPeriphHits{};
            bool anyPeriphHitBeforeFogEnd = false;
            double minAnyPeriphHit = std::numeric_limits<double>::infinity();
            if (!useLegacyStillFallbackSelection) {
                // Probe straight-outward center corridor and left/right peripheral frustum rays.
                centerLeftHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosCenterGuard - rx * sinCenterGuard,
                    nz * cosCenterGuard - rz * sinCenterGuard);
                centerRightHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosCenterGuard + rx * sinCenterGuard,
                    nz * cosCenterGuard + rz * sinCenterGuard);

                for (std::size_t ia = 0u; ia < kPeriphRaysPerSide; ++ia) {
                    const double c = periphCos[ia];
                    const double s = periphSin[ia];
                    leftPeriphHits[ia] = computeRayPolygonHitDistanceFromEdge(
                        polygon, cand.edgeIndex, eyeX, eyeZ,
                        nx * c - rx * s, nz * c - rz * s);
                    rightPeriphHits[ia] = computeRayPolygonHitDistanceFromEdge(
                        polygon, cand.edgeIndex, eyeX, eyeZ,
                        nx * c + rx * s, nz * c + rz * s);
                    if (leftPeriphHits[ia].has_value()) {
                        minAnyPeriphHit = std::min(minAnyPeriphHit, *leftPeriphHits[ia]);
                        if (*leftPeriphHits[ia] < origFogEnd) {
                            anyPeriphHitBeforeFogEnd = true;
                        }
                    }
                    if (rightPeriphHits[ia].has_value()) {
                        minAnyPeriphHit = std::min(minAnyPeriphHit, *rightPeriphHits[ia]);
                        if (*rightPeriphHits[ia] < origFogEnd) {
                            anyPeriphHitBeforeFogEnd = true;
                        }
                    }
                }
            }

            const bool centerOpen = !outwardHit.has_value();
            const bool centerClearsFog = centerOpen || (*outwardHit >= origFogEnd);
            const bool centerCorridorClearsFog =
                centerClearsFog &&
                (!centerLeftHit.has_value() || *centerLeftHit >= origFogEnd) &&
                (!centerRightHit.has_value() || *centerRightHit >= origFogEnd);

            const double inwardDepthVal = inwardHit.has_value() ? *inwardHit : 0.0;
            const double wallCoverageScore =
                (requireEyeWallBacking && exactBacking.eyeBackedByWall)
                    ? (2.0 * exactBacking.wallCoverageRatio)
                    : 0.0;

            bool surfaceDry = false;
            bool hasSurface = probeVisibleSurfaceDry(eyeX, eyeZ, surfaceDry);
            if (!hasSurface) {
                hasSurface = probeVisibleSurfaceDry(inProbeX, inProbeZ, surfaceDry);
            }

            EdgeFramingKind framingKind = EdgeFramingKind::OpenOutwardFallback;
            double totalScore = 0.0;
            std::size_t leftClearRays = 0u;
            std::size_t rightClearRays = 0u;
            std::size_t totalClearSamples = 0u;
            double leftVisScore = 0.0;
            double rightVisScore = 0.0;
            double minClearDist = std::numeric_limits<double>::infinity();

            // When the straight-outward center ray exits and peripheral rays re-enter the concave
            // perimeter before origFogEnd, verify actual 3D frustum + fog visibility of neighboring
            // foreground terrain using the exact straight-outward camera pose.
            if (centerClearsFog && anyPeriphHitBeforeFogEnd) {
                if (!haveCandHeight) {
                    computeFogViewEyeHeight(
                        FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces,
                        bounds, inradius, eyeX, eyeZ, nx, nz, inProbePt, candGroundY, candEyeY,
                        &visibleXzBounds);
                    haveCandHeight = std::isfinite(candGroundY) && std::isfinite(candEyeY) &&
                                     std::isfinite(static_cast<float>(candEyeY));
                }

                if (haveCandHeight) {
                    const double actualEyeOffset = candEyeY - candGroundY;
                    const double nearPlane = std::max(
                        origFar * 1e-4,
                        std::min(origFar * 0.01,
                                 std::min(0.20 * actualEyeOffset, 0.005 * inradius)));
                    const Vec3d straightLook = normalize3(
                        Vec3d{nx * cosEdgePitch, -sinEdgePitch, nz * cosEdgePitch},
                        Vec3d{nx, -0.17, nz});

                    pp::CameraPose candPose{};
                    candPose.eye = pp::Point{
                        cand.predicted.eye.x,
                        static_cast<float>(candEyeY),
                        cand.predicted.eye.y,
                    };
                    candPose.lookDirection = pp::Point{
                        static_cast<float>(straightLook.x),
                        static_cast<float>(straightLook.y),
                        static_cast<float>(straightLook.z),
                    };
                    candPose.up = pp::Point{0.f, 1.f, 0.f};
                    candPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    pp::PerspectiveParams candPersp{};
                    candPersp.verticalFovRadians = static_cast<float>(fovYRad);
                    candPersp.aspectRatio = static_cast<float>(safeAspect);
                    candPersp.nearPlane = static_cast<float>(nearPlane);
                    candPersp.farPlane = cfg.original.farClip;
                    candPersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    bool matsOk = false;
                    pp::CameraMatrices candMats{};
                    try {
                        candMats = pp::buildCameraMatrices(candPose, candPersp);
                        matsOk = true;
                    } catch (const std::exception&) {
                        matsOk = false;
                    }

                    if (matsOk) {
                        constexpr std::size_t kDepthSamples = 10u;
                        constexpr double kMinClearVisibility = 0.15;
                        const double tMax = std::min(origFogEnd * 0.98, origFar * 0.98);

                        auto evaluatePeripheralSide =
                            [&](double sideSign,
                                const PeriphHitArray& hits,
                                std::size_t& outClearRays,
                                double& outVisScore) {
                                outClearRays = 0u;
                                outVisScore = 0.0;
                                for (std::size_t ia = 0u; ia < kPeriphRaysPerSide; ++ia) {
                                    if (!hits[ia].has_value() || !(*hits[ia] < origFogEnd)) {
                                        continue;
                                    }
                                    const double tStart = std::max(nearPlane * 1.25, *hits[ia]);
                                    if (!(tMax > tStart)) {
                                        continue;
                                    }
                                    const double rayX = nx * periphCos[ia] + sideSign * rx * periphSin[ia];
                                    const double rayZ = nz * periphCos[ia] + sideSign * rz * periphSin[ia];

                                    bool haveTerrainOnRay = false;
                                    bool prevSampleWasInteriorTerrain = false;
                                    double rayMaxNdcY = -1.0;
                                    double rayVisSum = 0.0;
                                    std::size_t rayClearSamples = 0u;

                                    for (std::size_t id = 0u; id < kDepthSamples; ++id) {
                                        const double u =
                                            (static_cast<double>(id) + 0.5) /
                                            static_cast<double>(kDepthSamples);
                                        const double r = tStart + (u * u) * (tMax - tStart);
                                        const double px = eyeX + r * rayX;
                                        const double pz = eyeZ + r * rayZ;
                                        const float fpx = static_cast<float>(px);
                                        const float fpz = static_cast<float>(pz);
                                        if (!std::isfinite(fpx) || !std::isfinite(fpz)) {
                                            prevSampleWasInteriorTerrain = false;
                                            continue;
                                        }

                                        const TerrainSurfaceSample surf = probeVisibleSurfaceFast(px, pz);
                                        if (!surf.hasFace || !std::isfinite(surf.y) ||
                                            !std::isfinite(static_cast<float>(surf.y))) {
                                            prevSampleWasInteriorTerrain = false;
                                            continue;
                                        }

                                        const pp::ClipPoint clip = pp::transformToClip(
                                            pp::Point{fpx, static_cast<float>(surf.y), fpz},
                                            candMats.viewProjection);
                                        if (!std::isfinite(clip.x) || !std::isfinite(clip.y) ||
                                            !std::isfinite(clip.z) || !std::isfinite(clip.w) ||
                                            !(clip.w > 0.f) || clip.z < 0.f || clip.z > clip.w) {
                                            prevSampleWasInteriorTerrain = false;
                                            continue;
                                        }

                                        const double ndcX =
                                            static_cast<double>(clip.x) / static_cast<double>(clip.w);
                                        const double ndcY =
                                            static_cast<double>(clip.y) / static_cast<double>(clip.w);
                                        if (!std::isfinite(ndcX) || !std::isfinite(ndcY) ||
                                            std::abs(ndcX) > 1.0) {
                                            prevSampleWasInteriorTerrain = false;
                                            continue;
                                        }

                                        double deltaY = 0.0;
                                        const double prevTop = std::min(1.0, std::max(-1.0, rayMaxNdcY));
                                        const double currTop = std::min(1.0, std::max(-1.0, ndcY));
                                        if (prevSampleWasInteriorTerrain &&
                                            ndcY > rayMaxNdcY && currTop > prevTop) {
                                            deltaY = currTop - prevTop;
                                        }
                                        const bool unoccludedInView =
                                            ((ndcY >= -1.0 && ndcY <= 1.0) &&
                                             (!haveTerrainOnRay || ndcY > rayMaxNdcY)) ||
                                            (prevSampleWasInteriorTerrain && deltaY > 0.0);
                                        haveTerrainOnRay = true;
                                        rayMaxNdcY = std::max(rayMaxNdcY, ndcY);

                                        const pp::BoundaryDistanceSample bd =
                                            renderPolicy.measureDistance(pp::BoundaryPoint2D{fpx, fpz});
                                        if (bd.region != pp::BoundaryRegion::Interior ||
                                            !(bd.boundaryDistance > 0.f)) {
                                            prevSampleWasInteriorTerrain = false;
                                            continue;
                                        }
                                        prevSampleWasInteriorTerrain = true;
                                        if (!unoccludedInView) {
                                            continue;
                                        }

                                        const double distFog = static_cast<double>(
                                            pp::evaluateLinearFogOpacity(origFog, clip.w));
                                        const double effFade = evaluateShaderEffectiveWallFadeWidth(
                                            renderWallFadeWidth, static_cast<double>(clip.w));
                                        double wallOpacity = 0.0;
                                        if (!(effFade > 0.0)) {
                                            wallOpacity = 0.0;
                                        } else if (static_cast<double>(bd.boundaryDistance) < effFade) {
                                            const double rem =
                                                (effFade - static_cast<double>(bd.boundaryDistance)) / effFade;
                                            wallOpacity = pp::detail::boundary_fog::smootherstep01(rem);
                                        }
                                        const double combinedFog = std::max(distFog, wallOpacity);
                                        const double vis = std::max(0.0, 1.0 - combinedFog);
                                        if (vis >= kMinClearVisibility) {
                                            const double dryWeight = faceIsDry(surf.face) ? 1.0 : 0.70;
                                            const double yMargin = std::max(
                                                0.0, std::min(1.0, (1.0 - std::abs(currTop)) / 0.20));
                                            const double yWeight = 0.5 + 0.5 * yMargin;
                                            rayVisSum += (deltaY + 0.025) * vis * dryWeight * yWeight;
                                            ++rayClearSamples;
                                            ++totalClearSamples;
                                            minClearDist = std::min(minClearDist, r);
                                        }
                                    }

                                    if (rayClearSamples > 0u && rayVisSum > 0.0) {
                                        ++outClearRays;
                                        outVisScore += rayVisSum;
                                    }
                                }
                            };

                        evaluatePeripheralSide(-1.0, leftPeriphHits, leftClearRays, leftVisScore);
                        evaluatePeripheralSide(1.0, rightPeriphHits, rightClearRays, rightVisScore);

                        const std::size_t totalClearRays = leftClearRays + rightClearRays;
                        const double totalVis = leftVisScore + rightVisScore;
                        if (totalClearRays > 0u && totalClearSamples > 0u && totalVis > 0.0) {
                            if (centerOpen && centerCorridorClearsFog) {
                                framingKind = EdgeFramingKind::ConcavePeripheralOpenCenter;
                            } else if (centerOpen) {
                                framingKind = EdgeFramingKind::ConcavePeripheralNarrowExit;
                            } else {
                                framingKind = EdgeFramingKind::ConcavePeripheralFogCleared;
                            }

                            const double visTerm = 10.0 * (totalVis / (totalVis + 0.6));
                            const double breadthTerm =
                                4.0 * std::min(1.0, static_cast<double>(totalClearRays) / 8.0);
                            const double bilateralTerm =
                                (leftClearRays > 0u && rightClearRays > 0u)
                                    ? (2.5 * std::min(1.0, std::min(leftVisScore, rightVisScore) / 0.20))
                                    : 0.0;

                            const double nearClipSafe =
                                std::max(nearPlane * 3.0, 0.03 * origFogEnd);
                            const double nearClearanceScore =
                                (std::isfinite(minAnyPeriphHit) && minAnyPeriphHit < nearClipSafe)
                                    ? (2.5 * std::max(0.0, minAnyPeriphHit / nearClipSafe))
                                    : 2.5;
                            const double foregroundProxScore =
                                (!std::isfinite(minClearDist))
                                    ? 0.0
                                    : (minClearDist <= 0.65 * origFogEnd
                                           ? 1.5
                                           : (1.5 * std::max(0.0,
                                                             (origFogEnd - minClearDist) /
                                                                 (0.35 * origFogEnd))));

                            const double centerLeftOpenScore = !centerLeftHit.has_value()
                                ? 1.5
                                : (0.75 * std::min(1.0, *centerLeftHit / origFar));
                            const double centerRightOpenScore = !centerRightHit.has_value()
                                ? 1.5
                                : (0.75 * std::min(1.0, *centerRightHit / origFar));
                            const bool innerChannelSpacious =
                                (!leftPeriphHits[0].has_value() || *leftPeriphHits[0] >= 0.35 * origFogEnd) ||
                                (!rightPeriphHits[0].has_value() || *rightPeriphHits[0] >= 0.35 * origFogEnd);
                            const double centerSpaciousScore = innerChannelSpacious ? 1.0 : 0.0;

                            const double edgeLenScore =
                                2.0 * std::min(1.0, cand.edgeLen / std::max(1e-6, 0.10 * inradius));
                            const double inwardDepthScore =
                                1.5 * std::min(1.0, inwardDepthVal / framingWallFadeWidth);
                            const double surfaceScore =
                                hasSurface ? (surfaceDry ? 1.5 : 0.75) : 0.0;

                            totalScore = visTerm + breadthTerm + bilateralTerm +
                                         nearClearanceScore + foregroundProxScore +
                                         centerLeftOpenScore + centerRightOpenScore +
                                         centerSpaciousScore + edgeLenScore +
                                         inwardDepthScore + surfaceScore + wallCoverageScore;
                        }
                    }
                }
            }

            if (framingKind == EdgeFramingKind::OpenOutwardFallback) {
                const std::optional<double> leftHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosFan - rx * sinFan, nz * cosFan - rz * sinFan);
                const std::optional<double> rightHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosFan + rx * sinFan, nz * cosFan + rz * sinFan);
                const std::optional<double> outerLeftHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosOuterFan - rx * sinOuterFan, nz * cosOuterFan - rz * sinOuterFan);
                const std::optional<double> outerRightHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, cand.edgeIndex, eyeX, eyeZ,
                    nx * cosOuterFan + rx * sinOuterFan, nz * cosOuterFan + rz * sinOuterFan);
                if (outerLeftHit.has_value()) {
                    minAnyPeriphHit = std::min(minAnyPeriphHit, *outerLeftHit);
                }
                if (outerRightHit.has_value()) {
                    minAnyPeriphHit = std::min(minAnyPeriphHit, *outerRightHit);
                }

                const double openCenterScore = !outwardHit.has_value()
                    ? 20.0
                    : (10.0 * std::min(1.0, *outwardHit / origFar));
                const double openLeftScore = !leftHit.has_value()
                    ? 4.0
                    : (2.0 * std::min(1.0, *leftHit / origFar));
                const double openRightScore = !rightHit.has_value()
                    ? 4.0
                    : (2.0 * std::min(1.0, *rightHit / origFar));
                const double openOuterLeftScore = !outerLeftHit.has_value()
                    ? 2.0
                    : (1.0 * std::min(1.0, *outerLeftHit / origFar));
                const double openOuterRightScore = !outerRightHit.has_value()
                    ? 2.0
                    : (1.0 * std::min(1.0, *outerRightHit / origFar));
                const double edgeLenScore =
                    4.0 * std::min(1.0, cand.edgeLen / std::max(1e-6, 0.25 * inradius));
                const double inwardDepthScore =
                    3.0 * std::min(1.0, inwardDepthVal / framingWallFadeWidth);
                const double surfaceScore = hasSurface ? (surfaceDry ? 2.5 : 1.5) : 0.0;

                totalScore = openCenterScore + openLeftScore + openRightScore +
                             openOuterLeftScore + openOuterRightScore +
                             edgeLenScore + inwardDepthScore + surfaceScore + wallCoverageScore;
            }

            const bool outerOpen = !std::isfinite(minAnyPeriphHit);
            const std::optional<double> minClearOpt =
                std::isfinite(minClearDist) ? std::optional<double>(minClearDist) : std::nullopt;

            ScoredCandidate sc{};
            sc.candIdx = candIdx;
            sc.edgeIndex = cand.edgeIndex;
            sc.edgeLen = cand.edgeLen;
            sc.framingKind = framingKind;
            sc.score = totalScore;
            sc.outwardOpen = centerOpen;
            sc.outwardClearance =
                outwardHit.has_value() ? *outwardHit : std::numeric_limits<double>::infinity();
            sc.outerFrustumOpen = outerOpen;
            sc.outerFrustumClearance = minAnyPeriphHit;
            sc.inwardDepth = inwardDepthVal;
            sc.peripheralLeftClearRays = leftClearRays;
            sc.peripheralRightClearRays = rightClearRays;
            sc.peripheralClearSamples = totalClearSamples;
            sc.peripheralVisScore = leftVisScore + rightVisScore;
            sc.peripheralMinClearDist = minClearOpt;
            sc.backing = exactBacking;
            sc.outwardHit = outwardHit;
            sc.inwardHit = inwardHit;
            sc.verifiedInProbeX = inProbeX;
            sc.verifiedInProbeZ = inProbeZ;
            sc.baseGroundY = candGroundY;
            sc.baseEyeY = candEyeY;
            sc.hasBaseHeight = haveCandHeight;
            sc.hasSurface = hasSurface;
            sc.surfaceDry = surfaceDry;
            scored.push_back(sc);
        }

        outValidOutwardCount = scored.size();
        if (scored.empty()) {
            return std::nullopt;
        }

        std::sort(scored.begin(), scored.end(),
                  [requireEyeWallBacking](const ScoredCandidate& a, const ScoredCandidate& b) noexcept {
                      const int rankA = edgeFramingRank(a.framingKind);
                      const int rankB = edgeFramingRank(b.framingKind);
                      if (rankA != rankB) {
                          return rankA > rankB;
                      }
                      if (a.score != b.score) {
                          return a.score > b.score;
                      }
                      if (requireEyeWallBacking &&
                          a.backing.wallCoverageRatio != b.backing.wallCoverageRatio) {
                          return a.backing.wallCoverageRatio > b.backing.wallCoverageRatio;
                      }
                      if (a.edgeLen != b.edgeLen) {
                          return a.edgeLen > b.edgeLen;
                      }
                      return a.edgeIndex < b.edgeIndex;
                  });

        // Materialize a ranked valid edge directly via pp::boundaryWallCamera and verify exact
        // boundary contact, outward polarity, eye-height wall overlap (when required), and
        // configured fog/far-clip equality.
        auto materializeCandidate = [&](const ScoredCandidate& cand,
                                        bool demoteIfUnbacked) -> std::optional<BoundaryWallEdgeInfo> {
            pp::BoundaryWallCamera wallCam{};
            try {
                wallCam = pp::boundaryWallCamera(polygon, cand.edgeIndex);
            } catch (const std::invalid_argument&) {
                return std::nullopt;
            }

            const pp::BoundaryDistanceSample dist = renderPolicy.measureDistance(wallCam.eye);
            const pp::BoundaryViewFogResult view = renderPolicy.evaluateViewFog(wallCam.eye);
            const pp::BoundaryWallSample wall = renderPolicy.evaluateWallOpacity(wallCam.eye);
            const bool exactContact =
                dist.region == pp::BoundaryRegion::Boundary &&
                dist.signedDistance == 0.f &&
                dist.boundaryDistance == 0.f &&
                view.region == pp::BoundaryRegion::Boundary &&
                view.signedDistance == 0.f &&
                view.boundaryDistance == 0.f &&
                view.blendFactor == 0.f &&
                view.fog.enabled &&
                view.fog.start == cfg.original.fogStart &&
                view.fog.end == cfg.original.fogEnd &&
                view.farClip == cfg.original.farClip &&
                view.fog.color == cfg.color &&
                wall.region == pp::BoundaryRegion::Boundary &&
                wall.signedDistance == 0.f &&
                wall.boundaryDistance == 0.f &&
                wall.opacity == 1.f;
            if (!exactContact) {
                return std::nullopt;
            }

            double verifiedInX = 0.0;
            double verifiedInZ = 0.0;
            if (!verifyOutwardFacingStep(
                    renderPolicy, wallCam, cand.edgeLen, inradius,
                    cand.outwardHit, cand.inwardHit, verifiedInX, verifiedInZ)) {
                return std::nullopt;
            }

            const double rawOutX = static_cast<double>(wallCam.outward.x);
            const double rawOutZ = static_cast<double>(wallCam.outward.y);
            const double rawOutLen = std::hypot(rawOutX, rawOutZ);
            if (!std::isfinite(rawOutLen) || !(rawOutLen > 0.0)) {
                return std::nullopt;
            }
            const double outX = rawOutX / rawOutLen;
            const double outZ = rawOutZ / rawOutLen;
            double headX = outX;
            double headZ = outZ;
            if (cand.framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
                const double yawRad = cand.obliqueYawDeg * kPi / 180.0;
                const double cy = std::cos(yawRad);
                const double sy = std::sin(yawRad);
                const double outRx = outZ;
                const double outRz = -outX;
                const double rawHeadX = outX * cy + outRx * sy;
                const double rawHeadZ = outZ * cy + outRz * sy;
                const double headLen = std::hypot(rawHeadX, rawHeadZ);
                if (!std::isfinite(headLen) || !(headLen > 0.0)) {
                    return std::nullopt;
                }
                headX = rawHeadX / headLen;
                headZ = rawHeadZ / headLen;
                if (!(headX * outX + headZ * outZ > 0.0)) {
                    return std::nullopt;
                }
            }

            const pp::BoundaryPoint2D verifiedInPt{
                static_cast<float>(verifiedInX),
                static_cast<float>(verifiedInZ),
            };
            double finalGroundY = 0.0;
            double finalEyeY = 0.0;
            computeFogViewEyeHeight(
                FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                inradius, static_cast<double>(wallCam.eye.x), static_cast<double>(wallCam.eye.y),
                headX, headZ, verifiedInPt,
                finalGroundY, finalEyeY, &visibleXzBounds);
            if (!std::isfinite(finalGroundY) || !std::isfinite(finalEyeY) ||
                !std::isfinite(static_cast<float>(finalEyeY))) {
                return std::nullopt;
            }

            EdgeWallBacking finalBacking{};
            if (requireEyeWallBacking) {
                const double finalCamEyeY = static_cast<double>(static_cast<float>(finalEyeY));
                finalBacking = measureEdgeWallBackingAtEyeHeight(
                    polygon, cand.edgeIndex, wallCam.eye, finalCamEyeY,
                    cand.edgeLen, meshWalls, usedStillBoundaryFallback);
                if (!finalBacking.eyeBackedByWall) {
                    if (demoteIfUnbacked && outDemotedUnbacked) {
                        outDemotedUnbacked->push_back(cand.candIdx);
                    }
                    return std::nullopt;
                }
            }

            BoundaryWallEdgeInfo info{};
            info.edgeIndex = cand.edgeIndex;
            info.wallCamera = wallCam;
            info.edgeLength = cand.edgeLen;
            info.outwardOpenToInfinity = cand.outwardOpen;
            info.outwardPolygonClearance = cand.outwardClearance;
            info.outerFrustumOpenToInfinity = cand.outerFrustumOpen;
            info.outerFrustumClearance = cand.outerFrustumClearance;
            info.inwardPolygonDepth = cand.inwardDepth;
            info.verifiedInwardProbeX = verifiedInX;
            info.verifiedInwardProbeZ = verifiedInZ;
            info.groundY = finalGroundY;
            info.eyeY = finalEyeY;
            info.headingX = headX;
            info.headingZ = headZ;
            info.headingYawOffNormalDeg =
                (cand.framingKind == EdgeFramingKind::ObliqueOutwardFallback)
                    ? cand.obliqueYawDeg
                    : 0.0;
            info.headingOutwardDot = headX * outX + headZ * outZ;
            info.backingKind = backingKind;
            info.framingKind = cand.framingKind;
            info.realWallBacked = requireEyeWallBacking && finalBacking.eyeBackedByWall;
            info.peripheralLeftClearRays = cand.peripheralLeftClearRays;
            info.peripheralRightClearRays = cand.peripheralRightClearRays;
            info.peripheralClearSamples = cand.peripheralClearSamples;
            info.peripheralVisibilityScore = cand.peripheralVisScore;
            info.obliqueEstCoverage = cand.obliqueEstCoverage;
            info.peripheralMinClearDist = cand.peripheralMinClearDist;
            info.meshVerticalWallFaces = meshWalls.segments.size();
            info.edgeWallFaceCount = info.realWallBacked ? finalBacking.wallFaceCount : 0u;
            info.edgeWallCoverage = info.realWallBacked ? finalBacking.wallCoverageRatio : 0.0;
            info.totalEdges = n;
            info.representableEdges = representableCount;
            info.validOutwardEdges = outValidOutwardCount;
            return info;
        };

        if (!useLegacyStillFallbackSelection) {
            // 1. Always prefer valid straight-outward candidates seeing concave peripheral terrain.
            // Confirmed loops stay strictly on straight-outward wall contact (no oblique yaw rotation);
            // fallback framing when no closed wall loop exists stays on the untouched still-boundary path.
            for (const ScoredCandidate& cand : scored) {
                if (cand.framingKind == EdgeFramingKind::OpenOutwardFallback) {
                    break;
                }
                if (std::optional<BoundaryWallEdgeInfo> materialized =
                        materializeCandidate(cand, true);
                    materialized.has_value()) {
                    return materialized;
                }
            }
        }

        // 2. Straight-outward open boundary edge (or 2051 open-outward selection when real wall
        // loop is absent, paired with chooseEdgeObliqueFraming in buildFogViewSetup).
        for (const ScoredCandidate& cand : scored) {
            if (cand.framingKind != EdgeFramingKind::OpenOutwardFallback) {
                continue;
            }
            if (std::optional<BoundaryWallEdgeInfo> materialized =
                    materializeCandidate(cand, true);
                materialized.has_value()) {
                return materialized;
            }
        }
        return std::nullopt;
    };

    // Always prefer edges whose existing vertical wall triangles actually span the camera
    // midpoint at eye height when available.
    std::size_t validWallBackedOutwardCount = 0u;
    std::vector<std::size_t> demotedFromWallPool;
    const EdgeWallBackingKind backedKind = usedStillBoundaryFallback
        ? EdgeWallBackingKind::PartialMeshWall
        : EdgeWallBackingKind::MeshVerticalLoop;
    if (std::optional<BoundaryWallEdgeInfo> backedChoice =
            evaluatePool(potentialWallBackedPool, backedKind, true,
                         validWallBackedOutwardCount, &demotedFromWallPool);
        backedChoice.has_value()) {
        const std::size_t reportedWallBackedEdges =
            (potentialWallBackedPool.size() >= demotedFromWallPool.size())
                ? (potentialWallBackedPool.size() - demotedFromWallPool.size())
                : 0u;
        backedChoice->representableWallBackedEdges = reportedWallBackedEdges;
        backedChoice->validOutwardWallBackedEdges = validWallBackedOutwardCount;
        if (!useLegacyStillFallbackSelection) {
            if (backedChoice->framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
                std::ostringstream note;
                note << std::fixed
                     << "PreyZoneCapture note: --fog-view edge found no concave wall-backed "
                     << "perimeter edge seeing peripheral foreground terrain along straight "
                     << "outward normal; using oblique outward fallback at exact contact "
                     << "edge_index=" << backedChoice->edgeIndex
                     << " heading_yaw_deg=" << std::setprecision(2)
                     << backedChoice->headingYawOffNormalDeg
                     << " heading_outward_dot=" << std::setprecision(4)
                     << backedChoice->headingOutwardDot
                     << " est_terrain_coverage_pct=" << std::setprecision(1)
                     << (backedChoice->obliqueEstCoverage * 100.0) << "\n";
                std::cerr << note.str();
            } else if (backedChoice->framingKind == EdgeFramingKind::OpenOutwardFallback) {
                std::cerr << "PreyZoneCapture note: --fog-view edge found no concave wall-backed "
                          << "perimeter edge seeing peripheral foreground terrain along straight "
                          << "outward normal; using open straight-outward wall-backed edge_index="
                          << backedChoice->edgeIndex << "\n";
            }
        }
        return *backedChoice;
    }

    // Stage 2 (offline fallback only): when no closed perimeter loop exists and no polygon edge
    // is wall-backed, check whether any validated measured open strip can establish eye-height
    // wall contact with proven outward polarity and exact Boundary/Exterior original-fog contact
    // (never faking or modifying the polygon).
    std::size_t measuredStripCount =
        (usedStillBoundaryFallback && measuredOpenStrips) ? measuredOpenStrips->size() : 0u;
    std::size_t validOpenStripContacts = 0u;
    std::size_t stripRejectInterior = 0u;
    std::size_t stripRejectOffset = 0u;
    std::size_t stripRejectOutward = 0u;
    std::size_t stripRejectInwardTerrain = 0u;
    std::size_t stripRejectEyeY = 0u;
    if (usedStillBoundaryFallback && measuredOpenStrips && !measuredOpenStrips->empty()) {
        enum class StripOutwardReject : std::uint8_t {
            Ok = 0,
            InteriorContact = 1,
            TooFarExterior = 2,
            AmbiguousOrUnprovenOutward = 3,
            NoInwardTerrainSupport = 4,
        };

        const double weldTol = std::max(meshWalls.weldTol, 1e-12);
        const double maxStripExteriorOffset = std::min(framingWallFadeWidth, 0.20 * inradius);

        auto verifyStripOutwardSingle =
            [&](pp::BoundaryPoint2D pt,
                double candNx,
                double candNz,
                double spanLen,
                double& outInProbeX,
                double& outInProbeZ,
                std::optional<double>& outOutwardHit,
                std::optional<double>& outInwardHit) -> StripOutwardReject {
            if (!std::isfinite(pt.x) || !std::isfinite(pt.y) ||
                !std::isfinite(candNx) || !std::isfinite(candNz)) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }
            const pp::BoundaryDistanceSample ptSample = renderPolicy.measureDistance(pt);
            if (ptSample.region == pp::BoundaryRegion::Interior) {
                return StripOutwardReject::InteriorContact;
            }
            const double dExt = (ptSample.region == pp::BoundaryRegion::Exterior)
                ? std::abs(static_cast<double>(ptSample.signedDistance))
                : 0.0;
            if (!std::isfinite(dExt) || dExt > maxStripExteriorOffset) {
                return StripOutwardReject::TooFarExterior;
            }

            const double ptX = static_cast<double>(pt.x);
            const double ptZ = static_cast<double>(pt.y);
            const double coordScale = std::max(1.0, std::max(std::abs(ptX), std::abs(ptZ)));
            const double ulpStep =
                32.0 * coordScale * static_cast<double>(std::numeric_limits<float>::epsilon());
            const double baseStep =
                std::max(ulpStep, std::min(0.25 * std::max(spanLen, weldTol), 0.02 * inradius));

            const double minRayT = (dExt == 0.0) ? std::max(1e-6, 4.0 * ulpStep) : 1e-9;
            const std::optional<double> outwardHit =
                computeRayPolygonHitDistanceFromEdge(polygon, n, ptX, ptZ, candNx, candNz, minRayT);
            double outStep = baseStep;
            if (outwardHit.has_value() && *outwardHit > 0.0) {
                outStep = std::min(outStep, 0.25 * (*outwardHit));
            }
            outStep = std::max(outStep, ulpStep);

            const pp::BoundaryPoint2D outPt{
                static_cast<float>(ptX + outStep * candNx),
                static_cast<float>(ptZ + outStep * candNz),
            };
            if (!std::isfinite(outPt.x) || !std::isfinite(outPt.y)) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }
            const pp::BoundaryDistanceSample outSample = renderPolicy.measureDistance(outPt);
            if (outSample.region != pp::BoundaryRegion::Exterior ||
                !(outSample.signedDistance < 0.f) ||
                outSample.boundaryDistance != 0.f) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }
            const double outExt = std::abs(static_cast<double>(outSample.signedDistance));
            if (!(outExt >= dExt + 0.70 * outStep)) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }

            const std::optional<double> inHit =
                computeRayPolygonHitDistanceFromEdge(polygon, n, ptX, ptZ, -candNx, -candNz, minRayT);
            bool foundInterior = false;
            double foundInStep = 0.0;
            pp::BoundaryPoint2D foundInPt{};
            auto tryInStep = [&](double stepDist) -> bool {
                if (!std::isfinite(stepDist) || !(stepDist > 0.0)) {
                    return false;
                }
                const pp::BoundaryPoint2D candidatePt{
                    static_cast<float>(ptX - stepDist * candNx),
                    static_cast<float>(ptZ - stepDist * candNz),
                };
                if (!std::isfinite(candidatePt.x) || !std::isfinite(candidatePt.y)) {
                    return false;
                }
                const pp::BoundaryDistanceSample s = renderPolicy.measureDistance(candidatePt);
                if (s.region == pp::BoundaryRegion::Interior && s.signedDistance > 0.f) {
                    foundInterior = true;
                    foundInStep = stepDist;
                    foundInPt = candidatePt;
                    return true;
                }
                return false;
            };

            if (dExt == 0.0) {
                double inStep = baseStep;
                if (inHit.has_value() && *inHit > 0.0) {
                    inStep = std::min(inStep, 0.25 * (*inHit));
                }
                inStep = std::max(inStep, ulpStep);
                (void)tryInStep(inStep);
            } else {
                const double maxInwardCross =
                    std::min(maxStripExteriorOffset * 1.5, dExt / 0.70) + baseStep;
                if (!inHit.has_value() || !(*inHit > 0.0) || *inHit > maxInwardCross) {
                    return StripOutwardReject::AmbiguousOrUnprovenOutward;
                }
                if (!tryInStep(*inHit + baseStep) &&
                    !tryInStep(*inHit + 0.25 * baseStep)) {
                    (void)tryInStep(*inHit + ulpStep);
                }
            }
            if (!foundInterior) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }

            // Require actual visible terrain surface support on the strictly interior side.
            bool haveInwardTerrain = false;
            double terrainProbeX = static_cast<double>(foundInPt.x);
            double terrainProbeZ = static_cast<double>(foundInPt.y);
            const std::array<double, 3> extraInOffsets = {0.0, 0.005 * inradius, 0.02 * inradius};
            for (double extra : extraInOffsets) {
                const double probeDist = foundInStep + extra;
                const pp::BoundaryPoint2D probePt{
                    static_cast<float>(ptX - probeDist * candNx),
                    static_cast<float>(ptZ - probeDist * candNz),
                };
                if (!std::isfinite(probePt.x) || !std::isfinite(probePt.y)) {
                    continue;
                }
                const pp::BoundaryDistanceSample ps = renderPolicy.measureDistance(probePt);
                if (ps.region != pp::BoundaryRegion::Interior || !(ps.signedDistance > 0.f)) {
                    continue;
                }
                const TerrainSurfaceSample surf = probeVisibleSurfaceFast(
                    static_cast<double>(probePt.x), static_cast<double>(probePt.y));
                if (surf.hasFace && std::isfinite(surf.y)) {
                    haveInwardTerrain = true;
                    terrainProbeX = static_cast<double>(probePt.x);
                    terrainProbeZ = static_cast<double>(probePt.y);
                    break;
                }
            }
            if (!haveInwardTerrain) {
                return StripOutwardReject::NoInwardTerrainSupport;
            }

            outInProbeX = terrainProbeX;
            outInProbeZ = terrainProbeZ;
            outOutwardHit = outwardHit;
            outInwardHit = computeRayPolygonHitDistanceFromEdge(
                polygon, n, terrainProbeX, terrainProbeZ, -candNx, -candNz);
            return StripOutwardReject::Ok;
        };

        auto establishUniqueStripOutward =
            [&](pp::BoundaryPoint2D pt,
                double baseNx,
                double baseNz,
                double spanLen,
                double& outNx,
                double& outNz,
                double& outInProbeX,
                double& outInProbeZ,
                std::optional<double>& outOutwardHit,
                std::optional<double>& outInwardHit) -> StripOutwardReject {
            double inXPos = 0.0, inZPos = 0.0, inXNeg = 0.0, inZNeg = 0.0;
            std::optional<double> outHitPos, inHitPos, outHitNeg, inHitNeg;
            const StripOutwardReject rPos = verifyStripOutwardSingle(
                pt, baseNx, baseNz, spanLen, inXPos, inZPos, outHitPos, inHitPos);
            const StripOutwardReject rNeg = verifyStripOutwardSingle(
                pt, -baseNx, -baseNz, spanLen, inXNeg, inZNeg, outHitNeg, inHitNeg);
            const bool okPos = (rPos == StripOutwardReject::Ok);
            const bool okNeg = (rNeg == StripOutwardReject::Ok);
            if (okPos && !okNeg) {
                outNx = baseNx;
                outNz = baseNz;
                outInProbeX = inXPos;
                outInProbeZ = inZPos;
                outOutwardHit = outHitPos;
                outInwardHit = inHitPos;
                return StripOutwardReject::Ok;
            }
            if (okNeg && !okPos) {
                outNx = -baseNx;
                outNz = -baseNz;
                outInProbeX = inXNeg;
                outInProbeZ = inZNeg;
                outOutwardHit = outHitNeg;
                outInwardHit = inHitNeg;
                return StripOutwardReject::Ok;
            }
            if (okPos && okNeg) {
                return StripOutwardReject::AmbiguousOrUnprovenOutward;
            }
            if (rPos == StripOutwardReject::InteriorContact ||
                rNeg == StripOutwardReject::InteriorContact) {
                return StripOutwardReject::InteriorContact;
            }
            if (rPos == StripOutwardReject::TooFarExterior ||
                rNeg == StripOutwardReject::TooFarExterior) {
                return StripOutwardReject::TooFarExterior;
            }
            if (rPos == StripOutwardReject::NoInwardTerrainSupport ||
                rNeg == StripOutwardReject::NoInwardTerrainSupport) {
                return StripOutwardReject::NoInwardTerrainSupport;
            }
            return StripOutwardReject::AmbiguousOrUnprovenOutward;
        };

        auto recordStripReject = [&](StripOutwardReject rej) noexcept {
            switch (rej) {
                case StripOutwardReject::InteriorContact: ++stripRejectInterior; break;
                case StripOutwardReject::TooFarExterior: ++stripRejectOffset; break;
                case StripOutwardReject::NoInwardTerrainSupport: ++stripRejectInwardTerrain; break;
                case StripOutwardReject::AmbiguousOrUnprovenOutward: ++stripRejectOutward; break;
                case StripOutwardReject::Ok: break;
            }
        };

        auto checkExactStripFogContact = [&](pp::BoundaryPoint2D eye) -> bool {
            const pp::BoundaryDistanceSample dist = renderPolicy.measureDistance(eye);
            const pp::BoundaryViewFogResult view = renderPolicy.evaluateViewFog(eye);
            const pp::BoundaryWallSample wall = renderPolicy.evaluateWallOpacity(eye);
            const bool regionNonInterior =
                (dist.region == pp::BoundaryRegion::Boundary ||
                 dist.region == pp::BoundaryRegion::Exterior) &&
                (view.region == pp::BoundaryRegion::Boundary ||
                 view.region == pp::BoundaryRegion::Exterior) &&
                (wall.region == pp::BoundaryRegion::Boundary ||
                 wall.region == pp::BoundaryRegion::Exterior);
            return regionNonInterior &&
                   dist.boundaryDistance == 0.f &&
                   view.boundaryDistance == 0.f &&
                   view.blendFactor == 0.f &&
                   view.fog.enabled &&
                   view.fog.start == cfg.original.fogStart &&
                   view.fog.end == cfg.original.fogEnd &&
                   view.farClip == cfg.original.farClip &&
                   view.fog.color == cfg.color &&
                   wall.boundaryDistance == 0.f &&
                   wall.opacity == 1.f;
        };

        std::vector<MeshVerticalWallGeometry> stripGeoms(measuredOpenStrips->size());
        std::vector<double> stripRimLengths(measuredOpenStrips->size(), 0.0);
        for (std::size_t sIdx = 0u; sIdx < measuredOpenStrips->size(); ++sIdx) {
            const auto& strip = (*measuredOpenStrips)[sIdx];
            stripGeoms[sIdx] = buildMeshWallGeometryFromReconstructed(zoneMap, strip.wallFaces, weldTol);
            double rimLen = 0.0;
            for (std::size_t k = 0u; k + 1u < strip.bottomRimXZ.size(); ++k) {
                rimLen += std::hypot(
                    static_cast<double>(strip.bottomRimXZ[k + 1u].x) -
                        static_cast<double>(strip.bottomRimXZ[k].x),
                    static_cast<double>(strip.bottomRimXZ[k + 1u].y) -
                        static_cast<double>(strip.bottomRimXZ[k].y));
            }
            stripRimLengths[sIdx] = rimLen;
        }

        struct StripScoredCandidate {
            std::size_t stripIdx = 0u;
            std::uint32_t faceIndex = 0u;
            pp::BoundaryPoint2D eyeXZ{};
            pp::BoundaryRegion eyeRegion = pp::BoundaryRegion::Boundary;
            double outNx = 0.0;
            double outNz = 1.0;
            double tanUx = 1.0;
            double tanUz = 0.0;
            double verifiedInProbeX = 0.0;
            double verifiedInProbeZ = 0.0;
            double baseGroundY = 0.0;
            double baseEyeY = 0.0;
            StripEyeBacking backing{};
            double wallCoverageRatio = 0.0;
            std::optional<double> outwardHit;
            std::optional<double> inwardHit;
            EdgeFramingKind framingKind = EdgeFramingKind::OpenOutwardFallback;
            double score = 0.0;
            bool outwardOpen = false;
            double outwardClearance = 0.0;
            bool outerFrustumOpen = false;
            double outerFrustumClearance = 0.0;
            double inwardDepth = 0.0;
            std::size_t peripheralLeftClearRays = 0u;
            std::size_t peripheralRightClearRays = 0u;
            std::size_t peripheralClearSamples = 0u;
            double peripheralVisScore = 0.0;
            std::optional<double> peripheralMinClearDist;
            double obliqueYawDeg = 0.0;
            double obliqueEstCoverage = 0.0;
            bool obliqueCenterClearsFog = false;
            bool hasSurface = false;
            bool surfaceDry = false;
        };

        auto marchStripVisibilityRay =
            [&](double eyeX, double eyeZ, double rayX, double rayZ,
                double tStart, double tMax, std::size_t depthSamples, bool endpointInclusive,
                const pp::CameraMatrices& candMats,
                double& outCoveredHeight, double& outClearCoveredHeight,
                double& outRayVisSum, std::size_t& outRayClearSamples,
                double& ioMinClearDist) {
                constexpr double kMinClearVisibility = 0.15;
                outCoveredHeight = 0.0;
                outClearCoveredHeight = 0.0;
                outRayVisSum = 0.0;
                outRayClearSamples = 0u;
                bool haveTerrainOnRay = false;
                bool prevTerrain = false;
                bool prevInterior = false;
                double rayMaxNdcY = endpointInclusive ? -std::numeric_limits<double>::infinity() : -1.0;

                for (std::size_t id = 0u; id < depthSamples; ++id) {
                    const double u = endpointInclusive
                        ? (static_cast<double>(id) / static_cast<double>(depthSamples - 1u))
                        : ((static_cast<double>(id) + 0.5) / static_cast<double>(depthSamples));
                    const double r = tStart + (u * u) * (tMax - tStart);
                    const double px = eyeX + r * rayX;
                    const double pz = eyeZ + r * rayZ;
                    const float fpx = static_cast<float>(px);
                    const float fpz = static_cast<float>(pz);
                    if (!std::isfinite(fpx) || !std::isfinite(fpz)) {
                        prevTerrain = prevInterior = false;
                        continue;
                    }
                    const TerrainSurfaceSample surf = probeVisibleSurfaceFast(px, pz);
                    if (!surf.hasFace || !std::isfinite(surf.y) ||
                        !std::isfinite(static_cast<float>(surf.y))) {
                        prevTerrain = prevInterior = false;
                        continue;
                    }
                    const pp::ClipPoint clip = pp::transformToClip(
                        pp::Point{fpx, static_cast<float>(surf.y), fpz},
                        candMats.viewProjection);
                    if (!std::isfinite(clip.x) || !std::isfinite(clip.y) ||
                        !std::isfinite(clip.z) || !std::isfinite(clip.w) ||
                        !(clip.w > 0.f) || clip.z < 0.f || clip.z > clip.w) {
                        prevTerrain = prevInterior = false;
                        continue;
                    }
                    const double ndcX = static_cast<double>(clip.x) / static_cast<double>(clip.w);
                    const double ndcY = static_cast<double>(clip.y) / static_cast<double>(clip.w);
                    if (!std::isfinite(ndcX) || !std::isfinite(ndcY) || std::abs(ndcX) > 1.0) {
                        prevTerrain = prevInterior = false;
                        continue;
                    }
                    double deltaY = 0.0;
                    const double prevTop = (haveTerrainOnRay || !endpointInclusive)
                        ? std::min(1.0, std::max(-1.0, rayMaxNdcY))
                        : -1.0;
                    const double currTop = std::min(1.0, std::max(-1.0, ndcY));
                    if (prevTerrain && ndcY > rayMaxNdcY && currTop > prevTop) {
                        outCoveredHeight += (currTop - prevTop) * 0.5;
                    }
                    if (prevInterior && ndcY > rayMaxNdcY && currTop > prevTop) {
                        deltaY = currTop - prevTop;
                    }
                    const bool unoccluded =
                        ((ndcY >= -1.0 && ndcY <= 1.0) && (!haveTerrainOnRay || ndcY > rayMaxNdcY)) ||
                        (prevInterior && deltaY > 0.0);
                    if (!haveTerrainOnRay && endpointInclusive) {
                        rayMaxNdcY = ndcY;
                    } else {
                        rayMaxNdcY = std::max(rayMaxNdcY, ndcY);
                    }
                    haveTerrainOnRay = true;
                    prevTerrain = true;
                    if (endpointInclusive && static_cast<double>(clip.w) >= origFogEnd) {
                        prevInterior = false;
                        continue;
                    }
                    const pp::BoundaryDistanceSample bd =
                        renderPolicy.measureDistance(pp::BoundaryPoint2D{fpx, fpz});
                    if (bd.region != pp::BoundaryRegion::Interior || !(bd.boundaryDistance > 0.f)) {
                        prevInterior = false;
                        continue;
                    }
                    prevInterior = true;
                    if (!unoccluded) continue;

                    const double distFog = static_cast<double>(
                        pp::evaluateLinearFogOpacity(origFog, clip.w));
                    const double effFade = evaluateShaderEffectiveWallFadeWidth(
                        renderWallFadeWidth, static_cast<double>(clip.w));
                    double wallOpacity = 0.0;
                    if (effFade > 0.0 && static_cast<double>(bd.boundaryDistance) < effFade) {
                        const double rem =
                            (effFade - static_cast<double>(bd.boundaryDistance)) / effFade;
                        wallOpacity = pp::detail::boundary_fog::smootherstep01(rem);
                    }
                    const double vis = std::max(0.0, 1.0 - std::max(distFog, wallOpacity));
                    if (vis >= kMinClearVisibility) {
                        const double dryWeight = faceIsDry(surf.face) ? 1.0 : 0.70;
                        const double yMargin = std::max(
                            0.0, std::min(1.0, (1.0 - std::abs(currTop)) / 0.20));
                        const double yWeight = 0.5 + 0.5 * yMargin;
                        outRayVisSum += (deltaY + 0.025) * vis * dryWeight * yWeight;
                        outClearCoveredHeight += deltaY * 0.5;
                        ++outRayClearSamples;
                        ioMinClearDist = std::min(ioMinClearDist, r);
                    }
                }
            };

        std::vector<StripScoredCandidate> stripScored;
        for (std::size_t sIdx = 0u; sIdx < stripGeoms.size(); ++sIdx) {
            const MeshVerticalWallGeometry& sGeom = stripGeoms[sIdx];
            for (const VerticalWallSegment& seg : sGeom.segments) {
                const double e1x = seg.p1x - seg.p0x;
                const double e1y = seg.p1y - seg.p0y;
                const double e1z = seg.p1z - seg.p0z;
                const double e2x = seg.p2x - seg.p0x;
                const double e2y = seg.p2y - seg.p0y;
                const double e2z = seg.p2z - seg.p0z;
                const double n3x = e1y * e2z - e1z * e2y;
                const double n3z = e1x * e2y - e1y * e2x;
                const double hLen = std::hypot(n3x, n3z);
                if (!std::isfinite(hLen) || !(hLen > 1e-12)) {
                    continue;
                }
                const double baseNx = n3x / hLen;
                const double baseNz = n3z / hLen;

                double q0x = 0.0, q0z = 0.0, q1x = 0.0, q1z = 0.0;
                const double midY = 0.5 * (seg.minY + seg.maxY);
                if (!sliceWallSegmentAtY(seg, midY, q0x, q0z, q1x, q1z)) {
                    ++stripRejectEyeY;
                    continue;
                }
                const double refSpan = std::hypot(q1x - q0x, q1z - q0z);
                if (!std::isfinite(refSpan) || !(refSpan > weldTol)) {
                    ++stripRejectEyeY;
                    continue;
                }
                const pp::BoundaryPoint2D refPt{
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (q0x + q1x))),
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (q0z + q1z))),
                };

                double nx = 0.0, nz = 0.0, inProbeX = 0.0, inProbeZ = 0.0;
                std::optional<double> outwardHit, inwardHit;
                const StripOutwardReject initRej = establishUniqueStripOutward(
                    refPt, baseNx, baseNz, refSpan, nx, nz, inProbeX, inProbeZ, outwardHit, inwardHit);
                if (initRej != StripOutwardReject::Ok) {
                    recordStripReject(initRej);
                    continue;
                }

                const pp::BoundaryPoint2D initInPt{
                    static_cast<float>(inProbeX),
                    static_cast<float>(inProbeZ),
                };
                double initGroundY = 0.0, initEyeY = 0.0;
                computeFogViewEyeHeight(
                    FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                    inradius, static_cast<double>(refPt.x), static_cast<double>(refPt.y),
                    nx, nz, initInPt, initGroundY, initEyeY, &visibleXzBounds);
                if (!std::isfinite(initGroundY) || !std::isfinite(initEyeY) ||
                    !std::isfinite(static_cast<float>(initEyeY))) {
                    ++stripRejectEyeY;
                    continue;
                }

                double s0x = 0.0, s0z = 0.0, s1x = 0.0, s1z = 0.0;
                if (!sliceWallSegmentAtY(seg, static_cast<double>(static_cast<float>(initEyeY)),
                                         s0x, s0z, s1x, s1z)) {
                    ++stripRejectEyeY;
                    continue;
                }
                double eyeSliceLen = std::hypot(s1x - s0x, s1z - s0z);
                if (!std::isfinite(eyeSliceLen) || !(eyeSliceLen > weldTol)) {
                    ++stripRejectEyeY;
                    continue;
                }
                pp::BoundaryPoint2D eyeXZ{
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (s0x + s1x))),
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (s0z + s1z))),
                };

                // One fixed-point refinement pass so sloped strips snap onto the final eyeY slice.
                double refinedGroundY = 0.0, refinedEyeY = 0.0;
                computeFogViewEyeHeight(
                    FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                    inradius, static_cast<double>(eyeXZ.x), static_cast<double>(eyeXZ.y),
                    nx, nz, initInPt, refinedGroundY, refinedEyeY, &visibleXzBounds);
                if (std::isfinite(refinedEyeY) && std::isfinite(static_cast<float>(refinedEyeY))) {
                    double r0x = 0.0, r0z = 0.0, r1x = 0.0, r1z = 0.0;
                    if (sliceWallSegmentAtY(seg, static_cast<double>(static_cast<float>(refinedEyeY)),
                                            r0x, r0z, r1x, r1z)) {
                        const double rLen = std::hypot(r1x - r0x, r1z - r0z);
                        if (std::isfinite(rLen) && rLen > weldTol) {
                            eyeSliceLen = rLen;
                            eyeXZ = pp::BoundaryPoint2D{
                                pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (r0x + r1x))),
                                pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(0.5 * (r0z + r1z))),
                            };
                        }
                    }
                }

                // Re-verify all 3 proofs at the final float32 eyeXZ.
                const StripOutwardReject finalRej = establishUniqueStripOutward(
                    eyeXZ, baseNx, baseNz, eyeSliceLen, nx, nz, inProbeX, inProbeZ, outwardHit, inwardHit);
                if (finalRej != StripOutwardReject::Ok) {
                    recordStripReject(finalRej);
                    continue;
                }
                if (!checkExactStripFogContact(eyeXZ)) {
                    ++stripRejectInterior;
                    continue;
                }

                const pp::BoundaryPoint2D verifiedInPt{
                    static_cast<float>(inProbeX),
                    static_cast<float>(inProbeZ),
                };
                double candGroundY = 0.0, candEyeY = 0.0;
                computeFogViewEyeHeight(
                    FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                    inradius, static_cast<double>(eyeXZ.x), static_cast<double>(eyeXZ.y),
                    nx, nz, verifiedInPt, candGroundY, candEyeY, &visibleXzBounds);
                if (!std::isfinite(candGroundY) || !std::isfinite(candEyeY) ||
                    !std::isfinite(static_cast<float>(candEyeY))) {
                    ++stripRejectEyeY;
                    continue;
                }

                const double tanUx = -nz;
                const double tanUz = nx;
                const StripEyeBacking eyeBacking = measureStripEyeBacking(
                    sGeom, eyeXZ, static_cast<double>(static_cast<float>(candEyeY)),
                    tanUx, tanUz, nx, nz);
                if (!eyeBacking.eyeBackedByStrip) {
                    ++stripRejectEyeY;
                    continue;
                }

                const double eyeX = static_cast<double>(eyeXZ.x);
                const double eyeZ = static_cast<double>(eyeXZ.y);
                const double rx = nz;
                const double rz = -nx;
                const pp::BoundaryRegion eyeRegion = renderPolicy.measureDistance(eyeXZ).region;
                const double eyeCoordScale = std::max(1.0, std::max(std::abs(eyeX), std::abs(eyeZ)));
                const double eyeMinRayT = (eyeRegion == pp::BoundaryRegion::Boundary)
                    ? std::max(1e-6, 128.0 * eyeCoordScale * static_cast<double>(std::numeric_limits<float>::epsilon()))
                    : 1e-9;

                const std::optional<double> centerLeftHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, n, eyeX, eyeZ,
                    nx * cosCenterGuard - rx * sinCenterGuard,
                    nz * cosCenterGuard - rz * sinCenterGuard,
                    eyeMinRayT);
                const std::optional<double> centerRightHit = computeRayPolygonHitDistanceFromEdge(
                    polygon, n, eyeX, eyeZ,
                    nx * cosCenterGuard + rx * sinCenterGuard,
                    nz * cosCenterGuard + rz * sinCenterGuard,
                    eyeMinRayT);

                PeriphHitArray leftPeriphHits{};
                PeriphHitArray rightPeriphHits{};
                bool anyPeriphHitBeforeFogEnd = false;
                double minAnyPeriphHit = std::numeric_limits<double>::infinity();
                for (std::size_t ia = 0u; ia < kPeriphRaysPerSide; ++ia) {
                    const double c = periphCos[ia];
                    const double s = periphSin[ia];
                    leftPeriphHits[ia] = computeRayPolygonHitDistanceFromEdge(
                        polygon, n, eyeX, eyeZ, nx * c - rx * s, nz * c - rz * s, eyeMinRayT);
                    rightPeriphHits[ia] = computeRayPolygonHitDistanceFromEdge(
                        polygon, n, eyeX, eyeZ, nx * c + rx * s, nz * c + rz * s, eyeMinRayT);
                    if (leftPeriphHits[ia].has_value()) {
                        minAnyPeriphHit = std::min(minAnyPeriphHit, *leftPeriphHits[ia]);
                        if (*leftPeriphHits[ia] < origFogEnd) anyPeriphHitBeforeFogEnd = true;
                    }
                    if (rightPeriphHits[ia].has_value()) {
                        minAnyPeriphHit = std::min(minAnyPeriphHit, *rightPeriphHits[ia]);
                        if (*rightPeriphHits[ia] < origFogEnd) anyPeriphHitBeforeFogEnd = true;
                    }
                }

                const bool centerOpen = !outwardHit.has_value();
                const bool centerClearsFog = centerOpen || (*outwardHit >= origFogEnd);
                const bool centerCorridorClearsFog =
                    centerClearsFog &&
                    (!centerLeftHit.has_value() || *centerLeftHit >= origFogEnd) &&
                    (!centerRightHit.has_value() || *centerRightHit >= origFogEnd);
                const double inwardDepthVal = inwardHit.has_value() ? *inwardHit : 0.0;
                const double wallCov = (stripRimLengths[sIdx] > 0.0)
                    ? std::min(1.0, std::max(0.0, eyeBacking.spanLength / stripRimLengths[sIdx]))
                    : 1.0;

                bool surfaceDry = false;
                bool hasSurface = probeVisibleSurfaceDry(eyeX, eyeZ, surfaceDry);
                if (!hasSurface) {
                    hasSurface = probeVisibleSurfaceDry(inProbeX, inProbeZ, surfaceDry);
                }

                EdgeFramingKind framingKind = EdgeFramingKind::OpenOutwardFallback;
                double totalScore = 0.0;
                std::size_t leftClearRays = 0u;
                std::size_t rightClearRays = 0u;
                std::size_t totalClearSamples = 0u;
                double leftVisScore = 0.0;
                double rightVisScore = 0.0;
                double minClearDist = std::numeric_limits<double>::infinity();

                if (centerClearsFog && anyPeriphHitBeforeFogEnd) {
                    const double actualEyeOffset = candEyeY - candGroundY;
                    const double nearPlane = std::max(
                        origFar * 1e-4,
                        std::min(origFar * 0.01,
                                 std::min(0.20 * actualEyeOffset, 0.005 * inradius)));
                    const Vec3d straightLook = normalize3(
                        Vec3d{nx * cosEdgePitch, -sinEdgePitch, nz * cosEdgePitch},
                        Vec3d{nx, -0.17, nz});
                    pp::CameraPose candPose{};
                    candPose.eye = pp::Point{eyeXZ.x, static_cast<float>(candEyeY), eyeXZ.y};
                    candPose.lookDirection = pp::Point{
                        static_cast<float>(straightLook.x),
                        static_cast<float>(straightLook.y),
                        static_cast<float>(straightLook.z),
                    };
                    candPose.up = pp::Point{0.f, 1.f, 0.f};
                    candPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    pp::PerspectiveParams candPersp{};
                    candPersp.verticalFovRadians = static_cast<float>(fovYRad);
                    candPersp.aspectRatio = static_cast<float>(safeAspect);
                    candPersp.nearPlane = static_cast<float>(nearPlane);
                    candPersp.farPlane = cfg.original.farClip;
                    candPersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    bool matsOk = false;
                    pp::CameraMatrices candMats{};
                    try {
                        candMats = pp::buildCameraMatrices(candPose, candPersp);
                        matsOk = true;
                    } catch (const std::exception&) {
                        matsOk = false;
                    }
                    if (matsOk) {
                        const double tMax = std::min(origFogEnd * 0.98, origFar * 0.98);
                        auto evalSide = [&](double sideSign, const PeriphHitArray& hits,
                                            std::size_t& outClearRays, double& outVis) {
                            outClearRays = 0u;
                            outVis = 0.0;
                            for (std::size_t ia = 0u; ia < kPeriphRaysPerSide; ++ia) {
                                if (!hits[ia].has_value() || !(*hits[ia] < origFogEnd)) continue;
                                const double tStart = std::max(nearPlane * 1.25, *hits[ia]);
                                if (!(tMax > tStart)) continue;
                                const double rayX = nx * periphCos[ia] + sideSign * rx * periphSin[ia];
                                const double rayZ = nz * periphCos[ia] + sideSign * rz * periphSin[ia];
                                double covH = 0.0, clearCovH = 0.0, rayVisSum = 0.0;
                                std::size_t rayClearSamples = 0u;
                                marchStripVisibilityRay(
                                    eyeX, eyeZ, rayX, rayZ, tStart, tMax, 10u, false,
                                    candMats, covH, clearCovH, rayVisSum, rayClearSamples, minClearDist);
                                totalClearSamples += rayClearSamples;
                                if (rayClearSamples > 0u && rayVisSum > 0.0) {
                                    ++outClearRays;
                                    outVis += rayVisSum;
                                }
                            }
                        };
                        evalSide(-1.0, leftPeriphHits, leftClearRays, leftVisScore);
                        evalSide(1.0, rightPeriphHits, rightClearRays, rightVisScore);

                        const std::size_t totalClearRays = leftClearRays + rightClearRays;
                        const double totalVis = leftVisScore + rightVisScore;
                        if (totalClearRays > 0u && totalClearSamples > 0u && totalVis > 0.0) {
                            if (centerOpen && centerCorridorClearsFog) {
                                framingKind = EdgeFramingKind::ConcavePeripheralOpenCenter;
                            } else if (centerOpen) {
                                framingKind = EdgeFramingKind::ConcavePeripheralNarrowExit;
                            } else {
                                framingKind = EdgeFramingKind::ConcavePeripheralFogCleared;
                            }
                            const double visTerm = 10.0 * (totalVis / (totalVis + 0.6));
                            const double breadthTerm =
                                4.0 * std::min(1.0, static_cast<double>(totalClearRays) / 8.0);
                            const double bilateralTerm =
                                (leftClearRays > 0u && rightClearRays > 0u)
                                    ? (2.5 * std::min(1.0, std::min(leftVisScore, rightVisScore) / 0.20))
                                    : 0.0;
                            const double spanScore =
                                2.0 * std::min(1.0, eyeBacking.spanLength / std::max(1e-6, 0.10 * inradius));
                            const double inwardDepthScore =
                                1.5 * std::min(1.0, inwardDepthVal / framingWallFadeWidth);
                            const double surfaceScore = hasSurface ? (surfaceDry ? 1.5 : 0.75) : 0.0;
                            totalScore = visTerm + breadthTerm + bilateralTerm + spanScore +
                                         inwardDepthScore + surfaceScore + 2.0 * wallCov;
                        }
                    }
                }

                if (framingKind == EdgeFramingKind::OpenOutwardFallback) {
                    const double openCenterScore = !outwardHit.has_value()
                        ? 20.0
                        : (10.0 * std::min(1.0, *outwardHit / origFar));
                    const double spanScore =
                        4.0 * std::min(1.0, eyeBacking.spanLength / std::max(1e-6, 0.25 * inradius));
                    const double inwardDepthScore =
                        3.0 * std::min(1.0, inwardDepthVal / framingWallFadeWidth);
                    const double surfaceScore = hasSurface ? (surfaceDry ? 2.5 : 1.5) : 0.0;
                    totalScore = openCenterScore + spanScore + inwardDepthScore + surfaceScore + 2.0 * wallCov;
                }

                StripScoredCandidate sc{};
                sc.stripIdx = sIdx;
                sc.faceIndex = seg.faceIndex;
                sc.eyeXZ = eyeXZ;
                sc.eyeRegion = eyeRegion;
                sc.outNx = nx;
                sc.outNz = nz;
                sc.tanUx = tanUx;
                sc.tanUz = tanUz;
                sc.verifiedInProbeX = inProbeX;
                sc.verifiedInProbeZ = inProbeZ;
                sc.baseGroundY = candGroundY;
                sc.baseEyeY = candEyeY;
                sc.backing = eyeBacking;
                sc.wallCoverageRatio = wallCov;
                sc.outwardHit = outwardHit;
                sc.inwardHit = inwardHit;
                sc.framingKind = framingKind;
                sc.score = totalScore;
                sc.outwardOpen = centerOpen;
                sc.outwardClearance = outwardHit.has_value() ? *outwardHit
                                                             : std::numeric_limits<double>::infinity();
                sc.outerFrustumOpen = !std::isfinite(minAnyPeriphHit);
                sc.outerFrustumClearance = minAnyPeriphHit;
                sc.inwardDepth = inwardDepthVal;
                sc.peripheralLeftClearRays = leftClearRays;
                sc.peripheralRightClearRays = rightClearRays;
                sc.peripheralClearSamples = totalClearSamples;
                sc.peripheralVisScore = leftVisScore + rightVisScore;
                sc.peripheralMinClearDist = std::isfinite(minClearDist)
                    ? std::optional<double>(minClearDist)
                    : std::nullopt;
                sc.hasSurface = hasSurface;
                sc.surfaceDry = surfaceDry;
                stripScored.push_back(sc);
            }
        }

        validOpenStripContacts = stripScored.size();
        if (!stripScored.empty()) {
            std::sort(stripScored.begin(), stripScored.end(),
                      [](const StripScoredCandidate& a, const StripScoredCandidate& b) noexcept {
                          const int rankA = edgeFramingRank(a.framingKind);
                          const int rankB = edgeFramingRank(b.framingKind);
                          if (rankA != rankB) return rankA > rankB;
                          if (a.score != b.score) return a.score > b.score;
                          if (a.backing.spanLength != b.backing.spanLength) {
                              return a.backing.spanLength > b.backing.spanLength;
                          }
                          if (a.stripIdx != b.stripIdx) return a.stripIdx < b.stripIdx;
                          return a.faceIndex < b.faceIndex;
                      });

            auto materializeStripCandidate =
                [&](const StripScoredCandidate& cand) -> std::optional<BoundaryWallEdgeInfo> {
                if (!checkExactStripFogContact(cand.eyeXZ)) {
                    return std::nullopt;
                }
                const double outX = cand.outNx;
                const double outZ = cand.outNz;
                double headX = outX;
                double headZ = outZ;
                if (cand.framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
                    const double yawRad = cand.obliqueYawDeg * kPi / 180.0;
                    const double cy = std::cos(yawRad);
                    const double sy = std::sin(yawRad);
                    const double outRx = outZ;
                    const double outRz = -outX;
                    const double rawHeadX = outX * cy + outRx * sy;
                    const double rawHeadZ = outZ * cy + outRz * sy;
                    const double headLen = std::hypot(rawHeadX, rawHeadZ);
                    if (!std::isfinite(headLen) || !(headLen > 0.0)) {
                        return std::nullopt;
                    }
                    headX = rawHeadX / headLen;
                    headZ = rawHeadZ / headLen;
                    if (!(headX * outX + headZ * outZ > 0.0)) {
                        return std::nullopt;
                    }
                }

                const pp::BoundaryPoint2D verifiedInPt{
                    static_cast<float>(cand.verifiedInProbeX),
                    static_cast<float>(cand.verifiedInProbeZ),
                };
                double finalGroundY = 0.0, finalEyeY = 0.0;
                computeFogViewEyeHeight(
                    FogViewMode::Edge, framingPolicy, zoneMap, visibleFaceMask, visibleFaces, bounds,
                    inradius, static_cast<double>(cand.eyeXZ.x), static_cast<double>(cand.eyeXZ.y),
                    headX, headZ, verifiedInPt, finalGroundY, finalEyeY, &visibleXzBounds);
                if (!std::isfinite(finalGroundY) || !std::isfinite(finalEyeY) ||
                    !std::isfinite(static_cast<float>(finalEyeY))) {
                    return std::nullopt;
                }

                const StripEyeBacking finalBacking = measureStripEyeBacking(
                    stripGeoms[cand.stripIdx], cand.eyeXZ,
                    static_cast<double>(static_cast<float>(finalEyeY)),
                    cand.tanUx, cand.tanUz, outX, outZ);
                if (!finalBacking.eyeBackedByStrip) {
                    return std::nullopt;
                }

                const pp::BoundaryPoint2D outNormalF{
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outX)),
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outZ)),
                };
                if (!std::isfinite(outNormalF.x) || !std::isfinite(outNormalF.y) ||
                    !(std::hypot(static_cast<double>(outNormalF.x),
                                 static_cast<double>(outNormalF.y)) > 0.0)) {
                    return std::nullopt;
                }

                BoundaryWallEdgeInfo info{};
                info.edgeIndex = 0u;
                info.usesMeasuredOpenStripContact = true;
                info.measuredStripIndex = cand.stripIdx;
                info.measuredStripCount = measuredStripCount;
                info.measuredStripCandidates = validOpenStripContacts;
                info.wallCamera = pp::BoundaryWallCamera{cand.eyeXZ, outNormalF};
                info.edgeLength = finalBacking.spanLength;
                info.outwardOpenToInfinity = cand.outwardOpen;
                info.outwardPolygonClearance = cand.outwardClearance;
                info.outerFrustumOpenToInfinity = cand.outerFrustumOpen;
                info.outerFrustumClearance = cand.outerFrustumClearance;
                info.inwardPolygonDepth = cand.inwardDepth;
                info.verifiedInwardProbeX = cand.verifiedInProbeX;
                info.verifiedInwardProbeZ = cand.verifiedInProbeZ;
                info.groundY = finalGroundY;
                info.eyeY = finalEyeY;
                info.headingX = headX;
                info.headingZ = headZ;
                info.headingYawOffNormalDeg =
                    (cand.framingKind == EdgeFramingKind::ObliqueOutwardFallback)
                        ? cand.obliqueYawDeg
                        : 0.0;
                info.headingOutwardDot = headX * outX + headZ * outZ;
                info.backingKind = EdgeWallBackingKind::MeasuredOpenStrip;
                info.framingKind = cand.framingKind;
                info.realWallBacked = true;
                info.peripheralLeftClearRays = cand.peripheralLeftClearRays;
                info.peripheralRightClearRays = cand.peripheralRightClearRays;
                info.peripheralClearSamples = cand.peripheralClearSamples;
                info.peripheralVisibilityScore = cand.peripheralVisScore;
                info.obliqueEstCoverage = cand.obliqueEstCoverage;
                info.peripheralMinClearDist = cand.peripheralMinClearDist;
                info.meshVerticalWallFaces = meshWalls.segments.size();
                info.representableWallBackedEdges =
                    (potentialWallBackedPool.size() >= demotedFromWallPool.size())
                        ? (potentialWallBackedPool.size() - demotedFromWallPool.size())
                        : 0u;
                info.validOutwardWallBackedEdges = validWallBackedOutwardCount;
                info.edgeWallFaceCount = finalBacking.wallFaceCount;
                info.edgeWallCoverage = (stripRimLengths[cand.stripIdx] > 0.0)
                    ? std::min(1.0, std::max(0.0, finalBacking.spanLength / stripRimLengths[cand.stripIdx]))
                    : 1.0;
                info.totalEdges = n;
                info.representableEdges = representableCount;
                info.validOutwardEdges = validWallBackedOutwardCount;
                return info;
            };

            std::optional<BoundaryWallEdgeInfo> stripChoice;
            // 1. Prefer straight-outward concave peripheral open-strip contact.
            for (const StripScoredCandidate& cand : stripScored) {
                if (cand.framingKind == EdgeFramingKind::OpenOutwardFallback) {
                    break;
                }
                if (stripChoice = materializeStripCandidate(cand); stripChoice.has_value()) {
                    break;
                }
            }

            // 2. Oblique strictly outward fallback on validated open-strip contact.
            if (!stripChoice.has_value()) {
                constexpr std::size_t kObliqueCols = 24u;
                constexpr std::size_t kObliqueDepthSamples = 14u;
                constexpr double kMinObliqueYawDeg = 4.0;
                constexpr double kMaxObliqueYawDeg = 78.0;
                constexpr double kObliqueYawStepDeg = 2.0;
                constexpr double kTargetObliqueCoverage = 0.18;
                constexpr double kMinObliqueClearCoverage = 0.12;
                constexpr std::size_t kMinObliqueClearRays = 5u;
                constexpr std::size_t kMinObliqueClearSamples = 12u;
                constexpr double kMinObliqueVisScore = 0.20;

                const double tanHalfFovX = std::tan(halfFovXRad);
                std::array<double, kObliqueCols> colCos{};
                std::array<double, kObliqueCols> colSin{};
                std::array<bool, kObliqueCols> colIsRight{};
                for (std::size_t ic = 0u; ic < kObliqueCols; ++ic) {
                    const double u = -1.0 + 2.0 * (static_cast<double>(ic) + 0.5) /
                                                static_cast<double>(kObliqueCols);
                    const double alpha = std::atan(u * tanHalfFovX * cosEdgePitch);
                    colCos[ic] = std::cos(alpha);
                    colSin[ic] = std::sin(alpha);
                    colIsRight[ic] = (u > 0.0);
                }

                std::vector<StripScoredCandidate> partialStripOblique;
                for (double absYawDeg = kMinObliqueYawDeg;
                     absYawDeg <= kMaxObliqueYawDeg + 1e-9 && !stripChoice.has_value();
                     absYawDeg += kObliqueYawStepDeg) {
                    const double absYawRad = absYawDeg * kPi / 180.0;
                    const double cosYaw = std::cos(absYawRad);
                    const double sinAbsYaw = std::sin(absYawRad);
                    std::vector<StripScoredCandidate> primaryAtYaw;

                    for (const StripScoredCandidate& baseCand : stripScored) {
                        const double eyeX = static_cast<double>(baseCand.eyeXZ.x);
                        const double eyeZ = static_cast<double>(baseCand.eyeXZ.y);
                        const double nx = baseCand.outNx;
                        const double nz = baseCand.outNz;
                        const double rx = nz;
                        const double rz = -nx;
                        static constexpr std::array<double, 2> kSideSigns = {1.0, -1.0};
                        for (double sideSign : kSideSigns) {
                            const double sinYaw = sideSign * sinAbsYaw;
                            const double hx = nx * cosYaw + rx * sinYaw;
                            const double hz = nz * cosYaw + rz * sinYaw;
                            const double hRx = hz;
                            const double hRz = -hx;

                            double obliqueEyeY = baseCand.baseGroundY + edgeBaseEyeOffset;
                            const std::array<double, 3> aheadSteps = {
                                0.05 * framingWallFadeWidth,
                                0.15 * framingWallFadeWidth,
                                0.30 * framingWallFadeWidth,
                            };
                            for (double step : aheadSteps) {
                                const TerrainSurfaceSample aheadSurf =
                                    probeVisibleSurfaceFast(eyeX + hx * step, eyeZ + hz * step);
                                if (!aheadSurf.hasFace || !std::isfinite(aheadSurf.y)) continue;
                                const double clearanceY = aheadSurf.y + 0.35 * edgeBaseEyeOffset;
                                if (clearanceY > obliqueEyeY) {
                                    obliqueEyeY = std::min(
                                        clearanceY,
                                        baseCand.baseGroundY +
                                            kEdgeMaxEyeOffsetMult * edgeBaseEyeOffset);
                                }
                            }
                            if (!std::isfinite(obliqueEyeY) ||
                                !std::isfinite(static_cast<float>(obliqueEyeY))) {
                                continue;
                            }
                            const StripEyeBacking obliqueBacking = measureStripEyeBacking(
                                stripGeoms[baseCand.stripIdx], baseCand.eyeXZ,
                                static_cast<double>(static_cast<float>(obliqueEyeY)),
                                baseCand.tanUx, baseCand.tanUz, nx, nz);
                            if (!obliqueBacking.eyeBackedByStrip) {
                                continue;
                            }

                            const double eyeCoordScale =
                                std::max(1.0, std::max(std::abs(eyeX), std::abs(eyeZ)));
                            const double eyeMinRayT =
                                (baseCand.eyeRegion == pp::BoundaryRegion::Boundary)
                                    ? std::max(1e-6, 128.0 * eyeCoordScale *
                                                         static_cast<double>(
                                                             std::numeric_limits<float>::epsilon()))
                                    : 1e-9;
                            const std::optional<double> centerHit =
                                computeRayPolygonHitDistanceFromEdge(
                                    polygon, n, eyeX, eyeZ, hx, hz, eyeMinRayT);
                            const bool centerOpen = !centerHit.has_value();
                            const bool centerClearsFog = centerOpen || (*centerHit >= origFogEnd);

                            const double actualEyeOffset = obliqueEyeY - baseCand.baseGroundY;
                            const double nearPlane = std::max(
                                origFar * 1e-4,
                                std::min(origFar * 0.01,
                                         std::min(0.20 * actualEyeOffset, 0.005 * inradius)));
                            const Vec3d obliqueLook = normalize3(
                                Vec3d{hx * cosEdgePitch, -sinEdgePitch, hz * cosEdgePitch},
                                Vec3d{hx, -0.17, hz});

                            pp::CameraPose candPose{};
                            candPose.eye = pp::Point{
                                baseCand.eyeXZ.x, static_cast<float>(obliqueEyeY), baseCand.eyeXZ.y};
                            candPose.lookDirection = pp::Point{
                                static_cast<float>(obliqueLook.x),
                                static_cast<float>(obliqueLook.y),
                                static_cast<float>(obliqueLook.z),
                            };
                            candPose.up = pp::Point{0.f, 1.f, 0.f};
                            candPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                            pp::PerspectiveParams candPersp{};
                            candPersp.verticalFovRadians = static_cast<float>(fovYRad);
                            candPersp.aspectRatio = static_cast<float>(safeAspect);
                            candPersp.nearPlane = static_cast<float>(nearPlane);
                            candPersp.farPlane = cfg.original.farClip;
                            candPersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                            pp::CameraMatrices candMats{};
                            try {
                                candMats = pp::buildCameraMatrices(candPose, candPersp);
                            } catch (const std::exception&) {
                                continue;
                            }

                            double coveredHeightSum = 0.0;
                            double clearCoveredHeightSum = 0.0;
                            std::size_t leftClearRays = 0u;
                            std::size_t rightClearRays = 0u;
                            std::size_t totalClearSamples = 0u;
                            double leftVisScore = 0.0;
                            double rightVisScore = 0.0;
                            double minClearDist = std::numeric_limits<double>::infinity();
                            double minFrustumHit = std::numeric_limits<double>::infinity();

                            for (std::size_t ic = 0u; ic < kObliqueCols; ++ic) {
                                const double rayX = hx * colCos[ic] + hRx * colSin[ic];
                                const double rayZ = hz * colCos[ic] + hRz * colSin[ic];
                                const double rayOutDot = rayX * nx + rayZ * nz;
                                const double tMaxFar =
                                    (origFar * 0.99) / std::max(0.5, colCos[ic] * cosEdgePitch);
                                double tStart = nearPlane * 1.25;
                                if (rayOutDot >= -1e-9 ||
                                    baseCand.eyeRegion == pp::BoundaryRegion::Exterior) {
                                    const std::optional<double> rayHit =
                                        computeRayPolygonHitDistanceFromEdge(
                                            polygon, n, eyeX, eyeZ, rayX, rayZ, eyeMinRayT);
                                    if (rayHit.has_value()) {
                                        minFrustumHit = std::min(minFrustumHit, *rayHit);
                                    }
                                    if (!rayHit.has_value() || !(*rayHit < tMaxFar)) {
                                        continue;
                                    }
                                    tStart = std::max(tStart, *rayHit);
                                } else {
                                    minFrustumHit = 0.0;
                                }
                                if (!(tMaxFar > tStart)) continue;

                                double rayCoveredHeight = 0.0;
                                double rayClearCoveredHeight = 0.0;
                                double rayVisSum = 0.0;
                                std::size_t rayClearSamples = 0u;
                                marchStripVisibilityRay(
                                    eyeX, eyeZ, rayX, rayZ, tStart, tMaxFar, kObliqueDepthSamples, true,
                                    candMats, rayCoveredHeight, rayClearCoveredHeight, rayVisSum,
                                    rayClearSamples, minClearDist);
                                totalClearSamples += rayClearSamples;
                                coveredHeightSum += rayCoveredHeight;
                                clearCoveredHeightSum += rayClearCoveredHeight;
                                if (rayClearSamples > 0u && rayVisSum > 0.0) {
                                    if (colIsRight[ic]) {
                                        ++rightClearRays;
                                        rightVisScore += rayVisSum;
                                    } else {
                                        ++leftClearRays;
                                        leftVisScore += rayVisSum;
                                    }
                                }
                            }

                            const std::size_t totalClearRays = leftClearRays + rightClearRays;
                            const double totalVis = leftVisScore + rightVisScore;
                            const double estCoverage =
                                coveredHeightSum / static_cast<double>(kObliqueCols);
                            const double estClearCoverage =
                                clearCoveredHeightSum / static_cast<double>(kObliqueCols);
                            if (totalClearRays == 0u || totalClearSamples == 0u || !(totalVis > 0.0)) {
                                continue;
                            }

                            StripScoredCandidate obliqueCand = baseCand;
                            obliqueCand.framingKind = EdgeFramingKind::ObliqueOutwardFallback;
                            obliqueCand.obliqueYawDeg = sideSign * absYawDeg;
                            obliqueCand.obliqueEstCoverage = estCoverage;
                            obliqueCand.obliqueCenterClearsFog = centerClearsFog;
                            obliqueCand.score =
                                10.0 * (totalVis / (totalVis + 0.6)) +
                                4.0 * std::min(1.0, static_cast<double>(totalClearRays) / 8.0) +
                                (centerOpen ? 3.0 : (centerClearsFog ? 1.5 : 0.0)) +
                                2.0 * std::max(0.0, 1.0 - std::abs(estCoverage - 0.20) / 0.20) +
                                2.0 * baseCand.wallCoverageRatio;
                            obliqueCand.outerFrustumOpen = !std::isfinite(minFrustumHit);
                            obliqueCand.outerFrustumClearance = minFrustumHit;
                            obliqueCand.peripheralLeftClearRays = leftClearRays;
                            obliqueCand.peripheralRightClearRays = rightClearRays;
                            obliqueCand.peripheralClearSamples = totalClearSamples;
                            obliqueCand.peripheralVisScore = totalVis;
                            obliqueCand.peripheralMinClearDist = std::isfinite(minClearDist)
                                ? std::optional<double>(minClearDist)
                                : std::nullopt;
                            obliqueCand.backing = obliqueBacking;

                            if (centerClearsFog &&
                                estCoverage >= kTargetObliqueCoverage &&
                                estClearCoverage >= kMinObliqueClearCoverage &&
                                totalClearRays >= kMinObliqueClearRays &&
                                totalClearSamples >= kMinObliqueClearSamples &&
                                totalVis >= kMinObliqueVisScore) {
                                primaryAtYaw.push_back(obliqueCand);
                            } else {
                                partialStripOblique.push_back(obliqueCand);
                            }
                        }
                    }

                    if (!primaryAtYaw.empty()) {
                        std::sort(primaryAtYaw.begin(), primaryAtYaw.end(),
                                  [](const StripScoredCandidate& a, const StripScoredCandidate& b) noexcept {
                                      if (a.score != b.score) return a.score > b.score;
                                      if (a.stripIdx != b.stripIdx) return a.stripIdx < b.stripIdx;
                                      if (a.faceIndex != b.faceIndex) return a.faceIndex < b.faceIndex;
                                      return a.obliqueYawDeg > b.obliqueYawDeg;
                                  });
                        for (const StripScoredCandidate& cand : primaryAtYaw) {
                            if (stripChoice = materializeStripCandidate(cand); stripChoice.has_value()) {
                                break;
                            }
                        }
                    }
                }

                if (!stripChoice.has_value() && !partialStripOblique.empty()) {
                    std::sort(partialStripOblique.begin(), partialStripOblique.end(),
                              [](const StripScoredCandidate& a, const StripScoredCandidate& b) noexcept {
                                  if (a.obliqueCenterClearsFog != b.obliqueCenterClearsFog) {
                                      return a.obliqueCenterClearsFog && !b.obliqueCenterClearsFog;
                                  }
                                  if (a.obliqueEstCoverage != b.obliqueEstCoverage) {
                                      return a.obliqueEstCoverage > b.obliqueEstCoverage;
                                  }
                                  if (a.score != b.score) return a.score > b.score;
                                  const double absA = std::abs(a.obliqueYawDeg);
                                  const double absB = std::abs(b.obliqueYawDeg);
                                  if (absA != absB) return absA < absB;
                                  return a.stripIdx < b.stripIdx;
                              });
                    for (const StripScoredCandidate& cand : partialStripOblique) {
                        if (stripChoice = materializeStripCandidate(cand); stripChoice.has_value()) {
                            break;
                        }
                    }
                }
            }

            // 3. Open straight-outward fallback on validated open-strip contact.
            if (!stripChoice.has_value()) {
                for (const StripScoredCandidate& cand : stripScored) {
                    if (cand.framingKind != EdgeFramingKind::OpenOutwardFallback) continue;
                    if (stripChoice = materializeStripCandidate(cand); stripChoice.has_value()) {
                        break;
                    }
                }
            }

            if (stripChoice.has_value()) {
                std::cerr << "PreyZoneCapture note: --fog-view edge established eye-height contact "
                          << "directly on measured open wall strip " << stripChoice->measuredStripIndex
                          << "/" << measuredStripCount
                          << " (measured_strip_wall_faces=" << meshWalls.segments.size()
                          << ", valid_open_strip_contacts=" << validOpenStripContacts
                          << "; still_boundary polygon unchanged; offline approximation only, "
                          << "not a closed perimeter loop or authentic collision)\n";
                return *stripChoice;
            }
        }
    }

    // No valid outward edge had existing vertical wall geometry covering the camera midpoint at
    // eye height. Fall back to unbacked edges without preferring support away from the eye and
    // never report the approximate/unbacked fallback as real_wall_backed.
    std::vector<std::size_t> fallbackPool = unbackedPool;
    fallbackPool.insert(fallbackPool.end(), demotedFromWallPool.begin(), demotedFromWallPool.end());
    const std::size_t reportedWallBackedEdges =
        (potentialWallBackedPool.size() >= demotedFromWallPool.size())
            ? (potentialWallBackedPool.size() - demotedFromWallPool.size())
            : 0u;

    std::size_t validUnbackedOutwardCount = 0u;
    const EdgeWallBackingKind fallbackKind = usedStillBoundaryFallback
        ? EdgeWallBackingKind::GroundOutlineApproximation
        : EdgeWallBackingKind::MeshVerticalLoopUnbackedAtEye;
    if (std::optional<BoundaryWallEdgeInfo> fallbackChoice =
            evaluatePool(fallbackPool, fallbackKind, false,
                         validUnbackedOutwardCount, nullptr);
        fallbackChoice.has_value()) {
        fallbackChoice->representableWallBackedEdges = reportedWallBackedEdges;
        fallbackChoice->validOutwardWallBackedEdges = validWallBackedOutwardCount;
        fallbackChoice->validOutwardEdges = validWallBackedOutwardCount + validUnbackedOutwardCount;
        fallbackChoice->measuredStripCount = measuredStripCount;
        fallbackChoice->measuredStripCandidates = validOpenStripContacts;
        if (usedStillBoundaryFallback) {
            std::cerr << "PreyZoneCapture warning: --fog-view edge found no valid outward edge with "
                      << "existing vertical wall geometry covering camera midpoint at eye height "
                      << "(mesh_vertical_wall_faces=" << meshWalls.segments.size()
                      << ", representable_wall_backed_edges=" << reportedWallBackedEdges
                      << ", valid_outward_wall_backed_edges=" << validWallBackedOutwardCount;
            if (measuredStripCount > 0u) {
                std::cerr << ", measured_open_strips=" << measuredStripCount
                          << ", valid_open_strip_contacts=" << validOpenStripContacts
                          << ", strip_reject_interior=" << stripRejectInterior
                          << ", strip_reject_offset=" << stripRejectOffset
                          << ", strip_reject_outward=" << stripRejectOutward
                          << ", strip_reject_inward_terrain=" << stripRejectInwardTerrain
                          << ", strip_reject_eye_y=" << stripRejectEyeY;
            }
            std::cerr << "); using ground-outline approximation edge_index=" << fallbackChoice->edgeIndex
                      << " (offline approximation only; not wall geometry or collision)\n";
        } else {
            std::cerr << "PreyZoneCapture warning: --fog-view edge found no valid outward edge on the "
                      << "extracted mesh vertical loop with wall geometry covering camera midpoint at eye height "
                      << "(mesh_vertical_wall_faces=" << meshWalls.segments.size()
                      << ", representable_wall_backed_edges=" << reportedWallBackedEdges
                      << ", valid_outward_wall_backed_edges=" << validWallBackedOutwardCount
                      << "); using unbacked mesh-loop edge fallback edge_index=" << fallbackChoice->edgeIndex
                      << " (offline approximation only; no wall face spans eye height at midpoint)\n";
        }
        if (!useLegacyStillFallbackSelection) {
            if (fallbackChoice->framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
                std::ostringstream note;
                note << std::fixed
                     << "PreyZoneCapture note: --fog-view edge found no concave perimeter edge "
                     << "seeing peripheral foreground terrain along straight outward normal; "
                     << "using oblique outward fallback at exact contact "
                     << "edge_index=" << fallbackChoice->edgeIndex
                     << " heading_yaw_deg=" << std::setprecision(2)
                     << fallbackChoice->headingYawOffNormalDeg
                     << " heading_outward_dot=" << std::setprecision(4)
                     << fallbackChoice->headingOutwardDot
                     << " est_terrain_coverage_pct=" << std::setprecision(1)
                     << (fallbackChoice->obliqueEstCoverage * 100.0) << "\n";
                std::cerr << note.str();
            } else if (fallbackChoice->framingKind == EdgeFramingKind::OpenOutwardFallback) {
                std::cerr << "PreyZoneCapture note: --fog-view edge found no concave perimeter edge "
                          << "seeing peripheral foreground terrain along straight outward normal; "
                          << "using open straight-outward fallback edge_index="
                          << fallbackChoice->edgeIndex << "\n";
            }
        }
        return *fallbackChoice;
    }

    const std::size_t totalValidOutward = validWallBackedOutwardCount + validUnbackedOutwardCount;
    std::ostringstream oss;
    if (totalValidOutward == 0u) {
        oss << "failed to select valid outward-facing boundary edge from supplied polygon: "
            << "total_edges=" << n
            << " representable_edges=" << representableCount
            << " representable_wall_backed_edges=" << reportedWallBackedEdges
            << " valid_outward_edges=0";
    } else {
        oss << "pp::boundaryWallCamera rejected all candidate edges from supplied polygon: "
            << "total_edges=" << n
            << " representable_edges=" << representableCount
            << " representable_wall_backed_edges=" << reportedWallBackedEdges
            << " valid_outward_edges=" << totalValidOutward;
    }
    throw std::runtime_error(oss.str());
}

struct EdgeObliqueFraming {
    double viewDirX = 0.0;
    double viewDirZ = 1.0;
    double pitchDownDeg = kEdgePitchDownDeg;
};

// Offline static-PNG edge-view framing helper (2051 / a906cda reference for still-boundary
// fallback when no closed vertical wall loop exists): keeps the exact boundary-contact eye and
// policy/fog/far-clip unchanged, while turning obliquely off the outward normal (positive
// outward dot) and pitching downward so inward terrain is visible alongside the fog wall.
EdgeObliqueFraming chooseEdgeObliqueFraming(const pp::BoundaryFogPolicy& policy,
                                            const pp::BoundaryViewFogResult& viewFog,
                                            const pp::ZoneMap& zoneMap,
                                            const std::vector<bool>& visibleFaceMask,
                                            const std::vector<std::uint32_t>& visibleFaces,
                                            const TerrainBounds& bounds,
                                            const VisibleFaceXzBounds& visibleXzBounds,
                                            pp::BoundaryPoint2D camXZ,
                                            double eyeY,
                                            double outX,
                                            double outZ,
                                            double nearPlane,
                                            double farPlane,
                                            double aspect,
                                            double fovYRad) {
    const double yawRad = kEdgeObliqueYawDeg * kPi / 180.0;
    const double cosYaw = std::cos(yawRad);
    const double sinYaw = std::sin(yawRad);

    auto makeSideDir = [&](double sideSign) noexcept -> std::pair<double, double> {
        // Right tangent when facing outward N=(outX,outZ) is R_out=(outZ,-outX).
        // Rotating toward +R_out places inward terrain on the right side of the frame;
        // rotating toward -R_out places inward terrain on the left side of the frame.
        const double rawX = outX * cosYaw + sideSign * outZ * sinYaw;
        const double rawZ = outZ * cosYaw - sideSign * outX * sinYaw;
        const double len = std::hypot(rawX, rawZ);
        if (std::isfinite(len) && len > 1e-12) {
            return {rawX / len, rawZ / len};
        }
        return {outX, outZ};
    };

    const auto defaultDir = makeSideDir(1.0);
    EdgeObliqueFraming best{defaultDir.first, defaultDir.second, kEdgePitchDownDeg};

    const double safeAspect = (std::isfinite(aspect) && aspect > 0.1) ? aspect : (16.0 / 9.0);
    const double halfFovXRad = std::atan(std::tan(0.5 * fovYRad) * safeAspect);
    const double boundaryAngleRad = 0.5 * kPi - yawRad;
    if (!std::isfinite(halfFovXRad) || !(halfFovXRad > boundaryAngleRad + 1e-4)) {
        return best;
    }

    const double camX = static_cast<double>(camXZ.x);
    const double camZ = static_cast<double>(camXZ.y);
    const double fogEnd = static_cast<double>(viewFog.fog.end);
    const double minProbeR = std::max(nearPlane * 1.5, 0.12 * fogEnd);
    const double maxProbeR = std::max(minProbeR, std::min(farPlane * 0.95, 1.25 * fogEnd));

    struct PitchCandidate {
        double pitchDownDeg = kEdgePitchDownDeg;
        double comfortWeight = 1.0;
    };
    static constexpr std::array<PitchCandidate, 4> kPitchCandidates = {{
        {kEdgePitchDownDeg, 1.00},
        {14.0, 0.96},
        {18.0, 0.90},
        {7.0, 0.96},
    }};

    struct SurfaceProbe {
        pp::Point point{};
        float wallOpacity = 1.f;
    };

    constexpr int kAngleSamples = 6;
    constexpr int kDistSamples = 8;
    const double angleSpan = halfFovXRad - boundaryAngleRad;

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(fovYRad);
    persp.aspectRatio = static_cast<float>(aspect);
    persp.nearPlane = static_cast<float>(nearPlane);
    persp.farPlane = viewFog.farClip;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    bool haveBest = false;
    double bestScore = -1.0;

    for (double sideSign : {1.0, -1.0}) {
        const auto [dirX, dirZ] = makeSideDir(sideSign);
        // Unit horizontal vector perpendicular to (dirX, dirZ) pointing into the interior (-N).
        const double tx = sideSign * outZ;
        const double tz = -sideSign * outX;
        const double inPerpX = -sinYaw * outX + cosYaw * tx;
        const double inPerpZ = -sinYaw * outZ + cosYaw * tz;

        std::vector<SurfaceProbe> probes;
        probes.reserve(static_cast<std::size_t>(kAngleSamples * kDistSamples));

        for (int ia = 0; ia < kAngleSamples; ++ia) {
            const double fa = (kAngleSamples > 1)
                ? (static_cast<double>(ia) / static_cast<double>(kAngleSamples - 1))
                : 0.5;
            const double gamma = boundaryAngleRad + (0.10 + 0.85 * fa) * angleSpan;
            const double rayX = std::cos(gamma) * dirX + std::sin(gamma) * inPerpX;
            const double rayZ = std::cos(gamma) * dirZ + std::sin(gamma) * inPerpZ;

            for (int id = 0; id < kDistSamples; ++id) {
                const double fd = (kDistSamples > 1)
                    ? (static_cast<double>(id) / static_cast<double>(kDistSamples - 1))
                    : 0.5;
                const double r = minProbeR + fd * (maxProbeR - minProbeR);
                const double px = camX + r * rayX;
                const double pz = camZ + r * rayZ;
                const float fpx = static_cast<float>(px);
                const float fpz = static_cast<float>(pz);
                if (!std::isfinite(fpx) || !std::isfinite(fpz)) {
                    continue;
                }
                const pp::BoundaryWallSample wall =
                    policy.evaluateWallOpacity(pp::BoundaryPoint2D{fpx, fpz});
                if (wall.region != pp::BoundaryRegion::Interior) {
                    continue;
                }
                const TerrainSurfaceSample surf = sampleTerrainSurface(
                    zoneMap, visibleFaceMask, visibleFaces, bounds, px, pz, &visibleXzBounds, false);
                if (!surf.hasFace || !std::isfinite(surf.y) ||
                    !std::isfinite(static_cast<float>(surf.y))) {
                    continue;
                }
                probes.push_back(SurfaceProbe{
                    pp::Point{fpx, static_cast<float>(surf.y), fpz},
                    wall.opacity,
                });
            }
        }

        if (probes.empty()) {
            continue;
        }

        for (const PitchCandidate& pitchCand : kPitchCandidates) {
            const double pitchRad = pitchCand.pitchDownDeg * kPi / 180.0;
            const double horizonY = 0.5 + 0.5 * std::tan(-pitchRad) / std::tan(0.5 * fovYRad);
            if (!std::isfinite(horizonY) ||
                horizonY < kMinUsableHorizonY || horizonY > kMaxUsableHorizonY) {
                continue;
            }
            const double cosP = std::cos(pitchRad);
            const double sinP = std::sin(pitchRad);
            const Vec3d lookDir = normalize3(
                Vec3d{dirX * cosP, -sinP, dirZ * cosP},
                Vec3d{dirX, -0.17, dirZ});

            pp::CameraPose pose{};
            pose.eye = pp::Point{camXZ.x, static_cast<float>(eyeY), camXZ.y};
            pose.lookDirection = pp::Point{
                static_cast<float>(lookDir.x),
                static_cast<float>(lookDir.y),
                static_cast<float>(lookDir.z),
            };
            pose.up = pp::Point{0.f, 1.f, 0.f};
            pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

            pp::CameraMatrices mats{};
            try {
                mats = pp::buildCameraMatrices(pose, persp);
            } catch (const std::exception&) {
                continue;
            }

            double visScore = 0.0;
            std::size_t inFrustumCount = 0u;
            for (const SurfaceProbe& probe : probes) {
                const pp::ClipPoint clip = pp::transformToClip(probe.point, mats.viewProjection);
                if (!pp::isInsideClipVolume(clip)) {
                    continue;
                }
                ++inFrustumCount;
                const pp::Point ndc = pp::perspectiveDivide(clip);
                const double yMargin = std::max(
                    0.0, std::min(1.0, (1.0 - std::abs(static_cast<double>(ndc.y))) / 0.25));
                const double yWeight = 0.5 + 0.5 * yMargin;
                const float distFog = pp::evaluateLinearFogOpacity(viewFog.fog, clip.w);
                const float combinedFog = pp::combineBoundaryFogOpacity(distFog, probe.wallOpacity);
                const double vis = std::max(0.0, 1.0 - static_cast<double>(combinedFog));
                visScore += (vis + 0.02) * yWeight;
            }

            if (inFrustumCount == 0u) {
                continue;
            }
            const double totalScore = visScore * pitchCand.comfortWeight;
            if (!haveBest || totalScore > bestScore) {
                haveBest = true;
                bestScore = totalScore;
                best = EdgeObliqueFraming{dirX, dirZ, pitchCand.pitchDownDeg};
            }
        }
    }

    return best;
}

FogViewState buildFogViewSetup(
    FogViewMode mode,
    const pp::ZoneMap& zoneMap,
    const pp::MeshBoundary& meshBoundary,
    const std::vector<bool>& visibleFaceMask,
    const std::vector<std::uint32_t>& framingVisibleFaces,
    const std::vector<bool>& framingVisibleFaceMask,
    std::size_t uniqueVisibleFaceCount,
    const TerrainBounds& bounds,
    std::uint32_t width,
    std::uint32_t height,
    bool usedStillBoundaryFallback,
    const std::vector<pp::detail::mesh_boundary::ReconstructedWallFace>* reconstructedWallFaces,
    double reconstructedWeldTol,
    const std::vector<pp::detail::mesh_boundary::MeasuredOpenStrip>* measuredOpenStrips,
    const ResolvedStockZoneFog& stockFog,
    const ResolvedStockZoneFog* openCameraSelectionStockFog,
    const CustomFogRangeSpec& customFogRange,
    std::optional<std::uint32_t> fogInsetPercent,
    std::optional<double> pitchDegOverride,
    OverviewCamera& outCamera) {
    if (fogInsetPercent.has_value()) {
        pp::require(mode == FogViewMode::Matched &&
                        (*fogInsetPercent == 1u ||
                         *fogInsetPercent == 25u ||
                         *fogInsetPercent == 50u ||
                         *fogInsetPercent == 75u),
                    "--fog-inset 1|25|50|75 is only supported with --fog-view matched");
    }
    if (pitchDegOverride.has_value()) {
        pp::require(mode == FogViewMode::Interior &&
                        std::isfinite(*pitchDegOverride) &&
                        *pitchDegOverride >= -kMaxCliPitchDeg &&
                        *pitchDegOverride <= kMaxCliPitchDeg,
                    "--pitch-deg is only supported with --fog-view interior within [-89, 89] degrees");
    }
    pp::BoundaryZonePolygon boundaryPolygon(meshBoundary.polygon);
    const InteriorAnchor anchor =
        locateInteriorAnchor(boundaryPolygon, zoneMap, framingVisibleFaces);
    const VisibleFaceXzBounds visibleXzBounds =
        computeVisibleFaceXzBounds(zoneMap, framingVisibleFaces);

    // Apply mandatory playable wall fog clamp before blending at production config construction
    // for every TOD and view setting (no opt-in): preserves stock RGB, UI HIGH far clip, and
    // smooth custom interior while clamping fogEnd <= farClip (and fogStart if needed) so linear
    // fog always reaches 100% by farClip without needing an additive guard.
    pp::BoundaryViewFogConfig viewConfig{};
    pp::BoundaryFogRange rawOrigRange{};
    if (stockFog.resolved) {
        rawOrigRange = stockFog.originalRange;
        viewConfig.original = pp::clampBoundaryFogRange(rawOrigRange);
        viewConfig.color = stockFog.evaluation.fog.color;
    } else {
        rawOrigRange = makeIllustrativeFogRange(
            anchor.inradius,
            kIllustrativeOrigStartRatio,
            kIllustrativeOrigEndRatio,
            kIllustrativeOrigFarRatio);
        viewConfig.original = pp::clampBoundaryFogRange(rawOrigRange);
        viewConfig.color = kIllustrativeFogColor;
    }
    const DerivedCustomFogRange derivedCustom =
        buildDerivedCustomFogRange(stockFog, viewConfig.original, customFogRange);
    viewConfig.custom = derivedCustom.range;
    viewConfig.farClipConstraint = pp::BoundaryFarClipConstraint::AtLeastFogEnd;
    viewConfig.blendWidth = makePositiveWidth(anchor.inradius, kIllustrativeViewBlendRatio);
    const bool wallFogClamped =
        (viewConfig.original.fogStart != rawOrigRange.fogStart ||
         viewConfig.original.fogEnd != rawOrigRange.fogEnd);
    const float wallFadeWidth = makePositiveWidth(anchor.inradius, kIllustrativeWallFadeRatio);
    const float framingWallFadeWidth =
        makePositiveWidth(anchor.inradius, kIllustrativeFramingWallFadeRatio);

    pp::BoundaryFogPolicy framingPolicy(boundaryPolygon, viewConfig, framingWallFadeWidth);
    pp::BoundaryFogPolicy policy(std::move(boundaryPolygon), viewConfig, wallFadeWidth);

    const bool isWallContactMode = isWallContactFogView(mode);
    const bool useOpenSelection = usesOpenWallSelection(mode);
    double pitchDownDeg = (isWallContactMode || useOpenSelection)
        ? kEdgePitchDownDeg
        : kInteriorPitchDownDeg;
    if (pitchDegOverride.has_value()) {
        const double overriddenDown = -(*pitchDegOverride);
        pitchDownDeg = (overriddenDown == 0.0) ? 0.0 : overriddenDown;
    }
    const double aspect = static_cast<double>(width) / static_cast<double>(height);

    pp::BoundaryPoint2D camXZ = anchor.deepestPoint;
    double viewDirX = anchor.outwardDirX;
    double viewDirZ = anchor.outwardDirZ;
    double edgeOutwardX = 0.0;
    double edgeOutwardZ = 1.0;
    double boundaryHitX = static_cast<double>(anchor.closestBoundary.x);
    double boundaryHitZ = static_cast<double>(anchor.closestBoundary.y);
    std::optional<BoundaryWallEdgeInfo> wallEdge;
    std::optional<pp::detail::open_wall::OpenWallSelection> openWallSelection;
    std::optional<MatchedInteriorProof> matchedProof;
    std::optional<OuterGroundCutoffResult> precomputedOuterCutoff;
    if (mode == FogViewMode::Edge) {
        wallEdge = selectBoundaryWallEdge(
            meshBoundary.polygon, framingPolicy, policy, zoneMap, framingVisibleFaceMask,
            framingVisibleFaces, bounds, visibleXzBounds,
            anchor.inradius, aspect, usedStillBoundaryFallback,
            reconstructedWallFaces, reconstructedWeldTol, measuredOpenStrips);
        camXZ = wallEdge->wallCamera.eye;
        const double rawOutX = static_cast<double>(wallEdge->wallCamera.outward.x);
        const double rawOutZ = static_cast<double>(wallEdge->wallCamera.outward.y);
        const double rawOutLen = std::hypot(rawOutX, rawOutZ);
        pp::require(std::isfinite(rawOutLen) && rawOutLen > 0.0,
                    "pp::boundaryWallCamera returned degenerate outward normal");
        edgeOutwardX = rawOutX / rawOutLen;
        edgeOutwardZ = rawOutZ / rawOutLen;
        if (wallEdge->framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
            const double rawHeadLen = std::hypot(wallEdge->headingX, wallEdge->headingZ);
            pp::require(std::isfinite(rawHeadLen) && rawHeadLen > 0.0,
                        "oblique edge fog-view heading is degenerate");
            viewDirX = wallEdge->headingX / rawHeadLen;
            viewDirZ = wallEdge->headingZ / rawHeadLen;
        } else {
            viewDirX = edgeOutwardX;
            viewDirZ = edgeOutwardZ;
        }
        boundaryHitX = static_cast<double>(camXZ.x);
        boundaryHitZ = static_cast<double>(camXZ.y);
    } else if (useOpenSelection) {
        if (usedStillBoundaryFallback || !reconstructedWallFaces || reconstructedWallFaces->empty()) {
            std::ostringstream oss;
            oss << "--fog-view " << fogViewModeLabel(mode)
                << " requires an actual reconstructed closed vertical mesh wall loop "
                << "(no fake wall or ground-outline fallback; used_still_fallback="
                << (usedStillBoundaryFallback ? 1 : 0)
                << ", reconstructed_wall_faces="
                << (reconstructedWallFaces ? reconstructedWallFaces->size() : 0u)
                << ", measured_open_strips="
                << (measuredOpenStrips ? measuredOpenStrips->size() : 0u) << ")";
            throw std::runtime_error(oss.str());
        }

        precomputedOuterCutoff = extractOuterGroundCutoffPolygon(
            zoneMap, visibleFaceMask, policy.polygon(), anchor.deepestPoint);
        pp::BoundaryFogPolicy openOuterPolicy = policy;
        if (precomputedOuterCutoff->separated) {
            pp::BoundaryViewFogConfig openOuterCfg{};
            openOuterCfg.original = viewConfig.original;
            openOuterCfg.custom = viewConfig.original;
            openOuterCfg.color = viewConfig.color;
            openOuterCfg.blendWidth = viewConfig.blendWidth;
            openOuterCfg.farClipConstraint = viewConfig.farClipConstraint;
            openOuterPolicy = pp::BoundaryFogPolicy(
                pp::BoundaryZonePolygon(precomputedOuterCutoff->polygon),
                openOuterCfg,
                wallFadeWidth);
        }

        // Preserve identical fog2071 noon open-wall camera selection across mandatory clamped
        // wall fog, alternate TOD modes (e.g. --fog-view dawn and --fog-seconds), and
        // --fog-view matched by running open selection under raw noon stock fog while
        // evaluating final field/seam metrics and rendering under the clamped mandatory renderPolicy.
        std::optional<pp::BoundaryFogPolicy> selectionPolicyStorage;
        std::optional<pp::BoundaryFogPolicy> selectionOuterPolicyStorage;
        const ResolvedStockZoneFog& selStockFog =
            (openCameraSelectionStockFog != nullptr) ? *openCameraSelectionStockFog : stockFog;
        if (openCameraSelectionStockFog != nullptr || (stockFog.resolved && wallFogClamped)) {
            pp::BoundaryViewFogConfig selViewConfig = viewConfig;
            if (selStockFog.resolved) {
                selViewConfig.original = selStockFog.originalRange;
                selViewConfig.color = selStockFog.evaluation.fog.color;
                selViewConfig.farClipConstraint =
                    pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd;
            } else {
                selViewConfig.original = makeIllustrativeFogRange(
                    anchor.inradius,
                    kIllustrativeOrigStartRatio,
                    kIllustrativeOrigEndRatio,
                    kIllustrativeOrigFarRatio);
                selViewConfig.color = kIllustrativeFogColor;
                selViewConfig.farClipConstraint =
                    pp::BoundaryFarClipConstraint::AtLeastFogEnd;
            }
            selectionPolicyStorage.emplace(policy.polygon(), selViewConfig, wallFadeWidth);
            if (precomputedOuterCutoff->separated) {
                pp::BoundaryViewFogConfig selOuterCfg{};
                selOuterCfg.original = selViewConfig.original;
                selOuterCfg.custom = selViewConfig.original;
                selOuterCfg.color = selViewConfig.color;
                selOuterCfg.blendWidth = selViewConfig.blendWidth;
                selOuterCfg.farClipConstraint = selViewConfig.farClipConstraint;
                selectionOuterPolicyStorage.emplace(
                    openOuterPolicy.polygon(), selOuterCfg, wallFadeWidth);
            } else {
                selectionOuterPolicyStorage.emplace(*selectionPolicyStorage);
            }
        }

        const pp::detail::open_wall::OpenWallInput openInput{
            zoneMap,
            meshBoundary.polygon,
            framingPolicy,
            policy,
            openOuterPolicy,
            precomputedOuterCutoff->separated,
            visibleFaceMask,
            framingVisibleFaceMask,
            bounds.usedPoints,
            bounds.minP.y,
            bounds.maxP.y,
            anchor.inradius,
            aspect,
            kFogViewFovYDeg,
            kEdgePitchDownDeg,
            *reconstructedWallFaces,
            reconstructedWeldTol,
            selectionPolicyStorage.has_value() ? &(*selectionPolicyStorage) : nullptr,
            selectionOuterPolicyStorage.has_value() ? &(*selectionOuterPolicyStorage) : nullptr,
        };
        openWallSelection = pp::detail::open_wall::selectOpenWallCamera(openInput);

        const double rawOutX = static_cast<double>(openWallSelection->wallCamera.outward.x);
        const double rawOutZ = static_cast<double>(openWallSelection->wallCamera.outward.y);
        const double rawOutLen = std::hypot(rawOutX, rawOutZ);
        pp::require(std::isfinite(rawOutLen) && rawOutLen > 0.0,
                    "open fog-view selected degenerate outward normal");
        edgeOutwardX = rawOutX / rawOutLen;
        edgeOutwardZ = rawOutZ / rawOutLen;
        viewDirX = edgeOutwardX;
        viewDirZ = edgeOutwardZ;

        if (mode == FogViewMode::Matched) {
            double requestedInsetDist = 0.0;
            double actualStepFromOpenContact = 0.0;
            if (fogInsetPercent.has_value()) {
                const double insetFraction = static_cast<double>(*fogInsetPercent) / 100.0;
                requestedInsetDist =
                    insetFraction * static_cast<double>(policy.viewConfig().blendWidth);
                pp::require(std::isfinite(requestedInsetDist) && requestedInsetDist > 0.0,
                            "matched --fog-inset inward offset must be finite and positive");
                if (openWallSelection->inwardPolygonDepth > 0.0 &&
                    !(requestedInsetDist < openWallSelection->inwardPolygonDepth)) {
                    std::ostringstream oss;
                    oss << std::fixed << std::setprecision(4)
                        << "matched --fog-inset=" << *fogInsetPercent
                        << " requested inward offset (" << requestedInsetDist
                        << ") crosses opposite playable boundary along open wall normal (inward_depth="
                        << openWallSelection->inwardPolygonDepth
                        << ", blend_width=" << policy.viewConfig().blendWidth << ")";
                    throw std::runtime_error(oss.str());
                }
                const double openEyeX = static_cast<double>(openWallSelection->wallCamera.eye.x);
                const double openEyeZ = static_cast<double>(openWallSelection->wallCamera.eye.y);
                const double insetX = openEyeX - requestedInsetDist * edgeOutwardX;
                const double insetZ = openEyeZ - requestedInsetDist * edgeOutwardZ;
                pp::require(std::isfinite(insetX) && std::isfinite(insetZ) &&
                                std::isfinite(static_cast<float>(insetX)) &&
                                std::isfinite(static_cast<float>(insetZ)),
                            "matched --fog-inset camera coordinates are non-finite");
                camXZ = pp::BoundaryPoint2D{
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(insetX)),
                    pp::detail::boundary_fog::normalizeZeroFloat(static_cast<float>(insetZ)),
                };
                actualStepFromOpenContact = std::hypot(
                    static_cast<double>(camXZ.x) - openEyeX,
                    static_cast<double>(camXZ.y) - openEyeZ);
            } else {
                camXZ = anchor.deepestPoint;
            }
            const std::optional<double> wallHitDist = computeRayPolygonHitDistanceFromEdge(
                meshBoundary.polygon,
                meshBoundary.polygon.size(),
                static_cast<double>(camXZ.x),
                static_cast<double>(camXZ.y),
                viewDirX,
                viewDirZ);
            const double distToWall =
                (wallHitDist.has_value() && std::isfinite(*wallHitDist) && *wallHitDist > 0.0)
                    ? *wallHitDist
                    : (fogInsetPercent.has_value() ? actualStepFromOpenContact : anchor.inradius);
            boundaryHitX = static_cast<double>(camXZ.x) + distToWall * viewDirX;
            boundaryHitZ = static_cast<double>(camXZ.y) + distToWall * viewDirZ;

            MatchedInteriorProof proof{};
            proof.openEdgeIndex = openWallSelection->edgeIndex;
            proof.openSampleIndex = openWallSelection->sampleIndexOnEdge;
            proof.openEdgeFrac = openWallSelection->edgeFrac;
            proof.openEyeXZ = openWallSelection->wallCamera.eye;
            proof.openHeadingX = edgeOutwardX;
            proof.openHeadingZ = edgeOutwardZ;
            proof.openPitchDownDeg = kEdgePitchDownDeg;
            proof.openFovYDeg = kFogViewFovYDeg;
            proof.insetPercent = fogInsetPercent;
            proof.requestedInsetDist = requestedInsetDist;
            proof.actualStepFromOpenContact = actualStepFromOpenContact;
            proof.distToBoundaryAlongHeading = distToWall;
            matchedProof = proof;
            openWallSelection.reset();
        } else {
            camXZ = openWallSelection->wallCamera.eye;
            boundaryHitX = static_cast<double>(camXZ.x);
            boundaryHitZ = static_cast<double>(camXZ.y);

            BoundaryWallEdgeInfo openEdgeInfo{};
            openEdgeInfo.edgeIndex = openWallSelection->edgeIndex;
            openEdgeInfo.usesMeasuredOpenStripContact = false;
            openEdgeInfo.wallCamera = openWallSelection->wallCamera;
            openEdgeInfo.edgeLength = openWallSelection->edgeLength;
            openEdgeInfo.outwardOpenToInfinity = openWallSelection->outwardOpenToInfinity;
            openEdgeInfo.outwardPolygonClearance = openWallSelection->outwardPolygonClearance;
            openEdgeInfo.outerFrustumOpenToInfinity =
                (openWallSelection->fieldEval.seams.playableWallCrossCols == 0u);
            openEdgeInfo.outerFrustumClearance = openWallSelection->outwardPolygonClearance;
            openEdgeInfo.inwardPolygonDepth = openWallSelection->inwardPolygonDepth;
            openEdgeInfo.verifiedInwardProbeX = openWallSelection->verifiedInwardProbeX;
            openEdgeInfo.verifiedInwardProbeZ = openWallSelection->verifiedInwardProbeZ;
            openEdgeInfo.groundY = openWallSelection->groundY;
            openEdgeInfo.eyeY = openWallSelection->eyeY;
            openEdgeInfo.headingX = edgeOutwardX;
            openEdgeInfo.headingZ = edgeOutwardZ;
            openEdgeInfo.headingYawOffNormalDeg = 0.0;
            openEdgeInfo.headingOutwardDot = 1.0;
            openEdgeInfo.pitchDownDeg = kEdgePitchDownDeg;
            openEdgeInfo.backingKind = EdgeWallBackingKind::MeshVerticalLoop;
            openEdgeInfo.framingKind = EdgeFramingKind::OpenWallStraightOutward;
            openEdgeInfo.realWallBacked = openWallSelection->wallBacking.eyeBackedByWall;
            openEdgeInfo.meshVerticalWallFaces = openWallSelection->meshVerticalWallFaces;
            openEdgeInfo.representableWallBackedEdges = openWallSelection->sectionsSampled;
            openEdgeInfo.validOutwardWallBackedEdges = openWallSelection->wallBackedSamples;
            openEdgeInfo.edgeWallFaceCount = openWallSelection->wallBacking.wallFaceCount;
            openEdgeInfo.edgeWallCoverage = openWallSelection->wallBacking.wallCoverageRatio;
            openEdgeInfo.totalEdges = openWallSelection->totalEdges;
            openEdgeInfo.representableEdges = openWallSelection->sectionsSampled;
            openEdgeInfo.validOutwardEdges = openWallSelection->wallBackedSamples;
            wallEdge = openEdgeInfo;
        }
    }

    const pp::BoundaryDistanceSample camDistSample = policy.measureDistance(camXZ);
    const pp::BoundaryViewFogResult viewFog = policy.evaluateViewFog(camXZ);
    const pp::BoundaryWallSample wallAtCam = policy.evaluateWallOpacity(camXZ);
    if (isInteriorFogView(mode)) {
        pp::require(camDistSample.region == pp::BoundaryRegion::Interior &&
                    viewFog.region == pp::BoundaryRegion::Interior,
                    "fog-view camera failed strict interior placement check");
        if (mode == FogViewMode::Matched) {
            const auto& cfg = policy.viewConfig();
            if (fogInsetPercent.has_value()) {
                const bool intermediateOk =
                    camDistSample.boundaryDistance > 0.f &&
                    viewFog.boundaryDistance == camDistSample.boundaryDistance &&
                    viewFog.boundaryDistance < cfg.blendWidth &&
                    std::isfinite(viewFog.blendFactor) &&
                    viewFog.blendFactor > 0.f &&
                    viewFog.blendFactor < 1.f &&
                    viewFog.fog.enabled &&
                    std::isfinite(viewFog.farClip) &&
                    isValidFogRangePair(viewFog.fog.start, viewFog.fog.end) &&
                    viewFog.farClip >= viewFog.fog.end &&
                    viewFog.fog.color == cfg.color &&
                    std::isfinite(wallAtCam.opacity) &&
                    wallAtCam.opacity >= 0.f &&
                    wallAtCam.opacity <= 1.f;
                if (!intermediateOk) {
                    std::ostringstream oss;
                    oss << std::fixed << std::setprecision(4)
                        << "matched --fog-inset=" << *fogInsetPercent
                        << " camera failed intermediate boundary fog verification: "
                        << "region=" << boundaryRegionLabel(camDistSample.region)
                        << " boundary_dist=" << viewFog.boundaryDistance
                        << " blend_width=" << cfg.blendWidth
                        << " blend_factor=" << viewFog.blendFactor
                        << " wall_opacity=" << wallAtCam.opacity
                        << " active_range=(" << viewFog.fog.start << ","
                        << viewFog.fog.end << "," << viewFog.farClip << ")";
                    throw std::runtime_error(oss.str());
                }
            } else {
                pp::require(
                    viewFog.boundaryDistance >= cfg.blendWidth &&
                    viewFog.blendFactor == 1.f &&
                    viewFog.fog.enabled &&
                    viewFog.fog.start == cfg.custom.fogStart &&
                    viewFog.fog.end == cfg.custom.fogEnd &&
                    viewFog.farClip == cfg.custom.farClip &&
                    viewFog.fog.color == cfg.color &&
                    wallAtCam.opacity == 0.f,
                    "matched fog-view camera failed full custom interior verification");
            }
        }
    } else {
        const auto& cfg = policy.viewConfig();
        const bool allowExteriorStripContact =
            wallEdge.has_value() && wallEdge->usesMeasuredOpenStripContact;
        const bool camRegionOk = allowExteriorStripContact
            ? (camDistSample.region == pp::BoundaryRegion::Boundary ||
               camDistSample.region == pp::BoundaryRegion::Exterior)
            : (camDistSample.region == pp::BoundaryRegion::Boundary &&
               camDistSample.signedDistance == 0.f);
        const bool viewRegionOk = allowExteriorStripContact
            ? (viewFog.region == pp::BoundaryRegion::Boundary ||
               viewFog.region == pp::BoundaryRegion::Exterior)
            : (viewFog.region == pp::BoundaryRegion::Boundary &&
               viewFog.signedDistance == 0.f);
        const bool wallRegionOk = allowExteriorStripContact
            ? (wallAtCam.region == pp::BoundaryRegion::Boundary ||
               wallAtCam.region == pp::BoundaryRegion::Exterior)
            : (wallAtCam.region == pp::BoundaryRegion::Boundary &&
               wallAtCam.signedDistance == 0.f);
        const bool exactContact =
            camRegionOk &&
            camDistSample.boundaryDistance == 0.f &&
            viewRegionOk &&
            viewFog.boundaryDistance == 0.f &&
            viewFog.blendFactor == 0.f &&
            viewFog.fog.enabled &&
            viewFog.fog.start == cfg.original.fogStart &&
            viewFog.fog.end == cfg.original.fogEnd &&
            viewFog.farClip == cfg.original.farClip &&
            viewFog.fog.color == cfg.color &&
            wallRegionOk &&
            wallAtCam.boundaryDistance == 0.f &&
            wallAtCam.opacity == 1.f;
        if (!exactContact) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(4)
                << "edge fog-view camera failed exact boundary contact verification: "
                << "region=" << boundaryRegionLabel(camDistSample.region)
                << " signed_dist=" << camDistSample.signedDistance
                << " boundary_dist=" << camDistSample.boundaryDistance
                << " blend_factor=" << viewFog.blendFactor
                << " wall_opacity=" << wallAtCam.opacity
                << " active_range=(" << viewFog.fog.start << "," << viewFog.fog.end << "," << viewFog.farClip << ")"
                << " orig_range=(" << cfg.original.fogStart << "," << cfg.original.fogEnd << "," << cfg.original.farClip << ")";
            throw std::runtime_error(oss.str());
        }
    }

    const double camX = static_cast<double>(camXZ.x);
    const double camZ = static_cast<double>(camXZ.y);
    double groundY = 0.0;
    double eyeY = 0.0;
    if (wallEdge.has_value()) {
        groundY = wallEdge->groundY;
        eyeY = wallEdge->eyeY;
    } else {
        computeFogViewEyeHeight(
            mode, framingPolicy, zoneMap, framingVisibleFaceMask, framingVisibleFaces, bounds,
            anchor.inradius, camX, camZ, viewDirX, viewDirZ, std::nullopt, groundY, eyeY,
            &visibleXzBounds);
    }
    pp::require(std::isfinite(groundY) && std::isfinite(eyeY) &&
                std::isfinite(static_cast<float>(eyeY)),
                "fog-view camera eye height is non-finite");
    const double actualEyeOffset = eyeY - groundY;

    const double fovY = kFogViewFovYDeg * kPi / 180.0;
    const double farPlane = pp::boundaryProjectionFar(viewFog.farClip, viewFog.blendFactor);
    const double nearPlane = std::max(
        farPlane * 1e-4,
        std::min(farPlane * 0.01, std::min(0.20 * actualEyeOffset, 0.005 * anchor.inradius)));

    if (mode == FogViewMode::Edge &&
        usedStillBoundaryFallback &&
        wallEdge.has_value() &&
        !wallEdge->usesMeasuredOpenStripContact) {
        const EdgeObliqueFraming framing = chooseEdgeObliqueFraming(
            framingPolicy, viewFog, zoneMap, framingVisibleFaceMask, framingVisibleFaces,
            bounds, visibleXzBounds, camXZ, eyeY, edgeOutwardX, edgeOutwardZ,
            nearPlane, farPlane, aspect, fovY);
        viewDirX = framing.viewDirX;
        viewDirZ = framing.viewDirZ;
        pitchDownDeg = framing.pitchDownDeg;
        wallEdge->framingKind = EdgeFramingKind::ObliqueOutwardFallback;
    }

    const double pitchRad = pitchDownDeg * kPi / 180.0;
    const double cosPitch = std::cos(pitchRad);
    const double sinPitch = std::sin(pitchRad);
    const double lookY = (sinPitch == 0.0) ? 0.0 : -sinPitch;
    const Vec3d lookDir = normalize3(
        Vec3d{viewDirX * cosPitch, lookY, viewDirZ * cosPitch},
        Vec3d{0.0, -0.07, 1.0});

    double azimuthDeg = std::atan2(viewDirX, viewDirZ) * 180.0 / kPi;
    if (azimuthDeg < 0.0) {
        azimuthDeg += 360.0;
    }

    const double pitchUpRadiansD = (pitchRad == 0.0) ? 0.0 : -pitchRad;
    const double horizonYD = 0.5 + 0.5 * std::tan(pitchUpRadiansD) / std::tan(0.5 * fovY);
    if (pitchDegOverride.has_value()) {
        pp::require(std::isfinite(pitchUpRadiansD) &&
                    std::isfinite(static_cast<float>(pitchUpRadiansD)) &&
                    std::isfinite(horizonYD) &&
                    std::isfinite(static_cast<float>(horizonYD)),
                    "fog-view overridden pitch produced non-finite horizon");
    } else {
        pp::require(std::isfinite(horizonYD) &&
                    horizonYD >= kMinUsableHorizonY &&
                    horizonYD <= kMaxUsableHorizonY,
                    "fog-view projected horizon is outside usable viewport band");
    }

    OverviewCamera cam{};
    cam.pose.eye = pp::Point{
        camXZ.x,
        static_cast<float>(eyeY),
        camXZ.y,
    };
    cam.pose.lookDirection = pp::Point{
        static_cast<float>(lookDir.x),
        static_cast<float>(lookDir.y),
        static_cast<float>(lookDir.z),
    };
    cam.pose.up = pp::Point{0.f, 1.f, 0.f};
    cam.pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    cam.perspective.verticalFovRadians = static_cast<float>(fovY);
    cam.perspective.aspectRatio = static_cast<float>(aspect);
    cam.perspective.nearPlane = static_cast<float>(nearPlane);
    cam.perspective.farPlane = static_cast<float>(farPlane);
    cam.perspective.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    if (isWallContactMode) {
        pp::require(cam.perspective.farPlane == policy.viewConfig().original.farClip,
                    "edge fog-view camera far clip does not match configured boundary far clip");
    }

    cam.matrices = pp::buildCameraMatrices(cam.pose, cam.perspective);
    cam.basisRight = Vec3d{cam.matrices.basis.right.x, cam.matrices.basis.right.y, cam.matrices.basis.right.z};
    cam.basisUp = Vec3d{cam.matrices.basis.up.x, cam.matrices.basis.up.y, cam.matrices.basis.up.z};
    cam.basisForward = Vec3d{cam.matrices.basis.forward.x, cam.matrices.basis.forward.y, cam.matrices.basis.forward.z};

    if (wallEdge.has_value()) {
        const double horizLen = std::hypot(cam.basisForward.x, cam.basisForward.z);
        const double actualHeadingX = (horizLen > 1e-12) ? (cam.basisForward.x / horizLen) : viewDirX;
        const double actualHeadingZ = (horizLen > 1e-12) ? (cam.basisForward.z / horizLen) : viewDirZ;
        const double outwardDot = actualHeadingX * edgeOutwardX + actualHeadingZ * edgeOutwardZ;
        if (wallEdge->framingKind == EdgeFramingKind::ObliqueOutwardFallback) {
            pp::require(std::isfinite(outwardDot) && outwardDot > 0.0,
                        "oblique edge fog-view heading must remain strictly outward");
        } else {
            pp::require(std::isfinite(outwardDot) && outwardDot > 0.999,
                        "edge fog-view heading must remain aligned with straight outward normal");
        }
        const double rightDot = actualHeadingX * edgeOutwardZ - actualHeadingZ * edgeOutwardX;
        double yawOffNormalDeg = std::atan2(rightDot, outwardDot) * 180.0 / kPi;
        if (std::abs(yawOffNormalDeg) < 1e-6) {
            yawOffNormalDeg = 0.0;
        }
        wallEdge->headingX = actualHeadingX;
        wallEdge->headingZ = actualHeadingZ;
        wallEdge->headingOutwardDot = outwardDot;
        wallEdge->headingYawOffNormalDeg = yawOffNormalDeg;
        wallEdge->pitchDownDeg = pitchDownDeg;
    }

    cam.distance = isWallContactMode
        ? static_cast<double>(viewFog.farClip)
        : std::hypot(boundaryHitX - camX, boundaryHitZ - camZ);
    cam.target = Vec3d{
        camX + cam.basisForward.x * cam.distance,
        eyeY + cam.basisForward.y * cam.distance,
        camZ + cam.basisForward.z * cam.distance,
    };
    cam.elevationDeg = pitchDownDeg;
    cam.azimuthDeg = azimuthDeg;
    cam.fovYDeg = kFogViewFovYDeg;

    if (matchedProof.has_value()) {
        const double openPitchRad = kEdgePitchDownDeg * kPi / 180.0;
        const Vec3d openLookVec = normalize3(
            Vec3d{
                matchedProof->openHeadingX * std::cos(openPitchRad),
                -std::sin(openPitchRad),
                matchedProof->openHeadingZ * std::cos(openPitchRad),
            },
            Vec3d{0.0, -0.07, 1.0});
        const pp::Point openLookDirF{
            static_cast<float>(openLookVec.x),
            static_cast<float>(openLookVec.y),
            static_cast<float>(openLookVec.z),
        };
        double openAzimDeg =
            std::atan2(matchedProof->openHeadingX, matchedProof->openHeadingZ) * 180.0 / kPi;
        if (openAzimDeg < 0.0) {
            openAzimDeg += 360.0;
        }
        const double openFovYRadD = kFogViewFovYDeg * kPi / 180.0;
        const float openFovYRadF = static_cast<float>(openFovYRadD);
        const double openHorizonY =
            0.5 + 0.5 * std::tan(-openPitchRad) / std::tan(0.5 * openFovYRadD);

        const double matchedHorizLen = std::hypot(cam.basisForward.x, cam.basisForward.z);
        const double matchedHeadX =
            (matchedHorizLen > 1e-12) ? (cam.basisForward.x / matchedHorizLen) : viewDirX;
        const double matchedHeadZ =
            (matchedHorizLen > 1e-12) ? (cam.basisForward.z / matchedHorizLen) : viewDirZ;
        const double headingDot =
            matchedHeadX * matchedProof->openHeadingX + matchedHeadZ * matchedProof->openHeadingZ;

        const auto& cfg = policy.viewConfig();
        matchedProof->openLookDir = openLookDirF;
        matchedProof->openAzimDeg = openAzimDeg;
        matchedProof->openFovYRad = openFovYRadF;
        matchedProof->openHorizonY = openHorizonY;
        matchedProof->matchedHeadingX = matchedHeadX;
        matchedProof->matchedHeadingZ = matchedHeadZ;
        matchedProof->headingDot = headingDot;
        matchedProof->lookDirExact =
            (cam.pose.lookDirection.x == openLookDirF.x &&
             cam.pose.lookDirection.y == openLookDirF.y &&
             cam.pose.lookDirection.z == openLookDirF.z);
        matchedProof->azimExact = (cam.azimuthDeg == openAzimDeg);
        matchedProof->pitchExact = (cam.elevationDeg == kEdgePitchDownDeg);
        matchedProof->fovExact =
            (cam.fovYDeg == kFogViewFovYDeg && cam.perspective.verticalFovRadians == openFovYRadF);
        matchedProof->horizonExact = (horizonYD == openHorizonY);
        matchedProof->fullCustomInterior =
            (camDistSample.region == pp::BoundaryRegion::Interior &&
             viewFog.region == pp::BoundaryRegion::Interior &&
             viewFog.boundaryDistance >= cfg.blendWidth &&
             viewFog.blendFactor == 1.f &&
             viewFog.fog.enabled &&
             viewFog.fog.start == cfg.custom.fogStart &&
             viewFog.fog.end == cfg.custom.fogEnd &&
             viewFog.farClip == cfg.custom.farClip &&
             viewFog.fog.color == cfg.color &&
             wallAtCam.opacity == 0.f);
        matchedProof->intermediateBlendValid =
            (fogInsetPercent.has_value() &&
             camDistSample.region == pp::BoundaryRegion::Interior &&
             viewFog.region == pp::BoundaryRegion::Interior &&
             camDistSample.boundaryDistance > 0.f &&
             viewFog.boundaryDistance == camDistSample.boundaryDistance &&
             viewFog.boundaryDistance < cfg.blendWidth &&
             std::isfinite(viewFog.blendFactor) &&
             viewFog.blendFactor > 0.f &&
             viewFog.blendFactor < 1.f &&
             viewFog.fog.enabled &&
             std::isfinite(viewFog.farClip) &&
             isValidFogRangePair(viewFog.fog.start, viewFog.fog.end) &&
             viewFog.farClip >= viewFog.fog.end &&
             viewFog.fog.color == cfg.color &&
             std::isfinite(wallAtCam.opacity) &&
             wallAtCam.opacity >= 0.f &&
             wallAtCam.opacity <= 1.f);
        const bool fogPlacementProofOk = fogInsetPercent.has_value()
            ? matchedProof->intermediateBlendValid
            : matchedProof->fullCustomInterior;
        pp::require(
            matchedProof->lookDirExact &&
            matchedProof->azimExact &&
            matchedProof->pitchExact &&
            matchedProof->fovExact &&
            matchedProof->horizonExact &&
            fogPlacementProofOk &&
            std::isfinite(headingDot) &&
            headingDot > 0.999999,
            fogInsetPercent.has_value()
                ? "matched --fog-inset fog-view failed exact open heading/pitch/FOV or intermediate blend proof"
                : "matched fog-view failed exact open heading/pitch/FOV or full custom interior proof");
    }

    double minNdcX = std::numeric_limits<double>::infinity();
    double maxNdcX = -std::numeric_limits<double>::infinity();
    double minNdcY = std::numeric_limits<double>::infinity();
    double maxNdcY = -std::numeric_limits<double>::infinity();
    for (const pp::Point& p : bounds.usedPoints) {
        const pp::ClipPoint clip = pp::transformToClip(p, cam.matrices.viewProjection);
        if (clip.w <= 0.f) {
            continue;
        }
        const pp::Point ndc = pp::perspectiveDivide(clip);
        minNdcX = std::min(minNdcX, static_cast<double>(ndc.x));
        maxNdcX = std::max(maxNdcX, static_cast<double>(ndc.x));
        minNdcY = std::min(minNdcY, static_cast<double>(ndc.y));
        maxNdcY = std::max(maxNdcY, static_cast<double>(ndc.y));
    }
    if (std::isfinite(minNdcX) && std::isfinite(maxNdcX) &&
        std::isfinite(minNdcY) && std::isfinite(maxNdcY)) {
        cam.projMinNdcX = minNdcX;
        cam.projMaxNdcX = maxNdcX;
        cam.projMinNdcY = minNdcY;
        cam.projMaxNdcY = maxNdcY;
    }

    // Separate reconstructed code=0x02 mesh wall loop from outer physical terrain cutoff:
    // - `policy` stays bound to the reconstructed wall loop (horizontal collision enforcement
    //   and player standoff radius unverified in 1.0.0.1) for zero-standoff mesh camera contact,
    //   wall-proximity view-fog blending (stock at contact -> custom in interior), and sky blendFactor.
    // - `outerGroundPolicy` binds the outer physical terrain perimeter to the exact active
    //   distance fog and far clip resolved by `policy`, preserving stock distance fog through
    //   exterior scenery at wall contact while still masking the physical map edge to solid fog.
    pp::BoundaryFogPolicy outerGroundPolicy = policy;
    bool outerCutoffSeparated = false;
    const char* outerCutoffSource = "same_as_playable";
    if (!usedStillBoundaryFallback) {
        OuterGroundCutoffResult outerRes = precomputedOuterCutoff.has_value()
            ? std::move(*precomputedOuterCutoff)
            : extractOuterGroundCutoffPolygon(
                  zoneMap, visibleFaceMask, policy.polygon(), anchor.deepestPoint);
        if (outerRes.separated) {
            const pp::BoundaryFogRange activeRange{
                viewFog.fog.start,
                viewFog.fog.end,
                viewFog.farClip,
            };
            pp::BoundaryViewFogConfig outerViewConfig{};
            outerViewConfig.original = activeRange;
            outerViewConfig.custom = activeRange;
            outerViewConfig.color = viewFog.fog.color;
            outerViewConfig.blendWidth = policy.viewConfig().blendWidth;
            outerViewConfig.farClipConstraint = policy.viewConfig().farClipConstraint;

            pp::BoundaryFogPolicy candidateOuterPolicy(
                pp::BoundaryZonePolygon(std::move(outerRes.polygon)),
                outerViewConfig,
                wallFadeWidth);
            const pp::BoundaryViewFogResult outerCheck =
                candidateOuterPolicy.evaluateViewFog(camXZ);
            pp::require(
                outerCheck.fog.enabled &&
                outerCheck.fog.start == viewFog.fog.start &&
                outerCheck.fog.end == viewFog.fog.end &&
                outerCheck.farClip == viewFog.farClip &&
                outerCheck.fog.color == viewFog.fog.color,
                "outer ground cutoff policy drifted from resolved playable-wall view fog");
            outerGroundPolicy = std::move(candidateOuterPolicy);
            outerCutoffSeparated = true;
            outerCutoffSource = outerRes.sourceLabel;
        }
    }
    const pp::BoundaryDistanceSample outerCameraDist = outerGroundPolicy.measureDistance(camXZ);
    const pp::BoundaryWallSample outerWallAtCam = outerGroundPolicy.evaluateWallOpacity(camXZ);

    const bool farClipGuardRequested = isGuardedFogView(mode);
    pp::d3d11::BoundaryFarClipGuard farClipGuard{};
    pp::d3d11::ResolvedBoundaryFarClipGuard resolvedGuard{};
    if (farClipGuardRequested) {
        farClipGuard.enabled = true;
        farClipGuard.fadeBandFraction = kGuardedFarClipFadeBandFraction;
        farClipGuard.clipMarginFraction = kGuardedFarClipMarginFraction;
        pp::require(
            pp::d3d11::resolveBoundaryFarClipGuard(
                farClipGuard, viewFog.farClip, viewFog.fog.end, resolvedGuard),
            "failed to resolve additive far-clip seam guard for --fog-view guarded");
        pp::require(!resolvedGuard.active,
                    "additive far-clip seam guard must remain inactive under mandatory wall fog");
    }

    outCamera = cam;
    return FogViewState{
        std::move(policy),
        std::move(outerGroundPolicy),
        outerCutoffSeparated,
        outerCutoffSource,
        outerCameraDist,
        outerWallAtCam.opacity,
        stockFog,
        wallFogClamped,
        camXZ,
        viewFog,
        wallAtCam.opacity,
        static_cast<float>(pitchUpRadiansD),
        horizonYD,
        anchor.inradius,
        groundY,
        actualEyeOffset,
        meshBoundary.visibleFaces.size(),
        zoneMap.triangles.size() - uniqueVisibleFaceCount,
        wallEdge,
        std::move(openWallSelection),
        matchedProof,
        farClipGuardRequested,
        resolvedGuard.active,
        farClipGuard,
        resolvedGuard.guardStart,
        resolvedGuard.guardEnd,
        customFogRange,
        derivedCustom.scaleRelativeToHigh,
        derivedCustom.sourceLabel,
        derivedCustom.clamped,
        fogInsetPercent,
        pitchDegOverride,
    };
}

struct WalkFovDiagnostics {
    double baseFovYDeg = kFogViewFovYDeg;
    double effectiveFovYDeg = kFogViewFovYDeg;
    float projFovYRad = 0.f;
    float aimZoom = 1.0f;
    const char* baseFovSource = "placeholder_kFogViewFovYDeg";
    const char* effectiveFovSource = "placeholder_kFogViewFovYDeg";
};

WalkFovDiagnostics resolveWalkFovDiagnostics(double baseFovYDeg,
                                             double effectiveFovYDeg,
                                             float aimZoom,
                                             bool hasFieldBridge,
                                             float actualProjFovYRad) noexcept {
    WalkFovDiagnostics diag{};
    diag.baseFovYDeg =
        (std::isfinite(baseFovYDeg) && baseFovYDeg > 0.0 && baseFovYDeg < 180.0)
            ? baseFovYDeg
            : kFogViewFovYDeg;
    diag.effectiveFovYDeg =
        (std::isfinite(effectiveFovYDeg) && effectiveFovYDeg > 0.0 && effectiveFovYDeg < 180.0)
            ? effectiveFovYDeg
            : diag.baseFovYDeg;
    diag.aimZoom = (std::isfinite(aimZoom) && aimZoom > 0.0f) ? aimZoom : 1.0f;
    diag.projFovYRad = actualProjFovYRad;
    diag.baseFovSource = "placeholder_kFogViewFovYDeg";
    // PLACEHOLDER: pending PrimalPrey.exe parity — FieldBridge aim-zoom FOV scaling
    const bool aimZoomApplied =
        hasFieldBridge && std::fabs(diag.effectiveFovYDeg - diag.baseFovYDeg) > 1e-6;
    diag.effectiveFovSource = aimZoomApplied
        ? "placeholder_field_bridge_aim_zoom"
        : "placeholder_kFogViewFovYDeg";
    return diag;
}

void logWalkStartProvenance(std::ostream& os,
                            const pp::WalkRuntime& runtime,
                            const WalkFovDiagnostics& fovDiag,
                            bool hasPitchOverride) {
    const std::ios::fmtflags savedFlags = os.flags();
    const std::streamsize savedPrecision = os.precision();
    const auto& icfg = runtime.config().session.controller.input;
    const auto& gcfg = runtime.session().controller().config().ground;
    const auto& acfg = runtime.config().device.actions;
    os << std::fixed << std::setprecision(4)
       << "walk_start_source"
       << " movement_defaults=placeholder_ground_walk"
       << " walk_speed_source=placeholder_default"
       << " walk_speed=" << gcfg.walkSpeed
       // PLACEHOLDER: pending PrimalPrey.exe parity
       << " crouch_mult_source=placeholder_default"
       << " crouch_speed_mult=" << gcfg.crouchSpeedMultiplier
       << " sprint_mult_source=placeholder_default"
       << " sprint_speed_mult=" << gcfg.sprintSpeedMultiplier
       << " eye_height_source=placeholder_default"
       << " stand_eye_height=" << gcfg.standEyeHeight
       << " crouch_eye_height=" << gcfg.crouchEyeHeight
       // PLACEHOLDER: pending PrimalPrey.exe parity
       << " slope_source=placeholder_default"
       << " max_slope_rad=" << gcfg.maxSlopeRadians
       << " reject_steep_downhill=" << (gcfg.rejectSteepDownhill ? 1 : 0)
       // PLACEHOLDER: pending PrimalPrey.exe parity
       << " water_source=placeholder_default"
       << " max_water_depth=" << gcfg.maxWaterDepth
       << " pitch_source=" << (hasPitchOverride ? "cli_pitch_deg_override" : "placeholder_default")
       << " fov_y_source=" << fovDiag.baseFovSource
       << " base_fov_y_deg=" << fovDiag.baseFovYDeg
       << " effective_fov_y_deg=" << fovDiag.effectiveFovYDeg
       << " effective_fov_y_source=" << fovDiag.effectiveFovSource
       << " proj_fov_y_rad=" << fovDiag.projFovYRad
       << " proj_fov_y_deg=" << (static_cast<double>(fovDiag.projFovYRad) * 180.0 / kPi)
       << " aim_zoom=" << fovDiag.aimZoom
       << " camera_convention_source=native_d3d_lh_01"
       << " mouse_sens_source=placeholder_walk_input_default"
       << " mouse_yaw_deg_per_count=" << icfg.mouseYawDegreesPerCount
       << " mouse_pitch_deg_per_count=" << icfg.mousePitchDegreesPerCount
       << " stick_deadzone_source=placeholder_walk_input_default"
       << " move_deadzone=" << icfg.sticks.moveDeadzone
       << " look_deadzone=" << icfg.sticks.lookDeadzone
       << " controls_source=placeholder_native_bindings"
       << " toggle_crouch=" << (icfg.toggleCrouch ? 1 : 0)
       << " toggle_sprint=" << (icfg.toggleSprint ? 1 : 0)
       << " mouse_fire=" << (acfg.mousePrimaryFires ? 1 : 0)
       << " mouse_aim=" << (acfg.mouseSecondaryAims ? 1 : 0)
       << "\n";
    os.flags(savedFlags);
    os.precision(savedPrecision);
}

void applyWalkFrameToCameraAndFog(const pp::ZoneWalkFrame& walkFrame,
                                  std::uint32_t width,
                                  std::uint32_t height,
                                  const std::optional<double>& pitchDegOverride,
                                  FogViewState& fogViewState,
                                  OverviewCamera& camera,
                                  double verticalFovDeg = kFogViewFovYDeg) {
    const double resolvedFovDeg =
        (std::isfinite(verticalFovDeg) && verticalFovDeg > 0.0 && verticalFovDeg < 180.0)
            ? verticalFovDeg
            : kFogViewFovYDeg;
    const pp::WalkFrameView view = pp::buildWalkFrameView(
        walkFrame,
        fogViewState.policy,
        width,
        height,
        resolvedFovDeg,
        fogViewState.inradius);

    fogViewState.cameraXZ = view.cameraXZ;
    fogViewState.viewFog = view.viewFog;
    fogViewState.cameraWallOpacity = fogViewState.policy.evaluateWallOpacity(view.cameraXZ).opacity;
    if (fogViewState.outerCutoffSeparated) {
        const pp::BoundaryFogRange activeRange{
            view.viewFog.fog.start,
            view.viewFog.fog.end,
            view.viewFog.farClip,
        };
        pp::BoundaryViewFogConfig outerCfg{};
        outerCfg.original = activeRange;
        outerCfg.custom = activeRange;
        outerCfg.color = view.viewFog.fog.color;
        outerCfg.blendWidth = fogViewState.policy.viewConfig().blendWidth;
        outerCfg.farClipConstraint = pp::BoundaryFarClipConstraint::AtLeastFogEnd;
        fogViewState.outerGroundPolicy = pp::BoundaryFogPolicy(
            fogViewState.outerGroundPolicy.polygon(),
            outerCfg,
            fogViewState.outerGroundPolicy.wallFadeWidth());
    } else {
        fogViewState.outerGroundPolicy = fogViewState.policy;
    }
    fogViewState.outerCameraDist = fogViewState.outerGroundPolicy.measureDistance(view.cameraXZ);
    fogViewState.outerWallOpacityAtCam =
        fogViewState.outerGroundPolicy.evaluateWallOpacity(view.cameraXZ).opacity;
    fogViewState.pitchRadians = view.pitchRadians;
    fogViewState.horizonY = view.horizonY;
    fogViewState.groundY = static_cast<double>(walkFrame.footPosition.y);
    fogViewState.eyeOffset = view.eyeOffset;
    fogViewState.pitchDegOverride = pitchDegOverride;
    fogViewState.wallEdge.reset();
    fogViewState.openWall.reset();
    fogViewState.matchedProof.reset();

    camera.pose = view.cameraPose;
    camera.perspective = view.perspective;
    camera.matrices = view.matrices;
    camera.basisRight = Vec3d{
        view.matrices.basis.right.x, view.matrices.basis.right.y, view.matrices.basis.right.z};
    camera.basisUp = Vec3d{
        view.matrices.basis.up.x, view.matrices.basis.up.y, view.matrices.basis.up.z};
    camera.basisForward = Vec3d{
        view.matrices.basis.forward.x, view.matrices.basis.forward.y, view.matrices.basis.forward.z};
    camera.distance = std::max(1.0, fogViewState.inradius);
    camera.target = Vec3d{
        static_cast<double>(camera.pose.eye.x) + camera.basisForward.x * camera.distance,
        static_cast<double>(camera.pose.eye.y) + camera.basisForward.y * camera.distance,
        static_cast<double>(camera.pose.eye.z) + camera.basisForward.z * camera.distance,
    };
    camera.elevationDeg = static_cast<double>(view.pitchRadians) * 180.0 / kPi;
    double azimDeg = static_cast<double>(walkFrame.flyPose.yaw) * 180.0 / kPi;
    if (azimDeg < 0.0) {
        azimDeg += 360.0;
    }
    camera.azimuthDeg = azimDeg;
    camera.fovYDeg = resolvedFovDeg;
    camera.projMinNdcX = -1.0;
    camera.projMaxNdcX = 1.0;
    camera.projMinNdcY = -1.0;
    camera.projMaxNdcY = 1.0;
}

Color3f evaluateElevationPalette(float h) noexcept {
    static constexpr Color3f cLow{0.46f, 0.78f, 0.42f};
    static constexpr Color3f cMidLow{0.76f, 0.82f, 0.44f};
    static constexpr Color3f cMidHigh{0.88f, 0.68f, 0.46f};
    static constexpr Color3f cHigh{0.95f, 0.93f, 0.88f};

    const float u = clamp01(h);
    if (u < 0.33f) {
        return lerpColor(cLow, cMidLow, u / 0.33f);
    }
    if (u < 0.67f) {
        return lerpColor(cMidLow, cMidHigh, (u - 0.33f) / 0.34f);
    }
    return lerpColor(cMidHigh, cHigh, (u - 0.67f) / 0.33f);
}

// Fail-closed gate for additional Section 20 directional diffuse lights (e.g., Body 1 Moon).
// Per-frame Hunt lighting gate (B2) is verified OPEN on standard unaided-vision Hunt frames
// ([parser+0x472F9]==0 && [parser+0x472FA]==0, 2275-gate2114.out), but B1 material rules
// (RS 137 LIGHTING / TXT-Light, RS 145 DIFFUSEMATERIALSOURCE / TXT-RSDiffSrc, RS 147
// AMBIENTMATERIALSOURCE / TXT-RSAmbSrc, material ctor 0052B400..0052B670, TXT-TSColor*,
// corpus ground .stx tags) and multi-light calibration against offline ambient remain
// unverified. Must stay false until B1 and calibration are resolved; preserves the primary
// Sun baseline unchanged.
constexpr bool kEnableVerifiedAdditionalSection20Diffuse = false;
constexpr const char* kAdditionalDiffuseGateReason =
    "unverified_rs137_rs145_stx_gate_and_dual_light_calibration";

enum class TerrainDirectionalLightMode : std::uint8_t {
    ZoneSection20Active = 0,
    ZoneSection20DisabledNoFlag = 1,
    ZoneSection20DisabledSsmv = 2,
    CameraRelativeFallback = 3,
};

bool isZoneDirectionalDisabled(TerrainDirectionalLightMode mode) noexcept {
    return mode == TerrainDirectionalLightMode::ZoneSection20DisabledNoFlag ||
           mode == TerrainDirectionalLightMode::ZoneSection20DisabledSsmv;
}

struct ResolvedTerrainDirectionalLight {
    bool fromZoneTimeLight = false;
    Vec3d toLightDirection{};
    std::array<float, 3> diffuseRgb{1.f, 1.f, 1.f};
    std::uint8_t bodyIndex = 0u;
    std::int32_t directionalLightSlot = -1;
    std::int32_t sampledTimeOfDaySeconds = kStockOfflineCaptureTodSeconds;
    bool clampedToEndpoint = false;
    bool exactKeyMatch = false;
    bool wrappedMidnight = false;
    double intervalFraction = 0.0;
};

struct ResolvedTerrainLighting {
    TerrainDirectionalLightMode mode = TerrainDirectionalLightMode::CameraRelativeFallback;
    std::int32_t timeOfDaySeconds = kStockOfflineCaptureTodSeconds;
    ResolvedTerrainDirectionalLight primary{};
    std::vector<ResolvedTerrainDirectionalLight> additionalLights;
    std::string statusReason;
    std::string skippedInvalidPrimarySunReason;
    std::size_t skippedInvalidAdditionalLights = 0u;
};

bool isSsmvZonePath(const fs::path& zonePath) {
    const std::string stem = toLowerAscii(zonePath.stem().string());
    return stem == "trophy_gallery" ||
           endsWithAscii(stem, "-trophy_gallery") ||
           endsWithAscii(stem, "_trophy_gallery");
}

const char* terrainLightSourceLabel(const ResolvedTerrainLighting& lighting) noexcept {
    switch (lighting.mode) {
        case TerrainDirectionalLightMode::ZoneSection20Active:
            return (lighting.primary.bodyIndex == 0u)
                ? "zone_section20_sun"
                : "zone_section20_directional";
        case TerrainDirectionalLightMode::ZoneSection20DisabledNoFlag:
            return "zone_section20_disabled_no_directional_flag";
        case TerrainDirectionalLightMode::ZoneSection20DisabledSsmv:
            return "zone_section20_disabled_ssmv";
        case TerrainDirectionalLightMode::CameraRelativeFallback:
            return "camera_relative_fallback";
    }
    return "camera_relative_fallback";
}

const char* terrainPerFrameGateLabel(TerrainDirectionalLightMode mode) noexcept {
    switch (mode) {
        case TerrainDirectionalLightMode::ZoneSection20Active:
            return "hunt_unaided_open";
        case TerrainDirectionalLightMode::ZoneSection20DisabledNoFlag:
            return "hunt_no_directional_flag";
        case TerrainDirectionalLightMode::ZoneSection20DisabledSsmv:
            return "ssmv_celestial_disabled";
        case TerrainDirectionalLightMode::CameraRelativeFallback:
            return "fallback";
    }
    return "fallback";
}

const char* terrainDiffuseRgbSourceLabel(const ResolvedTerrainLighting& lighting) noexcept {
    switch (lighting.mode) {
        case TerrainDirectionalLightMode::ZoneSection20Active:
            return "zone_section20_primary_rgb";
        case TerrainDirectionalLightMode::ZoneSection20DisabledNoFlag:
        case TerrainDirectionalLightMode::ZoneSection20DisabledSsmv:
            return "disabled_zero";
        case TerrainDirectionalLightMode::CameraRelativeFallback:
            return "neutral_white_fallback";
    }
    return "neutral_white_fallback";
}

Vec3d computeFallbackFogViewSunDir(const OverviewCamera& camera) noexcept {
    const Vec3d horizRight = normalize3(
        Vec3d{camera.basisRight.x, 0.0, camera.basisRight.z},
        Vec3d{1.0, 0.0, 0.0});
    const Vec3d horizFwd = normalize3(
        Vec3d{camera.basisForward.x, 0.0, camera.basisForward.z},
        Vec3d{0.0, 0.0, 1.0});
    return normalize3(
        Vec3d{
            -0.45 * horizRight.x - 0.30 * horizFwd.x,
            0.84,
            -0.45 * horizRight.z - 0.30 * horizFwd.z,
        },
        Vec3d{-0.45, 0.84, -0.30});
}

bool trySampleSection20DirectionalLight(const pp::ZoneMap::TimeLightTrack& track,
                                        std::int32_t actualTodSeconds,
                                        ResolvedTerrainDirectionalLight& out,
                                        std::string& outReason) {
    if (!track.allocatesDirectionalLight()) {
        outReason = "zone section 20 body " + std::to_string(track.bodyIndex) +
                    " does not allocate a directional light";
        return false;
    }
    if (track.keys.empty()) {
        outReason = "zone section 20 body " + std::to_string(track.bodyIndex) +
                    " track has no valid keyframes";
        return false;
    }

    // Match 1.0.0.1 EvalCelestialTOD (004DFD00, 004DFD3D..004DFDAF), which clamps queries
    // outside [firstKey, lastKey] to the endpoint key instead of wrapping across midnight.
    bool clampedToEndpoint = false;
    std::int32_t queryTod = actualTodSeconds;
    if (actualTodSeconds >= 0 &&
        static_cast<std::uint32_t>(actualTodSeconds) <= pp::kZoneSecondsPerDay) {
        const std::uint32_t normalized =
            (static_cast<std::uint32_t>(actualTodSeconds) == pp::kZoneSecondsPerDay)
                ? 0u
                : static_cast<std::uint32_t>(actualTodSeconds);
        bool keyTimesValid = true;
        std::uint32_t minKeySec = pp::kZoneSecondsPerDay;
        std::uint32_t maxKeySec = 0u;
        for (const auto& key : track.keys) {
            if (key.timeMinutes >= pp::kZoneMinutesPerDay ||
                key.timeSeconds !=
                    static_cast<std::uint32_t>(key.timeMinutes) * pp::kZoneSecondsPerMinute) {
                keyTimesValid = false;
                break;
            }
            minKeySec = std::min(minKeySec, key.timeSeconds);
            maxKeySec = std::max(maxKeySec, key.timeSeconds);
        }
        if (keyTimesValid && minKeySec <= maxKeySec) {
            if (normalized < minKeySec) {
                queryTod = static_cast<std::int32_t>(minKeySec);
                clampedToEndpoint = true;
            } else if (normalized > maxKeySec) {
                queryTod = static_cast<std::int32_t>(maxKeySec);
                clampedToEndpoint = true;
            } else {
                queryTod = static_cast<std::int32_t>(normalized);
            }
        }
    }

    const std::optional<pp::ZoneMap::TimeLightSample> sample =
        pp::sampleTimeLightTrack(
            track, queryTod, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
    if (!sample.has_value()) {
        outReason = "zone section 20 body " + std::to_string(track.bodyIndex) +
                    " track has no valid keyframes";
        return false;
    }
    if (!sample->allocatesDirectionalLight()) {
        outReason = "zone section 20 body " + std::to_string(sample->bodyIndex) +
                    " does not allocate a directional light";
        return false;
    }
    if (!sample->direction.has_value()) {
        outReason = "zone section 20 body " + std::to_string(sample->bodyIndex) +
                    " direction is unresolved or non-finite";
        return false;
    }

    const pp::Point& toLight = sample->direction->toLightDirection;
    const Vec3d rawToLight{
        static_cast<double>(toLight.x),
        static_cast<double>(toLight.y),
        static_cast<double>(toLight.z),
    };
    const double lenSq = dot3(rawToLight, rawToLight);
    if (!std::isfinite(lenSq) || !(lenSq > 1e-12)) {
        outReason = "zone section 20 body " + std::to_string(sample->bodyIndex) +
                    " to-light vector is non-finite or zero";
        return false;
    }
    const double invLen = 1.0 / std::sqrt(lenSq);
    const Vec3d unitToLight{
        rawToLight.x * invLen,
        rawToLight.y * invLen,
        rawToLight.z * invLen,
    };
    if (!std::isfinite(unitToLight.x) ||
        !std::isfinite(unitToLight.y) ||
        !std::isfinite(unitToLight.z)) {
        outReason = "normalized zone section 20 body " + std::to_string(sample->bodyIndex) +
                    " vector is non-finite";
        return false;
    }

    constexpr std::array<float, 3> kColorScale = pp::kStockCluster5DefaultColorScale;
    std::array<float, 3> sampledRgb{};
    for (std::size_t c = 0u; c < 3u; ++c) {
        const float rawChannel = sample->primaryRgb[c];
        if (!std::isfinite(rawChannel) || rawChannel < 0.f || rawChannel > 1.f) {
            outReason = "zone section 20 body " + std::to_string(sample->bodyIndex) +
                        " primary RGB is non-finite or out of range";
            return false;
        }
        sampledRgb[c] = clamp01(rawChannel * kColorScale[c]);
    }

    out.fromZoneTimeLight = true;
    out.toLightDirection = unitToLight;
    out.diffuseRgb = sampledRgb;
    out.bodyIndex = sample->bodyIndex;
    out.directionalLightSlot = sample->directionalLightSlot;
    out.sampledTimeOfDaySeconds = queryTod;
    out.clampedToEndpoint = clampedToEndpoint;
    out.exactKeyMatch = !clampedToEndpoint && sample->exactKeyMatch;
    out.wrappedMidnight = sample->wrappedMidnight;
    out.intervalFraction = clampedToEndpoint ? 0.0 : sample->intervalFraction;
    return true;
}

// Resolves Primal Prey 1.0.0.1 Section 20 directional celestial light setup at actualTodSeconds:
//   - Verified D3D7 light-setup math, slot allocation, per-frame Hunt gate (B2), & fixed RS state:
//     * Trig order Slot80Cos_Slot7cSin (init 0x005BA320: sole writer [0x7AE144] = +128/pi at
//       0x005BA375, quarter-wave LUT 0x79E110..0x7AE110 = +sin(k*pi/32768) at 0x005BA3E0..0x005BA419,
//       [0x7AE180] = 0x47400000 = 49152.0f -> 1/256 ULP; [0x79E07C] 0x005BA440/0x005BA520 = +sin,
//       [0x79E080] 0x005BA5E0/0x005BA6C0 = +cos; Hunt_Init 0x004F5A72..0x004F5B4B ->
//       RenderCelestialBillboard 0x0050C4A1..0x0050C4C1 to_light = -ray_dir).
//     * Section 20 bytes0F (0x0053335A..0x005333AA) -> Hunt_Init 0x004F595B..0x004F59BF
//       (* f64[0x005C50A0] = 1/255) -> Parser_AddCelestialKey_15C 0x004DF7E0..0x004DF9EE ->
//       EvalCelestialTOD 0x004DFD00 (0x004DFD3D..0x004DFDAF endpoint clamping outside
//       [firstKey, lastKey], 0x004DFE74..0x004DFF01 linear RGB + NLERP ray_dir).
//     * Hunt_Init 0x004F5D59..0x004F5D95 allocates sequential slots only for bodyFlags & 0x4
//       ([raster+0x118] == 0 when all bodies clear bit 2). On every standard unaided-vision Hunt
//       frame ([parser+0x10]==2 -> 0x004DD8D3 -> Hunt_RenderFrame 0x0050A280 -> TOD_LightUpdate
//       0x0050A370 at 0x0050A2A3), Night Vision [parser+0x472F9] and Thermal [parser+0x472FA]
//       both remain 0 (init 0x004DBCAA/0x004DBCB0, sole writers vtable 0x005131F0/0x005132A0/
//       0x005132F0/0x00513410), so the per-frame gate 0x0050A410..0x0050A422 is OPEN and
//       0x0050A428..0x0050A5F6 runs SetLight (0x0050A5C0) + LightEnable(..., 1) (0x0050A5DA).
//     * Exhaustive whole-binary LightEnable (13/13 dev38), SetLight (8/8 dev38), and
//       SetRenderState (100/100 +0x50 sites: 48 immediate dev38, 0 hidden non-imm/non-dev38
//       sites) confirm no hidden per-frame Hunt disables (0x004E0186 reallocates non-celestial
//       0..[raster+0x110]-1 only; 0x0052B1E0 unload/init/cleanup only; 0x0052B270 restore only;
//       0x0052B2E0 dead code) and lock fixed D3D7 lighting state: RS 29 (SPECULARENABLE)=0,
//       RS 139 (AMBIENT)=0x01010101, SDK defaults RS 128 (COLORVERTEX)=1, RS 141 (LOCALVIEWER)=1,
//       RS 142 (NORMALIZENORMALS)=0, RS 146 (SPECULARMATERIALSOURCE)=COLOR2,
//       RS 148 (EMISSIVEMATERIALSOURCE)=MATERIAL.
//     * SSMV_LightUpdate 0x0050DF10..0x0050DFCF (0x004DD8D8 -> 0x0050DE60) disables all
//       [raster+0x118] celestial directional lights via LightEnable(..., 0) at 0x0050DF89
//       (keyed offline on trophy_gallery zone name).
//   - Unverified material & calibration gates (additional directional diffuse stays fail-closed,
//     diffuse_rgb_verified=0, and offline ambient stays preserved):
//     * B1 material rules: RS 137 (LIGHTING, 0x004FAA60 <- word [mat+0x50C], TXT-Light 0x005302A4),
//       RS 145 (DIFFUSEMATERIALSOURCE, 0x004FA99B <- dword [mat+0x4C4], TXT-RSDiffSrc 0x0052F117),
//       RS 147 (AMBIENTMATERIALSOURCE, 0x004FA9C6 <- dword [mat+0x4C8], TXT-RSAmbSrc 0x0052F226),
//       material ctor 0x0052B400..0x0052B670, TXT-TSColor*, and corpus ground .stx tags.
//     * Calibration/runtime gaps: clear-weather [parser+0x264]/[parser+0x268..+0x270] values
//       (Weather_InitRandom 0x004D54C7, Weather_UpdateTick 0x004D6F43, Weather_ComputeLightScalar
//       0x0045D888), Hunt non-celestial [raster+0x110] count (0x004F3710/0x004F3884), and
//       multi-light energy calibration against offline ambient.
// Disabled directional sources (SSMV or all Section 20 bodies having flags & 0x4 == 0) yield
// zero directional lighting instead of injecting a synthetic camera-relative sun. Falls back to
// the camera-relative neutral fog-view sun only when Section 20 has no tracks or all directional
// tracks fail validation.
ResolvedTerrainLighting resolveFogViewTerrainLighting(const pp::ZoneMap& zoneMap,
                                                      std::int32_t actualTodSeconds,
                                                      const OverviewCamera& camera,
                                                      const fs::path& zonePath) {
    constexpr std::uint8_t kSunBodyIndex = 0u;
    auto makeDisabled = [&](TerrainDirectionalLightMode mode, std::string reason) {
        ResolvedTerrainLighting res{};
        res.mode = mode;
        res.timeOfDaySeconds = actualTodSeconds;
        res.primary.bodyIndex = kSunBodyIndex;
        res.primary.sampledTimeOfDaySeconds = actualTodSeconds;
        res.primary.diffuseRgb = {0.f, 0.f, 0.f};
        res.statusReason = std::move(reason);
        return res;
    };
    auto makeFallback = [&](std::string reason) {
        ResolvedTerrainLighting res{};
        res.mode = TerrainDirectionalLightMode::CameraRelativeFallback;
        res.timeOfDaySeconds = actualTodSeconds;
        res.primary.bodyIndex = kSunBodyIndex;
        res.primary.sampledTimeOfDaySeconds = actualTodSeconds;
        res.primary.toLightDirection = computeFallbackFogViewSunDir(camera);
        res.statusReason = std::move(reason);
        return res;
    };

    try {
        if (isSsmvZonePath(zonePath)) {
            return makeDisabled(
                TerrainDirectionalLightMode::ZoneSection20DisabledSsmv,
                "ssmv mode disables all section 20 celestial directional lights (SSMV_LightUpdate 0050DF89)");
        }

        const std::vector<pp::ZoneMap::TimeLightTrack> allTracks = zoneMap.timeLightTracks();
        if (allTracks.empty()) {
            return makeFallback("zone section 20 has no celestial light tracks");
        }

        std::size_t directionalTrackCount = 0u;
        std::vector<ResolvedTerrainDirectionalLight> validLights;
        validLights.reserve(allTracks.size());
        std::string firstFailureReason;
        std::string invalidPrimarySunReason;
        std::size_t invalidAdditionalCount = 0u;

        for (const auto& track : allTracks) {
            if (!track.allocatesDirectionalLight()) {
                continue;
            }
            ++directionalTrackCount;
            ResolvedTerrainDirectionalLight resolved{};
            std::string reason;
            if (trySampleSection20DirectionalLight(track, actualTodSeconds, resolved, reason)) {
                validLights.push_back(std::move(resolved));
            } else {
                if (firstFailureReason.empty()) {
                    firstFailureReason = reason;
                }
                if (track.bodyIndex == kSunBodyIndex) {
                    invalidPrimarySunReason = std::move(reason);
                } else {
                    ++invalidAdditionalCount;
                }
            }
        }

        if (directionalTrackCount == 0u) {
            return makeDisabled(
                TerrainDirectionalLightMode::ZoneSection20DisabledNoFlag,
                "zone section 20 bodies all have directional flag 0x4 clear ([raster+0x118] == 0)");
        }
        if (validLights.empty()) {
            return makeFallback(firstFailureReason.empty()
                ? "zone section 20 directional lights are unresolved or non-finite"
                : std::move(firstFailureReason));
        }

        std::size_t primaryIdx = 0u;
        for (std::size_t i = 0u; i < validLights.size(); ++i) {
            if (validLights[i].bodyIndex == kSunBodyIndex) {
                primaryIdx = i;
                break;
            }
        }

        ResolvedTerrainLighting out{};
        out.mode = TerrainDirectionalLightMode::ZoneSection20Active;
        out.timeOfDaySeconds = actualTodSeconds;
        out.primary = std::move(validLights[primaryIdx]);
        out.additionalLights.reserve(validLights.size() - 1u);
        for (std::size_t i = 0u; i < validLights.size(); ++i) {
            if (i != primaryIdx) {
                out.additionalLights.push_back(std::move(validLights[i]));
            }
        }
        out.skippedInvalidPrimarySunReason = std::move(invalidPrimarySunReason);
        out.skippedInvalidAdditionalLights = invalidAdditionalCount;
        return out;
    } catch (const std::exception& ex) {
        return makeFallback(ex.what());
    }
}

void writeCommonDirectionalLightFields(std::ostream& os,
                                       const ResolvedTerrainDirectionalLight& light,
                                       std::int32_t timeOfDaySeconds,
                                       bool isActive,
                                       bool isDisabled,
                                       const char* diffuseRgbSource) {
    const bool trigVerified = isActive && !light.wrappedMidnight;
    const Vec3d rayDir = isDisabled
        ? Vec3d{0.0, 0.0, 0.0}
        : Vec3d{-light.toLightDirection.x, -light.toLightDirection.y, -light.toLightDirection.z};
    const double elevDeg = isDisabled
        ? 0.0
        : (std::asin(std::clamp(light.toLightDirection.y, -1.0, 1.0)) * 180.0 / kPi);
    const double azimDeg = isDisabled
        ? 0.0
        : (std::atan2(light.toLightDirection.x, light.toLightDirection.z) * 180.0 / kPi);
    os << " body_index=" << static_cast<unsigned>(light.bodyIndex)
       << " tod_seconds=" << timeOfDaySeconds
       << " tod_hhmmss=" << formatTodSeconds(timeOfDaySeconds)
       << " sampled_tod_seconds=" << light.sampledTimeOfDaySeconds
       << " clamped_endpoint=" << (light.clampedToEndpoint ? 1 : 0)
       << " trig_order=" << (isActive ? "slot80_cos_slot7c_sin" : "none")
       << " trig_verified=" << (trigVerified ? 1 : 0)
       << " exact_key=" << ((isActive && light.exactKeyMatch) ? 1 : 0)
       << " wrapped_midnight=" << (light.wrappedMidnight ? 1 : 0)
       << " interval_frac=" << light.intervalFraction
       << " to_light=(" << light.toLightDirection.x << ","
       << light.toLightDirection.y << "," << light.toLightDirection.z << ")"
       << " ray_dir=(" << rayDir.x << "," << rayDir.y << "," << rayDir.z << ")"
       << " elev_deg=" << elevDeg
       << " azim_deg=" << azimDeg
       << " diffuse_rgb_source=" << diffuseRgbSource
       << " diffuse_rgb_verified=0"
       << " d3dlight_setup_verified=" << (trigVerified ? 1 : 0)
       << " diffuse_rgb8=(" << static_cast<unsigned>(floatToByte(light.diffuseRgb[0])) << ","
       << static_cast<unsigned>(floatToByte(light.diffuseRgb[1])) << ","
       << static_cast<unsigned>(floatToByte(light.diffuseRgb[2])) << ")"
       << " diffuse_rgb=(" << light.diffuseRgb[0] << ","
       << light.diffuseRgb[1] << "," << light.diffuseRgb[2] << ")"
       << " diffuse_color_scale=(" << pp::kStockCluster5DefaultColorScale[0] << ","
       << pp::kStockCluster5DefaultColorScale[1] << ","
       << pp::kStockCluster5DefaultColorScale[2] << ")";
}

void shadeTerrainBatches(pp::SceneBatchList& scene,
                         const std::vector<Vec3d>& vertexNormals,
                         const TerrainBounds& bounds,
                         const OverviewCamera& camera,
                         bool brightFogLighting = false,
                         const ResolvedTerrainLighting* fogViewLighting = nullptr) {
    static_assert(
        !kEnableVerifiedAdditionalSection20Diffuse,
        "Additional Section 20 directional diffuse requires verified B1 material rules and calibration");

    // Camera-relative upper-left raking sunlight for overview mode (and fog-view fallback).
    // In fog-view mode, callers pass the Section 20 directional lighting state sampled at the
    // active fog-view TOD with 004DFD3D..004DFDAF endpoint clamping (unaided-vision Hunt
    // per-frame gate OPEN per 2275-gate2114.out):
    //   - ZoneSection20Active: preserves the primary Sun baseline (0.34/0.33/0.31 * ndotl * rgb)
    //     while keeping unverified additional directional diffuse lights (e.g., Body 1 Moon)
    //     fail-closed pending B1 material rules and dual-light calibration.
    //   - ZoneSection20DisabledNoFlag / ZoneSection20DisabledSsmv: applies zero directional light
    //     contribution (preserving offline ambient only; no synthetic camera-relative sun).
    //   - CameraRelativeFallback: preserves the existing camera-relative neutral white fallback.
    // Offline ambient (0.76/0.77/0.79 * upFactor), elevLift, framing, water, filtering, fog,
    // overview mode, and brightness coefficients remain unchanged.
    bool hasPrimaryDirectLight = true;
    Vec3d sunDir{};
    std::array<float, 3> sunDiffuseRgb{1.f, 1.f, 1.f};

    if (brightFogLighting) {
        if (fogViewLighting != nullptr &&
            isZoneDirectionalDisabled(fogViewLighting->mode)) {
            hasPrimaryDirectLight = false;
            sunDiffuseRgb = {0.f, 0.f, 0.f};
        } else if (fogViewLighting != nullptr &&
                   fogViewLighting->mode == TerrainDirectionalLightMode::ZoneSection20Active &&
                   fogViewLighting->primary.fromZoneTimeLight) {
            sunDir = fogViewLighting->primary.toLightDirection;
            sunDiffuseRgb = fogViewLighting->primary.diffuseRgb;
        } else {
            sunDir = computeFallbackFogViewSunDir(camera);
        }
    } else {
        const Vec3d horizRight = normalize3(
            Vec3d{camera.basisRight.x, 0.0, camera.basisRight.z},
            Vec3d{1.0, 0.0, 0.0});
        const Vec3d horizFwd = normalize3(
            Vec3d{camera.basisForward.x, 0.0, camera.basisForward.z},
            Vec3d{0.0, 0.0, 1.0});
        sunDir = normalize3(
            Vec3d{
                -0.70 * horizRight.x + 0.35 * horizFwd.x,
                0.62,
                -0.70 * horizRight.z + 0.35 * horizFwd.z,
            },
            Vec3d{-0.70, 0.62, 0.35});
    }
    const double ySpan = std::max(bounds.maxP.y - bounds.minP.y, 1e-4);

    static constexpr std::array<Color3f, 3> kOverlayTints = {{
        Color3f{0.92f, 0.84f, 0.62f},
        Color3f{0.58f, 0.82f, 0.56f},
        Color3f{0.86f, 0.76f, 0.64f},
    }};
    static constexpr Color3f kCliffColor{0.64f, 0.70f, 0.78f};

    for (auto& batch : scene.batches) {
        const bool isDiagnostic = (batch.texture.id == kDiagnosticTextureId);
        const std::size_t vCount = batch.vertices.size();

        for (std::size_t i = 0u; i < vCount; ++i) {
            const std::uint32_t srcIdx =
                (i < batch.sourceVertexIndices.size()) ? batch.sourceVertexIndices[i] : 0u;
            const Vec3d normal = (srcIdx < vertexNormals.size())
                                     ? vertexNormals[srcIdx]
                                     : Vec3d{0.0, 1.0, 0.0};
            const float ndotl = hasPrimaryDirectLight
                ? clamp01(static_cast<float>(dot3(normal, sunDir)))
                : 0.f;
            const float h = clamp01(static_cast<float>(
                (static_cast<double>(batch.vertices[i].position.y) - bounds.minP.y) / ySpan));

            if (!isDiagnostic) {
                // Preserve authored .zon corner RGB from buildZoneScene multiplicatively with
                // terrain lighting (exact identity for white 255 corners; alpha stays unchanged).
                const std::array<std::uint8_t, 4> authored{
                    batch.vertices[i].color[0],
                    batch.vertices[i].color[1],
                    batch.vertices[i].color[2],
                    batch.vertices[i].alpha,
                };
                std::array<std::uint8_t, 4> tinted{};
                if (brightFogLighting) {
                    const float elevLift = 0.96f + 0.08f * h;
                    const float upFactor = 0.68f + 0.32f * clamp01(static_cast<float>(normal.y));
                    const float r = clamp01((0.76f * upFactor + 0.34f * ndotl * sunDiffuseRgb[0]) * elevLift);
                    const float g = clamp01((0.77f * upFactor + 0.33f * ndotl * sunDiffuseRgb[1]) * elevLift);
                    const float b = clamp01((0.79f * upFactor + 0.31f * ndotl * sunDiffuseRgb[2]) * elevLift);
                    tinted = pp::applyTerrainTint(r, g, b, authored);
                } else {
                    const float elevLift = 0.94f + 0.09f * h;
                    const float upFactor = 0.45f + 0.55f * clamp01(static_cast<float>(normal.y));
                    const float r = clamp01((0.60f * upFactor + 0.45f * ndotl) * elevLift);
                    const float g = clamp01((0.62f * upFactor + 0.43f * ndotl) * elevLift);
                    const float b = clamp01((0.65f * upFactor + 0.39f * ndotl) * elevLift);
                    tinted = pp::applyTerrainTint(r, g, b, authored);
                }
                batch.vertices[i].color = {tinted[0], tinted[1], tinted[2]};
                batch.vertices[i].alpha = tinted[3];
            } else {
                Color3f col = evaluateElevationPalette(h);

                const float slope = clamp01(1.f - clamp01(static_cast<float>(normal.y)));
                const float cliffMix = smoothstep(0.12f, 0.48f, slope) * 0.75f;
                col = lerpColor(col, kCliffColor, cliffMix);

                if (batch.layerOrdinal > 0u) {
                    const std::size_t tintIdx =
                        static_cast<std::size_t>(batch.materialGroup + batch.layerOrdinal) %
                        kOverlayTints.size();
                    col = lerpColor(col, kOverlayTints[tintIdx], 0.22f);
                }

                const float shade = brightFogLighting
                    ? (0.76f + 0.24f * ndotl)
                    : (0.62f + 0.38f * ndotl);
                batch.vertices[i].color = {
                    floatToByte(col.r * shade),
                    floatToByte(col.g * shade),
                    floatToByte(col.b * shade),
                };
            }
        }
    }
}

HRESULT createHardwareD3D11Device(ComRef<ID3D11Device>& outDevice,
                                  ComRef<ID3D11DeviceContext>& outContext,
                                  D3D_FEATURE_LEVEL& outLevel) {
    static constexpr D3D_FEATURE_LEVEL kLevelsWith11_1[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        D3D11_CREATE_DEVICE_SINGLETHREADED,
        kLevelsWith11_1,
        static_cast<UINT>(sizeof(kLevelsWith11_1) / sizeof(kLevelsWith11_1[0])),
        D3D11_SDK_VERSION,
        outDevice.put(),
        &outLevel,
        outContext.put());
    if (hr == E_INVALIDARG) {
        static constexpr D3D_FEATURE_LEVEL kLevel11_0[] = {
            D3D_FEATURE_LEVEL_11_0,
        };
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_SINGLETHREADED,
            kLevel11_0,
            1u,
            D3D11_SDK_VERSION,
            outDevice.put(),
            &outLevel,
            outContext.put());
    }
    return hr;
}

HRESULT writePngViaWic(const fs::path& outputPath,
                       std::uint32_t width,
                       std::uint32_t height,
                       std::vector<std::uint8_t>& bgrPixels) {
    if (outputPath.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(outputPath.parent_path(), ec);
    }

    ComScope com;
    HRESULT hr = com.initialize();
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return hr;
    }

    {
        ComRef<IWICImagingFactory> factory;
        hr = CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IWICImagingFactory,
            reinterpret_cast<void**>(factory.put()));
        if (FAILED(hr) || !factory) {
            return FAILED(hr) ? hr : E_FAIL;
        }

        ComRef<IWICStream> stream;
        hr = factory->CreateStream(stream.put());
        if (FAILED(hr) || !stream) {
            return FAILED(hr) ? hr : E_FAIL;
        }
        const std::wstring widePath = outputPath.wstring();
        hr = stream->InitializeFromFilename(widePath.c_str(), GENERIC_WRITE);
        if (FAILED(hr)) {
            return hr;
        }

        ComRef<IWICBitmapEncoder> encoder;
        hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put());
        if (FAILED(hr) || !encoder) {
            return FAILED(hr) ? hr : E_FAIL;
        }
        hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
        if (FAILED(hr)) {
            return hr;
        }

        ComRef<IWICBitmapFrameEncode> frame;
        hr = encoder->CreateNewFrame(frame.put(), nullptr);
        if (FAILED(hr) || !frame) {
            return FAILED(hr) ? hr : E_FAIL;
        }
        hr = frame->Initialize(nullptr);
        if (FAILED(hr)) {
            return hr;
        }
        hr = frame->SetSize(width, height);
        if (FAILED(hr)) {
            return hr;
        }

        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        hr = frame->SetPixelFormat(&format);
        if (FAILED(hr)) {
            return hr;
        }
        if (!IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) {
            return WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT;
        }

        const UINT stride = width * 3u;
        const UINT bufferSize = static_cast<UINT>(bgrPixels.size());
        hr = frame->WritePixels(height, stride, bufferSize, bgrPixels.data());
        if (FAILED(hr)) {
            return hr;
        }
        hr = frame->Commit();
        if (FAILED(hr)) {
            return hr;
        }
        hr = encoder->Commit();
        if (FAILED(hr)) {
            return hr;
        }
    }

    return S_OK;
}

bool analyzeZoneWaterBatch(
    const pp::ZoneMap& zoneMap,
    const pp::detail::mesh_boundary::ZoneMaterialMetadata& matMeta,
    const pp::DrawBatch& batch,
    float& outFadeDepth) noexcept {
    outFadeDepth = 0.f;
    if (batch.source != pp::BatchSourceKind::ZoneTerrain ||
        batch.layerOrdinal != 0u ||
        batch.state.alpha != pp::AlphaMode::Opaque ||
        batch.state.depth != pp::DepthMode::ReadWrite) {
        return false;
    }

    bool isWaterMaterial = false;
    if (batch.materialGroup < matMeta.textureFlags.size() &&
        (matMeta.textureFlags[batch.materialGroup] & pp::detail::mesh_boundary::kTexWater) != 0u) {
        isWaterMaterial = true;
    }
    if (!isWaterMaterial && !batch.texture.name.empty() &&
        pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "water")) {
        isWaterMaterial = true;
    }
    if (!isWaterMaterial && matMeta.hasFaceCodeMetadata && !batch.sourceFaceIndices.empty()) {
        std::size_t waterCodeFaces = 0u;
        for (std::uint32_t faceIdx : batch.sourceFaceIndices) {
            if (faceIdx < zoneMap.triangles.size() && zoneMap.triangles[faceIdx].code == 0x43u) {
                ++waterCodeFaces;
            }
        }
        if (waterCodeFaces > 0u && waterCodeFaces * 2u >= batch.sourceFaceIndices.size()) {
            isWaterMaterial = true;
        }
    }
    if (!isWaterMaterial) {
        return false;
    }

    const std::size_t triCount = batch.indices.size() / 3u;
    if (triCount == 0u) {
        return false;
    }

    double totalArea2 = 0.0;
    double horizArea2 = 0.0;
    std::vector<float> horizEdges;
    try {
        horizEdges.reserve(triCount);
    } catch (...) {
        return false;
    }

    for (std::size_t t = 0u; t < triCount; ++t) {
        const pp::Point& p0 = batch.vertices[batch.indices[t * 3u + 0u]].position;
        const pp::Point& p1 = batch.vertices[batch.indices[t * 3u + 1u]].position;
        const pp::Point& p2 = batch.vertices[batch.indices[t * 3u + 2u]].position;

        const double e1x = static_cast<double>(p1.x) - static_cast<double>(p0.x);
        const double e1y = static_cast<double>(p1.y) - static_cast<double>(p0.y);
        const double e1z = static_cast<double>(p1.z) - static_cast<double>(p0.z);
        const double e2x = static_cast<double>(p2.x) - static_cast<double>(p0.x);
        const double e2y = static_cast<double>(p2.y) - static_cast<double>(p0.y);
        const double e2z = static_cast<double>(p2.z) - static_cast<double>(p0.z);

        const double nx = e1y * e2z - e1z * e2y;
        const double ny = e1z * e2x - e1x * e2z;
        const double nz = e1x * e2y - e1y * e2x;
        const double area2 = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!std::isfinite(area2) || !(area2 > 1e-12)) {
            continue;
        }
        totalArea2 += area2;

        const double absNy = std::abs(ny) / area2;
        if (absNy >= 0.95) {
            horizArea2 += area2;
            const double d01 = std::hypot(
                static_cast<double>(p1.x) - static_cast<double>(p0.x),
                static_cast<double>(p1.z) - static_cast<double>(p0.z));
            const double d12 = std::hypot(
                static_cast<double>(p2.x) - static_cast<double>(p1.x),
                static_cast<double>(p2.z) - static_cast<double>(p1.z));
            const double d20 = std::hypot(
                static_cast<double>(p0.x) - static_cast<double>(p2.x),
                static_cast<double>(p0.z) - static_cast<double>(p2.z));
            const double meanEdge = (d01 + d12 + d20) / 3.0;
            if (std::isfinite(meanEdge) && meanEdge > 0.0) {
                try {
                    horizEdges.push_back(static_cast<float>(meanEdge));
                } catch (...) {
                    return false;
                }
            }
        }
    }

    if (!(totalArea2 > 0.0) || horizArea2 < 0.90 * totalArea2 || horizEdges.empty()) {
        return false;
    }

    const std::size_t mid = horizEdges.size() / 2u;
    std::nth_element(
        horizEdges.begin(),
        horizEdges.begin() + static_cast<std::ptrdiff_t>(mid),
        horizEdges.end());
    const float medianEdge = horizEdges[mid];
    if (!std::isfinite(medianEdge) || !(medianEdge > 0.f)) {
        return false;
    }
    outFadeDepth = std::clamp(medianEdge * 0.10f, 0.12f, 2.0f);
    return true;
}

pp::StxTextureCorpus buildPlacedModelStxCorpus(const StxCorpus& src) {
    pp::StxTextureCorpus dst{};
    dst.entries.reserve(src.entries.size());
    dst.skippedInvalidLabel = src.skippedInvalidLabel;
    for (const auto& entry : src.entries) {
        dst.addEntry(
            entry.assetId,
            entry.filePath,
            entry.filename,
            entry.indexLabel,
            entry.hadNumericPrefix);
    }
    return dst;
}

pp::ScopedStxSubset buildPlacedModelScopedStx(const ScopedStxCorpus& src,
                                              const StxCorpus& corpus) {
    pp::ScopedStxSubset dst{};
    if (!src.active) {
        return dst;
    }
    dst.active = true;
    dst.assetIds = src.assetIds;
    dst.fileCount = src.fileCount;
    for (std::uint32_t assetId : src.assetIds) {
        const auto it = corpus.idToEntry.find(assetId);
        if (it != corpus.idToEntry.end()) {
            const auto& entry = corpus.entries[it->second];
            dst.index.add(entry.assetId, entry.indexLabel);
        }
    }
    return dst;
}

enum class PlacementModelBindKind : std::uint8_t {
    DirectSsm = 0,
    CatalogCompositeFullOwnSsm = 1,
    CatalogCompositeTwoPartOwnSsm = 2,
    CatalogCompositeFullStem = 3,
    CatalogCompositeTwoPartStem = 4,
    CatalogCompositeFullDep22 = 5,
    CatalogCompositeTwoPartDep22 = 6,
    UnresolvedInvalidPlacement = 7,
    UnresolvedNotInCatalog = 8,
    UnresolvedAmbiguousCatalog = 9,
    UnresolvedCatalogSsmMissing = 10,
    UnresolvedCatalogSsmAmbiguous = 11,
    UnresolvedDirectSsmAmbiguous = 12,
    CatalogCompositeFullModelFrame = 13,
    CatalogCompositeTwoPartModelFrame = 14,
};

const char* placementModelBindKindLabel(PlacementModelBindKind kind) noexcept {
    switch (kind) {
        case PlacementModelBindKind::DirectSsm:
            return "direct_ssm";
        case PlacementModelBindKind::CatalogCompositeFullModelFrame:
            return "catalog_composite_full_modelframe";
        case PlacementModelBindKind::CatalogCompositeTwoPartModelFrame:
            return "catalog_composite_two_part_modelframe";
        case PlacementModelBindKind::CatalogCompositeFullOwnSsm:
            return "catalog_composite_full_own_ssm";
        case PlacementModelBindKind::CatalogCompositeTwoPartOwnSsm:
            return "catalog_composite_two_part_own_ssm";
        case PlacementModelBindKind::CatalogCompositeFullStem:
            return "catalog_composite_full_stem";
        case PlacementModelBindKind::CatalogCompositeTwoPartStem:
            return "catalog_composite_two_part_stem";
        case PlacementModelBindKind::CatalogCompositeFullDep22:
            return "catalog_composite_full_dep22";
        case PlacementModelBindKind::CatalogCompositeTwoPartDep22:
            return "catalog_composite_two_part_dep22";
        case PlacementModelBindKind::UnresolvedInvalidPlacement:
            return "unresolved_invalid_placement";
        case PlacementModelBindKind::UnresolvedNotInCatalog:
            return "unresolved_not_in_catalog";
        case PlacementModelBindKind::UnresolvedAmbiguousCatalog:
            return "unresolved_ambiguous_catalog";
        case PlacementModelBindKind::UnresolvedCatalogSsmMissing:
            return "unresolved_catalog_ssm_missing";
        case PlacementModelBindKind::UnresolvedCatalogSsmAmbiguous:
            return "unresolved_catalog_ssm_ambiguous";
        case PlacementModelBindKind::UnresolvedDirectSsmAmbiguous:
            return "unresolved_direct_ssm_ambiguous";
    }
    return "unresolved";
}

bool isPlacementModelResolved(PlacementModelBindKind kind) noexcept {
    switch (kind) {
        case PlacementModelBindKind::DirectSsm:
        case PlacementModelBindKind::CatalogCompositeFullModelFrame:
        case PlacementModelBindKind::CatalogCompositeTwoPartModelFrame:
        case PlacementModelBindKind::CatalogCompositeFullOwnSsm:
        case PlacementModelBindKind::CatalogCompositeTwoPartOwnSsm:
        case PlacementModelBindKind::CatalogCompositeFullStem:
        case PlacementModelBindKind::CatalogCompositeTwoPartStem:
        case PlacementModelBindKind::CatalogCompositeFullDep22:
        case PlacementModelBindKind::CatalogCompositeTwoPartDep22:
            return true;
        default:
            return false;
    }
}

enum class CatalogModelMatchTier : std::uint8_t {
    NotFound = 0,
    ModelFrameFinder = 1,
    OwnSsm = 2,
    ItemStem = 3,
    Dep22 = 4,
    Ambiguous = 5,
};

struct CatalogModelEntry {
    pp::CatalogId catalogId = 0u;
    std::uint32_t kind = 0u;
    CatalogModelMatchTier tier = CatalogModelMatchTier::NotFound;
    std::optional<std::uint32_t> resolvedModelId;
    std::string detail;
};

struct CatalogModelResolutionTable {
    std::vector<CatalogModelEntry> items;
    std::map<std::string, std::vector<std::size_t>> fullKeyMap;
    std::map<std::string, std::vector<std::size_t>> twoPartKeyMap;
    std::size_t kind19ItemCount = 0u;
    std::size_t modelFrameChildCount = 0u;
};

CatalogModelResolutionTable buildCatalogModelResolutionTable(
    const pp::Catalog& catalog,
    const pp::SsmModelCorpus& modelCorpus) {
    namespace pm = pp::detail::placed_models;

    CatalogModelResolutionTable table{};
    const pm::Kind22ContainerMap kind22ByKey = pm::buildKind22ContainerMap(catalog);
    auto appendUnique = [](std::vector<std::size_t>& dst, std::size_t idx) {
        if (std::find(dst.begin(), dst.end(), idx) == dst.end()) {
            dst.push_back(idx);
        }
    };

    for (const auto& kv : catalog.records) {
        const pp::CatalogId id = kv.first;
        const pp::CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem") {
            continue;
        }
        if (rec.kind != 19u && rec.kind != 3u && rec.kind != 17u && rec.kind != 1u) {
            continue;
        }
        if (rec.kind == 19u) {
            ++table.kind19ItemCount;
        }

        std::vector<std::string> ownStrings;
        for (std::size_t s = 3u; s < rec.strings.size(); ++s) {
            if (!rec.strings[s].empty() && isValidCatalogText(rec.strings[s])) {
                ownStrings.push_back(rec.strings[s]);
            }
        }
        for (pp::CatalogId childId : rec.children) {
            const auto childIt = catalog.records.find(childId);
            if (childIt == catalog.records.end()) {
                continue;
            }
            const pp::CatalogRecord& child = childIt->second;
            if (child.className == "SModelFrame" && rec.kind == 19u) {
                ++table.modelFrameChildCount;
            }
            if (child.className != "SModelFrame" && child.className != "SFrame") {
                continue;
            }
            for (const std::string& cs : child.strings) {
                if (!cs.empty() && isValidCatalogText(cs)) {
                    ownStrings.push_back(cs);
                }
            }
        }

        CatalogModelEntry entry{};
        entry.catalogId = id;
        entry.kind = rec.kind;

        // Sub-tier 0 (verified Dino.cat SModelFrame -> kind-22 SFileFinder -> .ssm chain):
        // Match each SModelFrame child's (containerKey, finderKey) pair directly against the
        // targeted kind-22 container. When an explicit target is found (or an existing target
        // container lacks the requested finder key), stop here and never fall through to
        // Sub-tiers A/B/C (no substitution on explicit missing files).
        const pm::CatalogModelFrameResolution frameRes =
            pm::resolveCatalogRecordModelFrameSsm(catalog, rec, modelCorpus, kind22ByKey);
        bool stopAfterExplicitTarget = false;
        if (frameRes.matchedAnyFrameFinder) {
            stopAfterExplicitTarget = true;
            if (frameRes.targetSsmBasenames.size() > 1u) {
                entry.tier = CatalogModelMatchTier::Ambiguous;
                entry.detail = "SModelFrame->SFileFinder matched multiple distinct .ssm targets";
            } else if (frameRes.ambiguousInCorpus || frameRes.resolvedModelIds.size() > 1u) {
                entry.tier = CatalogModelMatchTier::Ambiguous;
                entry.detail = "SModelFrame->SFileFinder .ssm matched multiple flat .ssm files";
            } else if (frameRes.resolvedModelIds.size() == 1u) {
                entry.tier = CatalogModelMatchTier::ModelFrameFinder;
                entry.resolvedModelId = *frameRes.resolvedModelIds.begin();
            } else {
                entry.tier = CatalogModelMatchTier::NotFound;
                entry.detail = "SModelFrame->SFileFinder explicit .ssm file \"" +
                               (frameRes.targetSsmBasenames.empty()
                                    ? std::string("<unknown>")
                                    : *frameRes.targetSsmBasenames.begin()) +
                               "\" not found in --models directory";
            }
        } else if (frameRes.matchedAnyTargetContainer) {
            stopAfterExplicitTarget = true;
            entry.tier = CatalogModelMatchTier::NotFound;
            entry.detail = "SModelFrame finder key not found in targeted kind-22 container";
        }

        // Sub-tier A: explicit .ssm references owned directly by the catalog item or its
        // SModelFrame/SFrame children (checked before shared kind-22 dependencies so a shared
        // folder finder cannot falsely poison a unique item with sibling .ssm files).
        if (!stopAfterExplicitTarget && entry.tier == CatalogModelMatchTier::NotFound) {
            std::set<std::string> ownExplicitSsmTargets;
            std::set<std::uint32_t> ownSsmIds;
            bool ownSsmAmbig = false;
            for (const std::string& cand : ownStrings) {
                const auto lowerBase = pm::extractSafeLowerBasename(cand);
                if (!lowerBase.has_value() || !pm::isExplicitSsmBasenameLower(*lowerBase)) {
                    continue;
                }
                ownExplicitSsmTargets.insert(*lowerBase);
                const pm::ModelLookupResult r = pm::resolveSsmInCorpus(modelCorpus, cand);
                if (r.status == pm::CandidateStatus::Ambiguous) {
                    ownSsmAmbig = true;
                } else if (r.status == pm::CandidateStatus::Resolved && r.modelId.has_value()) {
                    ownSsmIds.insert(*r.modelId);
                }
            }

            if (!ownExplicitSsmTargets.empty()) {
                stopAfterExplicitTarget = true;
                if (ownExplicitSsmTargets.size() > 1u || ownSsmAmbig || ownSsmIds.size() > 1u) {
                    entry.tier = CatalogModelMatchTier::Ambiguous;
                    entry.detail = "multiple or ambiguous .ssm references on catalog item/children";
                } else if (ownSsmIds.size() == 1u) {
                    entry.tier = CatalogModelMatchTier::OwnSsm;
                    entry.resolvedModelId = *ownSsmIds.begin();
                } else {
                    entry.tier = CatalogModelMatchTier::NotFound;
                    entry.detail = "explicit catalog item/child .ssm file \"" +
                                   *ownExplicitSsmTargets.begin() +
                                   "\" not found in --models directory";
                }
            } else {
                // Sub-tier B: stem match on own variant/child strings, then rec.strings[1] (item name).
                std::set<std::uint32_t> ownStemIds;
                bool ownStemAmbig = false;
                for (const std::string& cand : ownStrings) {
                    const auto lowerBase = pm::extractSafeLowerBasename(cand);
                    if (!lowerBase.has_value() || endsWithAscii(*lowerBase, ".ssm")) {
                        continue;
                    }
                    const pm::ModelLookupResult r = pm::resolveSsmInCorpus(modelCorpus, cand);
                    if (r.status == pm::CandidateStatus::Ambiguous) {
                        ownStemAmbig = true;
                    } else if (r.status == pm::CandidateStatus::Resolved && r.modelId.has_value()) {
                        ownStemIds.insert(*r.modelId);
                    }
                }
                if (ownStemAmbig || ownStemIds.size() > 1u) {
                    entry.tier = CatalogModelMatchTier::Ambiguous;
                    entry.detail = "ambiguous stem match on catalog item/children";
                } else if (ownStemIds.size() == 1u) {
                    entry.tier = CatalogModelMatchTier::ItemStem;
                    entry.resolvedModelId = *ownStemIds.begin();
                } else if (rec.strings.size() >= 2u && !rec.strings[1].empty() &&
                           isValidCatalogText(rec.strings[1])) {
                    const pm::ModelLookupResult byItemName =
                        pm::resolveSsmInCorpus(modelCorpus, rec.strings[1]);
                    if (byItemName.status == pm::CandidateStatus::Resolved &&
                        byItemName.modelId.has_value()) {
                        entry.tier = CatalogModelMatchTier::ItemStem;
                        entry.resolvedModelId = *byItemName.modelId;
                    } else if (byItemName.status == pm::CandidateStatus::Ambiguous) {
                        entry.tier = CatalogModelMatchTier::Ambiguous;
                        entry.detail = "ambiguous stem match on catalog item name";
                    }
                }
            }
        }

        // Sub-tier C: kind-22 SFileFinder dependency lookup (only if no explicit target matched
        // above and own fields/children did not resolve).
        if (!stopAfterExplicitTarget && entry.tier == CatalogModelMatchTier::NotFound) {
            std::set<std::string> itemFilterStems;
            if (rec.strings.size() >= 2u && !rec.strings[1].empty() &&
                isValidCatalogText(rec.strings[1])) {
                if (const auto b = pm::extractSafeLowerBasename(rec.strings[1])) {
                    itemFilterStems.insert(pm::stripExtensionLower(*b, ".ssm"));
                }
            }
            for (const std::string& os : ownStrings) {
                if (const auto b = pm::extractSafeLowerBasename(os)) {
                    itemFilterStems.insert(pm::stripExtensionLower(*b, ".ssm"));
                }
            }

            std::set<std::string> depAllSsmTargets;
            std::set<std::string> depFilteredSsmTargets;
            std::set<std::uint32_t> depAllSsmIds;
            std::set<std::uint32_t> depFilteredSsmIds;
            bool depAmbig = false;
            for (pp::CatalogId depId : rec.dependencies) {
                const auto depIt = catalog.records.find(depId);
                if (depIt == catalog.records.end() || depIt->second.kind != 22u) {
                    continue;
                }
                for (pp::CatalogId ffId : depIt->second.children) {
                    const auto ffIt = catalog.records.find(ffId);
                    if (ffIt == catalog.records.end() ||
                        ffIt->second.className != "SFileFinder") {
                        continue;
                    }
                    for (const std::string& fsStr : ffIt->second.strings) {
                        if (fsStr.empty() || !isValidCatalogText(fsStr)) {
                            continue;
                        }
                        const auto lowerBase = pm::extractSafeLowerBasename(fsStr);
                        if (!lowerBase.has_value() || !pm::isExplicitSsmBasenameLower(*lowerBase)) {
                            continue;
                        }
                        depAllSsmTargets.insert(*lowerBase);
                        const std::string stem = pm::stripExtensionLower(*lowerBase, ".ssm");
                        const bool matchesFilter =
                            (itemFilterStems.find(stem) != itemFilterStems.end());
                        if (matchesFilter) {
                            depFilteredSsmTargets.insert(*lowerBase);
                        }
                        const pm::ModelLookupResult r = pm::resolveSsmInCorpus(modelCorpus, fsStr);
                        if (r.status == pm::CandidateStatus::Ambiguous) {
                            depAmbig = true;
                        } else if (r.status == pm::CandidateStatus::Resolved &&
                                   r.modelId.has_value()) {
                            depAllSsmIds.insert(*r.modelId);
                            if (matchesFilter) {
                                depFilteredSsmIds.insert(*r.modelId);
                            }
                        }
                    }
                }
            }

            if (depAllSsmTargets.size() == 1u && depAllSsmIds.size() == 1u && !depAmbig) {
                entry.tier = CatalogModelMatchTier::Dep22;
                entry.resolvedModelId = *depAllSsmIds.begin();
            } else if (depFilteredSsmTargets.size() == 1u && depFilteredSsmIds.size() == 1u && !depAmbig) {
                entry.tier = CatalogModelMatchTier::Dep22;
                entry.resolvedModelId = *depFilteredSsmIds.begin();
            } else if (depFilteredSsmTargets.size() == 1u && depFilteredSsmIds.empty() && !depAmbig) {
                entry.tier = CatalogModelMatchTier::NotFound;
                entry.detail = "kind-22 dependency explicit .ssm file \"" +
                               *depFilteredSsmTargets.begin() +
                               "\" not found in --models directory";
            } else if (depAllSsmTargets.size() == 1u && depAllSsmIds.empty() && !depAmbig) {
                entry.tier = CatalogModelMatchTier::NotFound;
                entry.detail = "kind-22 dependency explicit .ssm file \"" +
                               *depAllSsmTargets.begin() +
                               "\" not found in --models directory";
            } else if (depAmbig || depAllSsmTargets.size() > 1u || depFilteredSsmTargets.size() > 1u ||
                       depAllSsmIds.size() > 1u || depFilteredSsmIds.size() > 1u) {
                entry.tier = CatalogModelMatchTier::Ambiguous;
                entry.detail = "kind-22 dependency matched multiple flat .ssm files without unique item match";
            } else {
                entry.detail = "catalog item matched no flat .ssm file in --models directory";
            }
        }

        const std::size_t idx = table.items.size();
        table.items.push_back(std::move(entry));

        if (rec.strings.size() >= 2u &&
            !rec.strings[0].empty() && !rec.strings[1].empty() &&
            isValidCatalogText(rec.strings[0]) && isValidCatalogText(rec.strings[1])) {
            const std::string suffix = "-" + std::to_string(rec.kind) + "-0";
            if (rec.strings.size() >= 3u && isValidCatalogText(rec.strings[2])) {
                const std::string fullKey = toLowerAscii(
                    rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + suffix);
                appendUnique(table.fullKeyMap[fullKey], idx);
                if (!rec.strings[2].empty()) {
                    const std::string twoPartKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + suffix);
                    appendUnique(table.twoPartKeyMap[twoPartKey], idx);
                }
            } else if (rec.strings.size() == 2u) {
                const std::string fullKey = toLowerAscii(
                    rec.strings[0] + "-" + rec.strings[1] + "-" + suffix);
                appendUnique(table.fullKeyMap[fullKey], idx);
            }
        }
    }

    return table;
}

enum class PlacementSource : std::uint8_t {
    Section5 = 0,
    HuntFrame0 = 1,
    Section13Vegetation = 2,
};

struct RawZonePlacementEntry {
    PlacementSource source = PlacementSource::Section5;
    pp::PlacedModelSpec spec{};
    std::optional<std::size_t> huntSpawnIndex;
};

struct HuntScriptsData {
    fs::path missionsPath;
    fs::path dinosaursPath;
    std::optional<fs::path> projectilesPath;
    std::string missionsFilename;
    std::string dinosaursFilename;
    std::string projectilesFilename;
    pp::MissionScript missions;
    pp::DinosaurScript dinosaurs;
    std::optional<pp::ProjectileScript> projectiles;
};

std::string readTextFileBinary(const fs::path& path, const char* label) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(std::string("failed to open ") + label);
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    if (in.bad()) {
        throw std::runtime_error(std::string("failed while reading ") + label);
    }
    const std::string text = oss.str();
    if (text.empty()) {
        throw std::runtime_error(std::string(label) + " is empty");
    }
    if (text.find('\0') != std::string::npos) {
        throw std::runtime_error(std::string("embedded NUL byte in ") + label);
    }
    return text;
}

void validateUniqueSssObjectNames(const pp::sss::Document& doc, const std::string& filename) {
    std::set<std::string> seenNames;
    for (const auto& obj : doc.objects()) {
        const auto [name, parent] = pp::detail::hunt::splitObjectHeader(obj.name);
        (void)parent;
        if (name.empty()) {
            throw std::runtime_error(
                "empty SSS object name in " + filename + " at line " + std::to_string(obj.line));
        }
        const std::string lower = toLowerAscii(name);
        if (!seenNames.insert(lower).second) {
            throw std::runtime_error(
                "duplicate SSS object '" + name + "' in " + filename +
                " at line " + std::to_string(obj.line));
        }
    }
}

bool parseStrictMissionTimeOfDay(std::string_view raw, int& outHour, int& outMinute) noexcept {
    const std::string_view trimmed = pp::detail::hunt::trimAscii(raw);
    const std::size_t colon = trimmed.find(':');
    if (colon == std::string_view::npos ||
        trimmed.find(':', colon + 1u) != std::string_view::npos) {
        return false;
    }
    const std::string_view hourPart = pp::detail::hunt::trimAscii(trimmed.substr(0u, colon));
    const std::string_view minPart = pp::detail::hunt::trimAscii(trimmed.substr(colon + 1u));
    if (hourPart.empty() || minPart.empty()) {
        return false;
    }
    for (char c : hourPart) {
        if (!isAsciiDigit(c)) {
            return false;
        }
    }
    for (char c : minPart) {
        if (!isAsciiDigit(c)) {
            return false;
        }
    }
    const auto h = pp::detail::hunt::parseStrictInt64(hourPart);
    const auto m = pp::detail::hunt::parseStrictInt64(minPart);
    if (!h.has_value() || !m.has_value() || *h < 0 || *h > 23 || *m < 0 || *m > 59) {
        return false;
    }
    outHour = static_cast<int>(*h);
    outMinute = static_cast<int>(*m);
    return true;
}

void validateMissionScriptTimeOfDay(const pp::MissionScript& script, const std::string& filename) {
    for (const pp::MissionSpec& spec : script.missions) {
        const auto it = spec.resolvedFields.find("timeofday");
        if (it == spec.resolvedFields.end()) {
            continue;
        }
        int h = 0;
        int m = 0;
        if (!parseStrictMissionTimeOfDay(it->second, h, m) ||
            h != spec.timeOfDayHour || m != spec.timeOfDayMinute) {
            throw std::runtime_error(
                "invalid mission timeofday '" + it->second + "' on object '" +
                spec.objectName + "' in " + filename);
        }
    }
}

HuntScriptsData loadHuntScriptsFromDir(const fs::path& scriptsDir) {
    std::error_code ec;
    const fs::file_status dirStatus = fs::symlink_status(scriptsDir, ec);
    pp::require(!ec && !fs::is_symlink(dirStatus) && fs::is_directory(dirStatus),
                "scripts directory does not exist, is a symlink, or is not a directory");

    struct DiscoveredScript {
        fs::path path;
        std::string filename;
        std::string lowerLabel;
    };
    std::vector<DiscoveredScript> missionsMatches;
    std::vector<DiscoveredScript> dinosaursMatches;
    std::vector<DiscoveredScript> projectilesMatches;

    for (const auto& entry : fs::directory_iterator(scriptsDir, ec)) {
        pp::require(!ec, "failed while enumerating scripts directory");
        std::error_code fileEc;
        const fs::file_status st = fs::symlink_status(entry.path(), fileEc);
        if (fileEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string label = hasFourDigitPrefix(filename) ? filename.substr(5u) : filename;
        const std::string lowerLabel = toLowerAscii(label);
        if (lowerLabel == "missions.sss") {
            missionsMatches.push_back(DiscoveredScript{entry.path(), filename, lowerLabel});
        } else if (lowerLabel == "dinosaurs.sss") {
            dinosaursMatches.push_back(DiscoveredScript{entry.path(), filename, lowerLabel});
        } else if (lowerLabel == "projectiles.sss") {
            projectilesMatches.push_back(DiscoveredScript{entry.path(), filename, lowerLabel});
        }
    }
    pp::require(!ec, "failed to finish enumerating scripts directory");

    pp::require(!missionsMatches.empty(), "Missions.sss not found in --scripts directory");
    pp::require(missionsMatches.size() == 1u, "ambiguous Missions.sss entries in --scripts directory");
    pp::require(!dinosaursMatches.empty(), "Dinosaurs.sss not found in --scripts directory");
    pp::require(dinosaursMatches.size() == 1u, "ambiguous Dinosaurs.sss entries in --scripts directory");
    pp::require(projectilesMatches.size() <= 1u, "ambiguous Projectiles.sss entries in --scripts directory");

    HuntScriptsData out{};
    out.missionsPath = missionsMatches[0].path;
    out.missionsFilename = missionsMatches[0].filename;
    out.dinosaursPath = dinosaursMatches[0].path;
    out.dinosaursFilename = dinosaursMatches[0].filename;

    const std::string missionsText = readTextFileBinary(out.missionsPath, "Missions.sss");
    const std::string dinosaursText = readTextFileBinary(out.dinosaursPath, "Dinosaurs.sss");
    const pp::sss::Document missionsDoc = pp::sss::parse(missionsText);
    const pp::sss::Document dinosaursDoc = pp::sss::parse(dinosaursText);
    validateUniqueSssObjectNames(missionsDoc, out.missionsFilename);
    validateUniqueSssObjectNames(dinosaursDoc, out.dinosaursFilename);
    out.missions = pp::parseMissionScript(missionsDoc);
    validateMissionScriptTimeOfDay(out.missions, out.missionsFilename);
    out.dinosaurs = pp::parseDinosaurScript(dinosaursDoc);
    if (!projectilesMatches.empty()) {
        out.projectilesPath = projectilesMatches[0].path;
        out.projectilesFilename = projectilesMatches[0].filename;
        const std::string projectilesText =
            readTextFileBinary(*out.projectilesPath, "Projectiles.sss");
        const pp::sss::Document projectilesDoc = pp::sss::parse(projectilesText);
        validateUniqueSssObjectNames(projectilesDoc, out.projectilesFilename);
        out.projectiles = pp::parseProjectileScript(projectilesDoc);
    }
    return out;
}

struct PlacementModelBinding {
    std::size_t placementIndex = 0u;
    PlacementSource source = PlacementSource::Section5;
    std::optional<std::size_t> huntSpawnIndex;
    pp::PlacedModelSpec placement{};
    PlacementModelBindKind bindKind = PlacementModelBindKind::UnresolvedNotInCatalog;
    std::optional<pp::CatalogId> matchedCatalogId;
    std::optional<std::uint32_t> resolvedModelId;
    std::string matchedSsmFilename;
    std::string matchedSsmIndexLabel;
    std::string detail;
    std::optional<std::size_t> assemblySpecIndex;
};

struct ResolvedZonePlacements {
    std::vector<PlacementModelBinding> bindings;
    std::vector<pp::PlacedModelSpec> resolvedSpecs;
    std::vector<std::size_t> specToRawPlacementIndex;
};

ResolvedZonePlacements resolveZonePlacementsViaCatalog(
    const std::vector<RawZonePlacementEntry>& rawPlacements,
    const pp::SsmModelCorpus& modelCorpus,
    const CatalogModelResolutionTable& catTable) {
    namespace pm = pp::detail::placed_models;

    ResolvedZonePlacements out{};
    out.bindings.reserve(rawPlacements.size());
    out.resolvedSpecs.reserve(rawPlacements.size());
    out.specToRawPlacementIndex.reserve(rawPlacements.size());

    auto evaluateCatalogCandidates = [&](const std::vector<std::size_t>& candidates,
                                         bool isTwoPart,
                                         PlacementModelBinding& rec) -> bool {
        if (candidates.empty()) {
            return false;
        }
        if (candidates.size() != 1u) {
            rec.matchedCatalogId = catTable.items[candidates[0]].catalogId;
            rec.bindKind = PlacementModelBindKind::UnresolvedAmbiguousCatalog;
            rec.detail = "multiple catalog items matched composite model key";
            return true;
        }
        const CatalogModelEntry& item = catTable.items[candidates[0]];
        rec.matchedCatalogId = item.catalogId;
        if (item.resolvedModelId.has_value()) {
            rec.resolvedModelId = *item.resolvedModelId;
            switch (item.tier) {
                case CatalogModelMatchTier::ModelFrameFinder:
                    rec.bindKind = isTwoPart
                        ? PlacementModelBindKind::CatalogCompositeTwoPartModelFrame
                        : PlacementModelBindKind::CatalogCompositeFullModelFrame;
                    break;
                case CatalogModelMatchTier::OwnSsm:
                    rec.bindKind = isTwoPart
                        ? PlacementModelBindKind::CatalogCompositeTwoPartOwnSsm
                        : PlacementModelBindKind::CatalogCompositeFullOwnSsm;
                    break;
                case CatalogModelMatchTier::ItemStem:
                    rec.bindKind = isTwoPart
                        ? PlacementModelBindKind::CatalogCompositeTwoPartStem
                        : PlacementModelBindKind::CatalogCompositeFullStem;
                    break;
                case CatalogModelMatchTier::Dep22:
                    rec.bindKind = isTwoPart
                        ? PlacementModelBindKind::CatalogCompositeTwoPartDep22
                        : PlacementModelBindKind::CatalogCompositeFullDep22;
                    break;
                default:
                    rec.bindKind = PlacementModelBindKind::UnresolvedCatalogSsmMissing;
                    break;
            }
            return true;
        }
        if (item.tier == CatalogModelMatchTier::Ambiguous) {
            rec.bindKind = PlacementModelBindKind::UnresolvedCatalogSsmAmbiguous;
            rec.detail = item.detail;
            return true;
        }
        rec.bindKind = PlacementModelBindKind::UnresolvedCatalogSsmMissing;
        rec.detail = item.detail.empty()
            ? "unique catalog item did not resolve to a flat .ssm file"
            : item.detail;
        return true;
    };

    for (std::size_t pi = 0u; pi < rawPlacements.size(); ++pi) {
        const RawZonePlacementEntry& entry = rawPlacements[pi];
        const pp::PlacedModelSpec& p = entry.spec;
        PlacementModelBinding rec{};
        rec.placementIndex = pi;
        rec.source = entry.source;
        rec.huntSpawnIndex = entry.huntSpawnIndex;
        rec.placement = p;

        const bool transformValid =
            std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
            std::isfinite(p.yawRadians) && std::isfinite(p.scale) && (p.scale > 0.f);
        if (!transformValid || p.model.empty() || !isValidCatalogText(p.model)) {
            rec.bindKind = PlacementModelBindKind::UnresolvedInvalidPlacement;
            rec.detail = "non-finite placement transform, non-positive scale, or invalid model key";
            out.bindings.push_back(std::move(rec));
            continue;
        }

        // Tier 0: direct unique .ssm / stem match in enumerated --models folder.
        const std::optional<std::string> lowerDirectBase = pm::extractSafeLowerBasename(p.model);
        const bool isExplicitSsmRef =
            lowerDirectBase.has_value() && pm::isExplicitSsmBasenameLower(*lowerDirectBase);
        const pm::ModelLookupResult direct = pm::resolveSsmInCorpus(modelCorpus, p.model);
        if (direct.status == pm::CandidateStatus::Resolved && direct.modelId.has_value()) {
            rec.bindKind = PlacementModelBindKind::DirectSsm;
            rec.resolvedModelId = *direct.modelId;
        } else if (direct.status == pm::CandidateStatus::Ambiguous) {
            rec.bindKind = PlacementModelBindKind::UnresolvedDirectSsmAmbiguous;
            rec.detail = "direct model reference matched multiple flat .ssm files";
        } else if (isExplicitSsmRef) {
            rec.bindKind = PlacementModelBindKind::UnresolvedNotInCatalog;
            rec.detail = "explicit .ssm model file \"" + *lowerDirectBase +
                         "\" not found in --models directory";
        } else {
            // Tier 1: exact casefolded composite key in Dino.cat.
            const auto exactKey = normalizeExactCasefold(p.model);
            bool decided = false;
            if (exactKey.has_value()) {
                if (const auto it = catTable.fullKeyMap.find(*exactKey);
                    it != catTable.fullKeyMap.end()) {
                    decided = evaluateCatalogCandidates(it->second, false, rec);
                }
                if (!decided) {
                    if (const auto it = catTable.twoPartKeyMap.find(*exactKey);
                        it != catTable.twoPartKeyMap.end()) {
                        decided = evaluateCatalogCandidates(it->second, true, rec);
                    }
                }
            }
            if (!decided) {
                rec.bindKind = PlacementModelBindKind::UnresolvedNotInCatalog;
                rec.detail = "no direct .ssm or exact catalog composite key match";
            }
        }

        if (isPlacementModelResolved(rec.bindKind) && rec.resolvedModelId.has_value()) {
            const auto entryIt = modelCorpus.idToEntry.find(*rec.resolvedModelId);
            pp::require(entryIt != modelCorpus.idToEntry.end(),
                        "resolved SSM model ID missing from model corpus");
            const pp::SsmCorpusEntry& ssmEntry = modelCorpus.entries[entryIt->second];
            rec.matchedSsmFilename = ssmEntry.filename;
            rec.matchedSsmIndexLabel = ssmEntry.indexLabel;

            pp::PlacedModelSpec spec = p;
            // Pass exact flat unprefixed indexLabel so assemblePlacedModels binds the
            // uniquely catalog-resolved flat .ssm file without re-opening raw paths,
            // while preserving multi-group skin and visibility overrides verbatim.
            spec.model = ssmEntry.indexLabel;

            rec.assemblySpecIndex = out.resolvedSpecs.size();
            out.resolvedSpecs.push_back(std::move(spec));
            out.specToRawPlacementIndex.push_back(pi);
        }

        out.bindings.push_back(std::move(rec));
    }

    return out;
}

enum class DiagnosticTextureTargetKind : std::uint8_t {
    NotFound = 0,
    Ambiguous = 1,
    StexAsset = 2,
    SolidColor = 3,
};

struct DiagnosticStexProbeResult {
    bool bound = false;
    DiagnosticTextureTargetKind targetKind = DiagnosticTextureTargetKind::NotFound;
    std::optional<std::uint32_t> assetId;
    std::array<std::uint8_t, 4> solidRgba{255u, 255u, 255u, 255u};
    std::string reason;

    bool sameResolvedResource(const DiagnosticStexProbeResult& rhs) const noexcept {
        if (targetKind != rhs.targetKind) {
            return false;
        }
        if (targetKind == DiagnosticTextureTargetKind::StexAsset) {
            return assetId.has_value() && rhs.assetId.has_value() && *assetId == *rhs.assetId;
        }
        if (targetKind == DiagnosticTextureTargetKind::SolidColor) {
            return solidRgba == rhs.solidRgba;
        }
        return false;
    }
};

struct DiagnosticStexParseCacheEntry {
    bool ok = false;
    std::string errorReason;
};

DiagnosticStexProbeResult probePlacedModelTextureRef(
    std::string_view rawRef,
    const pp::StxTextureCorpus& stxCorpus,
    const pp::detail::placed_models::CatalogKind24Index* catTextures,
    const pp::ScopedStxSubset* scopedStx,
    std::unordered_map<std::uint32_t, DiagnosticStexParseCacheEntry>& stexParseCache,
    bool validateStex = true) {
    namespace pm = pp::detail::placed_models;

    auto validateStxAsset = [&](std::uint32_t assetId) -> DiagnosticStexProbeResult {
        if (!validateStex) {
            return DiagnosticStexProbeResult{
                false,
                DiagnosticTextureTargetKind::StexAsset,
                assetId,
                {255u, 255u, 255u, 255u},
                {},
            };
        }
        auto it = stexParseCache.find(assetId);
        if (it == stexParseCache.end()) {
            DiagnosticStexParseCacheEntry entry{};
            const auto stxIt = stxCorpus.idToEntry.find(assetId);
            if (stxIt == stxCorpus.idToEntry.end()) {
                entry.ok = false;
                entry.errorReason = "stx_asset_id_missing";
            } else {
                try {
                    pp::Reader stxReader(stxCorpus.entries[stxIt->second].filePath);
                    pp::StexTexture stex(stxReader);
                    (void)pp::inspectStexMaterialMetadata(stex, true);
                    entry.ok = true;
                } catch (const std::exception& ex) {
                    entry.ok = false;
                    entry.errorReason = std::string("stex_parse_failed: ") + ex.what();
                }
            }
            it = stexParseCache.emplace(assetId, std::move(entry)).first;
        }
        if (it->second.ok) {
            return DiagnosticStexProbeResult{
                true,
                DiagnosticTextureTargetKind::StexAsset,
                assetId,
                {255u, 255u, 255u, 255u},
                {},
            };
        }
        return DiagnosticStexProbeResult{
            false,
            DiagnosticTextureTargetKind::StexAsset,
            assetId,
            {255u, 255u, 255u, 255u},
            it->second.errorReason,
        };
    };

    std::array<std::uint8_t, 4> solidRgba{};
    if (pp::tryParseColorSchemeMaterial(rawRef, solidRgba)) {
        return DiagnosticStexProbeResult{
            true,
            DiagnosticTextureTargetKind::SolidColor,
            std::nullopt,
            solidRgba,
            {},
        };
    }

    bool sawAmbiguous = false;
    std::string missReason = "stx_not_found";

    const pm::StxLookupResult direct = pm::resolveStxInIndex(stxCorpus.index, rawRef);
    if (direct.status == pm::CandidateStatus::Resolved && direct.assetId.has_value()) {
        return validateStxAsset(*direct.assetId);
    }
    if (direct.status == pm::CandidateStatus::Ambiguous) {
        if (scopedStx != nullptr && scopedStx->active && !direct.matchedQuery.empty()) {
            const pm::StxLookupResult scopedRes =
                pm::resolveStxInIndex(scopedStx->index, direct.matchedQuery);
            if (scopedRes.status == pm::CandidateStatus::Resolved &&
                scopedRes.assetId.has_value()) {
                return validateStxAsset(*scopedRes.assetId);
            }
        }
        sawAmbiguous = true;
        missReason = "ambiguous_stx_basename";
    }

    if (catTextures != nullptr) {
        const pm::StxLookupResult catRes = catTextures->resolve(rawRef);
        if (catRes.status == pm::CandidateStatus::Resolved && catRes.assetId.has_value()) {
            return validateStxAsset(*catRes.assetId);
        }
        if (catRes.status == pm::CandidateStatus::Ambiguous) {
            sawAmbiguous = true;
            missReason = "ambiguous_catalog_kind24_stx";
        }
    }

    if (const auto seasonalBase = pp::seasonalModelTextureFallbackBasename(rawRef);
        seasonalBase.has_value()) {
        const pm::StxLookupResult seasonal =
            pm::resolveStxInIndex(stxCorpus.index, *seasonalBase);
        if (seasonal.status == pm::CandidateStatus::Resolved && seasonal.assetId.has_value()) {
            return validateStxAsset(*seasonal.assetId);
        }
        if (seasonal.status == pm::CandidateStatus::Ambiguous) {
            if (scopedStx != nullptr && scopedStx->active && !seasonal.matchedQuery.empty()) {
                const pm::StxLookupResult scopedRes =
                    pm::resolveStxInIndex(scopedStx->index, seasonal.matchedQuery);
                if (scopedRes.status == pm::CandidateStatus::Resolved &&
                    scopedRes.assetId.has_value()) {
                    return validateStxAsset(*scopedRes.assetId);
                }
            }
            sawAmbiguous = true;
            missReason = "ambiguous_seasonal_stx_basename";
        }
    }

    return DiagnosticStexProbeResult{
        false,
        sawAmbiguous ? DiagnosticTextureTargetKind::Ambiguous
                     : DiagnosticTextureTargetKind::NotFound,
        std::nullopt,
        {255u, 255u, 255u, 255u},
        missReason,
    };
}

std::string makePlacementSkinInspectKey(const pp::PlacedModelSpec& spec) {
    std::string key = toLowerAscii(spec.skin);
    key.push_back('|');
    for (const auto& ov : spec.groupSkinOverrides) {
        key += toLowerAscii(ov.group);
        key.push_back('=');
        key += toLowerAscii(ov.texture);
        key.push_back(';');
    }
    key.push_back('|');
    for (const auto& vis : spec.groupVisibilityOverrides) {
        key += toLowerAscii(vis.group);
        key.push_back('=');
        key.push_back(vis.visible ? '1' : '0');
        key.push_back(';');
    }
    return key;
}

struct MissedSkinDiagnostic {
    std::string ssmFilename;
    std::size_t groupIndex = 0u;
    std::optional<std::uint32_t> materialId;
    std::string rawTextureRef;
    std::string reason;
};

std::vector<MissedSkinDiagnostic> collectMissedSkinDiagnostics(
    const ResolvedZonePlacements& resolved,
    const pp::PlacedModelScene& modelScene,
    const pp::SsmModelCorpus& modelCorpus,
    const pp::StxTextureCorpus& stxCorpus,
    const pp::Catalog& catalog,
    const pp::ScopedStxSubset* scopedStx,
    pp::ExplicitGroupSkinOverridePolicy explicitGroupSkinPolicy) {
    namespace pm = pp::detail::placed_models;

    std::vector<MissedSkinDiagnostic> out;
    std::set<std::pair<std::uint32_t, std::string>> inspectedKeys;
    std::set<std::tuple<std::string, std::size_t, std::optional<std::uint32_t>, std::string, std::string>>
        emittedKeys;
    std::optional<pm::CatalogKind24Index> catTextures;
    std::unordered_map<std::uint32_t, DiagnosticStexParseCacheEntry> stexParseCache;

    auto emitUnique = [&](MissedSkinDiagnostic diag) {
        if (emittedKeys
                .emplace(diag.ssmFilename, diag.groupIndex, diag.materialId, diag.rawTextureRef,
                         diag.reason)
                .second) {
            out.push_back(std::move(diag));
        }
    };

    for (std::size_t si = 0u; si < modelScene.instances.size(); ++si) {
        const auto& rep = modelScene.instances[si];
        if (rep.skippedUnboundGroups == 0u &&
            rep.status != pp::PlacedModelStatus::SkippedNoEmittedBatches) {
            continue;
        }
        if (si >= resolved.specToRawPlacementIndex.size()) {
            continue;
        }
        const std::size_t rawIdx = resolved.specToRawPlacementIndex[si];
        const auto& bind = resolved.bindings[rawIdx];
        if (!bind.resolvedModelId.has_value()) {
            continue;
        }
        const std::uint32_t modelId = *bind.resolvedModelId;
        const std::string skinKey = makePlacementSkinInspectKey(bind.placement);
        if (!inspectedKeys.insert({modelId, skinKey}).second) {
            continue;
        }
        const auto entryIt = modelCorpus.idToEntry.find(modelId);
        if (entryIt == modelCorpus.idToEntry.end()) {
            continue;
        }
        const pp::SsmCorpusEntry& ssmEntry = modelCorpus.entries[entryIt->second];

        if (!catTextures.has_value()) {
            catTextures = pm::CatalogKind24Index::build(catalog, stxCorpus, scopedStx);
        }

        try {
            pp::Reader r(ssmEntry.filePath);
            pp::Model model(r);
            const std::vector<std::uint32_t> ssmGroupFlags0 = pm::readSsmGroupFlags0(r.bytes);
            const std::size_t groupCount = model.groupskins.size();
            const pp::ResolvedGroupVisibilityPlan visPlan = pp::resolveModelGroupVisibility(
                model,
                ssmGroupFlags0,
                pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes,
                bind.placement.groupVisibilityOverrides);
            std::vector<std::size_t> groupFaceCounts(groupCount, 0u);
            for (const pp::Face& f : model.faces) {
                if (static_cast<std::size_t>(f.group) < groupCount) {
                    ++groupFaceCounts[static_cast<std::size_t>(f.group)];
                }
            }

            // Mirror assemblePlacedModels() explicit per-group overrides so groups already bound
            // by an explicit override are not falsely reported as missed default skins.
            std::vector<std::vector<std::string_view>> pendingGroupOverrides(groupCount);
            for (const pp::PlacedModelGroupSkinOverride& ov : bind.placement.groupSkinOverrides) {
                if (ov.group.empty() || !pm::isSafeMetadataText(ov.group)) {
                    continue;
                }
                const std::string_view grpTrim = pm::trimAsciiSpaces(ov.group);
                if (grpTrim.empty() || pm::equalsIgnoreCaseAscii(grpTrim, "none")) {
                    continue;
                }
                if (ov.texture.empty() || !pm::isSafeMetadataText(ov.texture)) {
                    continue;
                }
                const std::string_view texTrim = pm::trimAsciiSpaces(ov.texture);
                if (texTrim.empty() || pm::equalsIgnoreCaseAscii(texTrim, "none")) {
                    continue;
                }
                const std::optional<std::size_t> matchedGroup =
                    pp::findSsmGroupByName(model, grpTrim);
                if (!matchedGroup.has_value() || *matchedGroup >= groupCount) {
                    continue;
                }
                const std::size_t g = *matchedGroup;
                const bool isVis = (g < visPlan.groupVisible.size()) ? visPlan.groupVisible[g] : true;
                if (!isVis || groupFaceCounts[g] == 0u) {
                    continue;
                }
                pendingGroupOverrides[g].push_back(texTrim);
            }

            const bool resolveStockSkinDiscrepancies =
                (explicitGroupSkinPolicy ==
                 pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies);
            std::vector<bool> hasExplicitGroupOverride(groupCount, false);
            for (std::size_t g = 0u; g < groupCount; ++g) {
                const auto& cands = pendingGroupOverrides[g];
                for (std::size_t ci = cands.size(); ci > 0u; --ci) {
                    const std::string_view texRef = cands[ci - 1u];
                    const DiagnosticStexProbeResult probe = probePlacedModelTextureRef(
                        texRef, stxCorpus, &(*catTextures), scopedStx, stexParseCache);
                    if (probe.bound) {
                        hasExplicitGroupOverride[g] = true;
                        break;
                    }
                    bool matchedEmbedded = false;
                    for (const auto& sk : model.groupskins[g]) {
                        if (!sk.second.empty() && pm::equalsIgnoreCaseAscii(sk.second, texRef)) {
                            if (sk.first < model.textures.size() &&
                                probePlacedModelTextureRef(
                                    model.textures[sk.first], stxCorpus, &(*catTextures),
                                    scopedStx, stexParseCache)
                                    .bound) {
                                hasExplicitGroupOverride[g] = true;
                                matchedEmbedded = true;
                            }
                            break;
                        }
                    }
                    if (!matchedEmbedded &&
                        resolveStockSkinDiscrepancies &&
                        probe.targetKind == DiagnosticTextureTargetKind::NotFound) {
                        const std::optional<unsigned> corroboratedMatId =
                            pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                                model, g, texRef);
                        if (corroboratedMatId.has_value() &&
                            *corroboratedMatId < model.textures.size() &&
                            probePlacedModelTextureRef(
                                model.textures[*corroboratedMatId], stxCorpus, &(*catTextures),
                                scopedStx, stexParseCache)
                                .bound) {
                            hasExplicitGroupOverride[g] = true;
                            matchedEmbedded = true;
                        }
                    }
                    if (matchedEmbedded) {
                        break;
                    }
                }
            }

            const std::string_view skinTrimmed = pm::trimAsciiSpaces(bind.placement.skin);
            const bool hasRequestedSkin =
                !skinTrimmed.empty() &&
                pm::isSafeMetadataText(skinTrimmed) &&
                !pm::equalsIgnoreCaseAscii(skinTrimmed, "none");
            pp::ResolvedGroupSkinPlan skinPlan = pp::resolveModelGroupSkins(
                model,
                bind.placement.skin,
                hasRequestedSkin,
                pp::ExternalSkinOverridePolicy::SingleGroupOnly);
            for (std::size_t g = 0u; g < groupCount; ++g) {
                if (hasExplicitGroupOverride[g] && g < skinPlan.useExternalOverride.size() &&
                    skinPlan.useExternalOverride[g]) {
                    skinPlan.useExternalOverride[g] = false;
                    if (skinPlan.externalSkinOverrides > 0u) {
                        --skinPlan.externalSkinOverrides;
                    }
                }
            }
            bool anyVisibleLegacyOverride = false;
            for (std::size_t g = 0u; g < skinPlan.useExternalOverride.size(); ++g) {
                const bool isVis = (g < visPlan.groupVisible.size()) ? visPlan.groupVisible[g] : true;
                if (skinPlan.useExternalOverride[g] && !hasExplicitGroupOverride[g] &&
                    isVis && groupFaceCounts[g] > 0u) {
                    anyVisibleLegacyOverride = true;
                    break;
                }
            }
            bool legacyExternalBound = false;
            if (anyVisibleLegacyOverride) {
                legacyExternalBound = probePlacedModelTextureRef(
                    skinTrimmed, stxCorpus, &(*catTextures), scopedStx, stexParseCache).bound;
                if (!legacyExternalBound) {
                    skinPlan = pp::resolveModelGroupSkins(
                        model,
                        bind.placement.skin,
                        false,
                        pp::ExternalSkinOverridePolicy::SingleGroupOnly);
                }
            } else if (skinPlan.externalSkinOverrides > 0u) {
                skinPlan = pp::resolveModelGroupSkins(
                    model,
                    bind.placement.skin,
                    false,
                    pp::ExternalSkinOverridePolicy::SingleGroupOnly);
            }

            for (std::size_t g = 0u; g < groupCount; ++g) {
                const bool isVis = (g < visPlan.groupVisible.size()) ? visPlan.groupVisible[g] : true;
                if (!isVis || groupFaceCounts[g] == 0u) {
                    continue;
                }
                if (hasExplicitGroupOverride[g]) {
                    continue;
                }
                if (legacyExternalBound && g < skinPlan.useExternalOverride.size() &&
                    skinPlan.useExternalOverride[g]) {
                    continue;
                }
                const auto& skins = model.groupskins[g];
                if (skins.empty()) {
                    emitUnique(MissedSkinDiagnostic{
                        ssmEntry.filename,
                        g,
                        std::nullopt,
                        "",
                        "group_has_no_skins",
                    });
                    continue;
                }
                const std::size_t skinIdx =
                    (g < skinPlan.groupSkinIndex.size()) ? skinPlan.groupSkinIndex[g] : 0u;
                if (skinIdx >= skins.size()) {
                    continue;
                }
                const std::uint32_t matId = skins[skinIdx].first;
                if (matId >= model.textures.size()) {
                    emitUnique(MissedSkinDiagnostic{
                        ssmEntry.filename,
                        g,
                        matId,
                        "",
                        "material_id_out_of_range",
                    });
                    continue;
                }
                const std::string& rawRef = model.textures[matId];
                const DiagnosticStexProbeResult probe = probePlacedModelTextureRef(
                    rawRef, stxCorpus, &(*catTextures), scopedStx, stexParseCache);
                if (!probe.bound) {
                    emitUnique(MissedSkinDiagnostic{
                        ssmEntry.filename,
                        g,
                        matId,
                        rawRef,
                        probe.reason,
                    });
                }
            }
        } catch (const std::exception& ex) {
            emitUnique(MissedSkinDiagnostic{
                ssmEntry.filename,
                0u,
                std::nullopt,
                "",
                std::string("ssm_inspect_failed: ") + ex.what(),
            });
        }
    }

    return out;
}

struct ExplicitSkinOverrideMissDiagnostic {
    bool isHuntSpawn = false;
    std::string ssmFilename;
    std::string groupName;
    std::string textureKey;
    std::string reason;
};

std::vector<ExplicitSkinOverrideMissDiagnostic> collectExplicitSkinOverrideMisses(
    const ResolvedZonePlacements& resolved,
    const pp::PlacedModelScene& modelScene,
    const pp::SsmModelCorpus& modelCorpus,
    const pp::StxTextureCorpus& stxCorpus,
    const pp::Catalog& catalog,
    const pp::ScopedStxSubset* scopedStx,
    pp::ExplicitGroupSkinOverridePolicy explicitGroupSkinPolicy) {
    namespace pm = pp::detail::placed_models;

    std::vector<ExplicitSkinOverrideMissDiagnostic> out;
    std::set<std::tuple<bool, std::uint32_t, std::string, std::string, std::string>> seenMisses;
    std::optional<pm::CatalogKind24Index> catTextures;
    std::unordered_map<std::uint32_t, std::pair<pp::Model, std::vector<std::uint32_t>>> modelCache;
    std::unordered_map<std::uint32_t, DiagnosticStexParseCacheEntry> stexParseCache;

    auto recordMiss = [&](bool isHuntSpawn,
                          std::uint32_t modelId,
                          const std::string& ssmFilename,
                          const std::string& groupName,
                          const std::string& textureKey,
                          const std::string& reason) {
        if (seenMisses
                .emplace(
                    isHuntSpawn,
                    modelId,
                    toLowerAscii(groupName),
                    toLowerAscii(textureKey),
                    reason)
                .second) {
            out.push_back(ExplicitSkinOverrideMissDiagnostic{
                isHuntSpawn, ssmFilename, groupName, textureKey, reason});
        }
    };

    for (std::size_t si = 0u; si < modelScene.instances.size(); ++si) {
        const auto& rep = modelScene.instances[si];
        if (rep.explicitGroupSkinOverridesMissedGroup == 0u &&
            rep.explicitGroupSkinOverridesUnresolvedTexture == 0u) {
            continue;
        }
        if (si >= resolved.specToRawPlacementIndex.size()) {
            continue;
        }
        const std::size_t rawIdx = resolved.specToRawPlacementIndex[si];
        const auto& bind = resolved.bindings[rawIdx];
        if (!bind.resolvedModelId.has_value() || bind.placement.groupSkinOverrides.empty()) {
            continue;
        }
        const bool isHuntSpawn = (bind.source == PlacementSource::HuntFrame0);
        const std::uint32_t modelId = *bind.resolvedModelId;
        const auto entryIt = modelCorpus.idToEntry.find(modelId);
        if (entryIt == modelCorpus.idToEntry.end()) {
            continue;
        }
        const pp::SsmCorpusEntry& ssmEntry = modelCorpus.entries[entryIt->second];

        if (!catTextures.has_value()) {
            catTextures = pm::CatalogKind24Index::build(catalog, stxCorpus, scopedStx);
        }

        auto cacheIt = modelCache.find(modelId);
        if (cacheIt == modelCache.end()) {
            try {
                pp::Reader r(ssmEntry.filePath);
                pp::Model parsed(r);
                std::vector<std::uint32_t> flags0 = pm::readSsmGroupFlags0(r.bytes);
                cacheIt = modelCache.emplace(modelId, std::make_pair(std::move(parsed), std::move(flags0))).first;
            } catch (const std::exception&) {
                continue;
            }
        }
        const pp::Model& model = cacheIt->second.first;
        const std::vector<std::uint32_t>& flags0 = cacheIt->second.second;
        const std::size_t groupCount = model.groupskins.size();
        const pp::ResolvedGroupVisibilityPlan visPlan = pp::resolveModelGroupVisibility(
            model,
            flags0,
            pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes,
            bind.placement.groupVisibilityOverrides);
        std::vector<std::size_t> groupFaceCounts(groupCount, 0u);
        for (const pp::Face& f : model.faces) {
            if (static_cast<std::size_t>(f.group) < groupCount) {
                ++groupFaceCounts[static_cast<std::size_t>(f.group)];
            }
        }

        // Mirror placed_models.hpp::assemblePlacedModels() step 4a/4b/4b-post exact validation
        // order, reverse last-valid-wins per-group evaluation, STEX parseability, scopedStx
        // seasonal fallback disambiguation, and ExplicitGroupSkinOverridePolicy handling.
        const bool resolveStockSkinDiscrepancies =
            (explicitGroupSkinPolicy ==
             pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies);
        std::vector<std::vector<const pp::PlacedModelGroupSkinOverride*>> pendingGroupOverrides(
            groupCount);
        std::vector<const pp::PlacedModelGroupSkinOverride*> absentGroupOverrides;
        for (const pp::PlacedModelGroupSkinOverride& ov : bind.placement.groupSkinOverrides) {
            if (ov.group.empty()) {
                continue;
            }
            if (!pm::isSafeMetadataText(ov.group)) {
                recordMiss(
                    isHuntSpawn, modelId, ssmEntry.filename, ov.group, ov.texture, "invalid_group_text");
                continue;
            }
            const std::string_view grpTrim = pm::trimAsciiSpaces(ov.group);
            if (grpTrim.empty() || pm::equalsIgnoreCaseAscii(grpTrim, "none")) {
                continue;
            }
            if (ov.texture.empty()) {
                continue;
            }
            if (!pm::isSafeMetadataText(ov.texture)) {
                recordMiss(
                    isHuntSpawn,
                    modelId,
                    ssmEntry.filename,
                    ov.group,
                    ov.texture,
                    "invalid_texture_text");
                continue;
            }
            const std::string_view texTrim = pm::trimAsciiSpaces(ov.texture);
            if (texTrim.empty() || pm::equalsIgnoreCaseAscii(texTrim, "none")) {
                continue;
            }
            const std::optional<std::size_t> matchedGroup = pp::findSsmGroupByName(model, grpTrim);
            if (!matchedGroup.has_value() || *matchedGroup >= groupCount) {
                if (resolveStockSkinDiscrepancies) {
                    absentGroupOverrides.push_back(&ov);
                } else {
                    recordMiss(
                        isHuntSpawn,
                        modelId,
                        ssmEntry.filename,
                        ov.group,
                        ov.texture,
                        "group_not_found_in_ssm");
                }
                continue;
            }
            const std::size_t g = *matchedGroup;
            if ((g < visPlan.groupVisible.size() && !visPlan.groupVisible[g]) ||
                groupFaceCounts[g] == 0u) {
                continue;
            }
            pendingGroupOverrides[g].push_back(&ov);
        }

        std::vector<bool> hasExplicitGroupOverride(groupCount, false);
        std::vector<DiagnosticStexProbeResult> explicitGroupOverrideTargets(groupCount);
        for (std::size_t g = 0u; g < groupCount; ++g) {
            const auto& cands = pendingGroupOverrides[g];
            for (std::size_t ci = cands.size(); ci > 0u; --ci) {
                const pp::PlacedModelGroupSkinOverride& ov = *cands[ci - 1u];
                const std::string_view texTrim = pm::trimAsciiSpaces(ov.texture);
                const DiagnosticStexProbeResult probe = probePlacedModelTextureRef(
                    texTrim, stxCorpus, &(*catTextures), scopedStx, stexParseCache);
                if (probe.bound) {
                    hasExplicitGroupOverride[g] = true;
                    explicitGroupOverrideTargets[g] = probe;
                    break;
                }
                bool matchedEmbedded = false;
                for (const auto& sk : model.groupskins[g]) {
                    if (!sk.second.empty() && pm::equalsIgnoreCaseAscii(sk.second, texTrim)) {
                        if (sk.first < model.textures.size()) {
                            const DiagnosticStexProbeResult embProbe = probePlacedModelTextureRef(
                                model.textures[sk.first], stxCorpus, &(*catTextures), scopedStx,
                                stexParseCache);
                            if (embProbe.bound) {
                                hasExplicitGroupOverride[g] = true;
                                explicitGroupOverrideTargets[g] = embProbe;
                                matchedEmbedded = true;
                            }
                        }
                        break;
                    }
                }
                if (!matchedEmbedded &&
                    resolveStockSkinDiscrepancies &&
                    probe.targetKind == DiagnosticTextureTargetKind::NotFound) {
                    const std::optional<unsigned> corroboratedMatId =
                        pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                            model, g, texTrim);
                    if (corroboratedMatId.has_value() &&
                        *corroboratedMatId < model.textures.size()) {
                        const DiagnosticStexProbeResult embProbe = probePlacedModelTextureRef(
                            model.textures[*corroboratedMatId], stxCorpus, &(*catTextures),
                            scopedStx, stexParseCache);
                        if (embProbe.bound) {
                            hasExplicitGroupOverride[g] = true;
                            explicitGroupOverrideTargets[g] = embProbe;
                            matchedEmbedded = true;
                        }
                    }
                }
                if (matchedEmbedded) {
                    break;
                }
                const std::string reason =
                    (probe.assetId.has_value() && !probe.reason.empty())
                        ? probe.reason
                        : std::string("texture_unresolved_fallback_default");
                recordMiss(isHuntSpawn, modelId, ssmEntry.filename, ov.group, ov.texture, reason);
            }
        }

        if (!absentGroupOverrides.empty()) {
            std::size_t visibleNonEmptyGroups = 0u;
            bool allVisibleNonEmptyCovered = true;
            for (std::size_t g = 0u; g < groupCount; ++g) {
                const bool isVis = (g < visPlan.groupVisible.size()) ? visPlan.groupVisible[g] : true;
                if (!isVis || groupFaceCounts[g] == 0u) {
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

            for (const pp::PlacedModelGroupSkinOverride* ovPtr : absentGroupOverrides) {
                const pp::PlacedModelGroupSkinOverride& ov = *ovPtr;
                const std::string_view texTrim = pm::trimAsciiSpaces(ov.texture);
                bool redundantCovered = false;
                if (allVisibleNonEmptyCovered) {
                    const DiagnosticStexProbeResult absentTarget = probePlacedModelTextureRef(
                        texTrim, stxCorpus, &(*catTextures), scopedStx, stexParseCache, false);
                    if (absentTarget.targetKind == DiagnosticTextureTargetKind::StexAsset ||
                        absentTarget.targetKind == DiagnosticTextureTargetKind::SolidColor) {
                        for (std::size_t g = 0u; g < groupCount; ++g) {
                            const bool isVis =
                                (g < visPlan.groupVisible.size()) ? visPlan.groupVisible[g] : true;
                            if (isVis && groupFaceCounts[g] > 0u && hasExplicitGroupOverride[g] &&
                                explicitGroupOverrideTargets[g].sameResolvedResource(absentTarget)) {
                                redundantCovered = true;
                                break;
                            }
                        }
                    }
                }
                if (!redundantCovered) {
                    recordMiss(
                        isHuntSpawn,
                        modelId,
                        ssmEntry.filename,
                        ov.group,
                        ov.texture,
                        "group_not_found_in_ssm");
                }
            }
        }
    }

    return out;
}

struct ClipVec4d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;
};

double clipPlaneEval(const ClipVec4d& v, int plane) noexcept {
    switch (plane) {
        case 0: return v.z;           // z >= 0 (near)
        case 1: return v.w - v.z;     // z <= w (far)
        case 2: return v.x + v.w;     // x >= -w (left)
        case 3: return v.w - v.x;     // x <= w (right)
        case 4: return v.y + v.w;     // y >= -w (bottom)
        case 5: return v.w - v.y;     // y <= w (top)
        default: return 0.0;
    }
}

std::uint32_t clipOutcode(const ClipVec4d& v) noexcept {
    std::uint32_t mask = 0u;
    if (v.z < 0.0) mask |= 1u << 0u;
    if (v.z > v.w) mask |= 1u << 1u;
    if (v.x < -v.w) mask |= 1u << 2u;
    if (v.x > v.w) mask |= 1u << 3u;
    if (v.y < -v.w) mask |= 1u << 4u;
    if (v.y > v.w) mask |= 1u << 5u;
    return mask;
}

bool clipTriangleToFrustum(const ClipVec4d& a,
                           const ClipVec4d& b,
                           const ClipVec4d& c,
                           std::vector<ClipVec4d>& poly) {
    if ((clipOutcode(a) & clipOutcode(b) & clipOutcode(c)) != 0u) {
        return false;
    }
    poly.clear();
    poly.push_back(a);
    poly.push_back(b);
    poly.push_back(c);

    std::vector<ClipVec4d> nextPoly;
    nextPoly.reserve(10u);

    for (int plane = 0; plane < 6; ++plane) {
        if (poly.empty()) {
            return false;
        }
        nextPoly.clear();
        const std::size_t n = poly.size();
        ClipVec4d prev = poly[n - 1u];
        double prevDist = clipPlaneEval(prev, plane);
        for (std::size_t i = 0u; i < n; ++i) {
            const ClipVec4d& cur = poly[i];
            const double curDist = clipPlaneEval(cur, plane);
            const bool prevIn = (prevDist >= 0.0);
            const bool curIn = (curDist >= 0.0);
            if (curIn != prevIn) {
                const double denom = prevDist - curDist;
                if (std::isfinite(denom) && std::abs(denom) > 1e-18) {
                    const double t = std::clamp(prevDist / denom, 0.0, 1.0);
                    nextPoly.push_back(ClipVec4d{
                        prev.x + t * (cur.x - prev.x),
                        prev.y + t * (cur.y - prev.y),
                        prev.z + t * (cur.z - prev.z),
                        prev.w + t * (cur.w - prev.w),
                    });
                }
            }
            if (curIn) {
                nextPoly.push_back(cur);
            }
            prev = cur;
            prevDist = curDist;
        }
        poly.swap(nextPoly);
    }

    return poly.size() >= 3u;
}

enum class InstanceScreenPixelStatus : std::uint8_t {
    OutsideFrustumZero = 0,
    Measured = 1,
    UnmeasuredCoarseAabb = 2,
    UnmeasuredNoGpuDiff = 3,
};

struct PlacedModelInstanceVisibility {
    std::size_t rawPlacementIndex = 0u;
    std::size_t assemblySpecIndex = 0u;
    bool inFrustum = false;
    bool inFogRange = false;
    bool inVis10Range = false;
    bool coarseVisibilityOnly = false;
    std::size_t inFrustumTriangles = 0u;
    std::size_t totalTriangles = 0u;
    double dist3D = 0.0;
    double distXZ = 0.0;
    double minViewZ = std::numeric_limits<double>::infinity();
    double maxViewZ = 0.0;
    double maxFogVisibility = 0.0;
    std::uint32_t projMinX = 0u;
    std::uint32_t projMaxX = 0u;
    std::uint32_t projMinY = 0u;
    std::uint32_t projMaxY = 0u;
    bool hasScreenBox = false;
    InstanceScreenPixelStatus screenPixelStatus = InstanceScreenPixelStatus::OutsideFrustumZero;
    std::uint64_t estimatedVisiblePixels = 0u;
};

struct PlacedModelReadbackVisibility {
    bool measuredGpuPixels = false;
    std::uint64_t visiblePixels = 0u;
    std::uint64_t opaqueVisiblePixels = 0u;
    std::uint64_t alphaVisiblePixels = 0u;
    std::uint64_t waterOccludedPixels = 0u;
    std::uint64_t nonOpaqueFogPixels = 0u;
    std::uint64_t vis10Pixels = 0u;
    std::uint64_t colorDistinctPixels = 0u;
    bool hasScreenBbox = false;
    std::uint32_t minPxX = 0u;
    std::uint32_t maxPxX = 0u;
    std::uint32_t minPxY = 0u;
    std::uint32_t maxPxY = 0u;
    bool hasDepthRange = false;
    double minViewZ = std::numeric_limits<double>::infinity();
    double maxViewZ = 0.0;
};

std::vector<PlacedModelInstanceVisibility> computePlacedModelGeometricVisibility(
    const ResolvedZonePlacements& resolved,
    const pp::PlacedModelScene& modelScene,
    const OverviewCamera& camera,
    std::uint32_t width,
    std::uint32_t height,
    const FogViewState* fogViewState,
    std::size_t* outVegInFrustum = nullptr,
    std::size_t* outVegInFogRange = nullptr,
    std::size_t* outVegInVis10Range = nullptr,
    const pp::ActorPlaybackScene* actorPlayback = nullptr,
    const pp::FieldBridge* fieldBridge = nullptr) {
    if (outVegInFrustum != nullptr) *outVegInFrustum = 0u;
    if (outVegInFogRange != nullptr) *outVegInFogRange = 0u;
    if (outVegInVis10Range != nullptr) *outVegInVis10Range = 0u;

    const std::size_t specCount = resolved.resolvedSpecs.size();
    std::vector<PlacedModelInstanceVisibility> vis(specCount);

    const bool fogActive = (fogViewState != nullptr) && fogViewState->viewFog.fog.enabled;
    const double fogStart = fogActive ? static_cast<double>(fogViewState->viewFog.fog.start) : 0.0;
    const double fogEnd = fogActive
        ? static_cast<double>(fogViewState->viewFog.fog.end)
        : static_cast<double>(camera.perspective.farPlane);
    const bool guardActive = (fogViewState != nullptr) && fogViewState->farClipGuardActive;
    const double guardStart = guardActive ? static_cast<double>(fogViewState->farClipGuardStart) : 0.0;
    const double guardEnd = guardActive ? static_cast<double>(fogViewState->farClipGuardEnd) : fogEnd;

    for (std::size_t si = 0u; si < specCount; ++si) {
        const std::size_t rawIdx = resolved.specToRawPlacementIndex[si];
        const auto& p = resolved.bindings[rawIdx].placement;
        vis[si].rawPlacementIndex = rawIdx;
        vis[si].assemblySpecIndex = si;
        vis[si].coarseVisibilityOnly =
            (resolved.bindings[rawIdx].source == PlacementSource::Section13Vegetation);
        const double dx = static_cast<double>(p.x) - static_cast<double>(camera.pose.eye.x);
        const double dy = static_cast<double>(p.y) - static_cast<double>(camera.pose.eye.y);
        const double dz = static_cast<double>(p.z) - static_cast<double>(camera.pose.eye.z);
        vis[si].dist3D = std::sqrt(dx * dx + dy * dy + dz * dz);
        vis[si].distXZ = std::hypot(dx, dz);
    }
    if (fieldBridge != nullptr) {
        for (const pp::FieldActorSyncState& simActor : fieldBridge->runtime().actors()) {
            if (simActor.placementIndex < specCount) {
                const double dx =
                    static_cast<double>(simActor.position.x) - static_cast<double>(camera.pose.eye.x);
                const double dy =
                    static_cast<double>(simActor.position.y) - static_cast<double>(camera.pose.eye.y);
                const double dz =
                    static_cast<double>(simActor.position.z) - static_cast<double>(camera.pose.eye.z);
                vis[simActor.placementIndex].dist3D = std::sqrt(dx * dx + dy * dy + dz * dz);
                vis[simActor.placementIndex].distXZ = std::hypot(dx, dz);
            }
        }
    }

    std::vector<ClipVec4d> clippedPoly;
    clippedPoly.reserve(10u);

    const double widthD = static_cast<double>(width);
    const double heightD = static_cast<double>(height);
    const double maxPxXD = (width > 0u) ? static_cast<double>(width - 1u) : 0.0;
    const double maxPxYD = (height > 0u) ? static_cast<double>(height - 1u) : 0.0;

    // For large Section 13 vegetation sets (rawPlacementIndex >= detailedRawPlacementLimit),
    // cache one local AABB per unique modelAssetId and run O(1) 8-corner AABB frustum checks
    // instead of expensive per-triangle clipping and per-pixel attribution.
    struct LocalModelAabb {
        std::size_t ownerSpecIndex = 0u;
        bool valid = false;
        pp::Point minP{};
        pp::Point maxP{};
    };
    std::unordered_map<std::uint32_t, LocalModelAabb> coarseAabbByModel;
    std::vector<bool> hasCoarseSpec(specCount, false);
    std::vector<std::uint32_t> coarseSpecModelId(specCount, 0u);
    std::vector<pp::Matrix> coarseSpecWorld(specCount, pp::identityMatrix());

    auto processVisibilityBatch = [&](const pp::PlacedModelBatch& pmb) {
        if (pmb.placementIndex >= specCount) {
            return;
        }
        PlacedModelInstanceVisibility& inst = vis[pmb.placementIndex];
        const pp::DrawBatch& batch = pmb.batch;
        const std::size_t vCount = batch.vertices.size();
        const std::size_t triCount = batch.indices.size() / 3u;
        inst.totalTriangles += triCount;

        if (inst.coarseVisibilityOnly) {
            if (!hasCoarseSpec[pmb.placementIndex]) {
                hasCoarseSpec[pmb.placementIndex] = true;
                coarseSpecModelId[pmb.placementIndex] = pmb.modelAssetId;
                coarseSpecWorld[pmb.placementIndex] = batch.world;
            }
            auto it = coarseAabbByModel.find(pmb.modelAssetId);
            if (it == coarseAabbByModel.end()) {
                it = coarseAabbByModel.emplace(
                    pmb.modelAssetId,
                    LocalModelAabb{pmb.placementIndex, false, {}, {}}).first;
            }
            if (it->second.ownerSpecIndex == pmb.placementIndex) {
                for (std::size_t vi = 0u; vi < vCount; ++vi) {
                    const pp::Point& lp = batch.vertices[vi].position;
                    if (!it->second.valid) {
                        it->second.minP = lp;
                        it->second.maxP = lp;
                        it->second.valid = true;
                    } else {
                        it->second.minP.x = std::min(it->second.minP.x, lp.x);
                        it->second.minP.y = std::min(it->second.minP.y, lp.y);
                        it->second.minP.z = std::min(it->second.minP.z, lp.z);
                        it->second.maxP.x = std::max(it->second.maxP.x, lp.x);
                        it->second.maxP.y = std::max(it->second.maxP.y, lp.y);
                        it->second.maxP.z = std::max(it->second.maxP.z, lp.z);
                    }
                }
            }
            return;
        }

        std::vector<ClipVec4d> clipVerts(vCount);
        for (std::size_t vi = 0u; vi < vCount; ++vi) {
            const pp::Point wp = pp::transformPoint(batch.vertices[vi].position, batch.world);
            const pp::ClipPoint cp = pp::transformToClip(wp, camera.matrices.viewProjection);
            clipVerts[vi] = ClipVec4d{
                static_cast<double>(cp.x),
                static_cast<double>(cp.y),
                static_cast<double>(cp.z),
                static_cast<double>(cp.w),
            };
        }

        for (std::size_t t = 0u; t < triCount; ++t) {
            const std::uint32_t i0 = batch.indices[t * 3u + 0u];
            const std::uint32_t i1 = batch.indices[t * 3u + 1u];
            const std::uint32_t i2 = batch.indices[t * 3u + 2u];
            if (i0 >= vCount || i1 >= vCount || i2 >= vCount) {
                continue;
            }
            if (!clipTriangleToFrustum(clipVerts[i0], clipVerts[i1], clipVerts[i2], clippedPoly)) {
                continue;
            }
            inst.inFrustum = true;
            ++inst.inFrustumTriangles;

            for (const ClipVec4d& cv : clippedPoly) {
                if (!std::isfinite(cv.w) || !(cv.w > 0.0)) {
                    continue;
                }
                inst.minViewZ = std::min(inst.minViewZ, cv.w);
                inst.maxViewZ = std::max(inst.maxViewZ, cv.w);
                const double ndcX = std::clamp(cv.x / cv.w, -1.0, 1.0);
                const double ndcY = std::clamp(cv.y / cv.w, -1.0, 1.0);
                const double pxX = std::clamp((ndcX * 0.5 + 0.5) * widthD, 0.0, maxPxXD);
                const double pxY = std::clamp((0.5 - ndcY * 0.5) * heightD, 0.0, maxPxYD);
                const std::uint32_t ix = static_cast<std::uint32_t>(std::floor(pxX));
                const std::uint32_t iy = static_cast<std::uint32_t>(std::floor(pxY));
                if (!inst.hasScreenBox) {
                    inst.hasScreenBox = true;
                    inst.projMinX = ix;
                    inst.projMaxX = ix;
                    inst.projMinY = iy;
                    inst.projMaxY = iy;
                } else {
                    inst.projMinX = std::min(inst.projMinX, ix);
                    inst.projMaxX = std::max(inst.projMaxX, ix);
                    inst.projMinY = std::min(inst.projMinY, iy);
                    inst.projMaxY = std::max(inst.projMaxY, iy);
                }
            }
        }
    };

    for (const pp::PlacedModelBatch& pmb : modelScene.batches) {
        processVisibilityBatch(pmb);
    }
    if (fieldBridge != nullptr) {
        fieldBridge->forEachActiveActorBatch(processVisibilityBatch);
    } else if (actorPlayback != nullptr) {
        actorPlayback->forEachActiveBatch(processVisibilityBatch);
    }

    const double nearPlaneD = static_cast<double>(camera.perspective.nearPlane);
    for (std::size_t si = 0u; si < specCount; ++si) {
        if (!hasCoarseSpec[si]) {
            continue;
        }
        const auto aabbIt = coarseAabbByModel.find(coarseSpecModelId[si]);
        if (aabbIt == coarseAabbByModel.end() || !aabbIt->second.valid) {
            continue;
        }
        const pp::Point& mn = aabbIt->second.minP;
        const pp::Point& mx = aabbIt->second.maxP;
        const std::array<pp::Point, 8> corners{{
            {mn.x, mn.y, mn.z},
            {mx.x, mn.y, mn.z},
            {mn.x, mx.y, mn.z},
            {mx.x, mx.y, mn.z},
            {mn.x, mn.y, mx.z},
            {mx.x, mn.y, mx.z},
            {mn.x, mx.y, mx.z},
            {mx.x, mx.y, mx.z},
        }};
        std::uint32_t outcodeAnd = 0x3Fu;
        bool anyBehindNear = false;
        double minPosW = std::numeric_limits<double>::infinity();
        double maxPosW = 0.0;
        for (const pp::Point& lc : corners) {
            const pp::Point wp = pp::transformPoint(lc, coarseSpecWorld[si]);
            const pp::ClipPoint cp = pp::transformToClip(wp, camera.matrices.viewProjection);
            const ClipVec4d cv{
                static_cast<double>(cp.x),
                static_cast<double>(cp.y),
                static_cast<double>(cp.z),
                static_cast<double>(cp.w),
            };
            outcodeAnd &= clipOutcode(cv);
            if (!std::isfinite(cv.w) || cv.w <= nearPlaneD) {
                anyBehindNear = true;
            } else {
                minPosW = std::min(minPosW, cv.w);
                maxPosW = std::max(maxPosW, cv.w);
            }
        }
        if (outcodeAnd == 0u) {
            PlacedModelInstanceVisibility& inst = vis[si];
            inst.inFrustum = true;
            inst.hasScreenBox = false; // Keep Section 13 trees out of the per-pixel attribution loop.
            inst.minViewZ = anyBehindNear ? nearPlaneD : minPosW;
            inst.maxViewZ = std::max(inst.minViewZ, maxPosW);
        }
    }

    for (PlacedModelInstanceVisibility& inst : vis) {
        if (!inst.inFrustum) {
            inst.minViewZ = 0.0;
            inst.maxViewZ = 0.0;
            inst.maxFogVisibility = 0.0;
            inst.screenPixelStatus = InstanceScreenPixelStatus::OutsideFrustumZero;
            continue;
        }
        inst.screenPixelStatus = inst.coarseVisibilityOnly
            ? InstanceScreenPixelStatus::UnmeasuredCoarseAabb
            : InstanceScreenPixelStatus::UnmeasuredNoGpuDiff;
        if (!std::isfinite(inst.minViewZ)) {
            inst.minViewZ = 0.0;
            inst.maxViewZ = 0.0;
            inst.maxFogVisibility = 0.0;
            continue;
        }
        if (!fogActive) {
            inst.maxFogVisibility = 1.0;
            inst.inFogRange = true;
            inst.inVis10Range = true;
        } else {
            const double distFog = (fogEnd > fogStart)
                ? std::clamp((inst.minViewZ - fogStart) / (fogEnd - fogStart), 0.0, 1.0)
                : 0.0;
            double effFog = distFog;
            if (guardActive && guardEnd > guardStart) {
                const double guardT = (inst.minViewZ - guardStart) / (guardEnd - guardStart);
                const double guardFade = pp::detail::boundary_fog::smootherstep01(guardT);
                effFog = distFog + (1.0 - distFog) * guardFade;
            }
            inst.maxFogVisibility = std::clamp(1.0 - effFog, 0.0, 1.0);
            inst.inFogRange = guardActive ? (inst.minViewZ < guardEnd) : (inst.minViewZ < fogEnd);
            inst.inVis10Range = (inst.maxFogVisibility >= 0.10);
        }
        if (inst.coarseVisibilityOnly) {
            if (outVegInFrustum != nullptr) ++(*outVegInFrustum);
            if (inst.inFogRange && outVegInFogRange != nullptr) ++(*outVegInFogRange);
            if (inst.inVis10Range && outVegInVis10Range != nullptr) ++(*outVegInVis10Range);
        }
    }

    return vis;
}

struct PlacedModelsLightingParams {
    pp::Point toLightDirection{0.f, 1.f, 0.f};
    std::array<float, 3> diffuseRgb{1.f, 1.f, 1.f};
    std::array<float, 3> ambientRgb{0.60f, 0.62f, 0.65f};
    float diffuseWeight = 0.42f;
};

PlacedModelsLightingParams resolvePlacedModelsLighting(
    const OverviewCamera& camera,
    bool brightFogLighting,
    const ResolvedTerrainLighting* fogViewLighting) noexcept {
    PlacedModelsLightingParams out{};
    if (brightFogLighting) {
        out.ambientRgb = {0.76f, 0.77f, 0.79f};
        if (fogViewLighting != nullptr && isZoneDirectionalDisabled(fogViewLighting->mode)) {
            out.toLightDirection = {0.f, 1.f, 0.f};
            out.diffuseRgb = {0.f, 0.f, 0.f};
            out.diffuseWeight = 0.f;
        } else if (fogViewLighting != nullptr &&
                   fogViewLighting->mode == TerrainDirectionalLightMode::ZoneSection20Active &&
                   fogViewLighting->primary.fromZoneTimeLight) {
            out.toLightDirection = pp::Point{
                static_cast<float>(fogViewLighting->primary.toLightDirection.x),
                static_cast<float>(fogViewLighting->primary.toLightDirection.y),
                static_cast<float>(fogViewLighting->primary.toLightDirection.z),
            };
            out.diffuseRgb = fogViewLighting->primary.diffuseRgb;
            out.diffuseWeight = 0.33f;
        } else {
            const Vec3d dir = computeFallbackFogViewSunDir(camera);
            out.toLightDirection = pp::Point{
                static_cast<float>(dir.x),
                static_cast<float>(dir.y),
                static_cast<float>(dir.z),
            };
            out.diffuseRgb = {1.f, 1.f, 1.f};
            out.diffuseWeight = 0.33f;
        }
    } else {
        const Vec3d horizRight = normalize3(
            Vec3d{camera.basisRight.x, 0.0, camera.basisRight.z},
            Vec3d{1.0, 0.0, 0.0});
        const Vec3d horizFwd = normalize3(
            Vec3d{camera.basisForward.x, 0.0, camera.basisForward.z},
            Vec3d{0.0, 0.0, 1.0});
        const Vec3d sunDir = normalize3(
            Vec3d{
                -0.70 * horizRight.x + 0.35 * horizFwd.x,
                0.62,
                -0.70 * horizRight.z + 0.35 * horizFwd.z,
            },
            Vec3d{-0.70, 0.62, 0.35});
        out.toLightDirection = pp::Point{
            static_cast<float>(sunDir.x),
            static_cast<float>(sunDir.y),
            static_cast<float>(sunDir.z),
        };
        out.diffuseRgb = {1.f, 1.f, 1.f};
        out.ambientRgb = {0.60f, 0.62f, 0.65f};
        out.diffuseWeight = 0.42f;
    }
    return out;
}

const char* placedModelStatusLabel(pp::PlacedModelStatus status) noexcept {
    switch (status) {
        case pp::PlacedModelStatus::Assembled: return "assembled";
        case pp::PlacedModelStatus::SkippedInvalidTransform: return "skipped_invalid_transform";
        case pp::PlacedModelStatus::SkippedInvalidModelName: return "skipped_invalid_model_name";
        case pp::PlacedModelStatus::SkippedModelNotFound: return "skipped_model_not_found";
        case pp::PlacedModelStatus::SkippedModelAmbiguous: return "skipped_model_ambiguous";
        case pp::PlacedModelStatus::SkippedModelLoadFailed: return "skipped_model_load_failed";
        case pp::PlacedModelStatus::SkippedNoEmittedBatches: return "skipped_zero_batches";
    }
    return "unknown";
}

const char* huntGroundSurfacePolicyLabel(pp::HuntGroundSurfacePolicy policy) noexcept {
    switch (policy) {
        case pp::HuntGroundSurfacePolicy::TerrainCode07Highest:
            return "terrain_code_07_highest";
        case pp::HuntGroundSurfacePolicy::WaterOrTerrainStock1001:
            return "water_or_terrain_stock_1001";
        case pp::HuntGroundSurfacePolicy::HighestAnySurface:
            return "highest_any_surface";
        case pp::HuntGroundSurfacePolicy::StockSlotZeroHighest:
            return "stock_slot_zero_highest";
    }
    return "unknown";
}

using Mat3d = std::array<std::array<double, 3>, 3>;

Mat3d mulMat3d(const Mat3d& a, const Mat3d& b) noexcept {
    Mat3d out{};
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    return out;
}

// Static 1.0.0.1 Renderer::RenderObject (00501A43..00501A5E, 00501C65..00501C80,
// 00501D8F..00501DAA) -> MatRotEuler(+pitch, -yaw * yawSign, -roll) (005BCD90):
//   MatRotEuler(a, b, c) = RotZ(c) * RotX(a) * RotY(b)
// with single-axis row-vector matrices 005BBEE0 (RotX), 005BBF20 (RotY), 005BBF60 (RotZ).
// Returns R_delta = RotY(+assembledYaw * yawSign) * MatRotEuler(+pitch, -yaw * yawSign, -roll)
// so composing M_assembled * T(-pivot) * R_delta * T(+pivot) replaces placed_models.hpp's
// yaw-only RotY(-assembledYaw * yawSign) with the full stock Euler rotation without duplicating
// makePlacementWorldMatrix() or re-parsing SSM files / Normal anchors from disk.
Mat3d makeStockEulerDelta3x3(double assembledYawRad,
                             double pitchRad,
                             double yawRad,
                             double rollRad,
                             double yawSign) {
    const double effAssembledYaw = assembledYawRad * yawSign;
    const double effYaw = yawRad * yawSign;
    const double ca = std::cos(effAssembledYaw);
    const double sa = std::sin(effAssembledYaw);
    const double cx = std::cos(pitchRad);
    const double sx = std::sin(pitchRad);
    const double cy = std::cos(effYaw);
    const double sy = std::sin(effYaw);
    const double cz = std::cos(rollRad);
    const double sz = std::sin(rollRad);
    pp::require(std::isfinite(ca) && std::isfinite(sa) &&
                    std::isfinite(cx) && std::isfinite(sx) &&
                    std::isfinite(cy) && std::isfinite(sy) &&
                    std::isfinite(cz) && std::isfinite(sz),
                "non-finite hunt orientation trig");

    const Mat3d invAssembledRotY{{
        { ca, 0.0, sa},
        {0.0, 1.0, 0.0},
        {-sa, 0.0, ca},
    }};
    const Mat3d rotZ{{
        { cz,  sz, 0.0},
        {-sz,  cz, 0.0},
        {0.0, 0.0, 1.0},
    }};
    const Mat3d rotX{{
        {1.0, 0.0, 0.0},
        {0.0,  cx, -sx},
        {0.0,  sx,  cx},
    }};
    const Mat3d rotY{{
        { cy, 0.0, -sy},
        {0.0, 1.0, 0.0},
        { sy, 0.0,  cy},
    }};
    const Mat3d objRot = mulMat3d(mulMat3d(rotZ, rotX), rotY);
    return mulMat3d(invAssembledRotY, objRot);
}

// Applies an orthonormal right-multiplied rotation about the placement world pivot:
//   M_out = M_assembled * T(-pivot) * rotDelta * T(+pivot)
// preserving M_axis, Normal-anchor origin/inverse/length-scale, and column 3 == {0, 0, 0, 1}.
pp::Matrix applyWorldRotationAboutPivot(const pp::Matrix& assembledWorld,
                                        const pp::Point& pivot,
                                        const Mat3d& rotDelta) {
    namespace pm = pp::detail::placed_models;
    pp::require(pm::isAffineRowMajor4x4(assembledWorld),
                "hunt placement world matrix must be affine row-major");
    pp::require(std::isfinite(pivot.x) && std::isfinite(pivot.y) && std::isfinite(pivot.z),
                "non-finite hunt placement pivot");

    Mat3d linearAsm{};
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) {
            linearAsm[r][c] = static_cast<double>(assembledWorld[r][c]);
        }
    }
    const Mat3d linearNew = mulMat3d(linearAsm, rotDelta);

    const pm::Vec3d relShift{
        static_cast<double>(assembledWorld[3][0]) - static_cast<double>(pivot.x),
        static_cast<double>(assembledWorld[3][1]) - static_cast<double>(pivot.y),
        static_cast<double>(assembledWorld[3][2]) - static_cast<double>(pivot.z),
    };
    const pm::Vec3d rotShift = pm::mulRowVec3x3(relShift, rotDelta);

    pp::Matrix out = pp::identityMatrix();
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) {
            out[r][c] = pm::narrowToFloat(linearNew[r][c], "hunt world matrix overflow");
        }
        out[r][3] = 0.f;
    }
    out[3][0] = pm::narrowToFloat(
        static_cast<double>(pivot.x) + rotShift.x, "hunt world matrix tx overflow");
    out[3][1] = pm::narrowToFloat(
        static_cast<double>(pivot.y) + rotShift.y, "hunt world matrix ty overflow");
    out[3][2] = pm::narrowToFloat(
        static_cast<double>(pivot.z) + rotShift.z, "hunt world matrix tz overflow");
    out[3][3] = 1.f;
    pp::validateMatrix(out, "non-finite hunt placement world matrix");
    return out;
}

std::size_t applyHuntInitialOrientationsToPlacedScene(
    pp::PlacedModelScene& scene,
    const ResolvedZonePlacements& resolved,
    const pp::HuntSpawnResult& huntSpawnResult,
    const pp::ModelTransformOptions& transformOpts) {
    pp::require(!transformOpts.groundBaseToPlacementY,
                "hunt Euler placement transform requires groundBaseToPlacementY=false");
    pp::require(std::isfinite(transformOpts.yawSign) && transformOpts.yawSign != 0.f,
                "yawSign must be finite and non-zero");

    const std::size_t specCount = resolved.resolvedSpecs.size();
    std::vector<std::optional<Mat3d>> rotDeltaCache(specCount);
    std::vector<bool> instanceCounted(specCount, false);
    std::size_t orientedInstances = 0u;

    for (pp::PlacedModelBatch& pmb : scene.batches) {
        const std::size_t si = pmb.placementIndex;
        if (si >= resolved.specToRawPlacementIndex.size() || si >= specCount) {
            continue;
        }
        const std::size_t rawIdx = resolved.specToRawPlacementIndex[si];
        if (rawIdx >= resolved.bindings.size()) {
            continue;
        }
        const PlacementModelBinding& bind = resolved.bindings[rawIdx];
        if (bind.source != PlacementSource::HuntFrame0 || !bind.huntSpawnIndex.has_value()) {
            continue;
        }
        pp::require(*bind.huntSpawnIndex < huntSpawnResult.spawns.size(),
                    "hunt spawn index out of range when applying initial orientation");
        const pp::HuntDinosaurSpawn& dino = huntSpawnResult.spawns[*bind.huntSpawnIndex];
        const pp::PlacedModelSpec& spec = resolved.resolvedSpecs[si];
        pp::require(std::isfinite(dino.pitchRadians) &&
                        std::isfinite(dino.yawRadians) &&
                        std::isfinite(dino.rollRadians) &&
                        std::isfinite(spec.yawRadians),
                    "non-finite hunt placement Euler orientation");

        if (dino.pitchRadians != 0.f || dino.rollRadians != 0.f ||
            dino.yawRadians != spec.yawRadians) {
            if (!rotDeltaCache[si].has_value()) {
                rotDeltaCache[si] = makeStockEulerDelta3x3(
                    static_cast<double>(spec.yawRadians),
                    static_cast<double>(dino.pitchRadians),
                    static_cast<double>(dino.yawRadians),
                    static_cast<double>(dino.rollRadians),
                    static_cast<double>(transformOpts.yawSign));
            }
            pmb.batch.world = applyWorldRotationAboutPivot(
                pmb.batch.world,
                pp::Point{spec.x, spec.y, spec.z},
                *rotDeltaCache[si]);
            pp::validateDrawBatch(pmb.batch, pmb.batch.texture.bound);
        }

        if (!instanceCounted[si]) {
            instanceCounted[si] = true;
            ++orientedInstances;
        }
    }

    return orientedInstances;
}

std::vector<pp::AnimatedActorSpec> buildHuntAnimatedActorSpecs(
    const ResolvedZonePlacements& resolved,
    const pp::HuntSpawnResult& huntSpawnResult) {
    std::vector<pp::AnimatedActorSpec> specs;
    specs.reserve(huntSpawnResult.spawns.size());
    for (std::size_t si = 0u; si < resolved.resolvedSpecs.size(); ++si) {
        if (si >= resolved.specToRawPlacementIndex.size()) {
            continue;
        }
        const std::size_t rawIdx = resolved.specToRawPlacementIndex[si];
        if (rawIdx >= resolved.bindings.size()) {
            continue;
        }
        const PlacementModelBinding& bind = resolved.bindings[rawIdx];
        if (bind.source != PlacementSource::HuntFrame0 || !bind.huntSpawnIndex.has_value()) {
            continue;
        }
        if (*bind.huntSpawnIndex >= huntSpawnResult.spawns.size()) {
            continue;
        }
        const pp::HuntDinosaurSpawn& dino = huntSpawnResult.spawns[*bind.huntSpawnIndex];
        pp::AnimatedActorSpec spec{};
        spec.placementIndex = si;
        spec.rawPlacementIndex = rawIdx;
        spec.huntSpawnIndex = *bind.huntSpawnIndex;
        spec.modelAssetId = bind.resolvedModelId.value_or(0u);
        spec.actorName = dino.actorName;
        spec.speciesName = dino.speciesName;
        spec.ssmFilename = bind.matchedSsmFilename;
        spec.preferredClipName = dino.standAnim;
        spec.isFlyer = (dino.species == pp::DinosaurSpecies::Quetzalcoatlus) ||
                       (dino.flightHeight > pp::kHuntFlightHeightThreshold);
        spec.playbackOptions = pp::PlaybackOptions{pp::ClipWrapMode::Loop, true, 0u};
        specs.push_back(std::move(spec));
    }
    return specs;
}

const char* explicitGroupSkinPolicyLabel(pp::ExplicitGroupSkinOverridePolicy policy) noexcept {
    switch (policy) {
        case pp::ExplicitGroupSkinOverridePolicy::StrictStock1001:
            return "strict_stock_1001";
        case pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies:
            return "resolve_corroborated_stock_discrepancies";
    }
    return "unknown";
}

struct PlacedModelsPipelineState {
    pp::SsmModelCorpus modelCorpus{};
    CatalogModelResolutionTable catalogModelTable{};
    pp::VerifiedSection5PlacementsResult section5Decode{};
    std::size_t section5PlacementCount = 0u;
    bool hasHuntSpawns = false;
    pp::HuntGroundSurfacePolicy huntGroundSurfacePolicy =
        pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;
    pp::ExplicitGroupSkinOverridePolicy explicitGroupSkinPolicy =
        pp::ExplicitGroupSkinOverridePolicy::StrictStock1001;
    std::string huntMissionsFilename;
    std::string huntDinosaursFilename;
    std::size_t huntMissionsSssDiagnostics = 0u;
    std::size_t huntDinosaursSssDiagnostics = 0u;
    std::size_t huntZoneRegionCount = 0u;
    std::size_t huntZoneTerritoryCount = 0u;
    pp::HuntSpawnResult huntSpawnResult{};
    std::optional<pp::MissionSpec> huntMissionSpec;
    std::optional<pp::DinosaurScript> huntDinosaurs;
    std::optional<pp::ProjectileScript> huntProjectiles;
    std::size_t huntPlacementCount = 0u;
    std::size_t huntSkippedUnresolvedGround = 0u;
    std::size_t huntOrientationAppliedInstances = 0u;
    std::vector<std::optional<std::size_t>> huntSpawnToRawPlacementIndex;
    bool actorPlaybackEnabled = false;
    double initialAnimationTime = 0.0;
    pp::ActorPlaybackScene actorPlayback{};
    bool hasVegetationScatter = false;
    pp::VegetationPopulationResult vegetationPopulation{};
    std::int32_t vegetationTreeDensity = pp::kVegetationUiHighTreeDensity;
    std::size_t vegetationModelsInspected = 0u;
    std::size_t vegetationModelsWithNormalAnchor = 0u;
    std::size_t vegetationModelsExplicitClipToWater = 0u;
    std::size_t vegetationModelsTerrain1D4Height = 0u;
    std::size_t vegetationModelsWaterOrTerrain1E4Height = 0u;
    std::size_t vegetationRenderedObjects = 0u;
    std::size_t vegetationSkippedUnresolvedY = 0u;
    std::size_t vegetationInFrustumCount = 0u;
    std::size_t vegetationInFogRangeCount = 0u;
    std::size_t vegetationInVis10RangeCount = 0u;
    std::vector<RawZonePlacementEntry> rawPlacements;
    ResolvedZonePlacements resolved{};
    pp::PlacedModelScene scene{};
    pp::PlacedModelScene mergedDrawScene{};
    pp::PlacedModelVisibilityCache flyVisibilityCache{};
    pp::d3d11::PlacedModelGpuCache gpuCache;
    pp::d3d11::PlacedModelUploadStats uploadStats{};
    pp::d3d11::PlacedModelSubmitStats opaqueSubmitStats{};
    pp::d3d11::PlacedModelSubmitStats alphaSubmitStats{};
    std::vector<MissedSkinDiagnostic> missedSkins;
    std::vector<ExplicitSkinOverrideMissDiagnostic> explicitSkinOverrideMisses;
    std::vector<PlacedModelInstanceVisibility> instanceVisibility;
    PlacedModelReadbackVisibility readbackVisibility{};
};

struct ZoneSkyboxFaceGpu {
    pp::SkyFace face = pp::SkyFace::Front;
    std::string expectedFilename;
    std::string matchedFilename;
    std::string status = "missing";
    std::string source = "missing";
    bool ok = false;
    std::uint32_t stexWidth = 0u;
    std::uint32_t stexHeight = 0u;
    std::uint32_t stexDeclaredLevels = 0u;
    bool isExternalizedStub = false;
    pp::ExternalImageMatchStatus externalMatchStatus = pp::ExternalImageMatchStatus::NotApplicable;
    std::string externalRgbRelativePath;
    std::string externalMatchDetail;
    bool usedExternalImage = false;
    bool externalDecodeFallbackToStex = false;
    std::string fallbackReason;
    UploadedStxGpu gpu{};
};

struct ZoneSkyboxGpuState {
    bool attempted = false;
    std::string skyboxStem;
    std::string stemSource = "none";
    std::array<ZoneSkyboxFaceGpu, pp::kSkyFaceCount> faces{};
    std::size_t loadedFaceCount = 0u;
    std::size_t missingFaceCount = pp::kSkyFaceCount;
    std::size_t externalizedStubCount = 0u;
    std::size_t externalUploadedCount = 0u;
    std::size_t embeddedUploadedCount = 0u;
    std::size_t stexFallbackCount = 0u;
    std::size_t externalDecodeFallbackCount = 0u;
    bool usingTexturedSkybox = false;

    std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> srvArray() const noexcept {
        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> out{};
        for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
            if (faces[i].ok && faces[i].gpu.ok && faces[i].gpu.srv) {
                out[i] = faces[i].gpu.srv.get();
            }
        }
        return out;
    }
};

std::pair<std::string, const char*> resolveZoneSkyboxStem(
    const pp::ZoneMap& zoneMap,
    const ResolvedStockZoneFog& stockFog,
    FogViewMode effectiveFogView,
    std::optional<std::int32_t> explicitTodSeconds) {
    auto isSafeSkyboxStem = [](std::string_view stem) -> bool {
        if (stem.empty()) {
            return false;
        }
        try {
            (void)pp::makeStockSkyFaceFilename(stem, pp::SkyFace::Front);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };

    if (stockFog.resolved && isSafeSkyboxStem(stockFog.primarySkyboxStem)) {
        return {stockFog.primarySkyboxStem, "stock_tod_primary"};
    }

    auto stemStartsWithCi = [](std::string_view stem, std::string_view prefix) noexcept -> bool {
        if (stem.size() < prefix.size()) {
            return false;
        }
        for (std::size_t i = 0u; i < prefix.size(); ++i) {
            if (asciiLower(stem[i]) != asciiLower(prefix[i])) {
                return false;
            }
        }
        return true;
    };

    try {
        const std::vector<pp::StockTodSlotSpec> todSlots = pp::parseZoneTodSlots(zoneMap);
        if (!todSlots.empty()) {
            const std::int32_t targetTodSec = explicitTodSeconds.has_value()
                ? *explicitTodSeconds
                : (isDawnFogView(effectiveFogView)
                       ? kStockOfflineDawnTargetSeconds
                       : kStockOfflineCaptureTodSeconds);
            const pp::StockTodSelection sel = pp::selectStockTodSlots(todSlots, targetTodSec);
            if (sel.primarySlot < todSlots.size()) {
                const std::optional<std::string> stripped =
                    pp::stripStockSkyBackgroundExtension(todSlots[sel.primarySlot].backgroundFile);
                if (stripped.has_value() && isSafeSkyboxStem(*stripped)) {
                    return {*stripped, "zone_tod_slot_parsed"};
                }
            }
            for (const pp::StockTodSlotSpec& slot : todSlots) {
                const std::optional<std::string> stripped =
                    pp::stripStockSkyBackgroundExtension(slot.backgroundFile);
                if (stripped.has_value() && isSafeSkyboxStem(*stripped) &&
                    stemStartsWithCi(*stripped, "day")) {
                    return {*stripped, "zone_day_slot_parsed"};
                }
            }
            const std::optional<std::string> firstStripped =
                pp::stripStockSkyBackgroundExtension(todSlots[0].backgroundFile);
            if (firstStripped.has_value() && isSafeSkyboxStem(*firstStripped)) {
                return {*firstStripped, "zone_slot00_parsed"};
            }
        }
    } catch (const std::exception&) {
        // Fall through to direct MapBackground00 tag inspection.
    }

    for (const auto& tag : zoneMap.header.tags) {
        if (tag.first == "MapBackground00") {
            const std::optional<std::string> stripped =
                pp::stripStockSkyBackgroundExtension(tag.second);
            if (stripped.has_value() && isSafeSkyboxStem(*stripped)) {
                return {*stripped, "zone_mapbackground00_parsed"};
            }
        }
    }

    return {{}, "none"};
}

ZoneSkyboxGpuState loadZoneSkyboxGpu(ID3D11Device* device,
                                     const pp::ZoneMap& zoneMap,
                                     const pp::Catalog& catalog,
                                     const StxCorpus& corpus,
                                     const pp::ExternalImageCorpus* externalImages,
                                     const ResolvedStockZoneFog& stockFog,
                                     FogViewMode effectiveFogView,
                                     std::optional<std::int32_t> explicitTodSeconds) {
    ZoneSkyboxGpuState state{};
    state.attempted = true;
    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        state.faces[i].face = pp::kStockSkyLoadOrder[i];
    }

    if (!device) {
        for (auto& faceOut : state.faces) {
            faceOut.fallbackReason = "missing D3D11 device";
        }
        return state;
    }

    const auto [stem, source] =
        resolveZoneSkyboxStem(zoneMap, stockFog, effectiveFogView, explicitTodSeconds);
    state.skyboxStem = stem;
    state.stemSource = source;
    if (stem.empty()) {
        for (auto& faceOut : state.faces) {
            faceOut.fallbackReason = "no skybox stem resolved";
        }
        return state;
    }

    const std::string lowerStem = toLowerAscii(stem);

    // Index Dino.cat SkyTextures children parsed via sky_faces.hpp for the selected stem.
    std::array<std::vector<std::string>, pp::kSkyFaceCount> catRefsByFace{};
    for (const auto& kv : catalog.records) {
        const pp::CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 24u || rec.strings.size() < 2u ||
            !isValidCatalogText(rec.strings[0]) || !isValidCatalogText(rec.strings[1]) ||
            toLowerAscii(rec.strings[0]) != "skytextures" ||
            toLowerAscii(rec.strings[1]) != lowerStem) {
            continue;
        }
        for (pp::CatalogId childId : rec.children) {
            const auto childIt = catalog.records.find(childId);
            if (childIt == catalog.records.end() ||
                childIt->second.className != "STextureData") {
                continue;
            }
            for (const std::string& s : childIt->second.strings) {
                if (s.empty() || !isValidCatalogText(s)) {
                    continue;
                }
                const std::optional<pp::ParsedSkyFaceFilename> parsed =
                    pp::parseStockSkyFaceName(s);
                if (parsed.has_value() && parsed->normalizedStem == lowerStem) {
                    catRefsByFace[pp::skyFaceIndex(parsed->face)].push_back(s);
                }
            }
        }
    }

    // Index enumerated flat STX files parsed via sky_faces.hpp (handles staged numeric prefixes).
    std::array<std::vector<std::size_t>, pp::kSkyFaceCount> corpusMatchesByFace{};
    for (std::size_t ei = 0u; ei < corpus.entries.size(); ++ei) {
        const std::optional<pp::ParsedSkyFaceFilename> parsed =
            pp::parseStockSkyFaceName(corpus.entries[ei].filename);
        if (parsed.has_value() && parsed->normalizedStem == lowerStem) {
            corpusMatchesByFace[pp::skyFaceIndex(parsed->face)].push_back(ei);
        }
    }

    auto verifyCorpusEntryFace = [&](std::uint32_t assetId,
                                     pp::SkyFace expectedFace) -> const StxCorpusEntry* {
        const auto entryIt = corpus.idToEntry.find(assetId);
        if (entryIt == corpus.idToEntry.end()) {
            return nullptr;
        }
        const StxCorpusEntry& entry = corpus.entries[entryIt->second];
        const std::optional<pp::ParsedSkyFaceFilename> parsed =
            pp::parseStockSkyFaceName(entry.filename);
        if (!parsed.has_value() ||
            parsed->normalizedStem != lowerStem ||
            parsed->face != expectedFace) {
            return nullptr;
        }
        return &entry;
    };

#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
    std::optional<pp::WicImageDecoderSession> wicSession;
#endif

    for (std::size_t faceIdx = 0u; faceIdx < pp::kSkyFaceCount; ++faceIdx) {
        const pp::SkyFace face = pp::kStockSkyLoadOrder[faceIdx];
        ZoneSkyboxFaceGpu& faceOut = state.faces[faceIdx];
        faceOut.face = face;
        try {
            faceOut.expectedFilename = pp::makeStockSkyFaceFilename(stem, face);
        } catch (const std::exception&) {
            faceOut.status = "invalid_name";
            faceOut.source = "invalid_name";
            faceOut.fallbackReason = "invalid skybox face filename";
            continue;
        }

        const StxCorpusEntry* matchedEntry = nullptr;
        std::string matchedCatRefHint;
        bool sawAmbiguous = false;

        for (const std::string& childStr : catRefsByFace[faceIdx]) {
            const StxCandidateResult cand = resolveStxCandidate(corpus.index, childStr);
            if (cand.status == StxCandidateStatus::Resolved && cand.assetId.has_value()) {
                matchedEntry = verifyCorpusEntryFace(*cand.assetId, face);
                if (matchedEntry != nullptr) {
                    matchedCatRefHint = childStr;
                    break;
                }
            } else if (cand.status == StxCandidateStatus::Ambiguous) {
                sawAmbiguous = true;
            }
        }

        if (matchedEntry == nullptr) {
            const StxCandidateResult direct =
                resolveStxCandidate(corpus.index, faceOut.expectedFilename);
            if (direct.status == StxCandidateStatus::Resolved && direct.assetId.has_value()) {
                matchedEntry = verifyCorpusEntryFace(*direct.assetId, face);
            } else if (direct.status == StxCandidateStatus::Ambiguous) {
                sawAmbiguous = true;
            }
        }

        if (matchedEntry == nullptr) {
            const auto& matches = corpusMatchesByFace[faceIdx];
            if (matches.size() == 1u) {
                matchedEntry = &corpus.entries[matches[0]];
            } else if (matches.size() > 1u) {
                sawAmbiguous = true;
            }
        }

        if (matchedEntry == nullptr) {
            faceOut.status = sawAmbiguous ? "ambiguous" : "missing";
            faceOut.source = faceOut.status;
            faceOut.fallbackReason = sawAmbiguous
                ? "ambiguous skybox STEX match in corpus"
                : "skybox STEX not found in corpus";
            continue;
        }

        faceOut.matchedFilename = matchedEntry->filename;

        std::string rawRefHint = matchedCatRefHint;
        if (rawRefHint.find_first_of("/\\") == std::string::npos) {
            for (const std::string& ref : catRefsByFace[faceIdx]) {
                if (ref.find_first_of("/\\") != std::string::npos) {
                    rawRefHint = ref;
                    break;
                }
            }
        }
        if (rawRefHint.empty() && !catRefsByFace[faceIdx].empty()) {
            rawRefHint = catRefsByFace[faceIdx].front();
        }

        std::optional<pp::StexTexture> stex;
        try {
            pp::Reader reader(matchedEntry->filePath);
            stex.emplace(reader);
        } catch (const std::exception& ex) {
            faceOut.ok = false;
            faceOut.status = "upload_failed";
            faceOut.source = "upload_failed";
            faceOut.gpu.errorDetail = ex.what();
            faceOut.fallbackReason = faceOut.gpu.errorDetail;
            continue;
        }

        const pp::StexMaterialMetadata meta = pp::inspectStexMaterialMetadata(*stex, false);
        faceOut.stexWidth = meta.width;
        faceOut.stexHeight = meta.height;
        faceOut.stexDeclaredLevels = meta.declaredLevels;
        faceOut.isExternalizedStub = meta.is4x4ExternalizedStub;
        faceOut.gpu.formatString = meta.formatString;
        if (faceOut.isExternalizedStub) {
            ++state.externalizedStubCount;
        }

        pp::ExternalImageMatchResult extMatch{};
        if (meta.is4x4ExternalizedStub) {
            if (externalImages == nullptr) {
                extMatch.status = pp::ExternalImageMatchStatus::NoImageRoot;
                extMatch.detail = "4x4 Externalized STEX without --images root";
            } else {
                const std::string_view corroboratedRgbHint =
                    pp::corroborateExternRgbHintWithSiblingStex(
                        *externalImages,
                        corpus,
                        matchedEntry->assetId,
                        matchedEntry->filePath,
                        matchedEntry->indexLabel,
                        stex->rawBytes,
                        meta.externRgbMip0TagValue);
                // Skybox faces are opaque self-lit RGB textures (PSBoundarySkybox ignores alpha).
                extMatch = pp::resolveExternalImagesForStex(
                    *externalImages,
                    matchedEntry->indexLabel,
                    false,
                    false,
                    rawRefHint,
                    meta.externAlphaMip0TagValue,
                    corroboratedRgbHint);
                if (extMatch.status == pp::ExternalImageMatchStatus::AmbiguousRgb) {
                    for (const std::string& ref : catRefsByFace[faceIdx]) {
                        if (ref == rawRefHint || ref.find_first_of("/\\") == std::string::npos) {
                            continue;
                        }
                        const pp::ExternalImageMatchResult retryMatch =
                            pp::resolveExternalImagesForStex(
                                *externalImages,
                                matchedEntry->indexLabel,
                                false,
                                false,
                                ref,
                                meta.externAlphaMip0TagValue,
                                corroboratedRgbHint);
                        if (retryMatch.bound()) {
                            extMatch = retryMatch;
                            break;
                        }
                    }
                }
            }
        } else {
            extMatch.status = pp::ExternalImageMatchStatus::NotApplicable;
        }

        faceOut.externalMatchStatus = extMatch.status;
        faceOut.externalRgbRelativePath = extMatch.rgbRelativePath;
        faceOut.externalMatchDetail = extMatch.detail;

        bool uploadedExternal = false;
        if (extMatch.bound() && !extMatch.rgbPath.empty()) {
#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
            if (!wicSession.has_value()) {
                wicSession.emplace();
            }
            if (!wicSession->ok()) {
                faceOut.externalDecodeFallbackToStex = true;
                faceOut.fallbackReason = wicSession->error().empty()
                    ? std::string("WIC decoder session initialization failed")
                    : wicSession->error();
            } else {
                pp::ExternalMipGenOptions mipOpts{};
                mipOpts.hasAlpha = false;
                mipOpts.preserveCutoutCoverage = false;

                pp::TextureUploadPlan extPlan{};
                std::string extErr;
                if (pp::tryBuildExternalImageUploadPlanWic(
                        extMatch.rgbPath,
                        nullptr,
                        mipOpts,
                        extPlan,
                        &extErr,
                        wicSession->factory())) {
                    // Skybox face textures are self-lit (TXT-RSFog="No"): never apply terrain fog-view lift.
                    ComRef<ID3D11ShaderResourceView> extSrv;
                    const HRESULT hr = pp::d3d11::createTexture2DSrv(device, extPlan, extSrv);
                    if (SUCCEEDED(hr) && extSrv) {
                        faceOut.gpu.ok = true;
                        faceOut.gpu.srv = std::move(extSrv);
                        faceOut.gpu.usedBaseOnlyFallback = false;
                        faceOut.gpu.width = extPlan.width;
                        faceOut.gpu.height = extPlan.height;
                        faceOut.gpu.mipCount = static_cast<std::uint32_t>(extPlan.levels.size());
                        faceOut.usedExternalImage = true;
                        uploadedExternal = true;
                    } else {
                        faceOut.externalDecodeFallbackToStex = true;
                        faceOut.fallbackReason = "D3D11 external skybox texture creation failed";
                    }
                } else {
                    faceOut.externalDecodeFallbackToStex = true;
                    faceOut.fallbackReason = extErr.empty()
                        ? std::string("external JPEG decode failed")
                        : std::move(extErr);
                }
            }
#else
            faceOut.externalDecodeFallbackToStex = true;
            faceOut.fallbackReason = "WIC external JPEG decoding unavailable";
#endif
        }

        if (!uploadedExternal) {
            // Skybox face textures are self-lit (TXT-RSFog="No"): never apply terrain fog-view lift.
            faceOut.gpu = uploadParsedStxGpu(device, *stex, false);
            if (faceOut.isExternalizedStub && faceOut.fallbackReason.empty()) {
                faceOut.fallbackReason = !faceOut.externalMatchDetail.empty()
                    ? faceOut.externalMatchDetail
                    : std::string(pp::externalImageMatchStatusLabel(faceOut.externalMatchStatus));
            }
        }

        if (faceOut.externalDecodeFallbackToStex) {
            ++state.externalDecodeFallbackCount;
        }

        if (faceOut.gpu.ok && faceOut.gpu.srv) {
            faceOut.ok = true;
            faceOut.status = "loaded";
            if (faceOut.usedExternalImage) {
                faceOut.source = "external_rgb_only";
                ++state.externalUploadedCount;
            } else if (faceOut.isExternalizedStub) {
                faceOut.source = "stex_fallback";
                ++state.stexFallbackCount;
            } else {
                faceOut.source = "stex_embedded";
                ++state.embeddedUploadedCount;
            }
            ++state.loadedFaceCount;
        } else {
            faceOut.ok = false;
            faceOut.status = "upload_failed";
            faceOut.source = "upload_failed";
            if (faceOut.fallbackReason.empty() && !faceOut.gpu.errorDetail.empty()) {
                faceOut.fallbackReason = faceOut.gpu.errorDetail;
            }
        }
    }

    state.missingFaceCount = pp::kSkyFaceCount - state.loadedFaceCount;
    state.usingTexturedSkybox = (state.loadedFaceCount > 0u);
    return state;
}

void printZoneSkyboxFaceLogs(std::ostream& os, const ZoneSkyboxGpuState& zoneSkybox) {
    for (std::size_t fi = 0u; fi < pp::kSkyFaceCount; ++fi) {
        const ZoneSkyboxFaceGpu& f = zoneSkybox.faces[fi];
        const bool isFallback = (!f.ok || f.source == "stex_fallback");
        os << "skybox_face[" << fi << "]"
           << " face=" << pp::skyFaceName(f.face)
           << " status=" << f.status
           << " expected=\"" << f.expectedFilename << "\"";
        if (!f.matchedFilename.empty()) {
            os << " stx=\"" << f.matchedFilename << "\"";
        }
        if (f.stexWidth > 0u && f.stexHeight > 0u) {
            os << " stex_size=" << f.stexWidth << "x" << f.stexHeight
               << " stex_mips=" << f.stexDeclaredLevels;
        }
        os << " externalized_stub=" << (f.isExternalizedStub ? 1 : 0)
           << " external_status="
           << pp::externalImageMatchStatusLabel(f.externalMatchStatus)
           << " source=" << f.source
           << " fallback=" << (isFallback ? 1 : 0);
        if (f.ok && f.gpu.ok) {
            os << " gpu_size=" << f.gpu.width << "x" << f.gpu.height
               << " gpu_mips=" << f.gpu.mipCount
               << " mip_mode=" << (f.gpu.usedBaseOnlyFallback ? "base_only" : "declared");
        }
        if (!f.externalRgbRelativePath.empty()) {
            os << " rgb_jpg=\"" << f.externalRgbRelativePath << "\"";
        }
        if (!f.fallbackReason.empty()) {
            os << " fallback_reason=\"" << f.fallbackReason << "\"";
        } else if (!f.externalMatchDetail.empty()) {
            os << " detail=\"" << f.externalMatchDetail << "\"";
        }
        os << "\n";
    }
}

HRESULT submitZoneSkyPass(pp::d3d11::ProductionD3D11Submitter& renderer,
                          const pp::d3d11::OffscreenPassTarget& target,
                          const ZoneSkyboxGpuState& skybox,
                          const pp::Point& lookDirection,
                          const pp::Point& upHint,
                          float fallbackPitchRadians,
                          float verticalFovRadians,
                          float aspectRatio) noexcept {
    if (skybox.usingTexturedSkybox) {
        const std::optional<pp::SkyCameraBasis> skyBasis = pp::makeSkyCameraBasis(
            pp::SkyVec3{lookDirection.x, lookDirection.y, lookDirection.z},
            pp::SkyVec3{upHint.x, upHint.y, upHint.z});
        if (skyBasis.has_value()) {
            pp::d3d11::BoundarySkyboxParams skyboxParams{};
            skyboxParams.faceSrvs = skybox.srvArray();
            skyboxParams.cameraBasis = *skyBasis;
            skyboxParams.verticalFovRadians = verticalFovRadians;
            skyboxParams.aspectRatio = aspectRatio;
            skyboxParams.fallbackZenith = kIllustrativeSkyZenith;
            skyboxParams.uvBounds = pp::kSkyUvUnit;
            return renderer.drawBoundarySkybox(target, skyboxParams);
        }
    }
    return renderer.drawBoundarySky(
        target, kIllustrativeSkyZenith, fallbackPitchRadians, verticalFovRadians);
}

struct FlyDepthTargets {
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    bool hasWaterSnapshot = false;
    ComRef<ID3D11Texture2D> depthTex;
    ComRef<ID3D11DepthStencilView> dsv;
    ComRef<ID3D11Texture2D> waterDepthSnapshotTex;
    ComRef<ID3D11ShaderResourceView> waterDepthSnapshotSrv;

    HRESULT ensure(ID3D11Device* device,
                   std::uint32_t targetWidth,
                   std::uint32_t targetHeight,
                   bool needWaterSnapshot) noexcept {
        if (!device || targetWidth == 0u || targetHeight == 0u) {
            return E_INVALIDARG;
        }
        if (depthTex && dsv &&
            width == targetWidth && height == targetHeight &&
            (!needWaterSnapshot || (hasWaterSnapshot && waterDepthSnapshotTex && waterDepthSnapshotSrv))) {
            return S_OK;
        }

        D3D11_TEXTURE2D_DESC depthDesc{};
        depthDesc.Width = targetWidth;
        depthDesc.Height = targetHeight;
        depthDesc.MipLevels = 1u;
        depthDesc.ArraySize = 1u;
        depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depthDesc.SampleDesc.Count = 1u;
        depthDesc.SampleDesc.Quality = 0u;
        depthDesc.Usage = D3D11_USAGE_DEFAULT;
        depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

        ComRef<ID3D11Texture2D> nextDepthTex;
        HRESULT hr = device->CreateTexture2D(&depthDesc, nullptr, nextDepthTex.put());
        if (FAILED(hr) || !nextDepthTex) {
            return FAILED(hr) ? hr : E_FAIL;
        }

        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        dsvDesc.Flags = 0u;
        dsvDesc.Texture2D.MipSlice = 0u;

        ComRef<ID3D11DepthStencilView> nextDsv;
        hr = device->CreateDepthStencilView(nextDepthTex.get(), &dsvDesc, nextDsv.put());
        if (FAILED(hr) || !nextDsv) {
            return FAILED(hr) ? hr : E_FAIL;
        }

        ComRef<ID3D11Texture2D> nextWaterTex;
        ComRef<ID3D11ShaderResourceView> nextWaterSrv;
        if (needWaterSnapshot) {
            D3D11_TEXTURE2D_DESC waterDepthDesc = depthDesc;
            waterDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            waterDepthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

            hr = device->CreateTexture2D(&waterDepthDesc, nullptr, nextWaterTex.put());
            if (FAILED(hr) || !nextWaterTex) {
                return FAILED(hr) ? hr : E_FAIL;
            }

            D3D11_SHADER_RESOURCE_VIEW_DESC waterDepthSrvDesc{};
            waterDepthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            waterDepthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            waterDepthSrvDesc.Texture2D.MostDetailedMip = 0u;
            waterDepthSrvDesc.Texture2D.MipLevels = 1u;

            hr = device->CreateShaderResourceView(
                nextWaterTex.get(), &waterDepthSrvDesc, nextWaterSrv.put());
            if (FAILED(hr) || !nextWaterSrv) {
                return FAILED(hr) ? hr : E_FAIL;
            }
        }

        depthTex = std::move(nextDepthTex);
        dsv = std::move(nextDsv);
        waterDepthSnapshotTex = std::move(nextWaterTex);
        waterDepthSnapshotSrv = std::move(nextWaterSrv);
        width = targetWidth;
        height = targetHeight;
        hasWaterSnapshot = needWaterSnapshot;
        return S_OK;
    }
};

} // namespace

int main(int argc, char** argv) {
    try {
        CliOptions opts{};
        if (!parseCli(argc, argv, opts)) {
            printUsage(argc > 0 ? argv[0] : "PreyZoneCapture");
            return 1;
        }

        std::error_code ec;
        pp::require(fs::exists(opts.zonePath, ec) && !ec && fs::is_regular_file(opts.zonePath, ec),
                    "zone file not found");
        pp::require(fs::exists(opts.catalogPath, ec) && !ec && fs::is_regular_file(opts.catalogPath, ec),
                    "catalog file not found");

        // 1. Parse zone, catalog, and enumerate flat STX directory.
        pp::Reader zoneReader(opts.zonePath);
        pp::ZoneMap zoneMap(zoneReader);

        pp::Reader catalogReader(opts.catalogPath);
        pp::Catalog catalog(catalogReader);

        const StxCorpus corpus = scanFlatStxFolder(opts.stxDir);
        const ScopedStxCorpus scopedCorpus = opts.scopePath.has_value()
            ? loadScopedStxCorpus(*opts.scopePath, corpus)
            : ScopedStxCorpus{};
        std::optional<pp::ExternalImageCorpus> externalImages;
        if (opts.imagesDir.has_value()) {
            externalImages = pp::scanExternalImageFolder(*opts.imagesDir);
        }

        std::size_t textureDataChildren = 0u;
        const std::vector<Kind24Item> kind24Items =
            extractKind24Items(catalog, corpus.index, scopedCorpus, textureDataChildren);
        std::size_t kind24WithStx = 0u;
        std::size_t kind24ScopedStx = 0u;
        for (const auto& item : kind24Items) {
            if (item.resolvedAssetId.has_value()) {
                ++kind24WithStx;
            } else if (item.scopedAssetId.has_value()) {
                ++kind24ScopedStx;
            }
        }

        std::vector<SlotResolution> slots = resolveZoneTextures(zoneMap, corpus, kind24Items);

        std::optional<PlacedModelsPipelineState> placedModels;
        if (opts.modelsDir.has_value()) {
            placedModels.emplace();
            placedModels->modelCorpus = pp::scanFlatSsmFolder(*opts.modelsDir);
            placedModels->catalogModelTable =
                buildCatalogModelResolutionTable(catalog, placedModels->modelCorpus);

            // Decode authored Section 5 placements with verified actor+0x1C uniform scale from
            // tail29[0..3] (core/vegetation.hpp) and authored Section 5 dinosaur trophies
            // (core/dino_placements.hpp; 18 on trophy_gallery.ZON, 0 on hunt zones).
            placedModels->section5Decode =
                pp::decodeVerifiedSection5Placements(zoneMap, zoneReader, &catalog, false);
            placedModels->section5PlacementCount = placedModels->section5Decode.placements.size();
            placedModels->rawPlacements.reserve(placedModels->section5PlacementCount);
            for (const pp::ZonePlacement& p : placedModels->section5Decode.placements) {
                placedModels->rawPlacements.push_back(RawZonePlacementEntry{
                    PlacementSource::Section5,
                    pp::toPlacedModelSpec(p),
                    std::nullopt,
                });
            }

            // Explicit opt-in deterministic frame-zero hunt dinosaur spawning via core/hunt.hpp
            // (--scripts <dir> --mission <MissionNN> --seed <uint32> [--need <1..N>]).
            // Validates that the requested mission targets the loaded hunt zone and emits actual
            // frame-zero spawns with per-group female skin overrides via placed_models.hpp
            // multi-group API (no invented placements when omitted or when a species is skipped).
            if (opts.scriptsDir.has_value() && opts.missionName.has_value() &&
                opts.huntSeed.has_value()) {
                const HuntScriptsData scripts = loadHuntScriptsFromDir(*opts.scriptsDir);
                const pp::MissionSpec* missionSpec = scripts.missions.findMission(*opts.missionName);
                if (missionSpec == nullptr) {
                    throw std::runtime_error(
                        "unknown mission '" + *opts.missionName + "' in " +
                        scripts.missionsFilename);
                }

                const std::string missionObjectLower = toLowerAscii(missionSpec->objectName);
                if (missionObjectLower == "mission" || missionObjectLower == "randommission") {
                    throw std::runtime_error(
                        "mission '" + missionSpec->objectName +
                        "' is a non-playable base template object");
                }
                if (missionSpec->usesNeedGroups()) {
                    if (missionSpec->needGroups.empty()) {
                        throw std::runtime_error(
                            "mission '" + missionSpec->objectName +
                            "' defines no playable need groups");
                    }
                    if (!opts.huntNeedIndex.has_value()) {
                        throw std::runtime_error(
                            "mission '" + missionSpec->objectName +
                            "' requires an explicit --need <1.." +
                            std::to_string(missionSpec->needGroups.size()) + ">");
                    }
                    if (*opts.huntNeedIndex < 1 ||
                        *opts.huntNeedIndex > static_cast<int>(missionSpec->needGroups.size())) {
                        throw std::runtime_error(
                            "mission '" + missionSpec->objectName +
                            "' --need " + std::to_string(*opts.huntNeedIndex) +
                            " is out of range 1.." +
                            std::to_string(missionSpec->needGroups.size()));
                    }
                    if (missionSpec->needGroups[static_cast<std::size_t>(*opts.huntNeedIndex - 1)]
                            .triggers.empty()) {
                        throw std::runtime_error(
                            "mission '" + missionSpec->objectName +
                            "' need " + std::to_string(*opts.huntNeedIndex) +
                            " defines no playable triggers");
                    }
                } else {
                    if (opts.huntNeedIndex.has_value()) {
                        throw std::runtime_error(
                            "non-random mission '" + missionSpec->objectName +
                            "' does not accept --need");
                    }
                    if (missionSpec->triggers.empty()) {
                        throw std::runtime_error(
                            "mission '" + missionSpec->objectName +
                            "' defines no playable triggers");
                    }
                }

                const std::optional<std::string> expectedZoneLower =
                    pp::detail::placed_models::extractSafeLowerBasename(missionSpec->mapName);
                if (!expectedZoneLower.has_value() ||
                    !endsWithAscii(*expectedZoneLower, ".zon")) {
                    throw std::runtime_error(
                        "mission '" + missionSpec->objectName +
                        "' has missing or invalid mapname");
                }

                const std::string actualZoneFilename = opts.zonePath.filename().string();
                const std::string actualZoneLower = toLowerAscii(actualZoneFilename);
                const std::string actualZoneUnprefixed = hasFourDigitPrefix(actualZoneFilename)
                    ? toLowerAscii(actualZoneFilename.substr(5u))
                    : actualZoneLower;
                if (actualZoneLower != *expectedZoneLower &&
                    actualZoneUnprefixed != *expectedZoneLower) {
                    throw std::runtime_error(
                        "zone mismatch: mission '" + missionSpec->objectName +
                        "' targets '" + missionSpec->mapName +
                        "' but input zone is '" + actualZoneFilename + "'");
                }
                pp::require(zoneMap.header.width >= 2u && zoneMap.header.height >= 2u &&
                                std::isfinite(zoneMap.header.scale) && zoneMap.header.scale > 0.f,
                            "hunt zone has invalid map dimensions or tile scale");
                pp::require(!zoneMap.regions.empty(),
                            "hunt zone contains no Section 10 regions");

                const std::vector<pp::HuntRegion> decodedRegions = pp::decodeHuntRegions(zoneMap);
                std::size_t territoryRegionCount = 0u;
                for (const pp::HuntRegion& reg : decodedRegions) {
                    if (reg.kind == pp::HuntRegionKind::Territory) {
                        ++territoryRegionCount;
                    }
                }

                pp::HuntSpawnOptions huntOpts{};
                huntOpts.catalog = &catalog;
                huntOpts.needIndex = opts.huntNeedIndex;
                // Verified Primal Prey 1.0.0.1 SDinosaur placement (0044DF01 -> 00403C99(pos, 0)
                // -> 004E84A0 -> 00403EEF): viewer-only dinosaur support uses slot-0 highest
                // AllBits 0x04 ((code & 0x04) == 0x04) strictly below ray origin (incl. 0x07
                // and 0x26), else slot-1 water 0x43, else highest any, preserving XZ and
                // leaving HuntSpawnOptions' legacy default and terrain audit unchanged.
                huntOpts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;
                pp::require(std::isfinite(huntOpts.flightHeightThreshold) &&
                                std::isfinite(huntOpts.flyerCeilingSlack),
                            "hunt spawn options require finite flightHeightThreshold and flyerCeilingSlack");

                placedModels->huntGroundSurfacePolicy = huntOpts.groundSurfacePolicy;
                placedModels->huntSpawnResult = pp::spawnHuntDinosaurs(
                    scripts.missions,
                    scripts.dinosaurs,
                    zoneMap,
                    *opts.missionName,
                    *opts.huntSeed,
                    huntOpts);
                placedModels->hasHuntSpawns = true;
                placedModels->huntMissionSpec = *missionSpec;
                placedModels->huntDinosaurs = scripts.dinosaurs;
                placedModels->huntProjectiles = scripts.projectiles;
                placedModels->huntMissionsFilename = scripts.missionsFilename;
                placedModels->huntDinosaursFilename = scripts.dinosaursFilename;
                placedModels->huntMissionsSssDiagnostics = scripts.missions.diagnostics.size();
                placedModels->huntDinosaursSssDiagnostics = scripts.dinosaurs.diagnostics.size();
                placedModels->huntZoneRegionCount = decodedRegions.size();
                placedModels->huntZoneTerritoryCount = territoryRegionCount;
                placedModels->huntSpawnToRawPlacementIndex.assign(
                    placedModels->huntSpawnResult.spawns.size(), std::nullopt);

                placedModels->rawPlacements.reserve(
                    placedModels->rawPlacements.size() +
                    placedModels->huntSpawnResult.spawns.size());
                for (std::size_t hi = 0u; hi < placedModels->huntSpawnResult.spawns.size(); ++hi) {
                    const pp::HuntDinosaurSpawn& dino = placedModels->huntSpawnResult.spawns[hi];
                    if (!dino.hasResolvedGround) {
                        ++placedModels->huntSkippedUnresolvedGround;
                        continue;
                    }
                    pp::require(
                        std::isfinite(dino.pitchRadians) &&
                            std::isfinite(dino.yawRadians) &&
                            std::isfinite(dino.rollRadians),
                        "non-finite hunt spawn initial orientation");
                    pp::PlacedModelSpec spec{};
                    spec.model = dino.model;
                    spec.skin.clear();
                    spec.kind = "dinosaur";
                    spec.x = dino.x;
                    spec.y = dino.y;
                    spec.z = dino.z;
                    spec.yawRadians = dino.yawRadians;
                    // Static 1.0.0.1 binary evidence (not live-game/visual parity):
                    // [0x5ED758] initializes to 8.0f in .data (kHuntSsmBaseScaleStaticInit)
                    // but is overwritten once at zone load (0047AF77..0047AF86) from
                    // [SD3D6Parser+0xA4] = [0x5C2A18] = 16.0f (004812EA..004812FE ->
                    // 00513920) before actor loading (0047AF93 -> 0047820A).
                    // SActor::SetModel (0040B4E6 -> 00517930) sets SSMInst+0xB8 = 16.0f and
                    // Render_Tree3DObject (00501BA0..00501BB6) scales by
                    // (16.0f / anchorLen) * (Size / 100.0f); dividing out world scale 16.0f
                    // yields raw-.zon ratio kHuntRawScaleFactor = 16.0f / 16.0f = 1.0f.
                    // With modelUnitScale=1.f and applyNormalAnchorTransform=true, passing
                    // dino.scale * kHuntRawScaleFactor preserves identical visual scale while
                    // reflecting the stock 16/16 factor.
                    static_assert(
                        pp::kHuntSsmBaseScale == static_cast<float>(pp::kHuntWorldUnitScale),
                        "stock 1.0.0.1 runtime [0x5ED758] matches world scale 16.0f");
                    static_assert(
                        pp::kHuntRawScaleFactor == 1.0f,
                        "stock 1.0.0.1 dinosaur raw-.zon scale factor is 16/16 = 1.0f");
                    pp::require(
                        dino.ssmBaseScale == pp::kHuntSsmBaseScale,
                        "unexpected hunt spawn ssmBaseScale metadata");
                    spec.scale = dino.scale * pp::kHuntRawScaleFactor;
                    spec.groupSkinOverrides.reserve(dino.skinOverrides.size());
                    for (const pp::HuntSkinOverride& ov : dino.skinOverrides) {
                        spec.groupSkinOverrides.push_back(
                            pp::PlacedModelGroupSkinOverride{ov.groupName, ov.textureKey});
                    }

                    const std::size_t rawIdx = placedModels->rawPlacements.size();
                    placedModels->huntSpawnToRawPlacementIndex[hi] = rawIdx;
                    placedModels->rawPlacements.push_back(RawZonePlacementEntry{
                        PlacementSource::HuntFrame0,
                        std::move(spec),
                        hi,
                    });
                    ++placedModels->huntPlacementCount;
                }
            }

            // Decode and place authored Section 12/13 deterministic 3D SSM vegetation via
            // core/vegetation.hpp (verified against 1.0.0.1 traces 2297-x64-trace.out and
            // 2307-lake2121.out):
            //   - Scatter + RNG + scaleByte + yaw: 004F6B80..004F7645
            //   - Consolidated stock height query (VegetationHeightPolicy::Stock1001):
            //     models without an explicit "ClipToWater" SSM tag query 004E6C50 (highest
            //     faceCode == 0x07 terrain/lakebed, including authentic submerged lakebed
            //     trees/fronds with zero water-exclusion filtering); models with an explicit
            //     "ClipToWater" tag hit the 00518C50 by-value CString quirk at
            //     004F7214..004F7277 and query 004E84A0 (water 0x43 preferred, else terrain
            //     0x04, else highestAny). Outer-edge cells with no qualifying surface return
            //     hasResolvedY == false (y = 0.0f) and are skipped below.
            //   - 3D render dispatch (004FD5D0..004FDDB2 -> 00501660): passes normalizedScale =
            //     scaleByte / 255.0; Render_Tree3DObject computes (16.0 / anchorLength) *
            //     normalizedScale -> raw map scale normalizedScale / anchorLength. Since
            //     assemblePlacedModels with applyNormalAnchorTransform=true divides by
            //     anchorLength once, pass VegetationScaleMode::NormalizedRaw here.
            //   - Table-0 direct billboards (seaweed01/02) remain excluded from 3D SSM drawing.
            const bool hasSection13 = std::any_of(
                zoneMap.sections.begin(),
                zoneMap.sections.end(),
                [](const pp::ZoneMap::Section& sec) noexcept { return sec.type == 13u; });
            if (hasSection13) {
                std::unordered_map<std::string, pp::VegetationSsmMetadata> ssmMetaByLowerBasename;
                pp::VegetationPopulationOptions popOpts{};
                popOpts.gfxTreeDensity = placedModels->vegetationTreeDensity;
                popOpts.scaleMode = pp::VegetationScaleMode::NormalizedRaw;
                popOpts.evaluateLodFallback = false;
                popOpts.scatter.includeDirectBillboards = false;
                popOpts.scatter.useSsmBasenameAsModel = true;
                popOpts.scatter.heightPolicy = pp::VegetationHeightPolicy::Stock1001;
                popOpts.ssmMetadataByLowerBasename = &ssmMetaByLowerBasename;
                popOpts.catalog = &catalog;

                const std::vector<pp::VegetationModelLink> vegLinks =
                    pp::decodeZoneVegetationLinks(zoneMap);
                for (const auto& link : vegLinks) {
                    if (link.isDirectBillboard || link.ssmBasename.empty()) {
                        continue;
                    }
                    if (ssmMetaByLowerBasename.find(link.ssmBasename) !=
                        ssmMetaByLowerBasename.end()) {
                        continue;
                    }
                    const auto lookup = pp::detail::placed_models::resolveSsmInCorpus(
                        placedModels->modelCorpus, link.ssmBasename);
                    if (lookup.status == pp::detail::placed_models::CandidateStatus::Resolved &&
                        lookup.modelId.has_value()) {
                        const auto entryIt = placedModels->modelCorpus.idToEntry.find(*lookup.modelId);
                        if (entryIt != placedModels->modelCorpus.idToEntry.end()) {
                            try {
                                pp::Reader ssmReader(
                                    placedModels->modelCorpus.entries[entryIt->second].filePath);
                                pp::VegetationSsmMetadata meta =
                                    pp::inspectVegetationSsmModel(ssmReader);
                                ++placedModels->vegetationModelsInspected;
                                if (meta.anchorGroupIndex.has_value()) {
                                    ++placedModels->vegetationModelsWithNormalAnchor;
                                }
                                if (meta.hasExplicitClipToWaterTag) {
                                    ++placedModels->vegetationModelsExplicitClipToWater;
                                }
                                if (pp::ssmFloatsOnWaterStock1001(meta)) {
                                    ++placedModels->vegetationModelsWaterOrTerrain1E4Height;
                                } else {
                                    ++placedModels->vegetationModelsTerrain1D4Height;
                                }
                                ssmMetaByLowerBasename.emplace(link.ssmBasename, std::move(meta));
                            } catch (const std::exception&) {
                                // Leave absent -> Stock1001 defaults to false (004E6C50 terrain-only) per 004F7197.
                            }
                        }
                    }
                }

                placedModels->vegetationPopulation =
                    pp::resolveZoneVegetationPopulation(zoneMap, zoneReader, popOpts);
                placedModels->hasVegetationScatter = true;

                placedModels->rawPlacements.reserve(
                    placedModels->rawPlacements.size() +
                    placedModels->vegetationPopulation.instances.size());
                for (const auto& inst : placedModels->vegetationPopulation.instances) {
                    if (inst.activeIsDirectBillboard) {
                        continue;
                    }
                    if (!inst.transform.hasResolvedY) {
                        ++placedModels->vegetationSkippedUnresolvedY;
                        continue;
                    }
                    placedModels->rawPlacements.push_back(RawZonePlacementEntry{
                        PlacementSource::Section13Vegetation,
                        pp::toPlacedModelSpec(inst.placement),
                        std::nullopt,
                    });
                    ++placedModels->vegetationRenderedObjects;
                }
            }

            placedModels->resolved = resolveZonePlacementsViaCatalog(
                placedModels->rawPlacements,
                placedModels->modelCorpus,
                placedModels->catalogModelTable);
        }

        // 2. Create offscreen hardware D3D11 device and initialize renderer.
        ComRef<ID3D11Device> device;
        ComRef<ID3D11DeviceContext> context;
        D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_9_1;
        HRESULT hr = createHardwareD3D11Device(device, context, featureLevel);
        if (FAILED(hr) || !device || !context) {
            std::cerr << "Failed to create hardware D3D11 device (HRESULT 0x"
                      << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")\n";
            return 2;
        }

        pp::d3d11::ProductionD3D11Submitter renderer;
        hr = renderer.initialize(device.get(), context.get());
        if (FAILED(hr)) {
            std::cerr << "Failed to initialize D3D11Renderer (HRESULT 0x"
                      << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
            if (!renderer.lastError().empty()) {
                std::cerr << " " << renderer.lastError();
            }
            std::cerr << "\n";
            return 2;
        }

        ComRef<ID3D11ShaderResourceView> diagnosticSrv;
        hr = createWhiteDiagnosticSrv(device.get(), diagnosticSrv);
        if (FAILED(hr) || !diagnosticSrv) {
            std::cerr << "Failed to create diagnostic texture SRV\n";
            return 2;
        }

        // 3. Validate and upload uniquely resolved STEX textures.
        const bool isWalkAny = opts.walkMode || opts.walkSeconds.has_value();
        const bool isInteractiveViewer = opts.flyMode || opts.walkMode;
        const FogViewMode effectiveFogView =
            (opts.fogView != FogViewMode::None)
                ? opts.fogView
                : ((opts.flyMode || isWalkAny) ? FogViewMode::Interior : FogViewMode::None);
        const bool useFogView = (effectiveFogView != FogViewMode::None);
        std::unordered_map<std::uint32_t, UploadedStxGpu> uploadedByAssetId;
        std::size_t uploadedUniqueDeclaredMips = 0u;
        std::size_t uploadedUniqueBaseOnly = 0u;
        std::size_t uploadedUniqueFailed = 0u;

        for (auto& slot : slots) {
            if (!isResolvedKind(slot.kind) || !slot.assetId.has_value()) {
                continue;
            }
            const std::uint32_t assetId = *slot.assetId;
            auto it = uploadedByAssetId.find(assetId);
            if (it == uploadedByAssetId.end()) {
                const auto entryIt = corpus.idToEntry.find(assetId);
                UploadedStxGpu gpu{};
                if (entryIt != corpus.idToEntry.end()) {
                    gpu = loadAndUploadStx(device.get(), corpus.entries[entryIt->second].filePath, useFogView);
                } else {
                    gpu.errorDetail = "asset ID missing from STX corpus table";
                }
                if (gpu.ok) {
                    if (gpu.usedBaseOnlyFallback) {
                        ++uploadedUniqueBaseOnly;
                    } else {
                        ++uploadedUniqueDeclaredMips;
                    }
                } else {
                    ++uploadedUniqueFailed;
                }
                it = uploadedByAssetId.emplace(assetId, std::move(gpu)).first;
            }

            const UploadedStxGpu& gpu = it->second;
            if (gpu.ok) {
                slot.gpuBound = true;
                slot.usedBaseOnlyFallback = gpu.usedBaseOnlyFallback;
                slot.uploadedMipCount = gpu.mipCount;
                slot.stexFormat = gpu.formatString;
            } else {
                slot.kind = SlotResolutionKind::UnresolvedStxUploadFailed;
                slot.detail = gpu.errorDetail;
                slot.gpuBound = false;
                slot.resolvedViaScope = false;
            }
        }

        // 4. Compute terrain bounds, vertex normals, and camera (overview or opt-in boundary fog view).
        std::optional<pp::MeshBoundary> meshBoundary;
        std::vector<std::uint32_t> framingVisibleFaces;
        std::vector<pp::detail::mesh_boundary::ReconstructedWallFace> reconstructedWallFaces;
        std::vector<pp::detail::mesh_boundary::MeasuredOpenStrip> measuredOpenStrips;
        double reconstructedWeldTol = 0.0;
        bool usedStillBoundaryFallback = false;
        std::vector<bool> visibleFaceMask;
        std::vector<bool> framingVisibleFaceMask;
        std::size_t uniqueVisibleFaceCount = 0u;

        if (useFogView) {
            auto extractOutcome = pp::detail::mesh_boundary::tryExtractMeshBoundaryDetailed(zoneMap);
            if (extractOutcome.status == pp::detail::mesh_boundary::MeshBoundaryExtractStatus::Extracted) {
                auto& detailed = extractOutcome.detailed;
                std::vector<bool> confirmedWallMask(zoneMap.triangles.size(), true);
                for (std::uint32_t faceIdx : detailed.boundary.visibleFaces) {
                    if (faceIdx < confirmedWallMask.size()) {
                        confirmedWallMask[faceIdx] = false;
                    }
                }
                for (const auto& wf : detailed.wallFaces) {
                    if (wf.faceIndex < confirmedWallMask.size()) {
                        confirmedWallMask[wf.faceIndex] = true;
                    }
                }
                auto filtered = pp::detail::still_boundary::filterStillVisibleFaces(
                    zoneMap, detailed.boundary.polygon, &confirmedWallMask);
                std::cerr << "mesh_boundary_reconstructed method="
                          << pp::detail::mesh_boundary::boundaryExtractionMethodLabel(detailed.method)
                          << " poly_verts=" << detailed.boundary.polygon.size()
                          << " wall_faces=" << detailed.wallFaces.size()
                          << " cand_wall=" << detailed.candidateWallFaces
                          << " wall_comps=" << detailed.wallComponentCount
                          << " visible=" << filtered.visibleFaces.size()
                          << " excl_wall=" << filtered.exclWall
                          << " excl_trans=" << filtered.exclTrans
                          << " kept_water=" << filtered.keptWater
                          << " overlap_water=" << filtered.overlapWater
                          << " excl_water=" << filtered.exclWater
                          << " overlap_mode=" << filtered.overlapMode << "\n";
                reconstructedWallFaces = std::move(detailed.wallFaces);
                reconstructedWeldTol = detailed.weldTol;
                meshBoundary = pp::MeshBoundary{
                    std::move(detailed.boundary.polygon),
                    std::move(filtered.visibleFaces),
                };
                framingVisibleFaces = std::move(filtered.framingVisibleFaces);
            } else if (extractOutcome.status ==
                       pp::detail::mesh_boundary::MeshBoundaryExtractStatus::MissingClosedLoop) {
                usedStillBoundaryFallback = true;
                reconstructedWallFaces = std::move(extractOutcome.measuredWallFaces);
                measuredOpenStrips = std::move(extractOutcome.measuredOpenStrips);
                reconstructedWeldTol = extractOutcome.weldTol;
                std::cerr << "PreyZoneCapture warning: closed vertical mesh loop missing; "
                          << "using offline still-image boundary approximation (pp::estimateStillBoundary; "
                          << "not authentic game walls): "
                          << extractOutcome.errorMessage << "\n";
                auto stillEstimate =
                    pp::detail::still_boundary::estimateStillBoundaryFallbackWithFraming(zoneMap);
                meshBoundary = std::move(stillEstimate.boundary);
                framingVisibleFaces = std::move(stillEstimate.framingVisibleFaces);
            } else {
                throw std::runtime_error(extractOutcome.errorMessage);
            }
            pp::require(meshBoundary->polygon.size() >= 3u,
                        "mesh boundary polygon has fewer than 3 vertices");
            pp::require(meshBoundary->polygon.size() <= pp::d3d11::kMaxBoundaryPolygonVertices,
                        "mesh boundary polygon exceeds renderer vertex limit");
            pp::require(!meshBoundary->visibleFaces.empty(),
                        "mesh boundary has no visible terrain faces");

            visibleFaceMask.assign(zoneMap.triangles.size(), false);
            for (std::uint32_t faceIdx : meshBoundary->visibleFaces) {
                pp::require(faceIdx < zoneMap.triangles.size(),
                            "mesh boundary visible face index out of range");
                if (!visibleFaceMask[faceIdx]) {
                    visibleFaceMask[faceIdx] = true;
                    ++uniqueVisibleFaceCount;
                }
            }
            // Keep camera/bounds/fog framing decoupled from centroid-exterior overlapping water
            // faces so preserving boundary-spanning water sheets never shifts camera or fog policy.
            framingVisibleFaceMask.assign(zoneMap.triangles.size(), false);
            for (std::uint32_t faceIdx : framingVisibleFaces) {
                pp::require(faceIdx < zoneMap.triangles.size(),
                            "mesh boundary framing face index out of range");
                framingVisibleFaceMask[faceIdx] = true;
            }
        }

        const std::vector<bool>* faceFilter = useFogView ? &visibleFaceMask : nullptr;
        const std::vector<bool>* framingFaceFilter = useFogView ? &framingVisibleFaceMask : nullptr;
        const TerrainBounds bounds = computeTerrainBounds(zoneMap, framingFaceFilter);
        pp::require(bounds.valid, "zone contains no valid terrain bounds");

        OverviewCamera camera{};
        std::optional<FogViewState> fogViewState;
        if (useFogView) {
            const StockTodPolicy todPolicy = isDawnFogView(effectiveFogView)
                ? StockTodPolicy::OfflineDawn
                : StockTodPolicy::OfflineNoon;
            const ResolvedStockZoneFog stockFog =
                resolveStockZoneFog(zoneMap, catalog, corpus, todPolicy, opts.fogSeconds);
            if (!stockFog.resolved) {
                std::cerr << "PreyZoneCapture warning: stock STEX/TOD fog unavailable ("
                          << stockFog.fallbackReason
                          << "); falling back to illustrative scale-relative fog\n";
            }
            std::optional<ResolvedStockZoneFog> noonCameraSelectionFog;
            if (effectiveFogView == FogViewMode::Dawn ||
                (opts.fogSeconds.has_value() && usesOpenWallSelection(effectiveFogView))) {
                noonCameraSelectionFog = resolveStockZoneFog(
                    zoneMap, catalog, corpus, StockTodPolicy::OfflineNoon);
            }
            fogViewState = buildFogViewSetup(
                effectiveFogView,
                zoneMap,
                *meshBoundary,
                visibleFaceMask,
                framingVisibleFaces,
                framingVisibleFaceMask,
                uniqueVisibleFaceCount,
                bounds,
                opts.width,
                opts.height,
                usedStillBoundaryFallback,
                reconstructedWallFaces.empty() ? nullptr : &reconstructedWallFaces,
                reconstructedWeldTol,
                measuredOpenStrips.empty() ? nullptr : &measuredOpenStrips,
                stockFog,
                noonCameraSelectionFog.has_value() ? &(*noonCameraSelectionFog) : nullptr,
                opts.fogRange.value_or(CustomFogRangeSpec{}),
                opts.fogInsetPercent,
                opts.pitchDeg,
                camera);
        } else {
            camera = buildOverviewCamera(bounds, opts.width, opts.height);
        }

        std::optional<pp::WalkRuntime> walkRuntime;
        std::optional<pp::XAudio2PlaybackBackend> audioBackend;
        std::optional<pp::FieldBridge> fieldBridge;
        const bool deferWalkDeterministicForField =
            opts.walkSeconds.has_value() &&
            placedModels.has_value() &&
            placedModels->hasHuntSpawns &&
            placedModels->huntPlacementCount > 0u;
        if (isWalkAny) {
            pp::require(fogViewState.has_value(),
                        "walk mode requires mandatory boundary fog state");
            // PLACEHOLDER: pending PrimalPrey.exe parity
            // Uses default WalkRuntimeConfig (WalkInputConfig, GroundWalkConfig,
            // WalkDeviceOptions); only --pitch-deg overrides initialPitchRadians.
            pp::WalkRuntimeConfig walkConfig{};
            if (opts.pitchDeg.has_value()) {
                walkConfig.initialPitchRadians = *opts.pitchDeg * kPi / 180.0;
            }
            walkRuntime.emplace(pp::WalkRuntime::create(zoneMap, walkConfig));
            const pp::ZoneWalkFrame activeWalkFrame =
                (opts.walkSeconds.has_value() && !deferWalkDeterministicForField)
                    ? walkRuntime->runDeterministicForward(*opts.walkSeconds)
                    : walkRuntime->currentFrame();
            applyWalkFrameToCameraAndFog(
                activeWalkFrame,
                opts.width,
                opts.height,
                opts.pitchDeg,
                *fogViewState,
                camera);
        }

        ZoneSkyboxGpuState zoneSkybox{};
        if (fogViewState.has_value()) {
            zoneSkybox = loadZoneSkyboxGpu(
                device.get(),
                zoneMap,
                catalog,
                corpus,
                externalImages.has_value() ? &(*externalImages) : nullptr,
                fogViewState->stockFog,
                effectiveFogView,
                opts.fogSeconds);
            if (zoneSkybox.missingFaceCount > 0u) {
                std::cerr << "PreyZoneCapture warning: skybox stem '" << zoneSkybox.skyboxStem
                          << "' loaded " << zoneSkybox.loadedFaceCount << "/" << pp::kSkyFaceCount
                          << " faces; preserving boundary sky fallback for missing face(s)\n";
            }
            if (zoneSkybox.externalDecodeFallbackCount > 0u) {
                std::cerr << "PreyZoneCapture warning: skybox stem '" << zoneSkybox.skyboxStem
                          << "' external JPEG decode/upload failed on "
                          << zoneSkybox.externalDecodeFallbackCount << "/" << pp::kSkyFaceCount
                          << " face(s); fell back to STEX\n";
            }
        }
        const std::vector<Vec3d> vertexNormals = computeSmoothUpwardNormals(zoneMap, faceFilter);

        // Inspect raw zone vertex color range for diagnostic logging.
        std::uint64_t rawColorSum = 0u;
        std::uint64_t rawColorSamples = 0u;
        std::uint8_t rawColorMin = 255u;
        std::uint8_t rawColorMax = 0u;
        std::size_t maxLayersPerFace = 0u;
        for (const auto& tri : zoneMap.triangles) {
            maxLayersPerFace = std::max(maxLayersPerFace, tri.layers.size());
            for (const auto& c : tri.colors) {
                for (std::uint8_t ch : c) {
                    rawColorSum += ch;
                    ++rawColorSamples;
                    rawColorMin = std::min(rawColorMin, ch);
                    rawColorMax = std::max(rawColorMax, ch);
                }
            }
        }

        // 5. Build terrain draw batches via PreyCore buildZoneScene.
        pp::DrawState baseState{};
        baseState.addressU = pp::AddressMode::Wrap;
        baseState.addressV = pp::AddressMode::Wrap;
        baseState.filter = pp::FilterMode::Linear;
        baseState.alpha = pp::AlphaMode::Opaque;
        baseState.alphaReference = 0.5f;
        baseState.depth = pp::DepthMode::ReadWrite;
        baseState.cull = pp::CullMode::None;
        baseState.frontCounterClockwise = false;
        baseState.colorOrder = pp::ColorChannelOrder::Rgb;
        baseState.vertexColor = pp::VertexColorMode::ModulateRgb;

        pp::DrawState overlayState = baseState;
        overlayState.alpha = pp::AlphaMode::AlphaBlend;
        overlayState.depth = pp::DepthMode::ReadOnly;
        overlayState.vertexColor = pp::VertexColorMode::ModulateRgba;

        pp::ZoneSceneOptions sceneOpts{};
        sceneOpts.world = pp::identityMatrix();
        sceneOpts.viewProjection = camera.matrices.viewProjection;
        sceneOpts.fog = fogViewState.has_value() ? fogViewState->viewFog.fog : pp::FogParams{};
        sceneOpts.defaultState = baseState;
        if (meshBoundary.has_value()) {
            sceneOpts.visibleFaces = meshBoundary->visibleFaces;
        }
        sceneOpts.missingMaterial = pp::MissingMaterialPolicy::Reject;
        sceneOpts.grouping = pp::BatchGrouping::ByLayerAndMaterial;

        sceneOpts.textureBindings.resize(zoneMap.textures.size());
        for (std::size_t t = 0u; t < slots.size(); ++t) {
            const auto& slot = slots[t];
            if (slot.gpuBound && slot.assetId.has_value()) {
                sceneOpts.textureBindings[t] = pp::MaterialBinding{
                    pp::TextureRef{*slot.assetId, true, slot.matchedStxFilename},
                    baseState,
                };
            } else {
                sceneOpts.textureBindings[t] = pp::MaterialBinding{
                    pp::TextureRef{kDiagnosticTextureId, true, "<diagnostic-unresolved>"},
                    baseState,
                };
            }
        }

        if (maxLayersPerFace > 0u) {
            sceneOpts.layerStateOverrides.resize(maxLayersPerFace);
            sceneOpts.layerStateOverrides[0] = baseState;
            for (std::size_t layer = 1u; layer < maxLayersPerFace; ++layer) {
                sceneOpts.layerStateOverrides[layer] = overlayState;
            }
        }

        pp::SceneBatchList scene = pp::buildZoneScene(zoneMap, sceneOpts);
        std::optional<ResolvedTerrainLighting> fogTerrainLighting;
        if (fogViewState.has_value()) {
            const std::int32_t actualTodSeconds =
                fogViewState->stockFog.resolved
                    ? fogViewState->stockFog.timeOfDaySeconds
                    : (opts.fogSeconds.has_value()
                           ? *opts.fogSeconds
                           : (isDawnFogView(effectiveFogView)
                                  ? kStockOfflineDawnTargetSeconds
                                  : kStockOfflineCaptureTodSeconds));
            fogTerrainLighting =
                resolveFogViewTerrainLighting(zoneMap, actualTodSeconds, camera, opts.zonePath);
            if (fogTerrainLighting->mode == TerrainDirectionalLightMode::CameraRelativeFallback) {
                std::cerr << "PreyZoneCapture warning: Section 20 world-space directional lights unavailable ("
                          << fogTerrainLighting->statusReason
                          << "); falling back to camera-relative fog-view sun direction\n";
            } else if (fogTerrainLighting->mode == TerrainDirectionalLightMode::ZoneSection20Active) {
                if (!fogTerrainLighting->skippedInvalidPrimarySunReason.empty()) {
                    std::cerr << "PreyZoneCapture warning: skipped invalid primary Body 0 (Sun) "
                              << "Section 20 directional track ("
                              << fogTerrainLighting->skippedInvalidPrimarySunReason
                              << "); promoted body "
                              << static_cast<unsigned>(fogTerrainLighting->primary.bodyIndex)
                              << " as primary directional light\n";
                }
                if (fogTerrainLighting->skippedInvalidAdditionalLights > 0u) {
                    std::cerr << "PreyZoneCapture warning: skipped "
                              << fogTerrainLighting->skippedInvalidAdditionalLights
                              << " invalid additional Section 20 directional light track(s)\n";
                }
            }
        }
        shadeTerrainBatches(
            scene,
            vertexNormals,
            bounds,
            camera,
            useFogView,
            fogTerrainLighting.has_value() ? &(*fogTerrainLighting) : nullptr);

        if (placedModels.has_value()) {
            const pp::StxTextureCorpus modelStxCorpus = buildPlacedModelStxCorpus(corpus);
            const pp::ScopedStxSubset modelScopedStx =
                buildPlacedModelScopedStx(scopedCorpus, corpus);

            pp::PlacedModelAssemblyOptions modelOpts{};
            modelOpts.viewProjection = camera.matrices.viewProjection;
            modelOpts.fog = fogViewState.has_value() ? fogViewState->viewFog.fog : pp::FogParams{};
            modelOpts.defaultState = baseState;
            modelOpts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
            modelOpts.transform.modelUnitScale = 1.f;
            modelOpts.transform.groundBaseToPlacementY = false;
            modelOpts.transform.yawSign = 1.f;
            modelOpts.transform.applyNormalAnchorTransform = true;
            modelOpts.groupVisibility =
                pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
            modelOpts.externalSkinPolicy = pp::ExternalSkinOverridePolicy::SingleGroupOnly;
            modelOpts.explicitGroupSkinPolicy =
                pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
            placedModels->explicitGroupSkinPolicy = modelOpts.explicitGroupSkinPolicy;
            modelOpts.missingMaterial = pp::MissingMaterialPolicy::Skip;
            modelOpts.invalidPlacement = pp::InvalidPlacementPolicy::Skip;
            modelOpts.useDiagnosticWhiteForUnbound = false;
            modelOpts.respectStexFogTag = true;
            modelOpts.expand5551BinaryAlpha = true;
            modelOpts.applyFogViewTextureLift = useFogView;
            modelOpts.fogViewTextureLiftGain = kFogViewTextureLiftGain;
            modelOpts.skipFogViewLiftOnFloatingVegetationCutouts = useFogView;
            modelOpts.colorKeyPolicy = pp::ColorKeyPolicy::FromStexTagsOnly;
            modelOpts.externalImages = externalImages.has_value() ? &(*externalImages) : nullptr;

            placedModels->scene = pp::assemblePlacedModels(
                placedModels->resolved.resolvedSpecs,
                placedModels->modelCorpus,
                modelStxCorpus,
                modelOpts,
                &catalog,
                modelScopedStx.active ? &modelScopedStx : nullptr);

            // Apply static-evidence-backed hunt.hpp initial (pitch, yaw, roll) to hunt dinosaur
            // world matrices before shading, batch merging, GPU submission, and visibility metrics,
            // composing RotY(+assembledYaw) * MatRotEuler(+pitch, -yaw, -roll) about each
            // placement pivot onto placed_models.hpp's Normal-anchor world matrix.
            if (placedModels->hasHuntSpawns) {
                placedModels->huntOrientationAppliedInstances =
                    applyHuntInitialOrientationsToPlacedScene(
                        placedModels->scene,
                        placedModels->resolved,
                        placedModels->huntSpawnResult,
                        modelOpts.transform);
            }

            const PlacedModelsLightingParams modelLight = resolvePlacedModelsLighting(
                camera,
                useFogView,
                fogTerrainLighting.has_value() ? &(*fogTerrainLighting) : nullptr);

            // M3 live actor playback: identical core/playback.hpp path shared between --fly,
            // --walk (live stand clips + Quetzalcoatlus fly), and offscreen --animation-time /
            // --walk-seconds captures. Parses each unique animated SSM once into memory at startup.
            const bool enableActorPlayback =
                placedModels->hasHuntSpawns &&
                (isInteractiveViewer || opts.walkSeconds.has_value() || opts.animationTime.has_value());
            if (enableActorPlayback) {
                const std::vector<pp::AnimatedActorSpec> actorSpecs =
                    buildHuntAnimatedActorSpecs(placedModels->resolved, placedModels->huntSpawnResult);
                pp::ActorLightingParams actorLighting{};
                actorLighting.toLightDirection = modelLight.toLightDirection;
                actorLighting.diffuseRgb = modelLight.diffuseRgb;
                actorLighting.ambientRgb = modelLight.ambientRgb;
                actorLighting.diffuseWeight = modelLight.diffuseWeight;
                placedModels->actorPlayback = pp::ActorPlaybackScene::build(
                    placedModels->scene,
                    placedModels->modelCorpus,
                    actorSpecs,
                    actorLighting);
                placedModels->actorPlaybackEnabled = true;

                const bool activateFieldBridge =
                    isWalkAny &&
                    walkRuntime.has_value() &&
                    walkRuntime->isGrounded() &&
                    !placedModels->actorPlayback.empty();
                if (activateFieldBridge) {
                    placedModels->actorPlayback.evaluateAtTime(0.0);
                    pp::FieldBridgeConfig bridgeCfg{};
                    bridgeCfg.runtime.autoSelectWeaponPayloadFromMission = true;
                    bridgeCfg.runtime.yawSign = modelOpts.transform.yawSign;
                    bridgeCfg.enableHudStatus = opts.walkMode;
                    bridgeCfg.enableAudioDistanceCull = opts.walkMode || opts.audioDistanceCull;
                    bridgeCfg.enableFootstepAudioCues = opts.walkMode || opts.footstepAudio;
                    if (opts.fogSeconds.has_value()) {
                        bridgeCfg.runtime.timeOfDayHourOverride =
                            static_cast<int>(*opts.fogSeconds / 3600);
                    }
                    if (opts.nightVision) {
                        bridgeCfg.runtime.session.hasNightVisionBinocs = true;
                    }
                    if (placedModels->huntProjectiles.has_value()) {
                        pp::applyProjectileScriptToBridgeConfig(
                            bridgeCfg, *placedModels->huntProjectiles);
                    }
                    fieldBridge.emplace(pp::FieldBridge::create(
                        *walkRuntime,
                        placedModels->actorPlayback,
                        placedModels->huntSpawnResult,
                        placedModels->huntMissionSpec.has_value()
                            ? &(*placedModels->huntMissionSpec)
                            : nullptr,
                        placedModels->huntDinosaurs.has_value()
                            ? &(*placedModels->huntDinosaurs)
                            : nullptr,
                        bridgeCfg));
                    if (opts.nightVision || opts.binoculars) {
                        if (opts.nightVision) {
                            fieldBridge->setHasNightVisionBinocs(true);
                        }
                        fieldBridge->setBinocularsActive(true);
                    }
                    // Use the SD3D6Parser::vtable[135] (0, 1, 0) shader tint on the D3D11
                    // renderer rather than stacking the translucent overlay fallback on top.
                    fieldBridge->setNightVisionOverlayEnabled(false);
                    const fs::path siblingAudioDir = pp::resolveSiblingAudioDir(opts.catalogPath);
                    std::error_code audioEc;
                    if (!siblingAudioDir.empty() &&
                        fs::exists(siblingAudioDir, audioEc) && !audioEc &&
                        fs::is_directory(siblingAudioDir, audioEc) && !audioEc) {
                        const pp::WavDurationScanResult audioScan =
                            fieldBridge->loadAudioDirectory(siblingAudioDir, &catalog);
                        std::cout << "audio_wav_scan dir=" << siblingAudioDir.string()
                                  << " files_scanned=" << audioScan.filesScanned
                                  << " wav_registered=" << audioScan.durationsRegistered
                                  << " files_skipped=" << audioScan.filesSkipped
                                  << " total_s=" << std::fixed << std::setprecision(2)
                                  << audioScan.totalDurationSeconds << "\n";
                    }
                    // Live interactive viewer only: guarded off during headless offscreen captures/CTest.
                    if (opts.walkMode && !siblingAudioDir.empty()) {
                        audioBackend.emplace();
                        const bool audioOk = audioBackend->initialize(
                            siblingAudioDir, fieldBridge->soundIndex());
                        if (audioOk) {
                            fieldBridge->setAudioPlaybackBackend(&(*audioBackend));
                            std::cout << "audio_backend mode=xaudio2 status=ready dir="
                                      << siblingAudioDir.string() << "\n";
                        } else {
                            audioBackend.reset();
                            std::cout << "audio_backend mode=xaudio2 status=unavailable\n";
                        }
                    }
                    const HRESULT reticleHr = fieldBridge->initializeReticle(device.get());
                    pp::require(SUCCEEDED(reticleHr),
                                "failed to initialize field reticle overlay");

                    // Bind SRailTrail per-frame STX SRVs (0x005F3FAC..0x005F3E6C, frames 0..10).
                    std::size_t railTrailSrvsLoaded = 0u;
                    for (std::size_t frameIdx = 0u; frameIdx < pp::kRailTrailFrameCount; ++frameIdx) {
                        const char* targetLabel = pp::kRailTrailStxBasenames[frameIdx];
                        if (!targetLabel) {
                            continue;
                        }
                        const std::string targetLower = toLowerAscii(targetLabel);
                        for (const StxCorpusEntry& stxEntry : corpus.entries) {
                            if (toLowerAscii(stxEntry.indexLabel) != targetLower) {
                                continue;
                            }
                            try {
                                pp::Reader stxReader(stxEntry.filePath);
                                const pp::StexTexture stex(stxReader);
                                UploadedStxGpu uploaded =
                                    uploadParsedStxGpu(device.get(), stex, false);
                                if (uploaded.ok && uploaded.srv &&
                                    fieldBridge->setRailTrailFrameSrv(
                                        frameIdx, std::move(uploaded.srv))) {
                                    ++railTrailSrvsLoaded;
                                }
                            } catch (const std::exception&) {
                                // Leave missing/invalid slot null so renderer falls back to whiteSrv_.
                            }
                            break;
                        }
                    }
                    std::cout << "rail_trail_srvs_loaded=" << railTrailSrvsLoaded
                              << "/" << pp::kRailTrailFrameCount << "\n";

                    // Bind blood-drop decal STX SRV (exe 0x004500F7..0x00450254 references
                    // "Markings-Blood--24-0" via decal spawner 0x0046DF34).
                    // Verified against Dino.cat:
                    //   - 0x6F65  Markings\Blood     -> 2d art\Overlays\Blood.stx (0030-Blood.stx, 4x4, 1 mip)
                    //   - 0x1196E MiscTextures\Blood -> 2d art\Particles\Blood.stx (0047-Blood.stx, 64x64, 5 mips)
                    // STX corpus ordering matches directory order (0030..0046 = Overlays, 0047..0054 = Particles),
                    // so prefer 0030-Blood.stx / first valid "blood.stx" (4x4 overlay).
                    bool bloodDropSrvLoaded = false;
                    for (const StxCorpusEntry& stxEntry : corpus.entries) {
                        if (toLowerAscii(stxEntry.indexLabel) != "blood.stx") {
                            continue;
                        }
                        try {
                            pp::Reader stxReader(stxEntry.filePath);
                            const pp::StexTexture stex(stxReader);
                            UploadedStxGpu uploaded =
                                uploadParsedStxGpu(device.get(), stex, false);
                            if (uploaded.ok && uploaded.srv &&
                                fieldBridge->setBloodDropDecalSrv(std::move(uploaded.srv))) {
                                bloodDropSrvLoaded = true;
                                break;
                            }
                        } catch (const std::exception&) {
                            // Try next matching entry if any.
                        }
                    }
                    std::cout << "blood_drop_srv_loaded=" << (bloodDropSrvLoaded ? 1 : 0) << "\n";

                    // Bind per-species and hunter footprint decal STX SRVs from the stock corpus
                    // (0034..0043-footprint_*.stx; Quetzalcoatlus is a flyer with no footprint).
                    // Exe 0x00450649..0x004506B2 formats "Overlays-footprint_%s--24-0" (0x005F2D5C)
                    // and calls shared decal spawner 0x0046DF34.
                    std::size_t footprintSpeciesSrvsLoaded = 0u;
                    bool footprintHunterSrvLoaded = false;
                    bool footprintFallbackSrvLoaded = false;
                    for (const StxCorpusEntry& stxEntry : corpus.entries) {
                        const std::string lowerLabel = toLowerAscii(stxEntry.indexLabel);
                        if (lowerLabel.rfind("footprint_", 0u) != 0u) {
                            continue;
                        }
                        const bool isHunter = pp::isHunterFootprintTextureLabel(lowerLabel);
                        const pp::DinosaurSpecies species =
                            pp::speciesFromFootprintTextureLabel(lowerLabel);
                        if (isHunter && footprintHunterSrvLoaded) {
                            continue;
                        }
                        if (!isHunter && species == pp::DinosaurSpecies::Unknown &&
                            (footprintFallbackSrvLoaded || footprintSpeciesSrvsLoaded > 0u)) {
                            continue;
                        }
                        if (!isHunter && species != pp::DinosaurSpecies::Unknown &&
                            fieldBridge->hasFootprintDecalSrvForSpecies(species)) {
                            continue;
                        }
                        try {
                            pp::Reader stxReader(stxEntry.filePath);
                            const pp::StexTexture stex(stxReader);
                            UploadedStxGpu uploaded =
                                uploadParsedStxGpu(device.get(), stex, false);
                            if (uploaded.ok && uploaded.srv) {
                                if (isHunter) {
                                    if (fieldBridge->setHunterFootprintDecalSrv(
                                            std::move(uploaded.srv))) {
                                        footprintHunterSrvLoaded = true;
                                    }
                                } else if (species != pp::DinosaurSpecies::Unknown) {
                                    if (fieldBridge->setFootprintDecalSrvForSpecies(
                                            species, std::move(uploaded.srv))) {
                                        ++footprintSpeciesSrvsLoaded;
                                    }
                                } else if (!footprintFallbackSrvLoaded &&
                                           fieldBridge->setFootprintDecalSrv(
                                               std::move(uploaded.srv))) {
                                    footprintFallbackSrvLoaded = true;
                                }
                            }
                        } catch (const std::exception&) {
                            // Try next matching entry if any.
                        }
                    }
                    std::cout << "footprint_srv_loaded="
                              << (fieldBridge->hasFootprintDecalSrv() ? 1 : 0)
                              << " footprint_species_srvs=" << footprintSpeciesSrvsLoaded
                              << " hunter_footprint_srv_loaded="
                              << (footprintHunterSrvLoaded ? 1 : 0) << "\n";

                    if (opts.walkSeconds.has_value()) {
                        const pp::FieldTickResult finalTick =
                            fieldBridge->runDeterministicForward(*walkRuntime, *opts.walkSeconds);
                        placedModels->initialAnimationTime = opts.animationTime.has_value()
                            ? *opts.animationTime
                            : fieldBridge->runtime().stats().elapsedSeconds;
                        placedModels->actorPlayback.evaluateAtTime(
                            placedModels->initialAnimationTime);
                        fieldBridge->syncVisualActors(placedModels->actorPlayback);

                        applyWalkFrameToCameraAndFog(
                            finalTick.walk,
                            opts.width,
                            opts.height,
                            opts.pitchDeg,
                            *fogViewState,
                            camera,
                            fieldBridge->zoomedVerticalFovDegrees(kFogViewFovYDeg));
                        for (auto& batch : scene.batches) {
                            batch.viewProjection = camera.matrices.viewProjection;
                            batch.fog = fogViewState->viewFog.fog;
                        }
                        for (auto& pmb : placedModels->scene.batches) {
                            pmb.batch.viewProjection = camera.matrices.viewProjection;
                            if (pmb.materialFogEnabled || pmb.batch.fog.enabled) {
                                pmb.batch.fog = fogViewState->viewFog.fog;
                            }
                        }
                    } else {
                        placedModels->initialAnimationTime = opts.animationTime.has_value()
                            ? *opts.animationTime
                            : 0.0;
                        placedModels->actorPlayback.evaluateAtTime(
                            placedModels->initialAnimationTime);
                        fieldBridge->syncVisualActors(placedModels->actorPlayback);
                    }
                } else {
                    if (deferWalkDeterministicForField &&
                        walkRuntime.has_value() &&
                        opts.walkSeconds.has_value()) {
                        const pp::ZoneWalkFrame activeWalkFrame =
                            walkRuntime->runDeterministicForward(*opts.walkSeconds);
                        applyWalkFrameToCameraAndFog(
                            activeWalkFrame,
                            opts.width,
                            opts.height,
                            opts.pitchDeg,
                            *fogViewState,
                            camera);
                        for (auto& batch : scene.batches) {
                            batch.viewProjection = camera.matrices.viewProjection;
                            batch.fog = fogViewState->viewFog.fog;
                        }
                        for (auto& pmb : placedModels->scene.batches) {
                            pmb.batch.viewProjection = camera.matrices.viewProjection;
                            if (pmb.materialFogEnabled || pmb.batch.fog.enabled) {
                                pmb.batch.fog = fogViewState->viewFog.fog;
                            }
                        }
                    }
                    placedModels->initialAnimationTime = opts.animationTime.has_value()
                        ? *opts.animationTime
                        : ((opts.walkSeconds.has_value() && walkRuntime.has_value())
                               ? walkRuntime->stats().elapsedSeconds
                               : 0.0);
                    placedModels->actorPlayback.evaluateAtTime(placedModels->initialAnimationTime);
                }
            }

            pp::shadePlacedModelScene(
                placedModels->scene,
                modelLight.toLightDirection,
                modelLight.diffuseRgb,
                modelLight.ambientRgb,
                modelLight.diffuseWeight);
            pp::sortPlacedModelBatchesForDraw(placedModels->scene, camera.pose.eye);
            if (isInteractiveViewer) {
                placedModels->flyVisibilityCache =
                    pp::PlacedModelVisibilityCache::build(placedModels->scene);
            } else {
                placedModels->mergedDrawScene =
                    pp::mergeStaticPlacedModelBatches(placedModels->scene);
            }

            placedModels->uploadStats =
                placedModels->gpuCache.uploadSceneTextures(device.get(), placedModels->scene);
            if (isInteractiveViewer) {
                std::vector<pp::PlacedModelBatch>{}.swap(placedModels->scene.batches);
            }
            if (!isInteractiveViewer) {
                if (fieldBridge.has_value()) {
                    fieldBridge->updateFrame(
                        camera.matrices.viewProjection,
                        camera.pose.eye,
                        fogViewState.has_value() ? &fogViewState->viewFog.fog : nullptr);
                } else if (placedModels->actorPlaybackEnabled) {
                    placedModels->actorPlayback.updateFrame(
                        camera.matrices.viewProjection,
                        camera.pose.eye,
                        fogViewState.has_value() ? &fogViewState->viewFog.fog : nullptr);
                }
                placedModels->missedSkins = collectMissedSkinDiagnostics(
                    placedModels->resolved,
                    placedModels->scene,
                    placedModels->modelCorpus,
                    modelStxCorpus,
                    catalog,
                    modelScopedStx.active ? &modelScopedStx : nullptr,
                    modelOpts.explicitGroupSkinPolicy);
                if (placedModels->hasHuntSpawns ||
                    placedModels->scene.stats.explicitGroupSkinOverridesMissedGroup > 0u ||
                    placedModels->scene.stats.explicitGroupSkinOverridesUnresolvedTexture > 0u) {
                    placedModels->explicitSkinOverrideMisses = collectExplicitSkinOverrideMisses(
                        placedModels->resolved,
                        placedModels->scene,
                        placedModels->modelCorpus,
                        modelStxCorpus,
                        catalog,
                        modelScopedStx.active ? &modelScopedStx : nullptr,
                        modelOpts.explicitGroupSkinPolicy);
                }
                placedModels->instanceVisibility = computePlacedModelGeometricVisibility(
                    placedModels->resolved,
                    placedModels->scene,
                    camera,
                    opts.width,
                    opts.height,
                    fogViewState.has_value() ? &(*fogViewState) : nullptr,
                    &placedModels->vegetationInFrustumCount,
                    &placedModels->vegetationInFogRangeCount,
                    &placedModels->vegetationInVis10RangeCount,
                    placedModels->actorPlaybackEnabled ? &placedModels->actorPlayback : nullptr,
                    fieldBridge.has_value() ? &(*fieldBridge) : nullptr);
            }
        }

        // Partition known buildZoneScene batch order once (shared between offscreen capture and --fly):
        //   1) Opaque non-water terrain (layer 0, writes terrain depth)
        //   2) Non-water terrain overlays (layer > 0, DepthMode::ReadOnly, leaves depth unchanged)
        //   3) One depth-aware water pass (layer 0 water, including swamp_water, reading one depth snapshot)
        //   4) Any water-face overlays (layer > 0 on water faces, if present)
        const pp::detail::mesh_boundary::ZoneMaterialMetadata zoneMatMeta =
            pp::detail::mesh_boundary::classifyZoneMaterials(zoneMap);
        struct WaterBatchEntry {
            std::size_t batchIndex = 0u;
            float fadeDepth = 0.f;
        };
        std::vector<std::size_t> opaqueTerrainBatches;
        std::vector<std::size_t> terrainOverlayBatches;
        std::vector<WaterBatchEntry> waterBatches;
        std::vector<std::size_t> waterOverlayBatches;
        std::vector<bool> waterFaceMask(zoneMap.triangles.size(), false);

        opaqueTerrainBatches.reserve(scene.batches.size());
        for (std::size_t b = 0u; b < scene.batches.size(); ++b) {
            const auto& batch = scene.batches[b];
            if (batch.layerOrdinal == 0u) {
                float fadeDepth = 0.f;
                if (analyzeZoneWaterBatch(zoneMap, zoneMatMeta, batch, fadeDepth)) {
                    waterBatches.push_back(WaterBatchEntry{b, fadeDepth});
                    for (std::uint32_t faceIdx : batch.sourceFaceIndices) {
                        if (faceIdx < waterFaceMask.size()) {
                            waterFaceMask[faceIdx] = true;
                        }
                    }
                } else {
                    opaqueTerrainBatches.push_back(b);
                }
            } else {
                bool touchesWaterFace = false;
                if (!waterBatches.empty()) {
                    for (std::uint32_t faceIdx : batch.sourceFaceIndices) {
                        if (faceIdx < waterFaceMask.size() && waterFaceMask[faceIdx]) {
                            touchesWaterFace = true;
                            break;
                        }
                    }
                }
                if (touchesWaterFace) {
                    waterOverlayBatches.push_back(b);
                } else {
                    terrainOverlayBatches.push_back(b);
                }
            }
        }

        const bool hasStaticOpaqueOrCutoutModels =
            placedModels.has_value() &&
            (isInteractiveViewer
                 ? placedModels->flyVisibilityCache.hasOpaqueOrAlphaTest()
                 : (placedModels->mergedDrawScene.stats.batchesOpaque +
                    placedModels->mergedDrawScene.stats.batchesAlphaTest) > 0u);
        const bool hasActorOpaqueOrCutoutModels =
            placedModels.has_value() &&
            (fieldBridge.has_value()
                 ? fieldBridge->hasOpaqueOrAlphaTest()
                 : (placedModels->actorPlaybackEnabled &&
                    placedModels->actorPlayback.hasOpaqueOrAlphaTest()));
        const bool hasOpaqueOrCutoutModels =
            hasStaticOpaqueOrCutoutModels || hasActorOpaqueOrCutoutModels;

        const bool hasStaticAlphaBlendModels =
            placedModels.has_value() &&
            (isInteractiveViewer
                 ? placedModels->flyVisibilityCache.hasAlphaBlend()
                 : placedModels->mergedDrawScene.stats.batchesAlphaBlend > 0u);
        const bool hasActorAlphaBlendModels =
            placedModels.has_value() &&
            (fieldBridge.has_value()
                 ? fieldBridge->hasAlphaBlend()
                 : (placedModels->actorPlaybackEnabled &&
                    placedModels->actorPlayback.hasAlphaBlend()));
        const bool hasAlphaBlendModels =
            hasStaticAlphaBlendModels || hasActorAlphaBlendModels;

        // Opt-in real-time interactive --fly / --walk map viewer path: shares the already-loaded
        // hardware D3D11 device/context, renderer shaders, terrain/water/model batches,
        // GPU textures, and mandatory boundary fog policy with zero per-frame readbacks
        // or asset reloading.
        if (isInteractiveViewer) {
            const bool isWalkViewer = opts.walkMode;
            const char* viewerFlagLabel = isWalkViewer ? "--walk" : "--fly";
            const char* viewerLogPrefix = isWalkViewer ? "walk_viewer" : "fly_viewer";
            const char* actorInitialTag = isWalkViewer ? "walk" : "fly";
            const char* actorLiveTag = isWalkViewer ? "walk_live" : "fly_live";

            pp::require(fogViewState.has_value(),
                        isWalkViewer ? "walk viewer requires mandatory boundary fog state"
                                     : "fly viewer requires mandatory boundary fog state");
            if (isWalkViewer) {
                pp::require(walkRuntime.has_value() && walkRuntime->isGrounded(),
                            "walk viewer requires grounded walk runtime");
            }

            std::vector<ID3D11ShaderResourceView*> terrainBatchSrvs(scene.batches.size(), nullptr);
            for (std::size_t b = 0u; b < scene.batches.size(); ++b) {
                const auto& batch = scene.batches[b];
                if (batch.texture.id == kDiagnosticTextureId) {
                    terrainBatchSrvs[b] = diagnosticSrv.get();
                } else {
                    const auto it = uploadedByAssetId.find(batch.texture.id);
                    pp::require(it != uploadedByAssetId.end() && it->second.ok && it->second.srv,
                                "missing uploaded GPU texture SRV for resolved terrain batch");
                    terrainBatchSrvs[b] = it->second.srv.get();
                }
            }

            const bool needWaterDepthSnapshot = !waterBatches.empty();
            FlyDepthTargets flyDepth{};
            hr = flyDepth.ensure(device.get(), opts.width, opts.height, needWaterDepthSnapshot);
            pp::require(SUCCEEDED(hr),
                        isWalkViewer ? "failed to create walk viewer depth resources"
                                     : "failed to create fly viewer depth resources");

            std::optional<pp::BoundaryFogPolicy> flyOuterPolicy;
            pp::BoundaryFogRange cachedOuterRange{};
            bool hasCachedOuterRange = false;
            if (fogViewState->outerCutoffSeparated) {
                flyOuterPolicy.emplace(fogViewState->outerGroundPolicy);
                cachedOuterRange = pp::BoundaryFogRange{
                    fogViewState->viewFog.fog.start,
                    fogViewState->viewFog.fog.end,
                    fogViewState->viewFog.farClip,
                };
                hasCachedOuterRange = true;
            }

            pp::FlyPose initialPose{};
            if (isWalkViewer) {
                initialPose = walkRuntime->currentFrame().flyPose;
            } else {
                initialPose.x = camera.pose.eye.x;
                initialPose.y = camera.pose.eye.y;
                initialPose.z = camera.pose.eye.z;
                initialPose.yaw = static_cast<float>(
                    std::atan2(camera.basisForward.x, camera.basisForward.z));
                initialPose.pitch = static_cast<float>(
                    std::asin(std::clamp(camera.basisForward.y, -1.0, 1.0)));
            }

            const double flyEyeClearanceBase = std::max(0.05, fogViewState->eyeOffset);
            const double flyInradiusBase = std::max(1.0, fogViewState->inradius);
            constexpr double kMaxFlyPitchRad = 0.5 * kPi - 0.001;

            std::cout << std::fixed << std::setprecision(4)
                      << viewerLogPrefix << " zone_file=" << opts.zonePath.filename().string()
                      << " viewport=" << opts.width << "x" << opts.height
                      << " feature_level=" << featureLevelLabel(featureLevel)
                      << " fog_mode=" << fogViewModeLabel(effectiveFogView)
                      << " initial_pose=(" << initialPose.x << "," << initialPose.y << ","
                      << initialPose.z << ")"
                      << " initial_yaw_rad=" << initialPose.yaw
                      << " initial_pitch_rad=" << initialPose.pitch
                      << " terrain_batches=" << scene.batches.size()
                      << " water_batches=" << waterBatches.size()
                      << " model_batches="
                      << (placedModels.has_value()
                              ? (placedModels->flyVisibilityCache.potentialDrawBatchCount() +
                                 placedModels->actorPlayback.totalBatchCount())
                              : 0u)
                      << " hunt_spawns="
                      << ((placedModels.has_value() && placedModels->hasHuntSpawns)
                              ? placedModels->huntSpawnResult.spawns.size()
                              : 0u)
                      << " animated_actors="
                      << ((placedModels.has_value() && placedModels->actorPlaybackEnabled)
                              ? placedModels->actorPlayback.animatedActorCount()
                              : 0u)
                      << " skybox_stem=\"" << zoneSkybox.skyboxStem << "\""
                      << " skybox_faces=" << zoneSkybox.loadedFaceCount << "/" << pp::kSkyFaceCount
                      << " skybox_external_uploaded=" << zoneSkybox.externalUploadedCount
                      << " skybox_embedded_uploaded=" << zoneSkybox.embeddedUploadedCount
                      << " skybox_stex_fallbacks=" << zoneSkybox.stexFallbackCount
                      << " explicit_group_skin_policy="
                      << (placedModels.has_value()
                              ? explicitGroupSkinPolicyLabel(placedModels->explicitGroupSkinPolicy)
                              : "none");
            if (placedModels.has_value() && placedModels->hasHuntSpawns) {
                const auto& flyModelStats = placedModels->scene.stats;
                std::cout << " explicit_skin_applied="
                          << flyModelStats.explicitGroupSkinOverridesApplied
                          << " explicit_skin_embedded="
                          << flyModelStats.explicitGroupSkinOverridesEmbeddedMatched
                          << " explicit_skin_redundant_absent="
                          << flyModelStats.explicitGroupSkinOverridesRedundantAbsentGroup
                          << " explicit_skin_missed_group="
                          << flyModelStats.explicitGroupSkinOverridesMissedGroup
                          << " explicit_skin_unresolved_tex="
                          << flyModelStats.explicitGroupSkinOverridesUnresolvedTexture;
            }
            std::cout << "\n";
            if (isWalkViewer) {
                pp::logWalkStart(std::cout, *walkRuntime);
                const WalkFovDiagnostics walkFovDiag = resolveWalkFovDiagnostics(
                    kFogViewFovYDeg,
                    camera.fovYDeg,
                    fieldBridge.has_value() ? fieldBridge->effectiveZoom() : 1.0f,
                    fieldBridge.has_value(),
                    camera.perspective.verticalFovRadians);
                logWalkStartProvenance(
                    std::cout, *walkRuntime, walkFovDiag, opts.pitchDeg.has_value());
                if (fieldBridge.has_value()) {
                    fieldBridge->logStart(std::cout);
                }
            }
            printZoneSkyboxFaceLogs(std::cout, zoneSkybox);
            if (placedModels.has_value() && placedModels->actorPlaybackEnabled) {
                pp::logActorPlaybackSamples(
                    std::cout,
                    placedModels->actorPlayback,
                    actorInitialTag,
                    placedModels->initialAnimationTime);
            } else if (opts.animationTime.has_value()) {
                pp::logActorPlaybackSamples(
                    std::cout, pp::ActorPlaybackScene{}, actorInitialTag, *opts.animationTime);
            }

            using FlyAnimClock = std::chrono::steady_clock;
            bool flyAnimClockStarted = false;
            FlyAnimClock::time_point flyLastAnimTick{};
            double flyNextSampleLogTime =
                (placedModels.has_value() && placedModels->actorPlaybackEnabled)
                    ? (placedModels->initialAnimationTime + 1.0)
                    : 1.0;

            bool loggedFlyFrameError = false;
            auto logFlyErrorOnce = [&](const char* stage, HRESULT errHr) {
                if (loggedFlyFrameError) {
                    return;
                }
                loggedFlyFrameError = true;
                std::cerr << "PreyZoneCapture " << viewerFlagLabel << " " << stage
                          << " failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(errHr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
            };

            auto renderLiveFrame = [&](const pp::FlyPose& pose,
                                       ID3D11RenderTargetView* backbufferRtv,
                                       double eyeClearanceBase,
                                       double verticalFovDeg,
                                       std::optional<float>* outProjFovYRad) -> void {
                try {
                    if (!backbufferRtv ||
                        !std::isfinite(pose.x) || !std::isfinite(pose.y) || !std::isfinite(pose.z) ||
                        !std::isfinite(pose.yaw) || !std::isfinite(pose.pitch)) {
                        return;
                    }

                    ComRef<ID3D11Resource> rtvResource;
                    backbufferRtv->GetResource(rtvResource.put());
                    ComRef<ID3D11Texture2D> rtvTex;
                    if (!rtvResource ||
                        FAILED(rtvResource->QueryInterface(
                            __uuidof(ID3D11Texture2D),
                            reinterpret_cast<void**>(rtvTex.put()))) ||
                        !rtvTex) {
                        return;
                    }

                    D3D11_TEXTURE2D_DESC rtvTexDesc{};
                    rtvTex->GetDesc(&rtvTexDesc);
                    const std::uint32_t rtWidth = rtvTexDesc.Width;
                    const std::uint32_t rtHeight = rtvTexDesc.Height;
                    if (rtWidth == 0u || rtHeight == 0u) {
                        return;
                    }

                    HRESULT frameHr = flyDepth.ensure(
                        device.get(), rtWidth, rtHeight, needWaterDepthSnapshot);
                    if (FAILED(frameHr)) {
                        logFlyErrorOnce("flyDepth.ensure", frameHr);
                        return;
                    }

                    const pp::BoundaryPoint2D frameCamXZ{pose.x, pose.z};
                    const pp::BoundaryViewFogResult frameViewFog =
                        fogViewState->policy.evaluateViewFog(frameCamXZ);

                    const double farPlane = pp::boundaryProjectionFar(
                        frameViewFog.farClip, frameViewFog.blendFactor);
                    const double nearPlane = std::max(
                        farPlane * 1e-4,
                        std::min(farPlane * 0.01,
                                 std::min(0.20 * eyeClearanceBase, 0.005 * flyInradiusBase)));
                    const double aspect = std::clamp(
                        static_cast<double>(rtWidth) / static_cast<double>(rtHeight),
                        1e-4,
                        1e4);

                    const double yaw = static_cast<double>(pose.yaw);
                    const double pitch = std::clamp(
                        static_cast<double>(pose.pitch), -kMaxFlyPitchRad, kMaxFlyPitchRad);
                    const double cosPitch = std::cos(pitch);
                    const double sinPitch = std::sin(pitch);
                    const Vec3d lookDir = normalize3(
                        Vec3d{cosPitch * std::sin(yaw), sinPitch, cosPitch * std::cos(yaw)},
                        Vec3d{0.0, 0.0, 1.0});

                    pp::CameraPose frameCamPose{};
                    frameCamPose.eye = pp::Point{pose.x, pose.y, pose.z};
                    frameCamPose.lookDirection = pp::Point{
                        static_cast<float>(lookDir.x),
                        static_cast<float>(lookDir.y),
                        static_cast<float>(lookDir.z),
                    };
                    frameCamPose.up = pp::Point{0.f, 1.f, 0.f};
                    frameCamPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    const double activeFovDeg =
                        (std::isfinite(verticalFovDeg) && verticalFovDeg > 0.0 && verticalFovDeg < 180.0)
                            ? verticalFovDeg
                            : kFogViewFovYDeg;
                    const double frameFovYRad = activeFovDeg * kPi / 180.0;

                    pp::PerspectiveParams framePersp{};
                    framePersp.verticalFovRadians = static_cast<float>(frameFovYRad);
                    framePersp.aspectRatio = static_cast<float>(aspect);
                    framePersp.nearPlane = static_cast<float>(nearPlane);
                    framePersp.farPlane = static_cast<float>(farPlane);
                    framePersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

                    const pp::CameraMatrices frameMats =
                        pp::buildCameraMatrices(frameCamPose, framePersp);
                    if (outProjFovYRad != nullptr) {
                        *outProjFovYRad = framePersp.verticalFovRadians;
                    }

                    for (auto& batch : scene.batches) {
                        batch.viewProjection = frameMats.viewProjection;
                        batch.fog = frameViewFog.fog;
                    }
                    if (placedModels.has_value()) {
                        placedModels->flyVisibilityCache.updateFrame(
                            frameMats.viewProjection,
                            frameCamPose.eye,
                            &frameViewFog.fog);
                        if (fieldBridge.has_value()) {
                            fieldBridge->updateFrame(
                                frameMats.viewProjection,
                                frameCamPose.eye,
                                &frameViewFog.fog);
                            if (placedModels->actorPlaybackEnabled &&
                                !placedModels->actorPlayback.empty() &&
                                placedModels->actorPlayback.elapsedSeconds() >= flyNextSampleLogTime) {
                                const double loggedT = placedModels->actorPlayback.elapsedSeconds();
                                pp::logActorPlaybackSamples(
                                    std::cout, placedModels->actorPlayback, actorLiveTag, loggedT);
                                flyNextSampleLogTime = std::floor(loggedT) + 1.0;
                            }
                        } else if (placedModels->actorPlaybackEnabled) {
                            const auto animNow = FlyAnimClock::now();
                            double animDt = 0.0;
                            if (flyAnimClockStarted) {
                                animDt = std::chrono::duration<double>(animNow - flyLastAnimTick).count();
                                if (!std::isfinite(animDt) || animDt < 0.0) {
                                    animDt = 0.0;
                                } else if (animDt > 0.1) {
                                    animDt = 0.1;
                                }
                            } else {
                                flyAnimClockStarted = true;
                            }
                            flyLastAnimTick = animNow;
                            placedModels->actorPlayback.advance(animDt);
                            placedModels->actorPlayback.updateFrame(
                                frameMats.viewProjection,
                                frameCamPose.eye,
                                &frameViewFog.fog);
                            if (!placedModels->actorPlayback.empty() &&
                                placedModels->actorPlayback.elapsedSeconds() >= flyNextSampleLogTime) {
                                const double loggedT = placedModels->actorPlayback.elapsedSeconds();
                                pp::logActorPlaybackSamples(
                                    std::cout, placedModels->actorPlayback, actorLiveTag, loggedT);
                                flyNextSampleLogTime = std::floor(loggedT) + 1.0;
                            }
                        }
                    }

                    const float clearColor[4] = {
                        frameViewFog.fog.color[0],
                        frameViewFog.fog.color[1],
                        frameViewFog.fog.color[2],
                        1.0f,
                    };
                    context->ClearRenderTargetView(backbufferRtv, clearColor);
                    context->ClearDepthStencilView(flyDepth.dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);

                    pp::d3d11::OffscreenPassTarget frameTarget{};
                    frameTarget.colorTarget = backbufferRtv;
                    frameTarget.depthTarget = flyDepth.dsv.get();
                    frameTarget.viewport = pp::Viewport{
                        0.f,
                        0.f,
                        static_cast<float>(rtWidth),
                        static_cast<float>(rtHeight),
                        0.f,
                        1.f,
                    };
                    frameTarget.boundaryFog = &fogViewState->policy;
                    frameTarget.cameraXZ = frameCamXZ;
                    frameTarget.farClipGuard = pp::d3d11::BoundaryFarClipGuard{};
                    frameTarget.boundaryFogRangePolicy =
                        pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

                    if (fieldBridge.has_value()) {
                        fieldBridge->syncNightVisionFrame(renderer);
                    } else {
                        renderer.setNightVisionActive(false);
                    }
                    frameHr = submitZoneSkyPass(
                        renderer,
                        frameTarget,
                        zoneSkybox,
                        frameCamPose.lookDirection,
                        frameCamPose.up,
                        static_cast<float>(pitch),
                        framePersp.verticalFovRadians,
                        framePersp.aspectRatio);
                    if (FAILED(frameHr)) {
                        logFlyErrorOnce("submitZoneSkyPass", frameHr);
                        return;
                    }

                    const pp::BoundaryFogPolicy* activeSceneFogPolicy = &fogViewState->policy;
                    if (fogViewState->outerCutoffSeparated) {
                        const pp::BoundaryFogRange activeRange{
                            frameViewFog.fog.start,
                            frameViewFog.fog.end,
                            frameViewFog.farClip,
                        };
                        if (!hasCachedOuterRange ||
                            !flyOuterPolicy.has_value() ||
                            activeRange.fogStart != cachedOuterRange.fogStart ||
                            activeRange.fogEnd != cachedOuterRange.fogEnd ||
                            activeRange.farClip != cachedOuterRange.farClip) {
                            pp::BoundaryViewFogConfig outerCfg{};
                            outerCfg.original = activeRange;
                            outerCfg.custom = activeRange;
                            outerCfg.color = frameViewFog.fog.color;
                            outerCfg.blendWidth = fogViewState->policy.viewConfig().blendWidth;
                            outerCfg.farClipConstraint =
                                pp::BoundaryFarClipConstraint::AtLeastFogEnd;
                            flyOuterPolicy.emplace(
                                fogViewState->outerGroundPolicy.polygon(),
                                outerCfg,
                                fogViewState->outerGroundPolicy.wallFadeWidth());
                            cachedOuterRange = activeRange;
                            hasCachedOuterRange = true;
                        }
                        activeSceneFogPolicy = &(*flyOuterPolicy);
                    }
                    frameTarget.boundaryFog = activeSceneFogPolicy;

                    for (std::size_t b : opaqueTerrainBatches) {
                        frameHr = renderer.submitBatch(
                            frameTarget, scene.batches[b], terrainBatchSrvs[b]);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("submitBatch(terrain)", frameHr);
                            return;
                        }
                    }

                    for (std::size_t b : terrainOverlayBatches) {
                        frameHr = renderer.submitBatch(
                            frameTarget, scene.batches[b], terrainBatchSrvs[b]);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("submitBatch(terrainOverlay)", frameHr);
                            return;
                        }
                    }

                    if (needWaterDepthSnapshot) {
                        // Snapshot opaque-terrain depth before placed models (matching
                        // D3D11Renderer::submitWaterBatch's opaque-terrain depth SRV contract)
                        // so wading/submerged models are never treated as shoreline banks.
                        context->CopyResource(
                            flyDepth.waterDepthSnapshotTex.get(),
                            flyDepth.depthTex.get());
                    }

                    if (hasOpaqueOrCutoutModels) {
                        if (hasStaticOpaqueOrCutoutModels) {
                            frameHr = pp::d3d11::submitCulledPlacedModelPass(
                                renderer,
                                frameTarget,
                                placedModels->flyVisibilityCache,
                                placedModels->gpuCache,
                                pp::ModelPassFilter::OpaqueAndAlphaTest,
                                nullptr,
                                true);
                            if (FAILED(frameHr)) {
                                logFlyErrorOnce("submitCulledPlacedModelPass(OpaqueAndAlphaTest)", frameHr);
                                return;
                            }
                        }
                        if (hasActorOpaqueOrCutoutModels) {
                            if (fieldBridge.has_value()) {
                                frameHr = fieldBridge->submitActors(
                                    renderer,
                                    frameTarget,
                                    placedModels->gpuCache,
                                    pp::ModelPassFilter::OpaqueAndAlphaTest,
                                    nullptr,
                                    true);
                            } else {
                                frameHr = pp::d3d11::submitAnimatedActorPass(
                                    renderer,
                                    frameTarget,
                                    placedModels->actorPlayback,
                                    placedModels->gpuCache,
                                    pp::ModelPassFilter::OpaqueAndAlphaTest,
                                    nullptr,
                                    true);
                            }
                            if (FAILED(frameHr)) {
                                logFlyErrorOnce("submitAnimatedActorPass(OpaqueAndAlphaTest)", frameHr);
                                return;
                            }
                        }
                    }

                    if (needWaterDepthSnapshot) {
                        for (const WaterBatchEntry& entry : waterBatches) {
                            frameHr = renderer.submitWaterBatch(
                                frameTarget,
                                scene.batches[entry.batchIndex],
                                terrainBatchSrvs[entry.batchIndex],
                                flyDepth.waterDepthSnapshotSrv.get(),
                                entry.fadeDepth);
                            if (FAILED(frameHr)) {
                                logFlyErrorOnce("submitWaterBatch", frameHr);
                                return;
                            }
                        }
                    }

                    for (std::size_t b : waterOverlayBatches) {
                        frameHr = renderer.submitBatch(
                            frameTarget, scene.batches[b], terrainBatchSrvs[b]);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("submitBatch(waterOverlay)", frameHr);
                            return;
                        }
                    }

                    if (fieldBridge.has_value()) {
                        frameHr = fieldBridge->submitBloodDropDecals(
                            renderer, frameTarget, frameViewFog.fog);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("fieldBridge.submitBloodDropDecals", frameHr);
                            return;
                        }
                        frameHr = fieldBridge->submitFootprintDecals(
                            renderer, frameTarget, frameViewFog.fog);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("fieldBridge.submitFootprintDecals", frameHr);
                            return;
                        }
                    }

                    if (hasAlphaBlendModels) {
                        if (hasStaticAlphaBlendModels) {
                            frameHr = pp::d3d11::submitCulledPlacedModelPass(
                                renderer,
                                frameTarget,
                                placedModels->flyVisibilityCache,
                                placedModels->gpuCache,
                                pp::ModelPassFilter::AlphaBlendOnly,
                                nullptr,
                                true);
                            if (FAILED(frameHr)) {
                                logFlyErrorOnce("submitCulledPlacedModelPass(AlphaBlendOnly)", frameHr);
                                return;
                            }
                        }
                        if (hasActorAlphaBlendModels) {
                            if (fieldBridge.has_value()) {
                                frameHr = fieldBridge->submitActors(
                                    renderer,
                                    frameTarget,
                                    placedModels->gpuCache,
                                    pp::ModelPassFilter::AlphaBlendOnly,
                                    nullptr,
                                    true);
                            } else {
                                frameHr = pp::d3d11::submitAnimatedActorPass(
                                    renderer,
                                    frameTarget,
                                    placedModels->actorPlayback,
                                    placedModels->gpuCache,
                                    pp::ModelPassFilter::AlphaBlendOnly,
                                    nullptr,
                                    true);
                            }
                            if (FAILED(frameHr)) {
                                logFlyErrorOnce("submitAnimatedActorPass(AlphaBlendOnly)", frameHr);
                                return;
                            }
                        }
                    }

                    renderer.setNightVisionActive(false);
                    if (fieldBridge.has_value() && fieldBridge->isReticleReady()) {
                        frameHr = fieldBridge->drawFieldOverlays(renderer, frameTarget);
                        if (FAILED(frameHr)) {
                            logFlyErrorOnce("fieldBridge.drawFieldOverlays", frameHr);
                            return;
                        }
                    }
                } catch (const std::exception& ex) {
                    if (!loggedFlyFrameError) {
                        loggedFlyFrameError = true;
                        std::cerr << "PreyZoneCapture " << viewerFlagLabel
                                  << " frame exception: " << ex.what() << "\n";
                    }
                }
            };

            if (isWalkViewer) {
                pp::WalkWindowOptions walkWindowOpts{};
                walkWindowOpts.input = walkRuntime->config().session.controller.input;
                walkWindowOpts.device = walkRuntime->config().device;
                walkWindowOpts.title = L"Primal Prey / Walk";

                bool walkWasZoomed = false;
                if (fieldBridge.has_value()) {
                    const float initialZoom = fieldBridge->effectiveZoom();
                    walkWasZoomed = std::isfinite(initialZoom) && initialZoom > 1.0f + 1e-4f;
                }

                auto renderWalkFrame = [&](const pp::WalkWindowFrame& frame,
                                           ID3D11RenderTargetView* backbufferRtv) -> void {
                    try {
                        pp::ZoneWalkFrame stepped{};
                        double frameFovDeg = kFogViewFovYDeg;
                        if (fieldBridge.has_value()) {
                            const pp::FieldTickResult tick =
                                fieldBridge->stepLiveFrame(*walkRuntime, frame, &std::cout);
                            stepped = tick.walk;
                            frameFovDeg = fieldBridge->zoomedVerticalFovDegrees(kFogViewFovYDeg);
                            if (placedModels.has_value() && placedModels->actorPlaybackEnabled) {
                                const double animStepDt =
                                    tick.sim.simulationFrozen
                                        ? 0.0
                                        : static_cast<double>(frame.dtSeconds);
                                fieldBridge->syncActorPlaybackSpeeds(placedModels->actorPlayback);
                                placedModels->actorPlayback.advance(animStepDt);
                                fieldBridge->syncVisualActors(placedModels->actorPlayback);
                            }
                        } else {
                            if (!frame.focused) {
                                walkRuntime->resetInput();
                            }
                            stepped = walkRuntime->stepLive(frame.input, frame.dtSeconds);
                        }
                        const double walkEyeClearance = std::max(
                            0.05,
                            static_cast<double>(stepped.cameraPose.eye.y) -
                                static_cast<double>(stepped.footPosition.y));
                        std::optional<float> liveProjFovYRad;
                        renderLiveFrame(
                            stepped.flyPose,
                            backbufferRtv,
                            walkEyeClearance,
                            frameFovDeg,
                            &liveProjFovYRad);
                        if (fieldBridge.has_value() && liveProjFovYRad.has_value()) {
                            const float aimZoom = fieldBridge->effectiveZoom();
                            const bool isZoomed =
                                std::isfinite(aimZoom) && aimZoom > 1.0f + 1e-4f;
                            if (isZoomed != walkWasZoomed) {
                                walkWasZoomed = isZoomed;
                                const WalkFovDiagnostics liveFovDiag = resolveWalkFovDiagnostics(
                                    kFogViewFovYDeg,
                                    frameFovDeg,
                                    aimZoom,
                                    true,
                                    *liveProjFovYRad);
                                const std::ios::fmtflags savedFlags = std::cout.flags();
                                const std::streamsize savedPrecision = std::cout.precision();
                                std::cout << std::fixed << std::setprecision(4)
                                          << "walk_zoom_transition"
                                          << " state=" << (isZoomed ? "entering" : "leaving")
                                          << " aim_zoom=" << liveFovDiag.aimZoom
                                          << " effective_fov_y_deg=" << liveFovDiag.effectiveFovYDeg
                                          << " effective_fov_y_source="
                                          << liveFovDiag.effectiveFovSource
                                          << " proj_fov_y_rad=" << liveFovDiag.projFovYRad
                                          << " proj_fov_y_deg="
                                          << (static_cast<double>(liveFovDiag.projFovYRad) * 180.0 /
                                              kPi)
                                          << "\n";
                                std::cout.flags(savedFlags);
                                std::cout.precision(savedPrecision);
                            }
                        }
                    } catch (const std::exception& ex) {
                        if (!loggedFlyFrameError) {
                            loggedFlyFrameError = true;
                            std::cerr << "PreyZoneCapture --walk frame exception: "
                                      << ex.what() << "\n";
                        }
                    }
                };

                const int walkExit = pp::runWalkWindow(
                    device.get(),
                    context.get(),
                    static_cast<unsigned>(opts.width),
                    static_cast<unsigned>(opts.height),
                    renderWalkFrame,
                    walkWindowOpts);
                pp::logWalkStats(std::cout, *walkRuntime, "live");
                if (fieldBridge.has_value()) {
                    fieldBridge->logSummary(std::cout, "live");
                }
                return walkExit;
            }

            auto renderFlyFrame = [&](const pp::FlyPose& pose,
                                      ID3D11RenderTargetView* backbufferRtv) -> void {
                renderLiveFrame(pose, backbufferRtv, flyEyeClearanceBase, kFogViewFovYDeg, nullptr);
            };

            return pp::runFlyWindow(
                device.get(),
                context.get(),
                static_cast<unsigned>(opts.width),
                static_cast<unsigned>(opts.height),
                initialPose,
                renderFlyFrame);
        }

        // 6. Create offscreen color, depth, and readback staging surfaces.
        D3D11_TEXTURE2D_DESC colorDesc{};
        colorDesc.Width = opts.width;
        colorDesc.Height = opts.height;
        colorDesc.MipLevels = 1u;
        colorDesc.ArraySize = 1u;
        colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorDesc.SampleDesc.Count = 1u;
        colorDesc.SampleDesc.Quality = 0u;
        colorDesc.Usage = D3D11_USAGE_DEFAULT;
        colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

        ComRef<ID3D11Texture2D> colorTex;
        hr = device->CreateTexture2D(&colorDesc, nullptr, colorTex.put());
        pp::require(SUCCEEDED(hr) && static_cast<bool>(colorTex), "failed to create offscreen color texture");

        D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtvDesc.Texture2D.MipSlice = 0u;

        ComRef<ID3D11RenderTargetView> rtv;
        hr = device->CreateRenderTargetView(colorTex.get(), &rtvDesc, rtv.put());
        pp::require(SUCCEEDED(hr) && static_cast<bool>(rtv), "failed to create offscreen RTV");

        D3D11_TEXTURE2D_DESC depthDesc{};
        depthDesc.Width = opts.width;
        depthDesc.Height = opts.height;
        depthDesc.MipLevels = 1u;
        depthDesc.ArraySize = 1u;
        depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depthDesc.SampleDesc.Count = 1u;
        depthDesc.SampleDesc.Quality = 0u;
        depthDesc.Usage = D3D11_USAGE_DEFAULT;
        depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

        ComRef<ID3D11Texture2D> depthTex;
        hr = device->CreateTexture2D(&depthDesc, nullptr, depthTex.put());
        pp::require(SUCCEEDED(hr) && static_cast<bool>(depthTex), "failed to create offscreen depth texture");

        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        dsvDesc.Flags = 0u;
        dsvDesc.Texture2D.MipSlice = 0u;

        ComRef<ID3D11DepthStencilView> dsv;
        hr = device->CreateDepthStencilView(depthTex.get(), &dsvDesc, dsv.put());
        pp::require(SUCCEEDED(hr) && static_cast<bool>(dsv), "failed to create offscreen DSV");

        D3D11_TEXTURE2D_DESC colorStagingDesc = colorDesc;
        colorStagingDesc.Usage = D3D11_USAGE_STAGING;
        colorStagingDesc.BindFlags = 0u;
        colorStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        ComRef<ID3D11Texture2D> colorStaging;
        hr = device->CreateTexture2D(&colorStagingDesc, nullptr, colorStaging.put());
        pp::require(SUCCEEDED(hr) && static_cast<bool>(colorStaging), "failed to create color staging texture");

        D3D11_TEXTURE2D_DESC depthStagingDesc = depthDesc;
        depthStagingDesc.Usage = D3D11_USAGE_STAGING;
        depthStagingDesc.BindFlags = 0u;
        depthStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        ComRef<ID3D11Texture2D> depthStaging;
        const bool hasDepthStaging =
            SUCCEEDED(device->CreateTexture2D(&depthStagingDesc, nullptr, depthStaging.put())) &&
            static_cast<bool>(depthStaging);

        // 7. Clear offscreen targets and submit all terrain batches.
        const float skyClear[4] = {0.46f, 0.67f, 0.88f, 0.0f};
        context->ClearRenderTargetView(rtv.get(), skyClear);
        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);

        pp::d3d11::OffscreenPassTarget passTarget{};
        passTarget.colorTarget = rtv.get();
        passTarget.depthTarget = dsv.get();
        passTarget.viewport = pp::Viewport{
            0.f,
            0.f,
            static_cast<float>(opts.width),
            static_cast<float>(opts.height),
            0.f,
            1.f,
        };
        if (fogViewState.has_value()) {
            passTarget.boundaryFog = &fogViewState->policy;
            passTarget.cameraXZ = fogViewState->cameraXZ;
            passTarget.farClipGuard = pp::d3d11::BoundaryFarClipGuard{};
            passTarget.boundaryFogRangePolicy =
                pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

            if (fieldBridge.has_value()) {
                fieldBridge->syncNightVisionFrame(renderer);
            } else {
                renderer.setNightVisionActive(false);
            }
            hr = submitZoneSkyPass(
                renderer,
                passTarget,
                zoneSkybox,
                camera.pose.lookDirection,
                camera.pose.up,
                fogViewState->pitchRadians,
                camera.perspective.verticalFovRadians,
                camera.perspective.aspectRatio);
            if (FAILED(hr)) {
                std::cerr << "submitZoneSkyPass failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
                return 3;
            }

            // Terrain submission uses the outer physical ground cutoff polygon while preserving
            // the exact active distance fog and far clip resolved from the playable wall policy.
            // Mandatory playable wall fog already guarantees fogEnd <= farClip across every TOD
            // and view setting, so no additive far-clip seam guard is needed.
            passTarget.boundaryFog = &fogViewState->outerGroundPolicy;
            passTarget.farClipGuard = pp::d3d11::BoundaryFarClipGuard{};
            passTarget.boundaryFogRangePolicy =
                pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
        }

        std::size_t batchesResolved = 0u;
        std::size_t batchesDiagnostic = 0u;
        std::size_t batchesLayer0 = 0u;
        std::size_t batchesOverlay = 0u;
        std::size_t trianglesResolved = 0u;
        std::size_t trianglesDiagnostic = 0u;

        auto resolveBatchSrv = [&](std::size_t b) -> ID3D11ShaderResourceView* {
            const auto& batch = scene.batches[b];
            const std::size_t triCount = batch.indices.size() / 3u;
            if (batch.layerOrdinal == 0u) {
                ++batchesLayer0;
            } else {
                ++batchesOverlay;
            }
            if (batch.texture.id == kDiagnosticTextureId) {
                ++batchesDiagnostic;
                trianglesDiagnostic += triCount;
                return diagnosticSrv.get();
            }
            const auto it = uploadedByAssetId.find(batch.texture.id);
            pp::require(it != uploadedByAssetId.end() && it->second.ok && it->second.srv,
                        "missing uploaded GPU texture SRV for resolved batch");
            ++batchesResolved;
            trianglesResolved += triCount;
            return it->second.srv.get();
        };

        auto reportBatchError = [&](const char* label, std::size_t b, HRESULT errHr) {
            const auto& batch = scene.batches[b];
            std::cerr << label << " failed at batch " << b
                      << " layer " << batch.layerOrdinal
                      << " material " << batch.materialGroup
                      << " (HRESULT 0x" << std::hex << static_cast<std::uint32_t>(errHr)
                      << std::dec << ")";
            if (!renderer.lastError().empty()) {
                std::cerr << " " << renderer.lastError();
            }
            std::cerr << "\n";
        };

        for (std::size_t b : opaqueTerrainBatches) {
            ID3D11ShaderResourceView* srv = resolveBatchSrv(b);
            hr = renderer.submitBatch(passTarget, scene.batches[b], srv);
            if (FAILED(hr)) {
                reportBatchError("submitBatch", b, hr);
                return 3;
            }
        }

        for (std::size_t b : terrainOverlayBatches) {
            ID3D11ShaderResourceView* srv = resolveBatchSrv(b);
            hr = renderer.submitBatch(passTarget, scene.batches[b], srv);
            if (FAILED(hr)) {
                reportBatchError("submitBatch", b, hr);
                return 3;
            }
        }

        ComRef<ID3D11Texture2D> waterDepthSnapshotTex;
        ComRef<ID3D11ShaderResourceView> waterDepthSnapshotSrv;
        if (!waterBatches.empty()) {
            D3D11_TEXTURE2D_DESC waterDepthDesc = depthDesc;
            waterDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            waterDepthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

            hr = device->CreateTexture2D(&waterDepthDesc, nullptr, waterDepthSnapshotTex.put());
            pp::require(SUCCEEDED(hr) && static_cast<bool>(waterDepthSnapshotTex),
                        "failed to create water depth snapshot texture");

            D3D11_SHADER_RESOURCE_VIEW_DESC waterDepthSrvDesc{};
            waterDepthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            waterDepthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            waterDepthSrvDesc.Texture2D.MostDetailedMip = 0u;
            waterDepthSrvDesc.Texture2D.MipLevels = 1u;

            hr = device->CreateShaderResourceView(
                waterDepthSnapshotTex.get(), &waterDepthSrvDesc, waterDepthSnapshotSrv.put());
            pp::require(SUCCEEDED(hr) && static_cast<bool>(waterDepthSnapshotSrv),
                        "failed to create water depth snapshot SRV");

            // Single opaque-terrain depth snapshot prior to placed models and water
            // (matching D3D11Renderer::submitWaterBatch's opaque-terrain depth SRV contract)
            // so wading/submerged models are never treated as shoreline banks.
            context->CopyResource(waterDepthSnapshotTex.get(), depthTex.get());
        }

        ComRef<ID3D11Texture2D> preModelDepthStaging;
        ComRef<ID3D11Texture2D> postOpaqueModelDepthStaging;
        ComRef<ID3D11Texture2D> preModelColorStaging;
        ComRef<ID3D11Texture2D> postOpaqueModelColorStaging;
        ComRef<ID3D11Texture2D> preAlphaModelColorStaging;
        bool hasPreModelDepthSnap = false;
        bool hasPostOpaqueModelDepthSnap = false;
        bool hasPreModelColorSnap = false;
        bool hasPostOpaqueModelColorSnap = false;
        bool hasPreAlphaModelColorSnap = false;

        auto accumulateModelSubmitStats = [](pp::d3d11::PlacedModelSubmitStats& dst,
                                             const pp::d3d11::PlacedModelSubmitStats& src) noexcept {
            dst.batchesSubmitted += src.batchesSubmitted;
            dst.batchesSubmittedAdditive += src.batchesSubmittedAdditive;
            dst.batchesSkippedMissingSrv += src.batchesSkippedMissingSrv;
            dst.batchesSkippedUnbound += src.batchesSkippedUnbound;
            dst.trianglesSubmitted += src.trianglesSubmitted;
        };

        if (hasOpaqueOrCutoutModels) {
            if (hasDepthStaging) {
                hasPreModelDepthSnap =
                    SUCCEEDED(device->CreateTexture2D(&depthStagingDesc, nullptr, preModelDepthStaging.put())) &&
                    static_cast<bool>(preModelDepthStaging) &&
                    SUCCEEDED(device->CreateTexture2D(&depthStagingDesc, nullptr, postOpaqueModelDepthStaging.put())) &&
                    static_cast<bool>(postOpaqueModelDepthStaging);
            }
            hasPreModelColorSnap =
                SUCCEEDED(device->CreateTexture2D(&colorStagingDesc, nullptr, preModelColorStaging.put())) &&
                static_cast<bool>(preModelColorStaging) &&
                SUCCEEDED(device->CreateTexture2D(&colorStagingDesc, nullptr, postOpaqueModelColorStaging.put())) &&
                static_cast<bool>(postOpaqueModelColorStaging);

            if (hasPreModelDepthSnap) {
                context->CopyResource(preModelDepthStaging.get(), depthTex.get());
            }
            if (hasPreModelColorSnap) {
                context->CopyResource(preModelColorStaging.get(), colorTex.get());
            }

            placedModels->opaqueSubmitStats = pp::d3d11::PlacedModelSubmitStats{};
            if (hasStaticOpaqueOrCutoutModels) {
                pp::d3d11::PlacedModelSubmitStats staticOpaqueStats{};
                hr = pp::d3d11::submitPlacedModelPass(
                    renderer,
                    passTarget,
                    placedModels->mergedDrawScene,
                    placedModels->gpuCache,
                    pp::ModelPassFilter::OpaqueAndAlphaTest,
                    &staticOpaqueStats,
                    true);
                if (FAILED(hr)) {
                    std::cerr << "submitPlacedModelPass(OpaqueAndAlphaTest) failed (HRESULT 0x"
                              << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                    if (!renderer.lastError().empty()) {
                        std::cerr << " " << renderer.lastError();
                    }
                    std::cerr << "\n";
                    return 3;
                }
                accumulateModelSubmitStats(placedModels->opaqueSubmitStats, staticOpaqueStats);
            }
            if (hasActorOpaqueOrCutoutModels) {
                pp::d3d11::PlacedModelSubmitStats actorOpaqueStats{};
                if (fieldBridge.has_value()) {
                    hr = fieldBridge->submitActors(
                        renderer,
                        passTarget,
                        placedModels->gpuCache,
                        pp::ModelPassFilter::OpaqueAndAlphaTest,
                        &actorOpaqueStats,
                        true);
                } else {
                    hr = pp::d3d11::submitAnimatedActorPass(
                        renderer,
                        passTarget,
                        placedModels->actorPlayback,
                        placedModels->gpuCache,
                        pp::ModelPassFilter::OpaqueAndAlphaTest,
                        &actorOpaqueStats,
                        true);
                }
                if (FAILED(hr)) {
                    std::cerr << "submitAnimatedActorPass(OpaqueAndAlphaTest) failed (HRESULT 0x"
                              << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                    if (!renderer.lastError().empty()) {
                        std::cerr << " " << renderer.lastError();
                    }
                    std::cerr << "\n";
                    return 3;
                }
                accumulateModelSubmitStats(placedModels->opaqueSubmitStats, actorOpaqueStats);
            }

            if (placedModels->opaqueSubmitStats.batchesSubmitted > 0u) {
                if (hasPreModelDepthSnap) {
                    context->CopyResource(postOpaqueModelDepthStaging.get(), depthTex.get());
                    hasPostOpaqueModelDepthSnap = true;
                }
                if (hasPreModelColorSnap) {
                    context->CopyResource(postOpaqueModelColorStaging.get(), colorTex.get());
                    hasPostOpaqueModelColorSnap = true;
                }
            }
        }

        if (!waterBatches.empty()) {
            for (const WaterBatchEntry& entry : waterBatches) {
                ID3D11ShaderResourceView* srv = resolveBatchSrv(entry.batchIndex);
                hr = renderer.submitWaterBatch(
                    passTarget,
                    scene.batches[entry.batchIndex],
                    srv,
                    waterDepthSnapshotSrv.get(),
                    entry.fadeDepth);
                if (FAILED(hr)) {
                    reportBatchError("submitWaterBatch", entry.batchIndex, hr);
                    return 3;
                }
            }
        }

        for (std::size_t b : waterOverlayBatches) {
            ID3D11ShaderResourceView* srv = resolveBatchSrv(b);
            hr = renderer.submitBatch(passTarget, scene.batches[b], srv);
            if (FAILED(hr)) {
                reportBatchError("submitBatch", b, hr);
                return 3;
            }
        }

        if (fieldBridge.has_value()) {
            const pp::FogParams decalFog =
                !scene.batches.empty() ? scene.batches.front().fog : pp::FogParams{};
            hr = fieldBridge->submitBloodDropDecals(renderer, passTarget, decalFog);
            if (FAILED(hr)) {
                std::cerr << "fieldBridge.submitBloodDropDecals failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
                return 3;
            }
            hr = fieldBridge->submitFootprintDecals(renderer, passTarget, decalFog);
            if (FAILED(hr)) {
                std::cerr << "fieldBridge.submitFootprintDecals failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
                return 3;
            }
        }

        if (hasAlphaBlendModels) {
            if (SUCCEEDED(device->CreateTexture2D(&colorStagingDesc, nullptr, preAlphaModelColorStaging.put())) &&
                static_cast<bool>(preAlphaModelColorStaging)) {
                context->CopyResource(preAlphaModelColorStaging.get(), colorTex.get());
                hasPreAlphaModelColorSnap = true;
            }
            placedModels->alphaSubmitStats = pp::d3d11::PlacedModelSubmitStats{};
            if (hasStaticAlphaBlendModels) {
                pp::d3d11::PlacedModelSubmitStats staticAlphaStats{};
                hr = pp::d3d11::submitPlacedModelPass(
                    renderer,
                    passTarget,
                    placedModels->mergedDrawScene,
                    placedModels->gpuCache,
                    pp::ModelPassFilter::AlphaBlendOnly,
                    &staticAlphaStats,
                    true);
                if (FAILED(hr)) {
                    std::cerr << "submitPlacedModelPass(AlphaBlendOnly) failed (HRESULT 0x"
                              << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                    if (!renderer.lastError().empty()) {
                        std::cerr << " " << renderer.lastError();
                    }
                    std::cerr << "\n";
                    return 3;
                }
                accumulateModelSubmitStats(placedModels->alphaSubmitStats, staticAlphaStats);
            }
            if (hasActorAlphaBlendModels) {
                pp::d3d11::PlacedModelSubmitStats actorAlphaStats{};
                if (fieldBridge.has_value()) {
                    hr = fieldBridge->submitActors(
                        renderer,
                        passTarget,
                        placedModels->gpuCache,
                        pp::ModelPassFilter::AlphaBlendOnly,
                        &actorAlphaStats,
                        true);
                } else {
                    hr = pp::d3d11::submitAnimatedActorPass(
                        renderer,
                        passTarget,
                        placedModels->actorPlayback,
                        placedModels->gpuCache,
                        pp::ModelPassFilter::AlphaBlendOnly,
                        &actorAlphaStats,
                        true);
                }
                if (FAILED(hr)) {
                    std::cerr << "submitAnimatedActorPass(AlphaBlendOnly) failed (HRESULT 0x"
                              << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                    if (!renderer.lastError().empty()) {
                        std::cerr << " " << renderer.lastError();
                    }
                    std::cerr << "\n";
                    return 3;
                }
                accumulateModelSubmitStats(placedModels->alphaSubmitStats, actorAlphaStats);
            }
            if (placedModels->alphaSubmitStats.batchesSubmitted == 0u) {
                hasPreAlphaModelColorSnap = false;
            }
        }

        // 8. GPU readback and metrics calculation.
        context->CopyResource(colorStaging.get(), colorTex.get());
        if (hasDepthStaging) {
            context->CopyResource(depthStaging.get(), depthTex.get());
        }

        D3D11_MAPPED_SUBRESOURCE colorMapped{};
        hr = context->Map(colorStaging.get(), 0u, D3D11_MAP_READ, 0u, &colorMapped);
        pp::require(SUCCEEDED(hr) && colorMapped.pData != nullptr, "failed to map color readback texture");
        MappedSurfaceGuard colorGuard(context.get(), colorStaging.get(), 0u);

        D3D11_MAPPED_SUBRESOURCE depthMapped{};
        MappedSurfaceGuard depthGuard;
        bool depthMappedOk = false;
        if (hasDepthStaging) {
            if (SUCCEEDED(context->Map(depthStaging.get(), 0u, D3D11_MAP_READ, 0u, &depthMapped)) &&
                depthMapped.pData != nullptr) {
                depthGuard.attach(context.get(), depthStaging.get(), 0u);
                depthMappedOk = true;
            }
        }

        D3D11_MAPPED_SUBRESOURCE preModelDepthMapped{};
        D3D11_MAPPED_SUBRESOURCE postOpaqueModelDepthMapped{};
        D3D11_MAPPED_SUBRESOURCE preModelColorMapped{};
        D3D11_MAPPED_SUBRESOURCE postOpaqueModelColorMapped{};
        D3D11_MAPPED_SUBRESOURCE preAlphaModelColorMapped{};
        MappedSurfaceGuard preModelDepthGuard;
        MappedSurfaceGuard postOpaqueModelDepthGuard;
        MappedSurfaceGuard preModelColorGuard;
        MappedSurfaceGuard postOpaqueModelColorGuard;
        MappedSurfaceGuard preAlphaModelColorGuard;
        bool modelDepthDiffMappedOk = false;
        bool modelColorDiffMappedOk = false;
        bool modelAlphaDiffMappedOk = false;

        if (placedModels.has_value()) {
            if (hasPreModelDepthSnap && hasPostOpaqueModelDepthSnap) {
                if (SUCCEEDED(context->Map(preModelDepthStaging.get(), 0u, D3D11_MAP_READ, 0u, &preModelDepthMapped)) &&
                    preModelDepthMapped.pData != nullptr) {
                    preModelDepthGuard.attach(context.get(), preModelDepthStaging.get(), 0u);
                    if (SUCCEEDED(context->Map(postOpaqueModelDepthStaging.get(), 0u, D3D11_MAP_READ, 0u, &postOpaqueModelDepthMapped)) &&
                        postOpaqueModelDepthMapped.pData != nullptr) {
                        postOpaqueModelDepthGuard.attach(context.get(), postOpaqueModelDepthStaging.get(), 0u);
                        modelDepthDiffMappedOk = true;
                    } else {
                        preModelDepthGuard.unmap();
                    }
                }
            }
            if (hasPreModelColorSnap && hasPostOpaqueModelColorSnap) {
                if (SUCCEEDED(context->Map(preModelColorStaging.get(), 0u, D3D11_MAP_READ, 0u, &preModelColorMapped)) &&
                    preModelColorMapped.pData != nullptr) {
                    preModelColorGuard.attach(context.get(), preModelColorStaging.get(), 0u);
                    if (SUCCEEDED(context->Map(postOpaqueModelColorStaging.get(), 0u, D3D11_MAP_READ, 0u, &postOpaqueModelColorMapped)) &&
                        postOpaqueModelColorMapped.pData != nullptr) {
                        postOpaqueModelColorGuard.attach(context.get(), postOpaqueModelColorStaging.get(), 0u);
                        modelColorDiffMappedOk = true;
                    } else {
                        preModelColorGuard.unmap();
                    }
                }
            }
            if (hasPreAlphaModelColorSnap) {
                if (SUCCEEDED(context->Map(preAlphaModelColorStaging.get(), 0u, D3D11_MAP_READ, 0u, &preAlphaModelColorMapped)) &&
                    preAlphaModelColorMapped.pData != nullptr) {
                    preAlphaModelColorGuard.attach(context.get(), preAlphaModelColorStaging.get(), 0u);
                    modelAlphaDiffMappedOk = true;
                }
            }
        }
        const bool measureModelGpuVisibility =
            placedModels.has_value() &&
            (modelDepthDiffMappedOk || modelColorDiffMappedOk || modelAlphaDiffMappedOk);
        std::vector<std::size_t> inFrustumModelVisIndices;
        if (placedModels.has_value()) {
            placedModels->readbackVisibility.measuredGpuPixels = measureModelGpuVisibility;
            for (std::size_t vi = 0u; vi < placedModels->instanceVisibility.size(); ++vi) {
                auto& iv = placedModels->instanceVisibility[vi];
                if (!iv.inFrustum) {
                    iv.screenPixelStatus = InstanceScreenPixelStatus::OutsideFrustumZero;
                } else if (iv.coarseVisibilityOnly) {
                    iv.screenPixelStatus = InstanceScreenPixelStatus::UnmeasuredCoarseAabb;
                } else if (iv.hasScreenBox && measureModelGpuVisibility) {
                    iv.screenPixelStatus = InstanceScreenPixelStatus::Measured;
                    inFrustumModelVisIndices.push_back(vi);
                } else {
                    iv.screenPixelStatus = InstanceScreenPixelStatus::UnmeasuredNoGpuDiff;
                }
            }
        }

        const std::size_t pixelCount =
            static_cast<std::size_t>(opts.width) * static_cast<std::size_t>(opts.height);
        std::vector<std::uint8_t> bgrPixels(pixelCount * 3u);

        RenderMetrics metrics{};
        metrics.totalPixels = static_cast<std::uint64_t>(pixelCount);
        metrics.usedDepthCoverage = depthMappedOk;
        double sumLumaAll = 0.0;
        double sumLumaTerrain = 0.0;
        double minLumaTerrain = 255.0;
        double maxLumaTerrain = 0.0;

        struct OpenWallReadbackStats {
            bool active = false;
            std::uint64_t coveredPixels = 0u;
            std::uint64_t visibleBeforeFogEndPixels = 0u;
            std::uint64_t visibleVis10Pixels = 0u;
            std::uint64_t opaqueFogCoveredPixels = 0u;
            std::uint64_t colorDistinctPixels = 0u;
            std::uint64_t beyondStartPixels = 0u;
            std::uint64_t bandBeforeStartPixels = 0u;
            std::uint64_t bandFogMidPixels = 0u;
            std::uint64_t bandFogFarPixels = 0u;
            std::uint64_t bandFogOpaquePixels = 0u;
            std::uint64_t bandNearClipCapPixels = 0u;
            std::uint64_t bottomRowMissPixels = 0u;
            std::uint64_t midColHolePixels = 0u;
            std::uint64_t farClipTopCols = 0u;
            std::uint64_t farClipSeamCols = 0u;
            int farClipSeamMaxRgbDelta = 0;
            double minDepth = 0.0;
            double p10Depth = 0.0;
            double p25Depth = 0.0;
            double p50Depth = 0.0;
            double p75Depth = 0.0;
            double p90Depth = 0.0;
            double p95Depth = 0.0;
            double maxDepth = 0.0;
            double meanDepth = 0.0;
        };
        OpenWallReadbackStats openReadback{};
        const bool collectFogMetrics = fogViewState.has_value();
        const bool collectOpenReadback =
            !walkRuntime.has_value() && isOpenFogView(opts.fogView) && depthMappedOk &&
            fogViewState.has_value();
        metrics.hasFogVisibilityMetrics = collectFogMetrics;
        metrics.hasDepthFogMetrics = collectFogMetrics && depthMappedOk;
        std::vector<float> openCoveredDepths;
        std::vector<bool> openColSawCovered;
        std::vector<std::uint8_t> prevRowR;
        std::vector<std::uint8_t> prevRowG;
        std::vector<std::uint8_t> prevRowB;
        double openDepthSum = 0.0;
        const double openNearP = static_cast<double>(camera.perspective.nearPlane);
        const double openFarP = static_cast<double>(camera.perspective.farPlane);
        const bool activeFogEnabled =
            fogViewState.has_value() && fogViewState->viewFog.fog.enabled;
        const double openFogStart = fogViewState.has_value()
            ? static_cast<double>(fogViewState->viewFog.fog.start)
            : 0.0;
        const double openFogEnd = fogViewState.has_value()
            ? static_cast<double>(fogViewState->viewFog.fog.end)
            : openFarP;
        const double openVisibleFogLimit = std::min(openFarP, openFogEnd);
        const double openFogMid = 0.5 * (openFogStart + openVisibleFogLimit);
        const double openNearClipCap = openFarP * 0.95;
        const bool openGuardActive =
            fogViewState.has_value() && fogViewState->farClipGuardActive;
        const double openGuardStart = openGuardActive
            ? static_cast<double>(fogViewState->farClipGuardStart)
            : 0.0;
        const double openGuardEnd = openGuardActive
            ? static_cast<double>(fogViewState->farClipGuardEnd)
            : openFarP;
        const std::uint8_t activeFogR8 = fogViewState.has_value()
            ? floatToByte(fogViewState->viewFog.fog.color[0])
            : 0u;
        const std::uint8_t activeFogG8 = fogViewState.has_value()
            ? floatToByte(fogViewState->viewFog.fog.color[1])
            : 0u;
        const std::uint8_t activeFogB8 = fogViewState.has_value()
            ? floatToByte(fogViewState->viewFog.fog.color[2])
            : 0u;
        if (collectOpenReadback) {
            openReadback.active = true;
            openCoveredDepths.reserve(pixelCount);
            openColSawCovered.assign(opts.width, false);
            prevRowR.assign(opts.width, 0u);
            prevRowG.assign(opts.width, 0u);
            prevRowB.assign(opts.width, 0u);
        }

        for (std::uint32_t y = 0u; y < opts.height; ++y) {
            const auto* colorRow =
                static_cast<const std::uint8_t*>(colorMapped.pData) +
                static_cast<std::size_t>(y) * static_cast<std::size_t>(colorMapped.RowPitch);
            const float* depthRow = depthMappedOk
                ? reinterpret_cast<const float*>(
                      static_cast<const std::uint8_t*>(depthMapped.pData) +
                      static_cast<std::size_t>(y) * static_cast<std::size_t>(depthMapped.RowPitch))
                : nullptr;
            const float* preModelDepthRow = modelDepthDiffMappedOk
                ? reinterpret_cast<const float*>(
                      static_cast<const std::uint8_t*>(preModelDepthMapped.pData) +
                      static_cast<std::size_t>(y) * static_cast<std::size_t>(preModelDepthMapped.RowPitch))
                : nullptr;
            const float* postOpaqueModelDepthRow = modelDepthDiffMappedOk
                ? reinterpret_cast<const float*>(
                      static_cast<const std::uint8_t*>(postOpaqueModelDepthMapped.pData) +
                      static_cast<std::size_t>(y) * static_cast<std::size_t>(postOpaqueModelDepthMapped.RowPitch))
                : nullptr;
            const std::uint8_t* preModelColorRow = modelColorDiffMappedOk
                ? (static_cast<const std::uint8_t*>(preModelColorMapped.pData) +
                   static_cast<std::size_t>(y) * static_cast<std::size_t>(preModelColorMapped.RowPitch))
                : nullptr;
            const std::uint8_t* postOpaqueModelColorRow = modelColorDiffMappedOk
                ? (static_cast<const std::uint8_t*>(postOpaqueModelColorMapped.pData) +
                   static_cast<std::size_t>(y) * static_cast<std::size_t>(postOpaqueModelColorMapped.RowPitch))
                : nullptr;
            const std::uint8_t* preAlphaModelColorRow = modelAlphaDiffMappedOk
                ? (static_cast<const std::uint8_t*>(preAlphaModelColorMapped.pData) +
                   static_cast<std::size_t>(y) * static_cast<std::size_t>(preAlphaModelColorMapped.RowPitch))
                : nullptr;

            for (std::uint32_t x = 0u; x < opts.width; ++x) {
                const std::size_t src = static_cast<std::size_t>(x) * 4u;
                const std::uint8_t r = colorRow[src + 0u];
                const std::uint8_t g = colorRow[src + 1u];
                const std::uint8_t b = colorRow[src + 2u];
                const std::uint8_t a = colorRow[src + 3u];

                const std::size_t dst =
                    (static_cast<std::size_t>(y) * static_cast<std::size_t>(opts.width) +
                     static_cast<std::size_t>(x)) * 3u;
                bgrPixels[dst + 0u] = b;
                bgrPixels[dst + 1u] = g;
                bgrPixels[dst + 2u] = r;

                const double luma =
                    0.2126 * static_cast<double>(r) +
                    0.7152 * static_cast<double>(g) +
                    0.0722 * static_cast<double>(b);
                sumLumaAll += luma;

                const bool covered = depthRow ? (depthRow[x] < 1.0f) : (a > 0u);
                double viewZ = openFarP;
                bool hasViewZ = false;
                if (covered) {
                    ++metrics.coveredPixels;
                    sumLumaTerrain += luma;
                    minLumaTerrain = std::min(minLumaTerrain, luma);
                    maxLumaTerrain = std::max(maxLumaTerrain, luma);

                    if (collectFogMetrics) {
                        const int dr = std::abs(static_cast<int>(r) - static_cast<int>(activeFogR8));
                        const int dg = std::abs(static_cast<int>(g) - static_cast<int>(activeFogG8));
                        const int db = std::abs(static_cast<int>(b) - static_cast<int>(activeFogB8));
                        const int fogRgbDelta = std::max(dr, std::max(dg, db));
                        if (fogRgbDelta >= 4) {
                            ++metrics.colorDistinctPixels;
                            if (collectOpenReadback) {
                                ++openReadback.colorDistinctPixels;
                            }
                        }

                        if (depthRow != nullptr) {
                            const double zNdc = static_cast<double>(depthRow[x]);
                            const double denom = openFarP - zNdc * (openFarP - openNearP);
                            viewZ = (std::isfinite(denom) && denom > 0.0)
                                ? std::min(openFarP, std::max(openNearP, (openNearP * openFarP) / denom))
                                : openFarP;
                            hasViewZ = true;

                            const double distFog = (activeFogEnabled && openFogEnd > openFogStart)
                                ? std::max(0.0, std::min(1.0, (viewZ - openFogStart) / (openFogEnd - openFogStart)))
                                : 0.0;
                            double effectiveDistFog = distFog;
                            if (activeFogEnabled && openGuardActive && openGuardEnd > openGuardStart) {
                                const double guardT =
                                    (viewZ - openGuardStart) / (openGuardEnd - openGuardStart);
                                const double guardFade =
                                    pp::detail::boundary_fog::smootherstep01(guardT);
                                effectiveDistFog = distFog + (1.0 - distFog) * guardFade;
                            }
                            const double distVis = 1.0 - effectiveDistFog;
                            const bool isOpaqueDistFog = activeFogEnabled &&
                                (openGuardActive ? (viewZ >= openGuardEnd) : (viewZ >= openFogEnd));
                            if (!isOpaqueDistFog) {
                                ++metrics.nonOpaqueCoveredPixels;
                                if (collectOpenReadback) {
                                    ++openReadback.visibleBeforeFogEndPixels;
                                }
                            } else {
                                ++metrics.opaqueFogCoveredPixels;
                                if (collectOpenReadback) {
                                    ++openReadback.opaqueFogCoveredPixels;
                                }
                            }
                            if (distVis >= 0.10) {
                                ++metrics.visibleVis10Pixels;
                                if (collectOpenReadback) {
                                    ++openReadback.visibleVis10Pixels;
                                }
                            }
                        }
                    }
                }
                if (measureModelGpuVisibility) {
                    bool opaqueModelDrew = false;
                    if (preModelDepthRow != nullptr && postOpaqueModelDepthRow != nullptr &&
                        postOpaqueModelDepthRow[x] < preModelDepthRow[x]) {
                        opaqueModelDrew = true;
                    }
                    if (!opaqueModelDrew &&
                        preModelColorRow != nullptr && postOpaqueModelColorRow != nullptr) {
                        if (postOpaqueModelColorRow[src + 0u] != preModelColorRow[src + 0u] ||
                            postOpaqueModelColorRow[src + 1u] != preModelColorRow[src + 1u] ||
                            postOpaqueModelColorRow[src + 2u] != preModelColorRow[src + 2u]) {
                            opaqueModelDrew = true;
                        }
                    }

                    bool occludedByWater = false;
                    if (opaqueModelDrew && depthRow != nullptr && postOpaqueModelDepthRow != nullptr &&
                        depthRow[x] < postOpaqueModelDepthRow[x]) {
                        occludedByWater = true;
                    }

                    bool alphaModelDrew = false;
                    if (preAlphaModelColorRow != nullptr) {
                        if (r != preAlphaModelColorRow[src + 0u] ||
                            g != preAlphaModelColorRow[src + 1u] ||
                            b != preAlphaModelColorRow[src + 2u]) {
                            alphaModelDrew = true;
                        }
                    }

                    auto& mv = placedModels->readbackVisibility;
                    if (opaqueModelDrew && occludedByWater) {
                        ++mv.waterOccludedPixels;
                    }
                    const bool opaqueModelVisible = opaqueModelDrew && !occludedByWater;
                    if (opaqueModelVisible || alphaModelDrew) {
                        ++mv.visiblePixels;
                        if (opaqueModelVisible) {
                            ++mv.opaqueVisiblePixels;
                        }
                        if (alphaModelDrew) {
                            ++mv.alphaVisiblePixels;
                        }
                        if (!mv.hasScreenBbox) {
                            mv.hasScreenBbox = true;
                            mv.minPxX = x;
                            mv.maxPxX = x;
                            mv.minPxY = y;
                            mv.maxPxY = y;
                        } else {
                            mv.minPxX = std::min(mv.minPxX, x);
                            mv.maxPxX = std::max(mv.maxPxX, x);
                            mv.minPxY = std::min(mv.minPxY, y);
                            mv.maxPxY = std::max(mv.maxPxY, y);
                        }

                        double pxViewZ = viewZ;
                        bool pxHasViewZ = hasViewZ;
                        if (!pxHasViewZ && depthRow != nullptr && covered) {
                            const double zNdc = static_cast<double>(depthRow[x]);
                            const double denom = openFarP - zNdc * (openFarP - openNearP);
                            pxViewZ = (std::isfinite(denom) && denom > 0.0)
                                ? std::min(openFarP, std::max(openNearP, (openNearP * openFarP) / denom))
                                : openFarP;
                            pxHasViewZ = true;
                        }
                        if (pxHasViewZ) {
                            mv.hasDepthRange = true;
                            mv.minViewZ = std::min(mv.minViewZ, pxViewZ);
                            mv.maxViewZ = std::max(mv.maxViewZ, pxViewZ);
                        }

                        if (collectFogMetrics) {
                            const int mdr = std::abs(static_cast<int>(r) - static_cast<int>(activeFogR8));
                            const int mdg = std::abs(static_cast<int>(g) - static_cast<int>(activeFogG8));
                            const int mdb = std::abs(static_cast<int>(b) - static_cast<int>(activeFogB8));
                            if (std::max(mdr, std::max(mdg, mdb)) >= 4) {
                                ++mv.colorDistinctPixels;
                            }
                            if (pxHasViewZ) {
                                const double distFog = (activeFogEnabled && openFogEnd > openFogStart)
                                    ? std::max(0.0, std::min(1.0, (pxViewZ - openFogStart) / (openFogEnd - openFogStart)))
                                    : 0.0;
                                double effFog = distFog;
                                if (activeFogEnabled && openGuardActive && openGuardEnd > openGuardStart) {
                                    const double guardT =
                                        (pxViewZ - openGuardStart) / (openGuardEnd - openGuardStart);
                                    const double guardFade =
                                        pp::detail::boundary_fog::smootherstep01(guardT);
                                    effFog = distFog + (1.0 - distFog) * guardFade;
                                }
                                const bool isOpaqueFog = activeFogEnabled &&
                                    (openGuardActive ? (pxViewZ >= openGuardEnd) : (pxViewZ >= openFogEnd));
                                if (!isOpaqueFog) {
                                    ++mv.nonOpaqueFogPixels;
                                }
                                if ((1.0 - effFog) >= 0.10) {
                                    ++mv.vis10Pixels;
                                }
                            }
                        } else {
                            ++mv.nonOpaqueFogPixels;
                            ++mv.vis10Pixels;
                            ++mv.colorDistinctPixels;
                        }

                        for (std::size_t visIdx : inFrustumModelVisIndices) {
                            auto& inst = placedModels->instanceVisibility[visIdx];
                            if (x < inst.projMinX || x > inst.projMaxX ||
                                y < inst.projMinY || y > inst.projMaxY) {
                                continue;
                            }
                            if (pxHasViewZ) {
                                const double zTol = std::max(
                                    0.05, 0.01 * std::max(1.0, inst.maxViewZ - inst.minViewZ));
                                if (pxViewZ < inst.minViewZ - zTol || pxViewZ > inst.maxViewZ + zTol) {
                                    continue;
                                }
                            }
                            ++inst.estimatedVisiblePixels;
                        }
                    }
                }
                if (collectOpenReadback) {
                    if (covered && hasViewZ) {
                        if (!openColSawCovered[x] && y > 0u && viewZ >= openNearClipCap) {
                            ++openReadback.farClipTopCols;
                            const int seamDr = std::abs(static_cast<int>(r) - static_cast<int>(prevRowR[x]));
                            const int seamDg = std::abs(static_cast<int>(g) - static_cast<int>(prevRowG[x]));
                            const int seamDb = std::abs(static_cast<int>(b) - static_cast<int>(prevRowB[x]));
                            const int seamDelta = std::max(seamDr, std::max(seamDg, seamDb));
                            if (seamDelta > openReadback.farClipSeamMaxRgbDelta) {
                                openReadback.farClipSeamMaxRgbDelta = seamDelta;
                            }
                            if (seamDelta >= 4) {
                                ++openReadback.farClipSeamCols;
                            }
                        }
                        openColSawCovered[x] = true;
                        ++openReadback.coveredPixels;
                        openCoveredDepths.push_back(static_cast<float>(viewZ));
                        openDepthSum += viewZ;
                        if (viewZ <= openFogStart) {
                            ++openReadback.bandBeforeStartPixels;
                        } else {
                            ++openReadback.beyondStartPixels;
                            const bool isOpaqueBand = activeFogEnabled &&
                                (openGuardActive ? (viewZ >= openGuardEnd) : (viewZ >= openFogEnd));
                            if (isOpaqueBand) {
                                ++openReadback.bandFogOpaquePixels;
                            } else if (viewZ <= openFogMid) {
                                ++openReadback.bandFogMidPixels;
                            } else {
                                ++openReadback.bandFogFarPixels;
                            }
                            if (viewZ >= openNearClipCap) {
                                ++openReadback.bandNearClipCapPixels;
                            }
                        }
                    } else if (!covered) {
                        if (openColSawCovered[x]) {
                            ++openReadback.midColHolePixels;
                        }
                        if (y + 1u == opts.height) {
                            ++openReadback.bottomRowMissPixels;
                        }
                    }
                    prevRowR[x] = r;
                    prevRowG[x] = g;
                    prevRowB[x] = b;
                }
            }
        }

        if (collectOpenReadback && !openCoveredDepths.empty()) {
            std::sort(openCoveredDepths.begin(), openCoveredDepths.end());
            auto quantF = [&](double q) noexcept -> double {
                const double pos = q * static_cast<double>(openCoveredDepths.size() - 1u);
                const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
                const std::size_t hi = std::min(openCoveredDepths.size() - 1u, lo + 1u);
                const double frac = pos - static_cast<double>(lo);
                return static_cast<double>(openCoveredDepths[lo]) +
                       frac * (static_cast<double>(openCoveredDepths[hi]) -
                               static_cast<double>(openCoveredDepths[lo]));
            };
            openReadback.minDepth = static_cast<double>(openCoveredDepths.front());
            openReadback.p10Depth = quantF(0.10);
            openReadback.p25Depth = quantF(0.25);
            openReadback.p50Depth = quantF(0.50);
            openReadback.p75Depth = quantF(0.75);
            openReadback.p90Depth = quantF(0.90);
            openReadback.p95Depth = quantF(0.95);
            openReadback.maxDepth = static_cast<double>(openCoveredDepths.back());
            openReadback.meanDepth = openDepthSum / static_cast<double>(openCoveredDepths.size());
        }

        if (metrics.totalPixels > 0u) {
            const double invTotal = 100.0 / static_cast<double>(metrics.totalPixels);
            metrics.coveragePercent = static_cast<double>(metrics.coveredPixels) * invTotal;
            metrics.nonOpaqueCoveragePercent =
                static_cast<double>(metrics.nonOpaqueCoveredPixels) * invTotal;
            metrics.visibleVis10CoveragePercent =
                static_cast<double>(metrics.visibleVis10Pixels) * invTotal;
            metrics.opaqueFogCoveragePercent =
                static_cast<double>(metrics.opaqueFogCoveredPixels) * invTotal;
            metrics.colorDistinctCoveragePercent =
                static_cast<double>(metrics.colorDistinctPixels) * invTotal;
            metrics.meanLumaAll = sumLumaAll / static_cast<double>(metrics.totalPixels);
        }
        if (metrics.coveredPixels > 0u) {
            metrics.meanLumaTerrain = sumLumaTerrain / static_cast<double>(metrics.coveredPixels);
            metrics.minLumaTerrain = minLumaTerrain;
            metrics.maxLumaTerrain = maxLumaTerrain;
        }

        // Unmap staging textures before optional reticle overlay and PNG encoding.
        preAlphaModelColorGuard.unmap();
        postOpaqueModelColorGuard.unmap();
        preModelColorGuard.unmap();
        postOpaqueModelDepthGuard.unmap();
        preModelDepthGuard.unmap();
        depthGuard.unmap();
        colorGuard.unmap();

        // Draw field overlays (hurt flash, OOB banner, high-contrast reticle) onto the
        // offscreen color target after scene-only metrics readback so model/fog metrics
        // remain uncontaminated while the output PNG renders the actual D3D11 overlays.
        renderer.setNightVisionActive(false);
        if (fieldBridge.has_value() && fieldBridge->isReticleReady()) {
            hr = fieldBridge->drawFieldOverlays(renderer, passTarget);
            if (FAILED(hr)) {
                std::cerr << "fieldBridge.drawFieldOverlays failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
                return 3;
            }
            context->CopyResource(colorStaging.get(), colorTex.get());
            D3D11_MAPPED_SUBRESOURCE reticleMapped{};
            hr = context->Map(colorStaging.get(), 0u, D3D11_MAP_READ, 0u, &reticleMapped);
            pp::require(SUCCEEDED(hr) && reticleMapped.pData != nullptr,
                        "failed to map post-reticle color readback texture");
            MappedSurfaceGuard reticleGuard(context.get(), colorStaging.get(), 0u);
            std::uint64_t reticleChangedPixels = 0u;
            for (std::uint32_t y = 0u; y < opts.height; ++y) {
                const auto* colorRow =
                    static_cast<const std::uint8_t*>(reticleMapped.pData) +
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(reticleMapped.RowPitch);
                for (std::uint32_t x = 0u; x < opts.width; ++x) {
                    const std::size_t src = static_cast<std::size_t>(x) * 4u;
                    const std::uint8_t r = colorRow[src + 0u];
                    const std::uint8_t g = colorRow[src + 1u];
                    const std::uint8_t b = colorRow[src + 2u];
                    const std::size_t dst =
                        (static_cast<std::size_t>(y) * static_cast<std::size_t>(opts.width) +
                         static_cast<std::size_t>(x)) * 3u;
                    if (bgrPixels[dst + 0u] != b ||
                        bgrPixels[dst + 1u] != g ||
                        bgrPixels[dst + 2u] != r) {
                        ++reticleChangedPixels;
                    }
                    bgrPixels[dst + 0u] = b;
                    bgrPixels[dst + 1u] = g;
                    bgrPixels[dst + 2u] = r;
                }
            }
            reticleGuard.unmap();
            fieldBridge->recordOffscreenReticleReadbackPixels(reticleChangedPixels);
        }

        // 9. Save PNG via WIC.
        hr = writePngViaWic(opts.outputPngPath, opts.width, opts.height, bgrPixels);
        if (FAILED(hr)) {
            std::cerr << "Failed to write output PNG via WIC (HRESULT 0x"
                      << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")\n";
            return 4;
        }

        // 10. Summarize binding counts, geometry, camera, and readback metrics.
        std::size_t directMatches = 0u;
        std::size_t catalogCompositeFull = 0u;
        std::size_t catalogCompositeTwoPart = 0u;
        std::size_t scopedMatches = 0u;
        std::size_t unresolvedNotInCatalog = 0u;
        std::size_t unresolvedAmbiguousCatalog = 0u;
        std::size_t unresolvedStxMissing = 0u;
        std::size_t unresolvedStxAmbiguous = 0u;
        std::size_t unresolvedUploadFailed = 0u;
        std::size_t boundSlots = 0u;

        for (const auto& slot : slots) {
            if (slot.gpuBound) {
                ++boundSlots;
                if (slot.resolvedViaScope) {
                    ++scopedMatches;
                }
            }
            switch (slot.kind) {
                case SlotResolutionKind::DirectMaterial: ++directMatches; break;
                case SlotResolutionKind::CatalogCompositeFull: ++catalogCompositeFull; break;
                case SlotResolutionKind::CatalogCompositeTwoPart: ++catalogCompositeTwoPart; break;
                case SlotResolutionKind::UnresolvedNotInCatalog: ++unresolvedNotInCatalog; break;
                case SlotResolutionKind::UnresolvedAmbiguousCatalog: ++unresolvedAmbiguousCatalog; break;
                case SlotResolutionKind::UnresolvedCatalogStxMissing: ++unresolvedStxMissing; break;
                case SlotResolutionKind::UnresolvedCatalogStxAmbiguous: ++unresolvedStxAmbiguous; break;
                case SlotResolutionKind::UnresolvedStxUploadFailed: ++unresolvedUploadFailed; break;
            }
        }
        const std::size_t unresolvedSlots = slots.size() - boundSlots;

        std::cout << std::fixed << std::setprecision(2);
        std::cout << "zone_file=" << opts.zonePath.filename().string()
                  << " grid=" << zoneMap.header.width << "x" << zoneMap.header.height
                  << " scale=" << zoneMap.header.scale
                  << " vertices=" << zoneMap.vertices.size()
                  << " triangles=" << zoneMap.triangles.size()
                  << " textures=" << zoneMap.textures.size()
                  << " max_layers=" << maxLayersPerFace
                  << " zero_layer_faces=" << scene.stats.zeroLayerFaces << "\n";

        std::cout << "bounds_min=(" << bounds.minP.x << "," << bounds.minP.y << "," << bounds.minP.z << ")"
                  << " bounds_max=(" << bounds.maxP.x << "," << bounds.maxP.y << "," << bounds.maxP.z << ")"
                  << " used_vertices=" << bounds.usedVertexCount << "\n";

        std::cout << "stx_corpus_files=" << corpus.entries.size()
                  << " numeric_prefixed=" << corpus.prefixedCount
                  << " distinct_labels=" << corpus.index.distinctExactLabelCount()
                  << " duplicate_labels=" << corpus.index.duplicateExactLabelCount()
                  << " ambiguous_basenames=" << corpus.index.ambiguousBasenameCount()
                  << " skipped_invalid_labels=" << corpus.skippedInvalidLabel
                  << " scoped_files=" << scopedCorpus.fileCount << "\n";

        if (externalImages.has_value()) {
            std::string imagesRootLabel = opts.imagesDir->filename().string();
            if (imagesRootLabel.empty() && opts.imagesDir->has_parent_path()) {
                imagesRootLabel = opts.imagesDir->parent_path().filename().string();
            }
            if (imagesRootLabel.empty()) {
                imagesRootLabel = opts.imagesDir->string();
            }
            std::cout << "external_image_corpus"
                      << " root=\"" << imagesRootLabel << "\""
                      << " jpeg_files=" << externalImages->entries.size()
                      << " rgb_candidates=" << externalImages->rgbCandidateCount
                      << " alpha_companions=" << externalImages->alphaCompanionCount
                      << " dirs_visited=" << externalImages->directoriesVisited
                      << " skipped_symlinks=" << externalImages->skippedSymlinks
                      << " skipped_unsafe=" << externalImages->skippedUnsafePaths
                      << " skipped_non_jpeg=" << externalImages->skippedNonJpeg << "\n";
        }

        std::cout << "catalog_records=" << catalog.records.size()
                  << " kind24_items=" << kind24Items.size()
                  << " stexturedata_children=" << textureDataChildren
                  << " kind24_resolved_stx=" << kind24WithStx
                  << " kind24_scoped_stx=" << kind24ScopedStx << "\n";

        std::cout << "bindings_total=" << slots.size()
                  << " bound_real_stx=" << boundSlots
                  << " unresolved_diagnostic=" << unresolvedSlots
                  << " direct=" << directMatches
                  << " catalog_composite_full=" << catalogCompositeFull
                  << " catalog_composite_two_part=" << catalogCompositeTwoPart
                  << " scoped=" << scopedMatches << "\n";

        std::cout << "unresolved_breakdown"
                  << " not_in_catalog=" << unresolvedNotInCatalog
                  << " ambiguous_catalog=" << unresolvedAmbiguousCatalog
                  << " stx_missing=" << unresolvedStxMissing
                  << " stx_ambiguous=" << unresolvedStxAmbiguous
                  << " stx_upload_failed=" << unresolvedUploadFailed << "\n";

        std::cout << "gpu_stx_uploads"
                  << " unique_declared_mips=" << uploadedUniqueDeclaredMips
                  << " unique_base_only=" << uploadedUniqueBaseOnly
                  << " unique_failed=" << uploadedUniqueFailed << "\n";

        std::cout << "scene_draw"
                  << " batches_total=" << scene.batches.size()
                  << " batches_real_stx=" << batchesResolved
                  << " batches_diagnostic=" << batchesDiagnostic
                  << " batches_layer0=" << batchesLayer0
                  << " batches_overlay=" << batchesOverlay
                  << " triangles_total=" << scene.stats.emittedTriangles
                  << " triangles_real_stx=" << trianglesResolved
                  << " triangles_diagnostic=" << trianglesDiagnostic
                  << " out_of_unit_uv_corners=" << scene.stats.outOfUnitUvCorners
                  << " non_binary_alpha_corners=" << scene.stats.nonBinaryAlphaCorners << "\n";

        const double rawColorMean =
            rawColorSamples > 0u ? (static_cast<double>(rawColorSum) / static_cast<double>(rawColorSamples)) : 0.0;
        const unsigned rawColorMinOut = rawColorSamples > 0u ? static_cast<unsigned>(rawColorMin) : 0u;
        const unsigned rawColorMaxOut = rawColorSamples > 0u ? static_cast<unsigned>(rawColorMax) : 0u;
        std::cout << "zone_raw_vertex_rgb"
                  << " min=" << rawColorMinOut
                  << " mean=" << rawColorMean
                  << " max=" << rawColorMaxOut << "\n";

        std::cout << "camera"
                  << " viewport=" << opts.width << "x" << opts.height
                  << " feature_level=" << featureLevelLabel(featureLevel)
                  << " elev_deg=" << camera.elevationDeg
                  << " azim_deg=" << camera.azimuthDeg
                  << " fov_y_deg=" << camera.fovYDeg
                  << " eye=(" << camera.pose.eye.x << "," << camera.pose.eye.y << "," << camera.pose.eye.z << ")"
                  << " target=(" << camera.target.x << "," << camera.target.y << "," << camera.target.z << ")"
                  << " distance=" << camera.distance
                  << " near=" << camera.perspective.nearPlane
                  << " far=" << camera.perspective.farPlane
                  << " proj_ndc_x=[" << camera.projMinNdcX << "," << camera.projMaxNdcX << "]"
                  << " proj_ndc_y=[" << camera.projMinNdcY << "," << camera.projMaxNdcY << "]";
        if (walkRuntime.has_value()) {
            const WalkFovDiagnostics camFovDiag = resolveWalkFovDiagnostics(
                kFogViewFovYDeg,
                camera.fovYDeg,
                fieldBridge.has_value() ? fieldBridge->effectiveZoom() : 1.0f,
                fieldBridge.has_value(),
                camera.perspective.verticalFovRadians);
            std::cout << " base_fov_y_deg=" << camFovDiag.baseFovYDeg
                      << " base_fov_y_source=" << camFovDiag.baseFovSource
                      << " effective_fov_y_deg=" << camFovDiag.effectiveFovYDeg
                      << " effective_fov_y_source=" << camFovDiag.effectiveFovSource
                      << " proj_fov_y_rad=" << camFovDiag.projFovYRad
                      << " aim_zoom=" << camFovDiag.aimZoom;
        }
        std::cout << "\n";

        if (fogViewState.has_value()) {
            const auto& cfg = fogViewState->policy.viewConfig();
            const auto& sf = fogViewState->stockFog;
            const bool atExactOrigRange = (fogViewState->viewFog.boundaryDistance <= 0.f);
            const bool atPureCustomRange = (fogViewState->viewFog.boundaryDistance >= cfg.blendWidth);
            const bool wallFogClamped = fogViewState->wallFogClamped;
            const float farClipFogOpacity = pp::evaluateLinearFogOpacity(
                fogViewState->viewFog.fog, fogViewState->viewFog.farClip);
            const char* colorSource = sf.resolved ? "stock_stex_tod" : "illustrative_palette";
            const char* origRangeSource = !sf.resolved
                ? "illustrative_scale_relative"
                : (wallFogClamped
                       ? "stock_stex_tod_clamped_to_hunt_ui_high_far"
                       : "stock_stex_tod_and_hunt_ui_high_far");
            const CustomFogRangePreset customPreset = fogViewState->customFogRange.preset;
            const bool isStockUiCustom =
                sf.resolved &&
                (customPreset == CustomFogRangePreset::High ||
                 customPreset == CustomFogRangePreset::Low);
            const char* customRangeSource = fogViewState->customRangeSource;
            const char* activeRangeSource = !sf.resolved
                ? (atExactOrigRange
                       ? origRangeSource
                       : (atPureCustomRange
                              ? customRangeSource
                              : "blended_illustrative_orig_and_custom"))
                : (atExactOrigRange
                       ? origRangeSource
                       : (atPureCustomRange
                              ? customRangeSource
                              : (customPreset == CustomFogRangePreset::High
                                     ? (wallFogClamped
                                            ? "blended_clamped_wall_orig_and_stock_ui_high_custom"
                                            : "blended_stock_orig_and_stock_ui_high_custom")
                                     : (customPreset == CustomFogRangePreset::Low
                                            ? (wallFogClamped
                                                   ? "blended_clamped_wall_orig_and_stock_ui_low_custom"
                                                   : "blended_stock_orig_and_stock_ui_low_custom")
                                            : (wallFogClamped
                                                   ? "blended_clamped_wall_orig_and_user_custom_distance"
                                                   : "blended_stock_orig_and_user_custom_distance")))));
            const char* compositionScope = !sf.resolved
                ? "offline_static_png_approximation_not_authentic_walls"
                : (effectiveFogView == FogViewMode::Matched
                       ? (fogViewState->fogInsetPercent.has_value()
                              ? "offline_static_png_matched_inset_blended_boundary_fog_with_stock_stex_color"
                              : "offline_static_png_matched_midmap_custom_interior_with_stock_stex_color")
                       : (isInteriorFogView(effectiveFogView)
                              ? (isStockUiCustom
                                     ? "offline_static_png_stock_ui_derived_interior_with_stock_stex_color"
                                     : "offline_static_png_user_custom_distance_interior_with_stock_stex_color")
                              : (wallFogClamped
                                     ? "offline_static_png_mandatory_clamped_wall_fog_and_outer_ground_cutoff"
                                     : "offline_static_png_stock_stex_fog_and_outer_ground_cutoff")));
            std::cout << std::setprecision(4);
            std::cout << "fog_view"
                      << " mode=" << fogViewModeLabel(effectiveFogView)
                      << " composition_scope=" << compositionScope
                      << " boundary_source="
                      << (usedStillBoundaryFallback ? "still_approximation" : "mesh_vertical_loop")
                      << " range_source=" << activeRangeSource
                      << " color_source=" << colorSource
                      << " orig_range_source=" << origRangeSource
                      << " custom_range_source=" << customRangeSource
                      << " custom_range_preset=" << customFogRangePresetLabel(customPreset)
                      << " custom_range_scale=" << fogViewState->customFogRangeScale;
            if (fogViewState->customFogRange.userDistanceRaw.has_value()) {
                std::cout << " custom_range_user_distance_raw="
                          << *fogViewState->customFogRange.userDistanceRaw
                          << " custom_range_user_distance_scaled="
                          << (static_cast<double>(*fogViewState->customFogRange.userDistanceRaw) *
                              static_cast<double>(sf.worldScale));
            }
            std::cout << " active_range_source=" << activeRangeSource
                      << " mandatory_wall_fog_clamped=" << (wallFogClamped ? 1 : 0)
                      << " far_clip_fog_opacity=" << farClipFogOpacity
                      << " polygon_vertices=" << fogViewState->policy.polygon().vertices().size()
                      << " polygon_signed_area=" << fogViewState->policy.polygon().signedArea()
                      << " outer_cutoff_separated=" << (fogViewState->outerCutoffSeparated ? 1 : 0)
                      << " outer_cutoff_source=" << fogViewState->outerCutoffSource
                      << " outer_cutoff_vertices="
                      << fogViewState->outerGroundPolicy.polygon().vertices().size()
                      << " outer_cutoff_signed_area="
                      << fogViewState->outerGroundPolicy.polygon().signedArea()
                      << " outer_camera_region="
                      << boundaryRegionLabel(fogViewState->outerCameraDist.region)
                      << " outer_camera_dist=" << fogViewState->outerCameraDist.boundaryDistance
                      << " outer_wall_opacity_at_cam=" << fogViewState->outerWallOpacityAtCam
                      << " visible_faces=" << fogViewState->visibleFaceCount
                      << " excluded_boundary_faces=" << fogViewState->excludedFaceCount
                      << " inradius=" << fogViewState->inradius
                      << " ground_y=" << fogViewState->groundY
                      << " eye_offset=" << fogViewState->eyeOffset
                      << " horizon_y=" << fogViewState->horizonY
                      << " camera_xz=(" << fogViewState->cameraXZ.x << "," << fogViewState->cameraXZ.y << ")"
                      << " camera_region=" << boundaryRegionLabel(fogViewState->viewFog.region)
                      << " camera_boundary_dist=" << fogViewState->viewFog.boundaryDistance
                      << " blend_factor=" << fogViewState->viewFog.blendFactor
                      << " wall_opacity_at_cam=" << fogViewState->cameraWallOpacity;
            if (fogViewState->fogInsetPercent.has_value()) {
                std::cout << " fog_inset_pct=" << *fogViewState->fogInsetPercent;
            }
            if (fogViewState->pitchDegOverride.has_value()) {
                std::cout << " pitch_deg=" << *fogViewState->pitchDegOverride;
            }
            if (fogViewState->farClipGuardRequested) {
                std::cout << " far_clip_seam_guard_requested=1"
                          << " far_clip_seam_guard_active="
                          << (fogViewState->farClipGuardActive ? 1 : 0);
            }
            std::cout << "\n";

            if (sf.resolved) {
                std::cout << "stock_fog"
                          << " status=resolved"
                          << " tod_slots=" << sf.todSlotCount
                          << " tod_seconds=" << sf.timeOfDaySeconds
                          << " tod_hhmmss=" << sf.todHhMmSs
                          << " tod_selection_mode=" << sf.todSelectionMode
                          << " tod_seconds_verified=0"
                          << " primary_slot=" << static_cast<unsigned>(sf.evaluation.selection.primarySlot)
                          << " primary_skybox=\"" << sf.primarySkyboxStem << "\""
                          << " primary_top_stx=\"" << sf.primaryTopStxFilename << "\""
                          << " secondary_slot=" << static_cast<unsigned>(sf.evaluation.selection.secondarySlot)
                          << " secondary_skybox=\"" << sf.secondarySkyboxStem << "\""
                          << " blend_byte=" << static_cast<unsigned>(sf.evaluation.selection.blendByte)
                          << " world_scale=" << sf.worldScale
                          << " world_scale_verified=1"
                          << " zone_header_scale=" << zoneMap.header.scale
                          << " tod_gate=" << sf.todGateValue
                          << " tod_gate_verified=1"
                          << " fog_gate=" << (sf.fogGateEnabled ? 1 : 0)
                          << " fog_gate_verified=1"
                          << " far_clip_selection=stock_hunt_ui_high"
                          << " gfx_landpop=" << sf.gfxLandpop
                          << " gfx_landpop_selection_verified=1"
                          << " gfx_landpop_ui_high=" << sf.gfxLandpopUiHigh
                          << " gfx_landpop_ui_high_verified=1"
                          << " gfx_landpop_ui_max=" << sf.gfxLandpopUiHigh
                          << " gfx_landpop_ui_max_verified=1"
                          << " gfx_landpop_ui_low=" << sf.gfxLandpopUiLow
                          << " gfx_landpop_ui_low_verified=1"
                          << " gfx_landpop_transfer_unclamped_verified=1"
                          << " gfx_landpop_full_byte=" << sf.gfxLandpopFullByte
                          << " hunt_formula_full_byte_verified=1"
                          << " gfx_landpop_ctor_default=" << sf.gfxLandpopCtorDefault
                          << " gfx_landpop_ctor_default_verified=1"
                          << " hunt_span=" << sf.selectedHuntFarClip.span
                          << " hunt_far_scaled=" << sf.selectedHuntFarClip.scaledInt
                          << " hunt_far_raw=" << sf.selectedHuntFarClip.rawMapDistance
                          << " hunt_ui_high_span=" << sf.uiHighHuntFarClip.span
                          << " hunt_ui_high_far_scaled=" << sf.uiHighHuntFarClip.scaledInt
                          << " hunt_ui_high_far_raw=" << sf.uiHighHuntFarClip.rawMapDistance
                          << " hunt_ui_low_span=" << sf.uiLowHuntFarClip.span
                          << " hunt_ui_low_far_scaled=" << sf.uiLowHuntFarClip.scaledInt
                          << " hunt_ui_low_far_raw=" << sf.uiLowHuntFarClip.rawMapDistance
                          << " hunt_full_byte_span=" << sf.fullByteHuntFarClip.span
                          << " hunt_full_byte_far_scaled=" << sf.fullByteHuntFarClip.scaledInt
                          << " hunt_full_byte_far_raw=" << sf.fullByteHuntFarClip.rawMapDistance
                          << " hunt_default_span=" << sf.defaultHuntFarClip.span
                          << " hunt_default_far_scaled=" << sf.defaultHuntFarClip.scaledInt
                          << " hunt_default_far_raw=" << sf.defaultHuntFarClip.rawMapDistance
                          << " far_clip_below_fog_end=" << (sf.farClipBelowFogEnd ? 1 : 0)
                          << " far_clip_clamped_to_fog_end=" << (sf.farClipClampedToFogEnd ? 1 : 0)
                          << " mandatory_wall_fog_clamped=" << (wallFogClamped ? 1 : 0)
                          << " clamped_wall_range_raw=(" << cfg.original.fogStart << ","
                          << cfg.original.fogEnd << "," << cfg.original.farClip << ")"
                          << " color_scale=(" << sf.multipliers.colorScale[0] << ","
                          << sf.multipliers.colorScale[1] << "," << sf.multipliers.colorScale[2] << ")"
                          << " color_scale_cluster5_verified=1"
                          << " color_scale_cluster2_init_verified=1"
                          << " start_scale=" << sf.multipliers.startScale
                          << " start_scale_verified=1"
                          << " txt_rsfog_enable_dword_verified=0"
                          << " stex_range_scaled=(" << sf.evaluation.effectiveStartScaled << ","
                          << sf.evaluation.endScaled << ")"
                          << " stex_range_raw=(" << sf.evaluation.fog.start << ","
                          << sf.evaluation.fog.end << ")"
                          << " stex_fog_rgb8=(" << static_cast<unsigned>(sf.evaluation.rgb8[0]) << ","
                          << static_cast<unsigned>(sf.evaluation.rgb8[1]) << ","
                          << static_cast<unsigned>(sf.evaluation.rgb8[2]) << ")";
                if (sf.evaluation.primaryWaterRgb.has_value()) {
                    const auto& w = *sf.evaluation.primaryWaterRgb;
                    std::cout << " stex_water_rgb8=(" << static_cast<unsigned>(w[0]) << ","
                              << static_cast<unsigned>(w[1]) << "," << static_cast<unsigned>(w[2]) << ")";
                }
                std::cout << " unverified_inputs=\"tod_seconds=" << sf.timeOfDaySeconds
                          << "(" << sf.todHhMmSs << "," << sf.todSelectionMode << "),"
                          << "txt_rsfog_enable_dword(ebx_before_0x0052DE00_uncaptured),"
                          << "sky_zenith(illustrative)";
                if (wallFogClamped) {
                    std::cout << ",mandatory_playable_wall_fog_clamp(fog_end_clamped_to_far_clip)";
                }
                if (!atExactOrigRange) {
                    if (!isStockUiCustom) {
                        std::cout << ",interior_custom_range(non_stock_user_custom_distance_scaled_from_ui_high)";
                    } else if (fogViewState->customRangeClamped && !wallFogClamped) {
                        std::cout << ",interior_custom_range_clamp(fog_end_clamped_to_far_clip)";
                    }
                }
                std::cout << "\"\n";
            } else {
                std::cout << "stock_fog"
                          << " status=fallback"
                          << " tod_slots=" << sf.todSlotCount
                          << " reason=\"" << sf.fallbackReason << "\"\n";
            }

            if (fogViewState->wallEdge.has_value()) {
                const auto& edge = *fogViewState->wallEdge;
                const char* wallCamSource =
                    isOpenFogView(opts.fogView)
                        ? "open_wall_section_sample"
                        : (edge.usesMeasuredOpenStripContact ? "measured_open_strip" : "pp::boundaryWallCamera");
                std::cout << "fog_wall_camera"
                          << " source=" << wallCamSource
                          << " edge_backing=" << edgeWallBackingLabel(edge.backingKind)
                          << " edge_framing=" << edgeFramingLabel(edge.framingKind)
                          << " real_wall_backed=" << (edge.realWallBacked ? 1 : 0)
                          << " mesh_vertical_wall_faces=" << edge.meshVerticalWallFaces
                          << " edges_wall_backed=" << edge.representableWallBackedEdges
                          << " edges_valid_outward_wall_backed=" << edge.validOutwardWallBackedEdges
                          << " edge_wall_faces=" << edge.edgeWallFaceCount
                          << " edge_wall_coverage=" << edge.edgeWallCoverage;
                if (edge.usesMeasuredOpenStripContact) {
                    std::cout << " edge_index=none"
                              << " strip_index=" << edge.measuredStripIndex
                              << " strips_total=" << edge.measuredStripCount
                              << " strip_valid_contacts=" << edge.measuredStripCandidates;
                } else {
                    std::cout << " edge_index=" << edge.edgeIndex;
                }
                std::cout << " edges_total=" << edge.totalEdges
                          << " edges_representable=" << edge.representableEdges
                          << " edges_valid_outward=" << edge.validOutwardEdges
                          << " edge_length=" << edge.edgeLength
                          << " eye_xz=(" << edge.wallCamera.eye.x << "," << edge.wallCamera.eye.y << ")"
                          << " outward_xz=(" << edge.wallCamera.outward.x << "," << edge.wallCamera.outward.y << ")"
                          << " heading_xz=(" << edge.headingX << "," << edge.headingZ << ")"
                          << " heading_yaw_deg=" << edge.headingYawOffNormalDeg
                          << " heading_outward_dot=" << edge.headingOutwardDot
                          << " peripheral_side="
                          << edgePeripheralSideLabel(edge.peripheralLeftClearRays > 0u,
                                                     edge.peripheralRightClearRays > 0u)
                          << " peripheral_clear_rays="
                          << (edge.peripheralLeftClearRays + edge.peripheralRightClearRays)
                          << " peripheral_clear_samples=" << edge.peripheralClearSamples
                          << " peripheral_vis_score=" << edge.peripheralVisibilityScore
                          << " peripheral_min_dist=";
                if (edge.peripheralMinClearDist.has_value()) {
                    std::cout << *edge.peripheralMinClearDist;
                } else {
                    std::cout << "none";
                }
                std::cout << " pitch_down_deg=" << edge.pitchDownDeg
                          << " outward_clearance=";
                if (edge.outwardOpenToInfinity) {
                    std::cout << "open";
                } else {
                    std::cout << edge.outwardPolygonClearance;
                }
                std::cout << " outer_frustum_clearance=";
                if (edge.outerFrustumOpenToInfinity) {
                    std::cout << "open";
                } else {
                    std::cout << edge.outerFrustumClearance;
                }
                std::cout << " inward_depth=" << edge.inwardPolygonDepth
                          << " exact_contact_fog="
                          << ((fogViewState->viewFog.fog.start == cfg.original.fogStart &&
                               fogViewState->viewFog.fog.end == cfg.original.fogEnd) ? 1 : 0)
                          << " exact_contact_far_clip="
                          << ((fogViewState->viewFog.farClip == cfg.original.farClip &&
                               camera.perspective.farPlane == cfg.original.farClip) ? 1 : 0)
                          << " horizon_y=" << fogViewState->horizonY
                          << " ground_y=" << fogViewState->groundY
                          << " eye_offset=" << fogViewState->eyeOffset << "\n";
            }

            std::cout << "fog_policy"
                      << " wall_fade_width=" << fogViewState->policy.wallFadeWidth()
                      << " outer_wall_fade_width=" << fogViewState->outerGroundPolicy.wallFadeWidth()
                      << " blend_width=" << cfg.blendWidth
                      << " color_source=" << colorSource
                      << " orig_range_source=" << origRangeSource
                      << " custom_range_source=" << customRangeSource
                      << " custom_range_preset=" << customFogRangePresetLabel(customPreset)
                      << " custom_range_scale=" << fogViewState->customFogRangeScale;
            if (fogViewState->customFogRange.userDistanceRaw.has_value()) {
                std::cout << " custom_range_user_distance_raw="
                          << *fogViewState->customFogRange.userDistanceRaw
                          << " custom_range_user_distance_scaled="
                          << (static_cast<double>(*fogViewState->customFogRange.userDistanceRaw) *
                              static_cast<double>(sf.worldScale));
            }
            std::cout << " active_range_source=" << activeRangeSource
                      << " sky_zenith_source=illustrative"
                      << " mandatory_wall_fog_clamped=" << (wallFogClamped ? 1 : 0)
                      << " far_clip_fog_opacity=" << farClipFogOpacity;
            if (sf.resolved) {
                std::cout << " raw_stock_orig_range=(" << sf.originalRange.fogStart << ","
                          << sf.originalRange.fogEnd << "," << sf.originalRange.farClip << ")";
            }
            std::cout << " orig_range=(" << cfg.original.fogStart << "," << cfg.original.fogEnd << "," << cfg.original.farClip << ")"
                      << " custom_range=(" << cfg.custom.fogStart << "," << cfg.custom.fogEnd << "," << cfg.custom.farClip << ")"
                      << " active_range=(" << fogViewState->viewFog.fog.start << "," << fogViewState->viewFog.fog.end << "," << fogViewState->viewFog.farClip << ")"
                      << " fog_rgb=(" << fogViewState->viewFog.fog.color[0] << "," << fogViewState->viewFog.fog.color[1] << "," << fogViewState->viewFog.fog.color[2] << ")"
                      << " sky_zenith_rgb=(" << kIllustrativeSkyZenith[0] << "," << kIllustrativeSkyZenith[1] << "," << kIllustrativeSkyZenith[2] << ")\n";

            std::cout << "skybox"
                      << " stem=\"" << zoneSkybox.skyboxStem << "\""
                      << " stem_source=" << zoneSkybox.stemSource
                      << " loaded_faces=" << zoneSkybox.loadedFaceCount
                      << " missing_faces=" << zoneSkybox.missingFaceCount
                      << " externalized_stubs=" << zoneSkybox.externalizedStubCount
                      << " external_uploaded=" << zoneSkybox.externalUploadedCount
                      << " embedded_uploaded=" << zoneSkybox.embeddedUploadedCount
                      << " stex_fallbacks=" << zoneSkybox.stexFallbackCount
                      << " external_decode_fallbacks=" << zoneSkybox.externalDecodeFallbackCount
                      << " mode="
                      << (zoneSkybox.loadedFaceCount == pp::kSkyFaceCount
                              ? "textured_five_face"
                              : (zoneSkybox.loadedFaceCount > 0u
                                     ? "textured_partial_with_fallback"
                                     : "gradient_fallback"));
            for (std::size_t fi = 0u; fi < pp::kSkyFaceCount; ++fi) {
                const ZoneSkyboxFaceGpu& f = zoneSkybox.faces[fi];
                std::cout << " " << pp::skyFaceName(f.face) << "="
                          << (f.ok ? f.matchedFilename : f.status);
            }
            std::cout << "\n";
            printZoneSkyboxFaceLogs(std::cout, zoneSkybox);

            if (fogViewState->matchedProof.has_value()) {
                const auto& mp = *fogViewState->matchedProof;
                std::cout << "matched_interior_proof"
                          << " open_selection=selectOpenWallCamera"
                          << " open_edge_index=" << mp.openEdgeIndex
                          << " open_sample_index=" << mp.openSampleIndex
                          << " open_edge_frac=" << mp.openEdgeFrac
                          << " open_eye_xz=(" << mp.openEyeXZ.x << "," << mp.openEyeXZ.y << ")"
                          << " open_heading_xz=(" << mp.openHeadingX << "," << mp.openHeadingZ << ")"
                          << " matched_eye_xz=(" << fogViewState->cameraXZ.x << "," << fogViewState->cameraXZ.y << ")"
                          << " matched_heading_xz=(" << mp.matchedHeadingX << "," << mp.matchedHeadingZ << ")"
                          << " heading_dot=" << mp.headingDot
                          << " open_look_dir=(" << mp.openLookDir.x << "," << mp.openLookDir.y << "," << mp.openLookDir.z << ")"
                          << " matched_look_dir=(" << camera.pose.lookDirection.x << "," << camera.pose.lookDirection.y << "," << camera.pose.lookDirection.z << ")"
                          << " open_azim_deg=" << mp.openAzimDeg
                          << " matched_azim_deg=" << camera.azimuthDeg
                          << " open_pitch_down_deg=" << mp.openPitchDownDeg
                          << " matched_pitch_down_deg=" << camera.elevationDeg
                          << " open_fov_y_deg=" << mp.openFovYDeg
                          << " matched_fov_y_deg=" << camera.fovYDeg
                          << " open_horizon_y=" << mp.openHorizonY
                          << " matched_horizon_y=" << fogViewState->horizonY
                          << " look_dir_exact=" << (mp.lookDirExact ? 1 : 0)
                          << " azim_exact=" << (mp.azimExact ? 1 : 0)
                          << " pitch_exact=" << (mp.pitchExact ? 1 : 0)
                          << " fov_exact=" << (mp.fovExact ? 1 : 0)
                          << " horizon_exact=" << (mp.horizonExact ? 1 : 0)
                          << " full_custom_interior=" << (mp.fullCustomInterior ? 1 : 0)
                          << " midmap_boundary_dist=" << fogViewState->viewFog.boundaryDistance
                          << " blend_width=" << cfg.blendWidth
                          << " dist_to_wall_along_heading=" << mp.distToBoundaryAlongHeading << "\n";
                if (mp.insetPercent.has_value()) {
                    const double effectiveInsetRatio =
                        (cfg.blendWidth > 0.f)
                            ? (static_cast<double>(fogViewState->viewFog.boundaryDistance) /
                               static_cast<double>(cfg.blendWidth))
                            : 0.0;
                    const double inwardNx = (mp.openHeadingX == 0.0) ? 0.0 : -mp.openHeadingX;
                    const double inwardNz = (mp.openHeadingZ == 0.0) ? 0.0 : -mp.openHeadingZ;
                    std::cout << "fog_inset"
                              << " inset_pct=" << *mp.insetPercent
                              << " blend_width=" << cfg.blendWidth
                              << " requested_inward_offset=" << mp.requestedInsetDist
                              << " actual_step_from_open_contact=" << mp.actualStepFromOpenContact
                              << " open_contact_xz=(" << mp.openEyeXZ.x << "," << mp.openEyeXZ.y << ")"
                              << " inward_normal_xz=(" << inwardNx << "," << inwardNz << ")"
                              << " camera_xz=(" << fogViewState->cameraXZ.x << "," << fogViewState->cameraXZ.y << ")"
                              << " camera_region=" << boundaryRegionLabel(fogViewState->viewFog.region)
                              << " nearest_boundary_dist=" << fogViewState->viewFog.boundaryDistance
                              << " signed_boundary_dist=" << fogViewState->viewFog.signedDistance
                              << " effective_inset_ratio=" << effectiveInsetRatio
                              << " blend_factor=" << fogViewState->viewFog.blendFactor
                              << " wall_opacity_at_cam=" << fogViewState->cameraWallOpacity
                              << " orig_range=(" << cfg.original.fogStart << ","
                              << cfg.original.fogEnd << "," << cfg.original.farClip << ")"
                              << " custom_range=(" << cfg.custom.fogStart << ","
                              << cfg.custom.fogEnd << "," << cfg.custom.farClip << ")"
                              << " effective_range=(" << fogViewState->viewFog.fog.start << ","
                              << fogViewState->viewFog.fog.end << "," << fogViewState->viewFog.farClip << ")"
                              << " ground_y=" << fogViewState->groundY
                              << " eye_y=" << camera.pose.eye.y
                              << " eye_offset=" << fogViewState->eyeOffset
                              << " intermediate_blend_verified="
                              << (mp.intermediateBlendValid ? 1 : 0) << "\n";
                }
            }

            if (fogViewState->farClipGuardRequested) {
                const float stockOpacityAtFar = pp::evaluateLinearFogOpacity(
                    fogViewState->viewFog.fog, fogViewState->viewFog.farClip);
                const float guardedOpacityAtFar = fogViewState->farClipGuardActive
                    ? 1.0f
                    : stockOpacityAtFar;
                std::cout << "far_clip_seam_guard"
                          << " mode=" << fogViewModeLabel(opts.fogView)
                          << " behavior_class=additive_non_stock_protective_fade"
                          << " stock_baseline_mode=open"
                          << " requested=1"
                          << " active=" << (fogViewState->farClipGuardActive ? 1 : 0)
                          << " activation_rule=\"stock_far_lt_fog_end\""
                          << " stock_fog_start=" << fogViewState->viewFog.fog.start
                          << " stock_fog_end=" << fogViewState->viewFog.fog.end
                          << " stock_far_clip=" << fogViewState->viewFog.farClip
                          << " stock_far_lt_fog_end="
                          << ((fogViewState->viewFog.farClip < fogViewState->viewFog.fog.end) ? 1 : 0)
                          << " stock_fog_opacity_at_far_clip=" << stockOpacityAtFar
                          << " guard_band_fraction=" << fogViewState->farClipGuard.fadeBandFraction
                          << " guard_clip_margin_fraction=" << fogViewState->farClipGuard.clipMarginFraction
                          << " guard_start=" << fogViewState->farClipGuardStart
                          << " guard_end=" << fogViewState->farClipGuardEnd
                          << " guard_blend_curve=\"lerp(stock_linear_fog,1,smootherstep01)\""
                          << " guarded_fog_opacity_at_far_clip=" << guardedOpacityAtFar
                          << " mandatory_wall_fog_clamped=" << (wallFogClamped ? 1 : 0)
                          << " stock_params_preserved=" << (wallFogClamped ? 0 : 1)
                          << " custom_interior_preserved=1"
                          << " camera_unchanged_vs_open=1\n";
            }

            if (fogViewState->openWall.has_value()) {
                const auto& ow = *fogViewState->openWall;
                const auto& fe = ow.fieldEval;
                const auto& ds = fe.depth;
                const auto& sl = fe.sightline;
                const auto& sm = fe.seams;
                const double invRays = (ds.totalRays > 0u) ? (100.0 / static_cast<double>(ds.totalRays)) : 0.0;
                const double invCols = (sl.colsTotal > 0u) ? (100.0 / static_cast<double>(sl.colsTotal)) : 0.0;

                std::cout << "open_wall_contact"
                          << " edge_index=" << ow.edgeIndex
                          << " sample_index=" << ow.sampleIndexOnEdge
                          << " edge_t=" << ow.edgeT
                          << " edge_frac=" << ow.edgeFrac
                          << " edge_length=" << ow.edgeLength
                          << " eye_xyz=(" << camera.pose.eye.x << "," << camera.pose.eye.y << "," << camera.pose.eye.z << ")"
                          << " ground_y=" << ow.groundY
                          << " eye_offset=" << (ow.eyeY - ow.groundY)
                          << " outward_xz=(" << ow.wallCamera.outward.x << "," << ow.wallCamera.outward.y << ")"
                          << " heading_outward_dot="
                          << (fogViewState->wallEdge.has_value() ? fogViewState->wallEdge->headingOutwardDot : 1.0)
                          << " heading_yaw_deg="
                          << (fogViewState->wallEdge.has_value() ? fogViewState->wallEdge->headingYawOffNormalDeg : 0.0)
                          << " wall_backed=" << (ow.wallBacking.eyeBackedByWall ? 1 : 0)
                          << " wall_faces=" << ow.wallBacking.wallFaceCount
                          << " wall_coverage=" << ow.wallBacking.wallCoverageRatio
                          << " wall_slice_span=" << ow.wallBacking.sliceSpanLength
                          << " wall_span_margin=" << ow.wallBacking.spanMargin
                          << " wall_y_range=[" << ow.wallBacking.wallMinY << "," << ow.wallBacking.wallMaxY << "]"
                          << " exact_boundary_contact="
                          << ((fogViewState->viewFog.region == pp::BoundaryRegion::Boundary &&
                               fogViewState->viewFog.boundaryDistance == 0.f &&
                               fogViewState->viewFog.blendFactor == 0.f) ? 1 : 0)
                          << " sections_sampled=" << ow.sectionsSampled
                          << " contact_samples_tested=" << ow.contactSamplesTested
                          << " wall_backed_samples=" << ow.wallBackedSamples
                          << " stage2_evaluated=" << ow.stage2Evaluated
                          << " stage3_evaluated=" << ow.stage3Evaluated << "\n";

                std::cout << "open_wall_field"
                          << " eval_grid=" << fe.gridCols << "x" << fe.gridRows
                          << " est_coverage_pct=" << fe.coveragePct
                          << " est_nonopaque_coverage_pct=" << fe.nonOpaqueCoveragePct
                          << " est_visible_vis10_pct=" << fe.visibleVis10CoveragePct
                          << " est_opaque_fog_covered_pct=" << fe.opaqueFogCoveredPct
                          << " meets_30_87_pct=" << (fe.meetsCoverageFloor ? 1 : 0)
                          << " est_beyond_start_pct=" << fe.beyondStartPct
                          << " est_visible_fogged_beyond_start_pct=" << fe.visibleFoggedBeyondStartPct
                          << " beyond_start_breadth_pct=" << fe.breadthBeyondStartPct
                          << " dry_beyond_start_pct=" << fe.dryBeyondStartPct
                          << " mean_vis_beyond_start=" << fe.meanVisBeyondStart
                          << " geom_seam_free=" << (sm.geomSeamFree() ? 1 : 0)
                          << " far_clip_seam_free=" << (sm.farClipSeamFree() ? 1 : 0)
                          << " seam_free=" << (sm.seamFree() ? 1 : 0)
                          << " near_clip_hits=" << sm.nearClipHits
                          << " bottom_edge_miss_cols=" << sm.bottomEdgeMissCols
                          << " mid_col_holes=" << sm.midColumnHoles
                          << " playable_reentry_hits=" << sm.playableReentryHits
                          << " playable_wall_cross_cols=" << sm.playableWallCrossCols
                          << " premature_mesh_edge_cols=" << sm.prematureMeshEdgeCols
                          << " outer_cutoff_blank_cols=" << sm.outerCutoffBlankCols
                          << " far_clip_hard_seam_cols=" << sm.farClipHardSeamCols
                          << " far_clip_hard_seam_cols_pct=" << (static_cast<double>(sm.farClipHardSeamCols) * invCols)
                          << " max_adj_sil_jump=" << sm.maxAdjSilhouetteJump
                          << " far_clip_stock_fog_opacity=" << fe.farClipStockFogOpacity
                          << " far_clip_clipped_cols=" << fe.farClipClippedCols
                          << " far_clip_clipped_cols_pct=" << (static_cast<double>(fe.farClipClippedCols) * invCols)
                          << " limitations=\"" << ow.limitationsSummary << "\"\n";

                std::cout << "open_wall_depth_raycast"
                          << " fog_start=" << cfg.original.fogStart
                          << " far_clip=" << cfg.original.farClip
                          << " fog_end=" << cfg.original.fogEnd
                          << " hit_rays=" << ds.hitRays
                          << " total_rays=" << ds.totalRays
                          << " beyond_start_rays=" << ds.beyondStartRays
                          << " band_before_start_pct=" << (static_cast<double>(ds.bandBeforeStartRays) * invRays)
                          << " band_fog_mid_pct=" << (static_cast<double>(ds.bandFogMidRays) * invRays)
                          << " band_fog_far_pct=" << (static_cast<double>(ds.bandFogFarRays) * invRays)
                          << " band_near_clip_cap_pct=" << (static_cast<double>(ds.bandNearClipCapRays) * invRays)
                          << " min=" << ds.minDepth
                          << " p10=" << ds.p10Depth
                          << " p25=" << ds.p25Depth
                          << " p50=" << ds.p50Depth
                          << " p75=" << ds.p75Depth
                          << " p90=" << ds.p90Depth
                          << " p95=" << ds.p95Depth
                          << " max=" << ds.maxDepth
                          << " mean=" << ds.meanDepth << "\n";

                std::cout << "open_wall_sightline"
                          << " target_fog_end=" << sl.targetFogEnd
                          << " preclip_max_query=" << sl.preclipMaxQuery
                          << " cols_total=" << sl.colsTotal
                          << " cols_beyond_far_clip=" << sl.colsBeyondFarClip
                          << " cols_beyond_far_clip_pct=" << (static_cast<double>(sl.colsBeyondFarClip) * invCols)
                          << " cols_reaching_fog_end=" << sl.colsReachingFogEnd
                          << " cols_reaching_fog_end_pct=" << (static_cast<double>(sl.colsReachingFogEnd) * invCols)
                          << " cols_reaching_fog_end_outer_inside=" << sl.colsReachingFogEndOuterInside
                          << " center_preclip_depth=" << sl.centerPreclipDepth
                          << " median_preclip_depth=" << sl.medianPreclipDepth
                          << " max_preclip_depth=" << sl.maxPreclipDepth
                          << " grid_rays_beyond_far_clip=" << sl.gridRaysBeyondFarClip
                          << " grid_rays_at_or_beyond_fog_end=" << sl.gridRaysAtOrBeyondFogEnd
                          << " sightline_to_fog_end_achieved=" << (sl.colsReachingFogEnd > 0u ? 1 : 0) << "\n";

                if (openReadback.active) {
                    const double invTotalPx = (metrics.totalPixels > 0u)
                        ? (100.0 / static_cast<double>(metrics.totalPixels))
                        : 0.0;
                    const double invCovPx = (openReadback.coveredPixels > 0u)
                        ? (100.0 / static_cast<double>(openReadback.coveredPixels))
                        : 0.0;
                    const double invWidthCols = (opts.width > 0u)
                        ? (100.0 / static_cast<double>(opts.width))
                        : 0.0;
                    std::cout << "open_wall_depth_readback"
                              << " coverage_pct=" << metrics.coveragePercent
                              << " visible_before_fog_end_pct_frame="
                              << (static_cast<double>(openReadback.visibleBeforeFogEndPixels) * invTotalPx)
                              << " visible_vis10_pct_frame="
                              << (static_cast<double>(openReadback.visibleVis10Pixels) * invTotalPx)
                              << " opaque_fog_covered_pct_frame="
                              << (static_cast<double>(openReadback.opaqueFogCoveredPixels) * invTotalPx)
                              << " color_distinct_pct_frame="
                              << (static_cast<double>(openReadback.colorDistinctPixels) * invTotalPx)
                              << " color_distinct_pct_covered="
                              << (static_cast<double>(openReadback.colorDistinctPixels) * invCovPx)
                              << " meets_30_87_pct="
                              << (metrics.coveragePercent >= pp::detail::open_wall::kOpenWallTargetCoveragePct ? 1 : 0)
                              << " beyond_start_pixels=" << openReadback.beyondStartPixels
                              << " beyond_start_pct_frame="
                              << (static_cast<double>(openReadback.beyondStartPixels) * invTotalPx)
                              << " beyond_start_pct_covered="
                              << (static_cast<double>(openReadback.beyondStartPixels) * invCovPx)
                              << " band_before_start_pct="
                              << (static_cast<double>(openReadback.bandBeforeStartPixels) * invTotalPx)
                              << " band_fog_mid_pct="
                              << (static_cast<double>(openReadback.bandFogMidPixels) * invTotalPx)
                              << " band_fog_far_pct="
                              << (static_cast<double>(openReadback.bandFogFarPixels) * invTotalPx)
                              << " band_fog_opaque_pct="
                              << (static_cast<double>(openReadback.bandFogOpaquePixels) * invTotalPx)
                              << " band_near_clip_cap_pct="
                              << (static_cast<double>(openReadback.bandNearClipCapPixels) * invTotalPx)
                              << " min=" << openReadback.minDepth
                              << " p10=" << openReadback.p10Depth
                              << " p25=" << openReadback.p25Depth
                              << " p50=" << openReadback.p50Depth
                              << " p75=" << openReadback.p75Depth
                              << " p90=" << openReadback.p90Depth
                              << " p95=" << openReadback.p95Depth
                              << " max=" << openReadback.maxDepth
                              << " mean=" << openReadback.meanDepth
                              << " far_clip_top_cols=" << openReadback.farClipTopCols
                              << " far_clip_seam_cols=" << openReadback.farClipSeamCols
                              << " far_clip_seam_cols_pct="
                              << (static_cast<double>(openReadback.farClipSeamCols) * invWidthCols)
                              << " far_clip_seam_max_rgb_delta=" << openReadback.farClipSeamMaxRgbDelta
                              << " rendered_far_clip_seam_free="
                              << (openReadback.farClipSeamCols == 0u ? 1 : 0)
                              << " rendered_bottom_row_miss_px=" << openReadback.bottomRowMissPixels
                              << " rendered_mid_col_hole_px=" << openReadback.midColHolePixels << "\n";
                }
            }
            std::cout << "fog_camera_assumptions"
                      << " mode=" << fogViewModeLabel(effectiveFogView)
                      << " eye_offset=" << fogViewState->eyeOffset
                      << " eye_offset_source="
                      << (walkRuntime.has_value() ? "walk_ground_config" : "heuristic")
                      << " eye_offset_verified=0"
                      << " collision_standoff="
                      << (fogViewState->wallEdge.has_value() ? "wall_zero_standoff" : "interior")
                      << " collision_standoff_verified=0\n";
            if (fogTerrainLighting.has_value()) {
                const auto& lighting = *fogTerrainLighting;
                const bool isZoneActive =
                    (lighting.mode == TerrainDirectionalLightMode::ZoneSection20Active) &&
                    lighting.primary.fromZoneTimeLight;
                const bool isZoneDisabled = isZoneDirectionalDisabled(lighting.mode);
                const std::size_t gatedAdditionalLights =
                    isZoneActive ? lighting.additionalLights.size() : 0u;
                std::cout << "terrain_sun_light"
                          << " source=" << terrainLightSourceLabel(lighting)
                          << " per_frame_gate=" << terrainPerFrameGateLabel(lighting.mode)
                          << " per_frame_gate_verified=" << ((isZoneActive || isZoneDisabled) ? 1 : 0);
                writeCommonDirectionalLightFields(
                    std::cout,
                    lighting.primary,
                    lighting.timeOfDaySeconds,
                    isZoneActive,
                    isZoneDisabled,
                    terrainDiffuseRgbSourceLabel(lighting));
                std::cout << " additional_directional_lights=0"
                          << " additional_directional_lights_detected=" << lighting.additionalLights.size()
                          << " additional_directional_lights_gated=" << gatedAdditionalLights
                          << " ambient_source=offline_preserved"
                          << " ambient_verified=0";
                if (isZoneDisabled && !lighting.statusReason.empty()) {
                    std::cout << " disable_reason=\"" << lighting.statusReason << "\"";
                } else if (!isZoneActive && !lighting.statusReason.empty()) {
                    std::cout << " fallback_reason=\"" << lighting.statusReason << "\"";
                }
                if (gatedAdditionalLights > 0u) {
                    std::cout << " additional_gate_reason=\"" << kAdditionalDiffuseGateReason << "\"";
                }
                std::cout << "\n";

                for (const auto& extra : lighting.additionalLights) {
                    std::cout << "terrain_directional_light"
                              << " slot=" << extra.directionalLightSlot
                              << " source=zone_section20_directional"
                              << " applied=0"
                              << " gated_fail_closed=1";
                    writeCommonDirectionalLightFields(
                        std::cout,
                        extra,
                        lighting.timeOfDaySeconds,
                        extra.fromZoneTimeLight,
                        false,
                        "zone_section20_primary_rgb");
                    std::cout << "\n";
                }
            }
            std::cout << std::setprecision(2);
        }

        std::cout << "readback"
                  << " coverage_percent=" << metrics.coveragePercent
                  << " covered_pixels=" << metrics.coveredPixels
                  << " total_pixels=" << metrics.totalPixels
                  << " coverage_source=" << (metrics.usedDepthCoverage ? "depth" : "alpha")
                  << " mean_brightness_all_255=" << metrics.meanLumaAll
                  << " mean_brightness_all_norm=" << (metrics.meanLumaAll / 255.0)
                  << " mean_brightness_terrain_255=" << metrics.meanLumaTerrain
                  << " mean_brightness_terrain_norm=" << (metrics.meanLumaTerrain / 255.0)
                  << " min_brightness_terrain_255=" << metrics.minLumaTerrain
                  << " max_brightness_terrain_255=" << metrics.maxLumaTerrain;
        if (metrics.hasFogVisibilityMetrics) {
            if (metrics.hasDepthFogMetrics) {
                std::cout << " nonopaque_coverage_percent=" << metrics.nonOpaqueCoveragePercent
                          << " visible_vis10_coverage_percent=" << metrics.visibleVis10CoveragePercent
                          << " opaque_fog_coverage_percent=" << metrics.opaqueFogCoveragePercent;
            }
            std::cout << " color_distinct_coverage_percent=" << metrics.colorDistinctCoveragePercent
                      << " color_distinct_pixels=" << metrics.colorDistinctPixels;
        }
        std::cout << "\n";

        for (const auto& slot : slots) {
            std::cout << "slot[" << slot.zoneIndex << "]"
                      << " name=\"" << slot.zoneName << "\""
                      << " status=" << slotKindLabel(slot.kind);
            if (slot.matchedCatalogId.has_value()) {
                std::cout << " cat_id=" << *slot.matchedCatalogId;
            }
            if (slot.gpuBound) {
                std::cout << " stx=\"" << slot.matchedStxFilename << "\""
                          << " format=" << slot.stexFormat
                          << " mips=" << slot.uploadedMipCount
                          << " mip_mode=" << (slot.usedBaseOnlyFallback ? "base_only" : "declared");
                if (slot.resolvedViaScope) {
                    std::cout << " scoped=1";
                }
            } else if (!slot.detail.empty()) {
                std::cout << " reason=\"" << slot.detail << "\"";
            }
            std::cout << "\n";
        }

        if (placedModels.has_value()) {
            const auto& pm = *placedModels;
            const auto& st = pm.scene.stats;

            std::size_t directSsmBindings = 0u;
            std::size_t catalogFullBindings = 0u;
            std::size_t catalogTwoPartBindings = 0u;
            std::size_t missedInvalidPlacements = 0u;
            std::size_t missedNotInCatalog = 0u;
            std::size_t missedAmbiguousCatalog = 0u;
            std::size_t missedCatalogSsmMissing = 0u;
            std::size_t missedCatalogSsmAmbiguous = 0u;
            std::size_t missedDirectSsmAmbiguous = 0u;
            for (const auto& b : pm.resolved.bindings) {
                switch (b.bindKind) {
                    case PlacementModelBindKind::DirectSsm:
                        ++directSsmBindings;
                        break;
                    case PlacementModelBindKind::CatalogCompositeFullModelFrame:
                    case PlacementModelBindKind::CatalogCompositeFullOwnSsm:
                    case PlacementModelBindKind::CatalogCompositeFullStem:
                    case PlacementModelBindKind::CatalogCompositeFullDep22:
                        ++catalogFullBindings;
                        break;
                    case PlacementModelBindKind::CatalogCompositeTwoPartModelFrame:
                    case PlacementModelBindKind::CatalogCompositeTwoPartOwnSsm:
                    case PlacementModelBindKind::CatalogCompositeTwoPartStem:
                    case PlacementModelBindKind::CatalogCompositeTwoPartDep22:
                        ++catalogTwoPartBindings;
                        break;
                    case PlacementModelBindKind::UnresolvedInvalidPlacement:
                        ++missedInvalidPlacements;
                        break;
                    case PlacementModelBindKind::UnresolvedNotInCatalog:
                        ++missedNotInCatalog;
                        break;
                    case PlacementModelBindKind::UnresolvedAmbiguousCatalog:
                        ++missedAmbiguousCatalog;
                        break;
                    case PlacementModelBindKind::UnresolvedCatalogSsmMissing:
                        ++missedCatalogSsmMissing;
                        break;
                    case PlacementModelBindKind::UnresolvedCatalogSsmAmbiguous:
                        ++missedCatalogSsmAmbiguous;
                        break;
                    case PlacementModelBindKind::UnresolvedDirectSsmAmbiguous:
                        ++missedDirectSsmAmbiguous;
                        break;
                }
            }

            std::size_t skippedZeroBatches = 0u;
            std::size_t skippedUnboundGroups = 0u;
            std::size_t matchedGroupSkinsTotal = 0u;
            std::size_t externalSkinOverridesTotal = 0u;
            std::size_t fallbackFirstSkinsTotal = 0u;
            for (const auto& rep : pm.scene.instances) {
                if (rep.status == pp::PlacedModelStatus::SkippedNoEmittedBatches) {
                    ++skippedZeroBatches;
                }
                skippedUnboundGroups += rep.skippedUnboundGroups;
                matchedGroupSkinsTotal += rep.matchedGroupSkins;
                externalSkinOverridesTotal += rep.externalSkinOverrides;
                fallbackFirstSkinsTotal += rep.fallbackFirstSkins;
            }

            std::size_t stexTexRequests = 0u;
            for (const auto& req : pm.scene.textureRequests) {
                if (req.kind == pp::ModelTextureKind::StexFile) {
                    ++stexTexRequests;
                }
            }

            const std::size_t totalSubmittedBatches =
                pm.opaqueSubmitStats.batchesSubmitted + pm.alphaSubmitStats.batchesSubmitted;
            const std::size_t totalSubmittedAdditiveBatches =
                pm.opaqueSubmitStats.batchesSubmittedAdditive + pm.alphaSubmitStats.batchesSubmittedAdditive;
            const std::size_t totalSubmittedTriangles =
                pm.opaqueSubmitStats.trianglesSubmitted + pm.alphaSubmitStats.trianglesSubmitted;
            const std::size_t totalSkippedMissingSrv =
                pm.opaqueSubmitStats.batchesSkippedMissingSrv + pm.alphaSubmitStats.batchesSkippedMissingSrv;
            const std::size_t totalSkippedUnboundBatches =
                pm.opaqueSubmitStats.batchesSkippedUnbound + pm.alphaSubmitStats.batchesSkippedUnbound;

            std::size_t instancesInFrustum = 0u;
            std::size_t instancesInFogRange = 0u;
            std::size_t instancesInVis10Range = 0u;
            std::size_t instancesScreenPixelsMeasured = 0u;
            std::size_t instancesScreenPixelsUnmeasured = 0u;
            std::size_t instancesWithScreenPixelsMeasured = 0u;
            for (const auto& iv : pm.instanceVisibility) {
                if (iv.inFrustum) {
                    ++instancesInFrustum;
                    if (iv.screenPixelStatus == InstanceScreenPixelStatus::Measured) {
                        ++instancesScreenPixelsMeasured;
                        if (iv.estimatedVisiblePixels > 0u) {
                            ++instancesWithScreenPixelsMeasured;
                        }
                    } else {
                        ++instancesScreenPixelsUnmeasured;
                    }
                }
                if (iv.inFogRange) ++instancesInFogRange;
                if (iv.inVis10Range) ++instancesInVis10Range;
            }

            std::cout << std::setprecision(4);
            std::cout << "model_corpus"
                      << " dir=\"" << opts.modelsDir->filename().string() << "\""
                      << " ssm_files=" << pm.modelCorpus.entries.size()
                      << " numeric_prefixed=" << pm.modelCorpus.prefixedCount
                      << " unique_filenames=" << pm.modelCorpus.filenameMap.size()
                      << " unique_stems=" << pm.modelCorpus.stemMap.size()
                      << " catalog_kind19_items=" << pm.catalogModelTable.kind19ItemCount
                      << " catalog_smodelframe_children=" << pm.catalogModelTable.modelFrameChildCount
                      << "\n";

            std::cout << "placed_models_summary"
                      << " placements_decoded=" << pm.rawPlacements.size()
                      << " resolved_models=" << pm.resolved.resolvedSpecs.size()
                      << " direct_ssm=" << directSsmBindings
                      << " catalog_composite_full=" << catalogFullBindings
                      << " catalog_composite_two_part=" << catalogTwoPartBindings
                      << " assembled_instances=" << st.assembledPlacements
                      << " unique_models_loaded=" << st.uniqueModelsLoaded
                      << " batches_total=" << st.batchesTotal
                      << " batches_opaque=" << st.batchesOpaque
                      << " batches_alpha_test=" << st.batchesAlphaTest
                      << " batches_alpha_blend=" << st.batchesAlphaBlend
                      << " batches_additive_blend=" << st.batchesAdditiveBlend
                      << " merged_draw_batches=" << pm.mergedDrawScene.batches.size()
                      << " batches_submitted=" << totalSubmittedBatches
                      << " batches_submitted_additive=" << totalSubmittedAdditiveBatches
                      << " triangles_emitted=" << st.emittedTriangles
                      << " triangles_submitted=" << totalSubmittedTriangles
                      << " vertices_emitted=" << st.emittedVertices
                      << " skipped_invalid=" << (missedInvalidPlacements + st.skippedInvalidPlacements)
                      << " skipped_missing_model="
                      << (missedNotInCatalog + missedCatalogSsmMissing + st.skippedMissingModels)
                      << " skipped_ambiguous_model="
                      << (missedAmbiguousCatalog + missedCatalogSsmAmbiguous +
                          missedDirectSsmAmbiguous + st.skippedAmbiguousModels)
                      << " skipped_load_failed=" << st.skippedModelLoadFailed
                      << " skipped_zero_batches=" << skippedZeroBatches
                      << " skipped_unbound_groups=" << skippedUnboundGroups
                      << " skipped_unbound_primitives=" << st.skippedUnboundPrimitives
                      << " skipped_missing_srv_batches=" << totalSkippedMissingSrv
                      << " skipped_unbound_batches=" << totalSkippedUnboundBatches
                      << "\n";

            std::cout << "placed_models_skins"
                      << " unique_texture_requests=" << st.uniqueTextureRequests
                      << " stex_requests=" << stexTexRequests
                      << " solid_color_requests=" << st.solidColorTextureRequests
                      << " color_keyed_requests=" << st.colorKeyedTextureRequests
                      << " diagnostic_requests=" << st.diagnosticTextureRequests
                      << " gpu_uploaded_declared_mips=" << pm.uploadStats.uploadedDeclaredMips
                      << " gpu_uploaded_base_only=" << pm.uploadStats.uploadedBaseOnly
                      << " gpu_upload_failed=" << pm.uploadStats.failed
                      << " matched_group_skins=" << matchedGroupSkinsTotal
                      << " external_skin_overrides=" << externalSkinOverridesTotal
                      << " fallback_first_skins=" << fallbackFirstSkinsTotal
                      << " externalized_stubs=" << st.externalizedStubTextureRequests
                      << " external_bound_rgb_only=" << st.externalImageBoundRgbOnlyRequests
                      << " external_bound_rgb_alpha=" << st.externalImageBoundRgbAndAlphaRequests
                      << " external_missing_rgb=" << st.externalImageMissingRgbRequests
                      << " external_ambiguous_rgb=" << st.externalImageAmbiguousRgbRequests
                      << " external_missing_alpha=" << st.externalImageMissingAlphaRequests
                      << " external_ambiguous_alpha=" << st.externalImageAmbiguousAlphaRequests
                      << " external_no_root=" << st.externalImageNoRootRequests
                      << " gpu_uploaded_external_rgb_only=" << pm.uploadStats.uploadedExternalRgbOnly
                      << " gpu_uploaded_external_rgb_alpha=" << pm.uploadStats.uploadedExternalRgbAndAlpha
                      << " gpu_external_decode_fallbacks=" << pm.uploadStats.externalDecodeFallbacks;
            if (pm.hasHuntSpawns ||
                st.explicitGroupSkinOverridesApplied > 0u ||
                st.explicitGroupSkinOverridesMissedGroup > 0u ||
                st.explicitGroupSkinOverridesUnresolvedTexture > 0u ||
                st.explicitGroupSkinOverridesHiddenOrEmptyGroup > 0u ||
                st.explicitGroupSkinOverridesRedundantAbsentGroup > 0u) {
                std::cout << " explicit_group_skin_policy="
                          << explicitGroupSkinPolicyLabel(pm.explicitGroupSkinPolicy)
                          << " explicit_group_skin_overrides_applied="
                          << st.explicitGroupSkinOverridesApplied
                          << " explicit_group_skin_overrides_embedded="
                          << st.explicitGroupSkinOverridesEmbeddedMatched
                          << " explicit_group_skin_overrides_redundant_absent="
                          << st.explicitGroupSkinOverridesRedundantAbsentGroup
                          << " explicit_group_skin_overrides_missed_group="
                          << st.explicitGroupSkinOverridesMissedGroup
                          << " explicit_group_skin_overrides_unresolved_texture="
                          << st.explicitGroupSkinOverridesUnresolvedTexture
                          << " explicit_group_skin_overrides_hidden_or_empty="
                          << st.explicitGroupSkinOverridesHiddenOrEmptyGroup;
            }
            std::cout << "\n";

            for (const auto& req : pm.scene.textureRequests) {
                const auto* uploaded = pm.gpuCache.find(req.textureId);
                const char* sourceLabel = "upload_failed";
                if (req.kind == pp::ModelTextureKind::SolidColorRgba8) {
                    sourceLabel = "solid_color";
                } else if (req.kind == pp::ModelTextureKind::DiagnosticWhite) {
                    sourceLabel = "diagnostic_white";
                } else if (uploaded != nullptr && uploaded->ok) {
                    if (uploaded->usedExternalImage) {
                        sourceLabel = uploaded->usedExternalAlpha
                            ? "external_rgb_alpha"
                            : "external_rgb_only";
                    } else if (uploaded->externalDecodeFallbackToStex) {
                        sourceLabel = "stex_fallback";
                    } else {
                        sourceLabel = "stex_embedded";
                    }
                }
                std::cout << "placed_model_skin[" << req.textureId << "]"
                          << " label=\"" << req.label << "\""
                          << " stx=\"" << req.stxPath.filename().string() << "\""
                          << " stex_size=" << req.stexWidth << "x" << req.stexHeight
                          << " stex_mips=" << req.stexDeclaredLevels
                          << " externalized_stub=" << (req.isExternalizedStub ? 1 : 0)
                          << " external_status="
                          << pp::externalImageMatchStatusLabel(req.externalMatchStatus)
                          << " source=" << sourceLabel;
                if (uploaded != nullptr && uploaded->ok) {
                    std::cout << " gpu_size=" << uploaded->width << "x" << uploaded->height
                              << " gpu_mips=" << uploaded->mipCount;
                }
                if (req.hasExternalImage && !req.externalRgbRelativePath.empty()) {
                    std::cout << " rgb_jpg=\"" << req.externalRgbRelativePath << "\"";
                }
                if (req.hasExternalAlpha && !req.externalAlphaRelativePath.empty()) {
                    std::cout << " alpha_jpg=\"" << req.externalAlphaRelativePath << "\"";
                }
                if (req.preserveCutoutMipCoverage) {
                    std::cout << " cutout_mip_coverage=1"
                              << " alpha_ref=" << req.cutoutAlphaReference;
                }
                if (useFogView && req.kind == pp::ModelTextureKind::StexFile && !req.applyFogViewLift) {
                    std::cout << " fog_view_lift=0";
                }
                if (uploaded != nullptr && uploaded->externalDecodeFallbackToStex &&
                    !uploaded->externalDetail.empty()) {
                    std::cout << " fallback_reason=\"" << uploaded->externalDetail << "\"";
                } else if (!req.externalMatchDetail.empty()) {
                    std::cout << " detail=\"" << req.externalMatchDetail << "\"";
                }
                std::cout << "\n";
            }

            std::cout << "placed_models_transform"
                      << " axis_convention=z_up_to_y_up_remap120_negyzx"
                      << " axis_verified=1"
                      << " normal_anchor_applied=" << st.normalAnchorAppliedPlacements
                      << " normal_anchor_missing=" << st.normalAnchorMissingPlacements
                      << " normal_anchor_chain_verified=1"
                      << " normal_anchor_tail_c120_verified=1"
                      << " group_visibility=ssm_visible_flag_and_frame0_group_bytes"
                      << " group_visibility_verified=1"
                      << " model_unit_scale=1.0000"
                      << " unit_scale_verified=1"
                      << " ground_snap=0"
                      << " ground_snap_verified=1"
                      << " yaw_sign=1.0000"
                      << " yaw_sign_verified=1"
                      << " slope_tilt_active=0"
                      << " slope_tilt_k22_flag_verified=1";
            if (pm.hasHuntSpawns) {
                std::cout << " hunt_initial_euler_active="
                          << (pm.huntOrientationAppliedInstances > 0u ? 1 : 0);
            }
            std::cout << " section5_fields01_zero_verified=1"
                      << " section5_yaw_field_verified=1"
                      << " section5_tail29_scale_used="
                      << (pm.section5Decode.usedTail29Scale ? 1 : 0)
                      << " section5_tail29_scale_verified=1"
                      << " section5_tail29_non_unit_scales="
                      << pm.section5Decode.tail29NonUnitScaleCount
                      << " no_invented_placements=1"
                      << "\n";

            if (!pm.hasHuntSpawns) {
                std::cout << "placed_models_dinosaurs"
                          << " authored_section5=" << pm.section5Decode.section5DinosaurCount
                          << " hunt_section10_invented=0"
                          << "\n";
            } else {
                const auto& huntRes = pm.huntSpawnResult;
                std::size_t huntMales = 0u;
                std::size_t huntFemales = 0u;
                std::size_t huntGrounded = 0u;
                std::size_t huntFlyers = 0u;
                std::size_t huntClamped = 0u;
                std::size_t huntMapFallback = 0u;
                std::size_t huntWithSlopePitch = 0u;
                std::size_t huntNonZeroPitch = 0u;
                std::size_t huntResolvedModels = 0u;
                std::size_t huntAssembled = 0u;
                std::size_t huntInFrustum = 0u;
                std::size_t huntInFogRange = 0u;
                std::size_t huntInVis10Range = 0u;
                std::size_t huntScreenPixelsMeasured = 0u;
                std::size_t huntScreenPixelsUnmeasured = 0u;
                std::size_t huntWithScreenPixelsMeasured = 0u;
                std::size_t huntSkinOverridesRequested = 0u;
                std::size_t huntSkinOverridesApplied = 0u;
                std::size_t huntSkinOverridesEmbedded = 0u;
                std::size_t huntSkinOverridesRedundantAbsent = 0u;
                std::size_t huntSkinOverridesMissedGroup = 0u;
                std::size_t huntSkinOverridesUnresolvedTex = 0u;
                std::size_t huntSkinOverridesHiddenOrEmpty = 0u;
                bool huntHasScreenBbox = false;
                std::uint32_t huntMinPxX = 0u;
                std::uint32_t huntMaxPxX = 0u;
                std::uint32_t huntMinPxY = 0u;
                std::uint32_t huntMaxPxY = 0u;

                for (std::size_t hi = 0u; hi < huntRes.spawns.size(); ++hi) {
                    const pp::HuntDinosaurSpawn& dino = huntRes.spawns[hi];
                    if (dino.sex == pp::DinosaurSex::Female) {
                        ++huntFemales;
                    } else {
                        ++huntMales;
                    }
                    if (dino.hasResolvedGround) {
                        ++huntGrounded;
                    }
                    if (dino.flightHeight > 0.0001f) {
                        ++huntFlyers;
                    }
                    if (dino.clampedToWorldBounds) {
                        ++huntClamped;
                    }
                    if (dino.usedMapFallback) {
                        ++huntMapFallback;
                    }
                    if (dino.hasInitialSlopePitch) {
                        ++huntWithSlopePitch;
                    }
                    if (std::abs(dino.pitchRadians) > 1e-6f) {
                        ++huntNonZeroPitch;
                    }
                    huntSkinOverridesRequested += dino.skinOverrides.size();

                    if (hi < pm.huntSpawnToRawPlacementIndex.size() &&
                        pm.huntSpawnToRawPlacementIndex[hi].has_value()) {
                        const std::size_t rawIdx = *pm.huntSpawnToRawPlacementIndex[hi];
                        const auto& bind = pm.resolved.bindings[rawIdx];
                        if (bind.assemblySpecIndex.has_value()) {
                            ++huntResolvedModels;
                            const std::size_t si = *bind.assemblySpecIndex;
                            if (si < pm.scene.instances.size()) {
                                const auto& rep = pm.scene.instances[si];
                                if (rep.status == pp::PlacedModelStatus::Assembled) {
                                    ++huntAssembled;
                                }
                                huntSkinOverridesApplied += rep.explicitGroupSkinOverridesApplied;
                                huntSkinOverridesEmbedded += rep.explicitGroupSkinOverridesEmbeddedMatched;
                                huntSkinOverridesRedundantAbsent +=
                                    rep.explicitGroupSkinOverridesRedundantAbsentGroup;
                                huntSkinOverridesMissedGroup += rep.explicitGroupSkinOverridesMissedGroup;
                                huntSkinOverridesUnresolvedTex +=
                                    rep.explicitGroupSkinOverridesUnresolvedTexture;
                                huntSkinOverridesHiddenOrEmpty +=
                                    rep.explicitGroupSkinOverridesHiddenOrEmptyGroup;
                            }
                            if (si < pm.instanceVisibility.size()) {
                                const auto& iv = pm.instanceVisibility[si];
                                if (iv.inFrustum) {
                                    ++huntInFrustum;
                                    if (iv.inFogRange) ++huntInFogRange;
                                    if (iv.inVis10Range) ++huntInVis10Range;
                                    if (iv.hasScreenBox) {
                                        if (!huntHasScreenBbox) {
                                            huntHasScreenBbox = true;
                                            huntMinPxX = iv.projMinX;
                                            huntMaxPxX = iv.projMaxX;
                                            huntMinPxY = iv.projMinY;
                                            huntMaxPxY = iv.projMaxY;
                                        } else {
                                            huntMinPxX = std::min(huntMinPxX, iv.projMinX);
                                            huntMaxPxX = std::max(huntMaxPxX, iv.projMaxX);
                                            huntMinPxY = std::min(huntMinPxY, iv.projMinY);
                                            huntMaxPxY = std::max(huntMaxPxY, iv.projMaxY);
                                        }
                                    }
                                    if (iv.screenPixelStatus == InstanceScreenPixelStatus::Measured) {
                                        ++huntScreenPixelsMeasured;
                                        if (iv.estimatedVisiblePixels > 0u) {
                                            ++huntWithScreenPixelsMeasured;
                                        }
                                    } else {
                                        ++huntScreenPixelsUnmeasured;
                                    }
                                }
                            }
                        }
                    }
                }

                std::cout << "placed_models_dinosaurs"
                          << " authored_section5=" << pm.section5Decode.section5DinosaurCount
                          << " hunt_frame0_spawned=" << huntRes.spawns.size()
                          << " hunt_frame0_placed=" << pm.huntPlacementCount
                          << " hunt_frame0_assembled=" << huntAssembled
                          << " hunt_section10_invented=0"
                          << "\n";

                std::cout << "placed_models_hunt"
                          << " mission=\"" << huntRes.missionName << "\""
                          << " map=\"" << huntRes.mapName << "\""
                          << " zone_validated=1"
                          << " seed=" << huntRes.seed
                          << " need_index=";
                if (huntRes.selectedNeedIndex.has_value()) {
                    std::cout << *huntRes.selectedNeedIndex;
                } else {
                    std::cout << "none";
                }
                std::cout << " mission_tod_hour=" << huntRes.timeOfDayHour
                          << " scripts_missions=\"" << pm.huntMissionsFilename << "\""
                          << " scripts_dinosaurs=\"" << pm.huntDinosaursFilename << "\""
                          << " sss_diagnostics="
                          << (pm.huntMissionsSssDiagnostics + pm.huntDinosaursSssDiagnostics)
                          << " zone_regions=" << pm.huntZoneRegionCount
                          << " zone_territories=" << pm.huntZoneTerritoryCount
                          << " requested_species=" << huntRes.requestedSpeciesRaw.size()
                          << " herds=" << huntRes.herds.size()
                          << " spawns_total=" << huntRes.spawns.size()
                          << " spawns_male=" << huntMales
                          << " spawns_female=" << huntFemales
                          << " spawns_grounded=" << huntGrounded
                          << " spawns_flyers=" << huntFlyers
                          << " spawns_clamped=" << huntClamped
                          << " spawns_map_fallback=" << huntMapFallback
                          << " spawns_with_slope_pitch=" << huntWithSlopePitch
                          << " spawns_nonzero_pitch=" << huntNonZeroPitch
                          << " orientation_applied=" << pm.huntOrientationAppliedInstances
                          << " skipped_unresolved_ground=" << pm.huntSkippedUnresolvedGround
                          << " resolved_models=" << huntResolvedModels
                          << " assembled=" << huntAssembled
                          << " in_frustum=" << huntInFrustum
                          << " in_fog_range=" << huntInFogRange
                          << " in_vis10_range=" << huntInVis10Range
                          << " with_screen_pixels=";
                if (huntScreenPixelsUnmeasured > 0u) {
                    std::cout << "unmeasured";
                } else {
                    std::cout << huntWithScreenPixelsMeasured;
                }
                std::cout << " with_screen_pixels_measured=" << huntWithScreenPixelsMeasured
                          << " screen_pixels_measured=" << huntScreenPixelsMeasured
                          << " screen_pixels_unmeasured=" << huntScreenPixelsUnmeasured;
                if (huntHasScreenBbox) {
                    std::cout << " screen_bbox_px=[" << huntMinPxX << ".." << huntMaxPxX
                              << "," << huntMinPxY << ".." << huntMaxPxY << "]";
                } else {
                    std::cout << " screen_bbox_px=none";
                }
                std::cout << " skin_overrides_policy="
                          << explicitGroupSkinPolicyLabel(pm.explicitGroupSkinPolicy)
                          << " skin_overrides_requested=" << huntSkinOverridesRequested
                          << " skin_overrides_applied=" << huntSkinOverridesApplied
                          << " skin_overrides_embedded=" << huntSkinOverridesEmbedded
                          << " skin_overrides_redundant_absent=" << huntSkinOverridesRedundantAbsent
                          << " skin_overrides_missed_group=" << huntSkinOverridesMissedGroup
                          << " skin_overrides_unresolved_tex=" << huntSkinOverridesUnresolvedTex
                          << " skin_overrides_hidden_or_empty=" << huntSkinOverridesHiddenOrEmpty
                          << " rng_draws=" << huntRes.rngDraws
                          << " final_rng_state=" << huntRes.finalRngState
                          // Static 1.0.0.1 binary proof only (no live-game/visual parity claim):
                          // [0x5ED758] static .data init is 8.0f (kHuntSsmBaseScaleStaticInit),
                          // overwritten once at zone load (0047AF77..0047AF86) from
                          // [SD3D6Parser+0xA4] = [0x5C2A18] = 16.0f before actor loading, so
                          // runtime SSMInst+0xB8 / world_scale == 16/16 == 1.0 (kHuntRawScaleFactor)
                          // and raw-.zon scale is (Size / 100.0f) / anchorLen (applied via
                          // applyNormalAnchorTransform=true; anchorLen == 1.000f on all 9 live
                          // dinosaur .ssm models). Live/visual scale parity remains unverified
                          // (scale_visual_verified=0).
                          << " scale_formula=size_div_100_raw"
                          << " ssm_base_scale=" << pp::kHuntSsmBaseScale
                          << " ssm_base_scale_static_init=" << pp::kHuntSsmBaseScaleStaticInit
                          << " ssm_world_scale=" << static_cast<float>(pp::kHuntWorldUnitScale)
                          << " raw_scale_factor=" << pp::kHuntRawScaleFactor
                          << " ssm_base_scale_applied=1"
                          << " ssm_base_scale_combination_verified=1"
                          << " scale_binary_verified=1"
                          << " scale_visual_verified=0"
                          // Static 1.0.0.1 binary evidence only (no live-game/visual parity claim):
                          // SActor_ctor (00409A16) -> SActor::Reset (00409C4A) -> SDinosaur_ctor
                          // (00448B40) -> SActor::UpdateRenderObj (0040B584) yields yaw=0 (00403200),
                          // roll=0 (00448FB1 clears RollToSlope -> 00403220), and slot-0 slope pitch
                          // via 0040EFAE -> SDinosaur::vtable+0x28 (0040C741(0.0f)); rendered via
                          // 00501BA0..00501CF9 / MatRotEuler(+pitch, -yaw, -roll) (005BCD90) after
                          // Normal-anchor inverse and scale. Live/visual orientation parity remains
                          // unverified (*_live_verified=0, *_visual_verified=0).
                          << " orientation_formula=anchor_then_matroteuler_pos_pitch_neg_yaw_neg_roll"
                          << " initial_orientation_binary_verified=1"
                          << " initial_orientation_live_verified=0"
                          << " initial_orientation_visual_verified=0"
                          << " initial_pitch_binary_verified=1"
                          << " initial_yaw_binary_verified=1"
                          << " initial_roll_binary_verified=1"
                          << " ground_surface_policy="
                          << huntGroundSurfacePolicyLabel(pm.huntGroundSurfacePolicy)
                          << " diagnostics=" << huntRes.diagnostics.size()
                          << "\n";

                for (const auto& herd : huntRes.herds) {
                    std::cout << "hunt_herd[" << herd.herdIndex << "]"
                              << " species=" << herd.speciesName
                              << " members=" << herd.memberCount
                              << " matching_territories=" << herd.matchingTerritoryCount
                              << " winning_region=";
                    if (herd.winningRegionIndex.has_value()) {
                        std::cout << *herd.winningRegionIndex;
                    } else {
                        std::cout << "none";
                    }
                    std::cout << " map_fallback=" << (herd.usedMapFallback ? 1 : 0) << "\n";
                }

                for (std::size_t hi = 0u; hi < huntRes.spawns.size(); ++hi) {
                    const pp::HuntDinosaurSpawn& dino = huntRes.spawns[hi];
                    const PlacementModelBinding* bindPtr = nullptr;
                    const pp::PlacedModelInstanceReport* repPtr = nullptr;
                    const PlacedModelInstanceVisibility* visPtr = nullptr;
                    if (hi < pm.huntSpawnToRawPlacementIndex.size() &&
                        pm.huntSpawnToRawPlacementIndex[hi].has_value()) {
                        const std::size_t rawIdx = *pm.huntSpawnToRawPlacementIndex[hi];
                        bindPtr = &pm.resolved.bindings[rawIdx];
                        if (bindPtr->assemblySpecIndex.has_value()) {
                            const std::size_t si = *bindPtr->assemblySpecIndex;
                            if (si < pm.scene.instances.size()) {
                                repPtr = &pm.scene.instances[si];
                            }
                            if (si < pm.instanceVisibility.size()) {
                                visPtr = &pm.instanceVisibility[si];
                            }
                        }
                    }

                    std::cout << "hunt_spawn[" << hi << "]"
                              << " actor=\"" << dino.actorName << "\""
                              << " species=" << dino.speciesName
                              << " sex=" << (dino.sex == pp::DinosaurSex::Female ? "female" : "male")
                              << " herd=" << dino.herdIndex
                              << " member=" << dino.memberIndexInHerd
                              << " leader=" << (dino.isLeader ? 1 : 0)
                              << " ssm=\""
                              << ((bindPtr != nullptr && !bindPtr->matchedSsmFilename.empty())
                                      ? bindPtr->matchedSsmFilename
                                      : dino.model)
                              << "\""
                              << " pos=(" << dino.x << "," << dino.y << "," << dino.z << ")"
                              << " ground_y=" << dino.groundY
                              << " grounded=" << (dino.hasResolvedGround ? 1 : 0)
                              << " ground_code=0x" << std::hex << dino.groundSurfaceCode << std::dec
                              << " flight_h=" << dino.flightHeight
                              << " clamped=" << (dino.clampedToWorldBounds ? 1 : 0)
                              << " pitch=" << dino.pitchRadians
                              << " yaw=" << dino.yawRadians
                              << " roll=" << dino.rollRadians
                              << " slope_pitch=" << (dino.hasInitialSlopePitch ? 1 : 0)
                              << " size=" << dino.interpolatedSize
                              << " scale=" << dino.scale;
                    if (dino.sourceRegionIndex.has_value()) {
                        std::cout << " region_idx=" << *dino.sourceRegionIndex
                                  << " region=\"" << dino.sourceRegionName << "\"";
                    } else {
                        std::cout << " region_idx=none map_fallback="
                                  << (dino.usedMapFallback ? 1 : 0);
                    }
                    std::cout << " skin_overrides=" << dino.skinOverrides.size();
                    if (repPtr != nullptr) {
                        std::cout << " applied=" << repPtr->explicitGroupSkinOverridesApplied
                                  << " embedded=" << repPtr->explicitGroupSkinOverridesEmbeddedMatched
                                  << " redundant_absent="
                                  << repPtr->explicitGroupSkinOverridesRedundantAbsentGroup
                                  << " missed_group=" << repPtr->explicitGroupSkinOverridesMissedGroup
                                  << " unresolved_tex="
                                  << repPtr->explicitGroupSkinOverridesUnresolvedTexture
                                  << " hidden_or_empty="
                                  << repPtr->explicitGroupSkinOverridesHiddenOrEmptyGroup
                                  << " status=" << placedModelStatusLabel(repPtr->status);
                    } else if (!dino.hasResolvedGround) {
                        std::cout << " status=skipped_unresolved_ground";
                    } else if (bindPtr != nullptr) {
                        std::cout << " status=" << placementModelBindKindLabel(bindPtr->bindKind);
                    } else {
                        std::cout << " status=not_placed";
                    }
                    if (visPtr != nullptr) {
                        std::cout << " in_frustum=" << (visPtr->inFrustum ? 1 : 0)
                                  << " dist_3d=" << visPtr->dist3D;
                        if (visPtr->inFrustum) {
                            std::cout << " min_z=" << visPtr->minViewZ
                                      << " max_z=" << visPtr->maxViewZ
                                      << " fog_vis=" << visPtr->maxFogVisibility
                                      << " in_fog_range=" << (visPtr->inFogRange ? 1 : 0)
                                      << " in_vis10_range=" << (visPtr->inVis10Range ? 1 : 0)
                                      << " frustum_tris=" << visPtr->inFrustumTriangles
                                      << "/" << visPtr->totalTriangles;
                            if (visPtr->hasScreenBox) {
                                std::cout << " screen_px=[" << visPtr->projMinX << ".."
                                          << visPtr->projMaxX << "," << visPtr->projMinY
                                          << ".." << visPtr->projMaxY << "]";
                            } else {
                                std::cout << " screen_px=none";
                            }
                            if (visPtr->screenPixelStatus == InstanceScreenPixelStatus::Measured) {
                                std::cout << " est_visible_pixels="
                                          << visPtr->estimatedVisiblePixels;
                            } else {
                                std::cout << " est_visible_pixels=unmeasured";
                            }
                        } else {
                            std::cout << " screen_px=none est_visible_pixels=0";
                        }
                    } else {
                        std::cout << " in_frustum=0 screen_px=none est_visible_pixels=0";
                    }
                    std::cout << "\n";
                }

                for (std::size_t di = 0u; di < huntRes.diagnostics.size(); ++di) {
                    std::cout << "hunt_diagnostic[" << di << "] msg=\""
                              << huntRes.diagnostics[di] << "\"\n";
                }
                for (const auto& om : pm.explicitSkinOverrideMisses) {
                    if (!om.isHuntSpawn) {
                        continue;
                    }
                    std::cout << "hunt_skin_override_miss"
                              << " ssm=\"" << om.ssmFilename << "\""
                              << " group=\"" << om.groupName << "\""
                              << " texture=\"" << om.textureKey << "\""
                              << " reason=\"" << om.reason << "\"\n";
                }
            }

            if (pm.hasVegetationScatter) {
                std::cout << "placed_models_vegetation"
                          << " links_total=" << pm.vegetationPopulation.links.size()
                          << " defs=" << pm.vegetationPopulation.defs.size()
                          << " requests=" << pm.vegetationPopulation.totalRequests
                          << " accepted_2d=" << pm.vegetationPopulation.totalAccepted2D
                          << " skipped_oob=" << pm.vegetationPopulation.skippedOutOfBounds
                          << " skipped_billboards=" << pm.vegetationPopulation.skippedDirectBillboards
                          << " skipped_density=" << pm.vegetationPopulation.skippedByDensity
                          << " gfx_tree_density=" << pm.vegetationTreeDensity
                          << " decoded_objects=" << pm.vegetationPopulation.emittedObjects
                          << " resolved_y=" << pm.vegetationPopulation.resolvedYCount
                          << " skipped_unresolved_y=" << pm.vegetationSkippedUnresolvedY
                          << " rendered_objects=" << pm.vegetationRenderedObjects
                          << " ssm_inspected=" << pm.vegetationModelsInspected
                          << " ssm_normal_anchor=" << pm.vegetationModelsWithNormalAnchor
                          << " ssm_explicit_clip_tag=" << pm.vegetationModelsExplicitClipToWater
                          << " ssm_height_1d4_terrain=" << pm.vegetationModelsTerrain1D4Height
                          << " ssm_height_1e4_water=" << pm.vegetationModelsWaterOrTerrain1E4Height
                          << " in_frustum=" << pm.vegetationInFrustumCount
                          << " in_fog_range=" << pm.vegetationInFogRangeCount
                          << " in_vis10_range=" << pm.vegetationInVis10RangeCount
                          << " with_screen_pixels="
                          << (pm.vegetationInFrustumCount > 0u ? "unmeasured" : "0")
                          << " per_instance_pixel_attribution=unmeasured_coarse_aabb"
                          << " height_query_verified=1"
                          << " height_branch_clip_to_water_byval_quirk=1"
                          << " render_dispatch_verified=1"
                          << " scale_formula=normalized_div_anchor_length"
                          << " scale_binary_verified=1"
                          << " scale_visual_verified=0"
                          << " direct_billboards_drawn=0"
                          << "\n";
            }

            const auto& mv = pm.readbackVisibility;
            const double modelCovPct = (metrics.totalPixels > 0u)
                ? (100.0 * static_cast<double>(mv.visiblePixels) /
                   static_cast<double>(metrics.totalPixels))
                : 0.0;
            const char* perInstancePixelAttribution =
                (instancesInFrustum == 0u)
                    ? "none_in_frustum"
                    : (instancesScreenPixelsUnmeasured == 0u
                           ? "all_measured"
                           : (instancesScreenPixelsMeasured > 0u
                                  ? "partial_unmeasured"
                                  : "unmeasured"));
            std::cout << "placed_models_visibility"
                      << " gpu_pixel_diff_measured=" << (mv.measuredGpuPixels ? 1 : 0)
                      << " instances_in_frustum=" << instancesInFrustum
                      << " instances_in_fog_range=" << instancesInFogRange
                      << " instances_in_vis10_range=" << instancesInVis10Range
                      << " instances_with_screen_pixels=";
            if (instancesScreenPixelsUnmeasured > 0u) {
                std::cout << "unmeasured";
            } else {
                std::cout << instancesWithScreenPixelsMeasured;
            }
            std::cout << " instances_with_screen_pixels_measured=" << instancesWithScreenPixelsMeasured
                      << " instances_screen_pixels_measured=" << instancesScreenPixelsMeasured
                      << " instances_screen_pixels_unmeasured=" << instancesScreenPixelsUnmeasured
                      << " per_instance_pixel_attribution=" << perInstancePixelAttribution
                      << " rendered_model_pixels=" << mv.visiblePixels
                      << " rendered_model_coverage_pct=" << modelCovPct
                      << " opaque_model_pixels=" << mv.opaqueVisiblePixels
                      << " alpha_model_pixels=" << mv.alphaVisiblePixels
                      << " water_occluded_model_pixels=" << mv.waterOccludedPixels
                      << " nonopaque_fog_model_pixels=" << mv.nonOpaqueFogPixels
                      << " vis10_model_pixels=" << mv.vis10Pixels
                      << " color_distinct_model_pixels=" << mv.colorDistinctPixels;
            if (mv.hasScreenBbox) {
                std::cout << " screen_bbox_px=[" << mv.minPxX << ".." << mv.maxPxX
                          << "," << mv.minPxY << ".." << mv.maxPxY << "]";
            } else {
                std::cout << " screen_bbox_px=none";
            }
            if (mv.hasDepthRange) {
                std::cout << " model_depth_range=[" << mv.minViewZ << ".." << mv.maxViewZ << "]";
            } else {
                std::cout << " model_depth_range=none";
            }
            std::cout << "\n";

            struct KindCounts {
                std::size_t decoded = 0u;
                std::size_t resolved = 0u;
                std::size_t assembled = 0u;
                std::size_t inFrustum = 0u;
                std::size_t coarseOnly = 0u;
                std::size_t inFrustumMeasured = 0u;
                std::size_t inFrustumUnmeasured = 0u;
                std::size_t inFrustumUnmeasuredCoarse = 0u;
                std::size_t withPixelsMeasured = 0u;
            };
            std::map<std::string, KindCounts> kindMap;
            for (const auto& b : pm.resolved.bindings) {
                auto& kc = kindMap[b.placement.kind.empty() ? std::string("unknown") : b.placement.kind];
                ++kc.decoded;
                if (b.assemblySpecIndex.has_value()) {
                    ++kc.resolved;
                    const std::size_t si = *b.assemblySpecIndex;
                    if (si < pm.scene.instances.size() &&
                        pm.scene.instances[si].status == pp::PlacedModelStatus::Assembled) {
                        ++kc.assembled;
                    }
                    if (si < pm.instanceVisibility.size()) {
                        const auto& iv = pm.instanceVisibility[si];
                        if (iv.coarseVisibilityOnly) {
                            ++kc.coarseOnly;
                        }
                        if (iv.inFrustum) {
                            ++kc.inFrustum;
                            if (iv.screenPixelStatus == InstanceScreenPixelStatus::Measured) {
                                ++kc.inFrustumMeasured;
                                if (iv.estimatedVisiblePixels > 0u) {
                                    ++kc.withPixelsMeasured;
                                }
                            } else {
                                ++kc.inFrustumUnmeasured;
                                if (iv.screenPixelStatus ==
                                    InstanceScreenPixelStatus::UnmeasuredCoarseAabb) {
                                    ++kc.inFrustumUnmeasuredCoarse;
                                }
                            }
                        }
                    }
                }
            }
            for (const auto& kv : kindMap) {
                const auto& kc = kv.second;
                const char* scopeLabel = "none_in_frustum";
                if (kc.inFrustumUnmeasured > 0u) {
                    if (kc.inFrustumMeasured > 0u) {
                        scopeLabel = "partial_unmeasured";
                    } else if (kc.inFrustumUnmeasuredCoarse == kc.inFrustumUnmeasured) {
                        scopeLabel = "unmeasured_coarse_aabb";
                    } else {
                        scopeLabel = "unmeasured_no_gpu_diff";
                    }
                } else if (kc.inFrustumMeasured > 0u) {
                    scopeLabel = "per_instance_measured";
                } else if (kc.coarseOnly > 0u && kc.coarseOnly == kc.resolved) {
                    scopeLabel = "coarse_aabb_none_in_frustum";
                }
                std::cout << "placed_models_kind"
                          << " kind=" << kv.first
                          << " decoded=" << kc.decoded
                          << " resolved=" << kc.resolved
                          << " assembled=" << kc.assembled
                          << " in_frustum=" << kc.inFrustum
                          << " with_screen_pixels=";
                if (kc.inFrustumUnmeasured > 0u) {
                    std::cout << "unmeasured";
                } else {
                    std::cout << kc.withPixelsMeasured;
                }
                std::cout << " with_screen_pixels_measured=" << kc.withPixelsMeasured
                          << " screen_pixels_measured=" << kc.inFrustumMeasured
                          << " screen_pixels_unmeasured=" << kc.inFrustumUnmeasured
                          << " screen_pixels_scope=" << scopeLabel << "\n";
            }

            std::size_t omittedCoarseInFrustum = 0u;
            std::size_t omittedCoarseInFogRange = 0u;
            std::size_t omittedCoarseInVis10Range = 0u;
            bool omittedHasDepthRange = false;
            double omittedMinViewZ = std::numeric_limits<double>::infinity();
            double omittedMaxViewZ = 0.0;
            for (const auto& iv : pm.instanceVisibility) {
                if (!iv.inFrustum) {
                    continue;
                }
                if (iv.coarseVisibilityOnly) {
                    ++omittedCoarseInFrustum;
                    if (iv.inFogRange) ++omittedCoarseInFogRange;
                    if (iv.inVis10Range) ++omittedCoarseInVis10Range;
                    if (std::isfinite(iv.minViewZ) && iv.minViewZ > 0.0) {
                        omittedHasDepthRange = true;
                        omittedMinViewZ = std::min(omittedMinViewZ, iv.minViewZ);
                        omittedMaxViewZ = std::max(omittedMaxViewZ, iv.maxViewZ);
                    }
                    continue;
                }
                const auto& b = pm.resolved.bindings[iv.rawPlacementIndex];
                std::cout << "placed_model_visible[" << iv.rawPlacementIndex << "]"
                          << " model=\"" << b.placement.model << "\""
                          << " ssm=\"" << b.matchedSsmFilename << "\""
                          << " kind=" << b.placement.kind
                          << " pos=(" << b.placement.x << "," << b.placement.y << "," << b.placement.z << ")";
                if (b.source == PlacementSource::HuntFrame0 &&
                    b.huntSpawnIndex.has_value() &&
                    *b.huntSpawnIndex < pm.huntSpawnResult.spawns.size()) {
                    const pp::HuntDinosaurSpawn& dino = pm.huntSpawnResult.spawns[*b.huntSpawnIndex];
                    std::cout << " pitch=" << dino.pitchRadians
                              << " yaw=" << dino.yawRadians
                              << " roll=" << dino.rollRadians;
                } else {
                    std::cout << " yaw=" << b.placement.yawRadians;
                }
                std::cout << " scale=" << b.placement.scale
                          << " dist_3d=" << iv.dist3D
                          << " min_z=" << iv.minViewZ
                          << " max_z=" << iv.maxViewZ
                          << " fog_vis=" << iv.maxFogVisibility
                          << " in_fog_range=" << (iv.inFogRange ? 1 : 0)
                          << " in_vis10_range=" << (iv.inVis10Range ? 1 : 0)
                          << " frustum_tris=" << iv.inFrustumTriangles << "/" << iv.totalTriangles;
                if (iv.hasScreenBox) {
                    std::cout << " screen_px=[" << iv.projMinX << ".." << iv.projMaxX
                              << "," << iv.projMinY << ".." << iv.projMaxY << "]";
                } else {
                    std::cout << " screen_px=none";
                }
                if (iv.screenPixelStatus == InstanceScreenPixelStatus::Measured) {
                    std::cout << " est_visible_pixels=" << iv.estimatedVisiblePixels << "\n";
                } else {
                    std::cout << " est_visible_pixels=unmeasured\n";
                }
            }
            if (omittedCoarseInFrustum > 0u) {
                std::cout << "placed_model_visible_omitted"
                          << " count=" << omittedCoarseInFrustum
                          << " in_fog_range=" << omittedCoarseInFogRange
                          << " in_vis10_range=" << omittedCoarseInVis10Range;
                if (omittedHasDepthRange) {
                    std::cout << " min_z=" << omittedMinViewZ
                              << " max_z=" << omittedMaxViewZ;
                } else {
                    std::cout << " min_z=none max_z=none";
                }
                std::cout << " frustum_tris=unmeasured"
                          << " screen_px=unmeasured"
                          << " est_visible_pixels=unmeasured"
                          << " reason=coarse_aabb_merged_draw\n";
            }

            const std::size_t unresolvedModelPlacements =
                pm.rawPlacements.size() - pm.resolved.resolvedSpecs.size();
            const pp::PlacedModelMissedBindingsSummary missedSummary =
                pp::summarizePlacedModelMissedBindings(
                    pm.scene,
                    unresolvedModelPlacements,
                    pm.uploadStats.failed,
                    totalSkippedMissingSrv,
                    pm.uploadStats.externalDecodeFallbacks);
            const std::size_t totalMissedSkinDiagnostics =
                pm.missedSkins.size() + pm.explicitSkinOverrideMisses.size();
            std::cout << "placed_models_missed_bindings"
                      << " missed_model_placements=" << missedSummary.missedModelPlacements
                      << " missed_skin_groups=" << missedSummary.missedSkinGroups
                      << " skipped_unbound_groups=" << missedSummary.skippedUnboundGroups
                      << " missed_explicit_skin_bindings=" << missedSummary.missedExplicitSkinBindings
                      << " missed_explicit_skin_groups=" << missedSummary.explicitSkinOverridesMissedGroup
                      << " redundant_absent_explicit_skin_groups="
                      << missedSummary.explicitSkinOverridesRedundantAbsentGroup
                      << " unresolved_explicit_skin_textures=" << missedSummary.explicitSkinOverridesUnresolvedTexture
                      << " missed_skin_diagnostics=" << totalMissedSkinDiagnostics
                      << " missed_default_skin_diagnostics=" << pm.missedSkins.size()
                      << " missed_explicit_skin_diagnostics=" << pm.explicitSkinOverrideMisses.size()
                      << " external_skin_fallbacks=" << missedSummary.externalSkinStubFallbacks
                      << " failed_gpu_skin_uploads=" << missedSummary.failedGpuSkinUploads
                      << " skipped_missing_srv_batches=" << missedSummary.skippedMissingSrvBatches
                      << "\n";

            for (const auto& b : pm.resolved.bindings) {
                if (!isPlacementModelResolved(b.bindKind)) {
                    std::cout << "placed_model_missed_model[" << b.placementIndex << "]"
                              << " model=\"" << b.placement.model << "\""
                              << " kind=" << b.placement.kind
                              << " status=" << placementModelBindKindLabel(b.bindKind);
                    if (b.matchedCatalogId.has_value()) {
                        std::cout << " cat_id=" << *b.matchedCatalogId;
                    }
                    if (!b.detail.empty()) {
                        std::cout << " reason=\"" << b.detail << "\"";
                    }
                    std::cout << "\n";
                } else if (b.assemblySpecIndex.has_value() &&
                           *b.assemblySpecIndex < pm.scene.instances.size()) {
                    const auto& rep = pm.scene.instances[*b.assemblySpecIndex];
                    if (rep.status != pp::PlacedModelStatus::Assembled) {
                        std::cout << "placed_model_missed_model[" << b.placementIndex << "]"
                                  << " model=\"" << b.placement.model << "\""
                                  << " ssm=\"" << b.matchedSsmFilename << "\""
                                  << " kind=" << b.placement.kind
                                  << " status=" << placedModelStatusLabel(rep.status);
                        if (b.matchedCatalogId.has_value()) {
                            std::cout << " cat_id=" << *b.matchedCatalogId;
                        }
                        if (!rep.detail.empty()) {
                            std::cout << " reason=\"" << rep.detail << "\"";
                        }
                        std::cout << "\n";
                    }
                }
            }

            for (const auto& ms : pm.missedSkins) {
                std::cout << "placed_model_missed_skin"
                          << " ssm=\"" << ms.ssmFilename << "\""
                          << " group=" << ms.groupIndex;
                if (ms.materialId.has_value()) {
                    std::cout << " material_id=" << *ms.materialId;
                }
                std::cout << " ref=\"" << ms.rawTextureRef << "\""
                          << " reason=\"" << ms.reason << "\"\n";
            }

            for (const auto& om : pm.explicitSkinOverrideMisses) {
                if (om.isHuntSpawn) {
                    continue;
                }
                std::cout << "placed_model_missed_explicit_skin"
                          << " ssm=\"" << om.ssmFilename << "\""
                          << " group=\"" << om.groupName << "\""
                          << " texture=\"" << om.textureKey << "\""
                          << " reason=\"" << om.reason << "\"\n";
            }

            for (const auto& req : pm.scene.textureRequests) {
                const auto* uploaded = pm.gpuCache.find(req.textureId);
                if (uploaded == nullptr || !uploaded->ok) {
                    std::cout << "placed_model_upload_failed"
                              << " tex_id=" << req.textureId
                              << " label=\"" << req.label << "\""
                              << " stx=\"" << req.stxPath.filename().string() << "\""
                              << " reason=\""
                              << ((uploaded && !uploaded->errorDetail.empty())
                                      ? uploaded->errorDetail
                                      : std::string("missing GPU upload entry"))
                              << "\"\n";
                }
            }
            std::cout << std::setprecision(2);
        }

        if (placedModels.has_value() && placedModels->actorPlaybackEnabled) {
            pp::logActorPlaybackSamples(
                std::cout,
                placedModels->actorPlayback,
                "offscreen",
                placedModels->initialAnimationTime);
        } else if (opts.animationTime.has_value()) {
            pp::logActorPlaybackSamples(
                std::cout,
                pp::ActorPlaybackScene{},
                "offscreen",
                *opts.animationTime);
        }

        if (walkRuntime.has_value()) {
            pp::logWalkStart(std::cout, *walkRuntime);
            const WalkFovDiagnostics walkFovDiag = resolveWalkFovDiagnostics(
                kFogViewFovYDeg,
                camera.fovYDeg,
                fieldBridge.has_value() ? fieldBridge->effectiveZoom() : 1.0f,
                fieldBridge.has_value(),
                camera.perspective.verticalFovRadians);
            logWalkStartProvenance(
                std::cout, *walkRuntime, walkFovDiag, opts.pitchDeg.has_value());
            pp::logWalkStats(std::cout, *walkRuntime, "offscreen_deterministic");
        }
        if (fieldBridge.has_value()) {
            fieldBridge->logStart(std::cout);
            fieldBridge->logSummary(std::cout, "offscreen_deterministic");
        }

        std::cout << "output_png=" << opts.outputPngPath.string() << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "PreyZoneCapture error: " << ex.what() << "\n";
        return 1;
    }
}
