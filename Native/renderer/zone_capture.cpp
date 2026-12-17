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

#include "assets.hpp"
#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/catalog.hpp"
#include "core/materials.hpp"
#include "core/scene.hpp"
#include "core/stex.hpp"
#include "core/texture_upload.hpp"
#include "core/zone.hpp"
#include "renderer/d3d11.hpp"
#include "renderer/mesh_boundary.hpp"
#include "renderer/still_boundary.hpp"
#include "renderer/texture_upload.hpp"

#include <algorithm>
#include <array>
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
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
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

// Explicitly illustrative, scale-relative daylight fog and sky palette for --fog-view.
constexpr std::array<float, 3> kIllustrativeFogColor{0.80f, 0.86f, 0.92f};
constexpr std::array<float, 3> kIllustrativeSkyZenith{0.34f, 0.58f, 0.88f};
constexpr double kIllustrativeWallFadeRatio = 0.20;
constexpr double kIllustrativeViewBlendRatio = 0.55;
constexpr double kIllustrativeOrigStartRatio = 0.08;
constexpr double kIllustrativeOrigEndRatio = 0.42;
constexpr double kIllustrativeOrigFarRatio = 0.68;
constexpr double kIllustrativeCustomStartRatio = 0.50;
constexpr double kIllustrativeCustomEndRatio = 1.45;
constexpr double kIllustrativeCustomFarRatio = 2.00;
constexpr double kEdgeTargetWallFadeFraction = 0.85;
constexpr double kEdgeMinValidWallFadeFraction = 0.75;
constexpr double kEdgeMaxValidWallFadeFraction = 0.95;
constexpr double kEdgeMaxBackoffFactor = 1.80;
// Modest soft-shoulder daylight lift applied to STX albedo in --fog-view modes only
// (preserves black/white endpoints, fog policy, sky, and ordinary overview rendering).
constexpr float kFogViewTextureLiftGain = 1.85f;

enum class FogViewMode : std::uint8_t {
    None = 0,
    Interior = 1,
    Edge = 2,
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
    FogViewMode fogView = FogViewMode::None;
    std::uint32_t width = kDefaultWidth;
    std::uint32_t height = kDefaultHeight;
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
        case FogViewMode::None: return "overview";
    }
    return "overview";
}

const char* boundaryRegionLabel(pp::BoundaryRegion region) noexcept {
    switch (region) {
        case pp::BoundaryRegion::Exterior: return "exterior";
        case pp::BoundaryRegion::Boundary: return "boundary";
        case pp::BoundaryRegion::Interior: return "interior";
    }
    return "exterior";
}

bool isMissingClosedWallLoopError(std::string_view message) noexcept {
    constexpr std::string_view kPrefix = "missing closed vertical perimeter wall loop";
    if (message.size() < kPrefix.size() ||
        message.substr(0u, kPrefix.size()) != kPrefix) {
        return false;
    }
    if (message.size() == kPrefix.size()) {
        return true;
    }
    const char next = message[kPrefix.size()];
    return next == ' ' || next == '[' || next == ':' || next == '(';
}

void printUsage(const char* prog) {
    std::cerr << "Usage: " << (prog ? prog : "PreyZoneCapture")
              << " <zone_file> <stx_folder> <dino_cat> <output_png>"
              << " [--width <64..4096>] [--height <64..4096>] [--scope <file>]"
              << " [--fog-view interior|edge]\n";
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
        } else if (arg == "--fog-view") {
            if (i + 1 >= argc || opts.fogView != FogViewMode::None) {
                return false;
            }
            const std::string_view val(argv[++i]);
            if (val == "interior") {
                opts.fogView = FogViewMode::Interior;
            } else if (val == "edge") {
                opts.fogView = FogViewMode::Edge;
            } else {
                return false;
            }
        } else if (arg == "--help" || arg == "-h") {
            return false;
        } else if (!arg.empty() && arg[0] == '-') {
            return false;
        } else {
            positional.emplace_back(arg);
        }
    }
    if (positional.size() != 4u) {
        return false;
    }
    opts.zonePath = fs::path(positional[0]);
    opts.stxDir = fs::path(positional[1]);
    opts.catalogPath = fs::path(positional[2]);
    opts.outputPngPath = fs::path(positional[3]);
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

UploadedStxGpu loadAndUploadStx(ID3D11Device* device,
                                const fs::path& stxPath,
                                bool applyFogLightingLift = false) {
    UploadedStxGpu out{};
    try {
        pp::Reader reader(stxPath);
        pp::StexTexture stex(reader);
        out.formatString = stex.formatString;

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

        out.mipCount = static_cast<std::uint32_t>(plan.levels.size());
        out.ok = true;
        return out;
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

TerrainSurfaceSample sampleTerrainSurface(const pp::ZoneMap& zoneMap,
                                          const std::vector<bool>& visibleFaceMask,
                                          const std::vector<std::uint32_t>& visibleFaces,
                                          const TerrainBounds& bounds,
                                          double x,
                                          double z) {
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
                           double z) {
    return sampleTerrainSurface(zoneMap, visibleFaceMask, visibleFaces, bounds, x, z).y;
}

struct FogViewState {
    pp::BoundaryFogPolicy policy;
    pp::BoundaryPoint2D cameraXZ{};
    pp::BoundaryViewFogResult viewFog{};
    float cameraWallOpacity = 0.f;
    double inradius = 0.0;
    double groundY = 0.0;
    double eyeOffset = 0.0;
    std::size_t visibleFaceCount = 0u;
    std::size_t excludedFaceCount = 0u;
};

struct EdgeViewPlacement {
    pp::BoundaryPoint2D camXZ{};
    double viewDirX = 0.0;
    double viewDirZ = 1.0;
    double boundaryHitX = 0.0;
    double boundaryHitZ = 0.0;
};

double computeRayPolygonHitDistance(const std::vector<pp::BoundaryPoint2D>& verts,
                                    double ox,
                                    double oz,
                                    double dirX,
                                    double dirZ) noexcept {
    double bestT = std::numeric_limits<double>::infinity();
    const std::size_t n = verts.size();
    for (std::size_t i = 0u; i < n; ++i) {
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
                t > 1e-9 && u >= -1e-9 && u <= 1.0 + 1e-9 && t < bestT) {
                bestT = t;
            }
        } else {
            const double crossWD = wx * dirZ - wz * dirX;
            if (std::abs(crossWD) <= 1e-9) {
                const double tA = wx * dirX + wz * dirZ;
                const double tB = (bx - ox) * dirX + (bz - oz) * dirZ;
                if (std::isfinite(tA) && tA > 1e-9 && tA < bestT) {
                    bestT = tA;
                }
                if (std::isfinite(tB) && tB > 1e-9 && tB < bestT) {
                    bestT = tB;
                }
            }
        }
    }
    return std::isfinite(bestT) ? bestT : 0.0;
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
                             double& outGroundY,
                             double& outEyeY) {
    const double groundY = sampleTerrainHeight(
        zoneMap, visibleFaceMask, visibleFaces, bounds, camX, camZ);
    const double ySpan = std::max(0.0, bounds.maxP.y - bounds.minP.y);
    const double wallFadeWidth = static_cast<double>(policy.wallFadeWidth());
    const double baseEyeOffset = (mode == FogViewMode::Edge)
        ? std::min(0.14 * wallFadeWidth, std::max(0.08 * wallFadeWidth, 0.07 * ySpan))
        : std::min(0.110 * inradius, std::max(0.055 * inradius, 0.18 * ySpan));

    double eyeY = groundY + baseEyeOffset;
    const std::array<double, 2> aheadSteps = (mode == FogViewMode::Edge)
        ? std::array<double, 2>{0.15 * wallFadeWidth, 0.30 * wallFadeWidth}
        : std::array<double, 2>{0.04 * inradius, 0.08 * inradius};
    const double maxEyeOffsetMult = (mode == FogViewMode::Edge) ? 1.8 : 2.5;
    for (double step : aheadSteps) {
        const double ax = camX + viewDirX * step;
        const double az = camZ + viewDirZ * step;
        const pp::BoundaryPoint2D aheadPt{static_cast<float>(ax), static_cast<float>(az)};
        if (!std::isfinite(aheadPt.x) || !std::isfinite(aheadPt.y) ||
            policy.measureDistance(aheadPt).region != pp::BoundaryRegion::Interior) {
            continue;
        }
        const double aheadY = sampleTerrainHeight(
            zoneMap, visibleFaceMask, visibleFaces, bounds, ax, az);
        const double clearanceY = aheadY + 0.35 * baseEyeOffset;
        if (clearanceY > eyeY) {
            eyeY = std::min(clearanceY, groundY + maxEyeOffsetMult * baseEyeOffset);
        }
    }
    outGroundY = groundY;
    outEyeY = eyeY;
}

struct RayBandCandidate {
    pp::BoundaryPoint2D camXZ{};
    pp::BoundaryDistanceSample sample{};
    double forwardDist = 0.0;
};

std::optional<RayBandCandidate> findRayPointAtBoundaryDistance(
    const pp::BoundaryFogPolicy& policy,
    double ox,
    double oz,
    double dirX,
    double dirZ,
    double tHit,
    double targetDist,
    double maxBackoffDist) {
    if (!std::isfinite(tHit) || !std::isfinite(targetDist) || !(targetDist > 0.0)) {
        return std::nullopt;
    }
    const double sMax = std::min(tHit, maxBackoffDist);
    if (!(sMax >= targetDist)) {
        return std::nullopt;
    }

    const double wallFadeWidth = static_cast<double>(policy.wallFadeWidth());
    auto sampleAtBackoff = [&](double s,
                               pp::BoundaryPoint2D& outPt,
                               pp::BoundaryDistanceSample& outSample) -> bool {
        const double t = tHit - s;
        if (!std::isfinite(t) || t < 0.0) {
            return false;
        }
        const pp::BoundaryPoint2D pt{
            static_cast<float>(ox + t * dirX),
            static_cast<float>(oz + t * dirZ),
        };
        if (!std::isfinite(pt.x) || !std::isfinite(pt.y)) {
            return false;
        }
        outPt = pt;
        outSample = policy.measureDistance(pt);
        return true;
    };

    auto isStrictlyInsideBand = [&](const pp::BoundaryDistanceSample& sample) -> bool {
        const double d = static_cast<double>(sample.boundaryDistance);
        return sample.region == pp::BoundaryRegion::Interior &&
               std::isfinite(d) && d > 0.0 && d < wallFadeWidth;
    };

    pp::BoundaryPoint2D ptStart{};
    pp::BoundaryDistanceSample sampleStart{};
    if (!sampleAtBackoff(targetDist, ptStart, sampleStart)) {
        return std::nullopt;
    }

    bool hasBest = false;
    RayBandCandidate best{};
    double bestErr = std::numeric_limits<double>::infinity();
    auto consider = [&](double s,
                        const pp::BoundaryPoint2D& pt,
                        const pp::BoundaryDistanceSample& sample) {
        if (!isStrictlyInsideBand(sample)) {
            return;
        }
        const double err = std::abs(static_cast<double>(sample.boundaryDistance) - targetDist);
        if (!hasBest || err < bestErr) {
            hasBest = true;
            bestErr = err;
            best = RayBandCandidate{pt, sample, s};
        }
    };
    consider(targetDist, ptStart, sampleStart);

    double sLo = targetDist;
    double sHi = targetDist;
    bool bracketed = false;
    if (sampleStart.region == pp::BoundaryRegion::Interior &&
        static_cast<double>(sampleStart.boundaryDistance) >= targetDist) {
        sLo = 0.95 * targetDist;
        sHi = targetDist;
        bracketed = true;
    } else if (sMax > targetDist) {
        constexpr int kBracketSteps = 16;
        double prevS = targetDist;
        for (int step = 1; step <= kBracketSteps; ++step) {
            const double frac = static_cast<double>(step) / static_cast<double>(kBracketSteps);
            const double s = targetDist + frac * (sMax - targetDist);
            pp::BoundaryPoint2D pt{};
            pp::BoundaryDistanceSample sample{};
            if (!sampleAtBackoff(s, pt, sample)) {
                break;
            }
            consider(s, pt, sample);
            if (sample.region == pp::BoundaryRegion::Interior &&
                static_cast<double>(sample.boundaryDistance) >= targetDist) {
                sLo = prevS;
                sHi = s;
                bracketed = true;
                break;
            }
            prevS = s;
        }
    }

    if (!bracketed) {
        return std::nullopt;
    }

    for (int iter = 0; iter < 20; ++iter) {
        const double sMid = 0.5 * (sLo + sHi);
        pp::BoundaryPoint2D pt{};
        pp::BoundaryDistanceSample sample{};
        if (!sampleAtBackoff(sMid, pt, sample)) {
            break;
        }
        consider(sMid, pt, sample);
        if (sample.region == pp::BoundaryRegion::Interior &&
            static_cast<double>(sample.boundaryDistance) >= targetDist) {
            sHi = sMid;
        } else {
            sLo = sMid;
        }
    }

    if (!hasBest) {
        return std::nullopt;
    }
    const double finalDist = static_cast<double>(best.sample.boundaryDistance);
    if (finalDist < kEdgeMinValidWallFadeFraction * wallFadeWidth ||
        finalDist > kEdgeMaxValidWallFadeFraction * wallFadeWidth) {
        return std::nullopt;
    }
    return best;
}

EdgeViewPlacement selectEdgeViewPlacement(const InteriorAnchor& anchor,
                                          const pp::BoundaryFogPolicy& policy,
                                          const pp::ZoneMap& zoneMap,
                                          const std::vector<bool>& visibleFaceMask,
                                          const std::vector<std::uint32_t>& visibleFaces,
                                          const TerrainBounds& bounds,
                                          double pitchDownDeg,
                                          double fovYDeg) {
    const double R = anchor.inradius;
    const double wallFadeWidth = static_cast<double>(policy.wallFadeWidth());
    const double targetDist = kEdgeTargetWallFadeFraction * wallFadeWidth;
    const double maxBackoffDist = kEdgeMaxBackoffFactor * targetDist;
    const double ySpan = std::max(0.0, bounds.maxP.y - bounds.minP.y);
    const double scaleH = std::max(ySpan, 0.15 * R);
    const double ox = static_cast<double>(anchor.deepestPoint.x);
    const double oz = static_cast<double>(anchor.deepestPoint.y);
    const auto& polyVerts = policy.polygon().vertices();

    const double pitchRad = pitchDownDeg * kPi / 180.0;
    const double cosPitch = std::cos(pitchRad);
    const double sinPitch = std::sin(pitchRad);
    const double tanHalfFovY = std::tan(0.5 * fovYDeg * kPi / 180.0);

    static constexpr std::size_t kSearchDirections = 72u;
    static constexpr std::array<double, 5> kFanAnglesDeg = {-24.0, -12.0, 0.0, 12.0, 24.0};
    static constexpr std::array<double, 5> kDepthFracs = {0.20, 0.36, 0.54, 0.72, 0.90};

    // Classify liquid (water/lava/liquid) vs dry terrain faces so edge-photo selection
    // strongly favors dry varied-relief foreground over flat water expanses.
    std::vector<bool> isLiquidTex(zoneMap.textures.size(), false);
    std::vector<bool> isTransparentTex(zoneMap.textures.size(), false);
    for (std::size_t t = 0u; t < zoneMap.textures.size(); ++t) {
        const std::string lower = toLowerAscii(zoneMap.textures[t]);
        if (lower.find("water") != std::string::npos ||
            lower.find("lava") != std::string::npos ||
            lower.find("liquid") != std::string::npos) {
            isLiquidTex[t] = true;
        }
        if (lower.find("transparent") != std::string::npos) {
            isTransparentTex[t] = true;
        }
    }
    std::vector<bool> liquidFaceMask(zoneMap.triangles.size(), false);
    for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
        const auto& layers = zoneMap.triangles[f].layers;
        if (layers.empty()) {
            continue;
        }
        if (layers[0] < isLiquidTex.size() && isLiquidTex[layers[0]]) {
            liquidFaceMask[f] = true;
            continue;
        }
        bool anyLiquid = false;
        bool anyDrySolid = false;
        for (unsigned tid : layers) {
            if (tid >= isLiquidTex.size()) {
                continue;
            }
            if (isLiquidTex[tid]) {
                anyLiquid = true;
            } else if (!isTransparentTex[tid]) {
                anyDrySolid = true;
            }
        }
        if (anyLiquid && !anyDrySolid) {
            liquidFaceMask[f] = true;
        }
    }

    auto recordDryFaceTextures = [&](std::uint32_t faceIdx, std::vector<unsigned>& seenTex) {
        if (faceIdx >= zoneMap.triangles.size()) {
            return;
        }
        const auto& tri = zoneMap.triangles[faceIdx];
        for (std::size_t li = 0u; li < tri.layers.size(); ++li) {
            const unsigned tid = tri.layers[li];
            if (tid >= isLiquidTex.size() || isLiquidTex[tid] || isTransparentTex[tid]) {
                continue;
            }
            if (li > 0u) {
                if (tri.firstLayer > zoneMap.layerAttributes.size() ||
                    li >= zoneMap.layerAttributes.size() - tri.firstLayer) {
                    continue;
                }
                const auto& corners = zoneMap.layerAttributes[tri.firstLayer + li].corners;
                if (corners[0].alpha < 32u && corners[1].alpha < 32u && corners[2].alpha < 32u) {
                    continue;
                }
            }
            if (std::find(seenTex.begin(), seenTex.end(), tid) == seenTex.end()) {
                seenTex.push_back(tid);
            }
        }
    };

    std::vector<std::pair<double, double>> dirs;
    dirs.reserve(kSearchDirections + 1u);
    dirs.emplace_back(anchor.outwardDirX, anchor.outwardDirZ);
    for (std::size_t i = 0u; i < kSearchDirections; ++i) {
        const double theta = (2.0 * kPi * static_cast<double>(i)) / static_cast<double>(kSearchDirections);
        dirs.emplace_back(std::sin(theta), std::cos(theta));
    }

    bool foundBest = false;
    double bestScore = -std::numeric_limits<double>::infinity();
    EdgeViewPlacement bestPlacement{};
    std::vector<unsigned> seenDryTextures;

    for (const auto& dir : dirs) {
        const double dirX = dir.first;
        const double dirZ = dir.second;
        const double tHit = computeRayPolygonHitDistance(polyVerts, ox, oz, dirX, dirZ);
        if (!(tHit > targetDist) || !std::isfinite(tHit)) {
            continue;
        }
        const std::optional<RayBandCandidate> cand = findRayPointAtBoundaryDistance(
            policy, ox, oz, dirX, dirZ, tHit, targetDist, maxBackoffDist);
        if (!cand.has_value()) {
            continue;
        }

        const double hitX = ox + tHit * dirX;
        const double hitZ = oz + tHit * dirZ;
        const double rightX = dirZ;
        const double rightZ = -dirX;
        const pp::BoundaryPoint2D candXZ = cand->camXZ;
        const pp::BoundaryDistanceSample& camSample = cand->sample;
        const double forwardDist = cand->forwardDist;

        const TerrainSurfaceSample camSurface = sampleTerrainSurface(
            zoneMap, visibleFaceMask, visibleFaces, bounds,
            static_cast<double>(candXZ.x), static_cast<double>(candXZ.y));
        const bool camIsLiquid =
            !camSurface.hasFace ||
            (camSurface.face < liquidFaceMask.size() && liquidFaceMask[camSurface.face]);

        double groundY = 0.0;
        double eyeY = 0.0;
        computeFogViewEyeHeight(
            FogViewMode::Edge, policy, zoneMap, visibleFaceMask, visibleFaces, bounds,
            R, static_cast<double>(candXZ.x), static_cast<double>(candXZ.y),
            dirX, dirZ, groundY, eyeY);

        int interiorProbes = 0;
        int fgProbes = 0;
        int dryProbes = 0;
        int dryFgProbes = 0;
        int liquidProbes = 0;
        int liquidFgProbes = 0;
        int clearFgProbes = 0;
        int dryClearFgProbes = 0;
        int visibleFogProbes = 0;
        int dryVisibleFogProbes = 0;
        int validCols = 0;
        int dryYCount = 0;
        int fgDryYCount = 0;
        int dryStepCount = 0;
        double dryMinY = std::numeric_limits<double>::infinity();
        double dryMaxY = -std::numeric_limits<double>::infinity();
        double fgDryMinY = std::numeric_limits<double>::infinity();
        double fgDryMaxY = -std::numeric_limits<double>::infinity();
        double dryAbsSlopeSum = 0.0;
        double maxAboveEye = 0.0;
        double maxUpSlope = 0.0;
        double sumColHorizonNdcY = 0.0;
        double peakNdcY = -1.0;

        seenDryTextures.clear();
        if (!camIsLiquid) {
            dryMinY = groundY;
            dryMaxY = groundY;
            fgDryMinY = groundY;
            fgDryMaxY = groundY;
            dryYCount = 1;
            fgDryYCount = 1;
            recordDryFaceTextures(camSurface.face, seenDryTextures);
        }

        for (double angDeg : kFanAnglesDeg) {
            const double angRad = angDeg * kPi / 180.0;
            const double cosAng = std::cos(angRad);
            const double sinAng = std::sin(angRad);
            const double rayX = dirX * cosAng + rightX * sinAng;
            const double rayZ = dirZ * cosAng + rightZ * sinAng;

            double prevY = groundY;
            double prevDist = 0.0;
            bool prevIsDry = !camIsLiquid;
            double colMaxNdcY = -1.0;
            bool colHasInterior = false;

            for (std::size_t k = 0u; k < kDepthFracs.size(); ++k) {
                const double dist = kDepthFracs[k] * forwardDist;
                const double sx = static_cast<double>(candXZ.x) + rayX * dist;
                const double sz = static_cast<double>(candXZ.y) + rayZ * dist;
                const pp::BoundaryPoint2D probePt{static_cast<float>(sx), static_cast<float>(sz)};
                if (!std::isfinite(probePt.x) || !std::isfinite(probePt.y)) {
                    break;
                }
                const pp::BoundaryDistanceSample ps = policy.measureDistance(probePt);
                if (ps.region != pp::BoundaryRegion::Interior) {
                    break;
                }

                ++interiorProbes;
                if (k <= 1u) {
                    ++fgProbes;
                }
                colHasInterior = true;

                const TerrainSurfaceSample surf = sampleTerrainSurface(
                    zoneMap, visibleFaceMask, visibleFaces, bounds, sx, sz);
                const double sy = surf.y;
                const bool probeIsLiquid =
                    surf.hasFace &&
                    (surf.face < liquidFaceMask.size() && liquidFaceMask[surf.face]);
                const bool probeIsDry = surf.hasFace && !probeIsLiquid;

                if (probeIsDry) {
                    ++dryProbes;
                    dryMinY = std::min(dryMinY, sy);
                    dryMaxY = std::max(dryMaxY, sy);
                    ++dryYCount;
                    if (k <= 1u) {
                        ++dryFgProbes;
                    }
                    if (k <= 2u) {
                        fgDryMinY = std::min(fgDryMinY, sy);
                        fgDryMaxY = std::max(fgDryMaxY, sy);
                        ++fgDryYCount;
                        recordDryFaceTextures(surf.face, seenDryTextures);
                    }
                } else if (probeIsLiquid) {
                    ++liquidProbes;
                    if (k <= 1u) {
                        ++liquidFgProbes;
                    }
                }

                maxAboveEye = std::max(maxAboveEye, sy - eyeY);

                const double stepDist = dist - prevDist;
                if (stepDist > 1e-3) {
                    maxUpSlope = std::max(maxUpSlope, (sy - prevY) / stepDist);
                    if (probeIsDry && prevIsDry) {
                        dryAbsSlopeSum += std::abs(sy - prevY) / stepDist;
                        ++dryStepCount;
                    }
                }
                prevY = sy;
                prevDist = dist;
                prevIsDry = probeIsDry;

                const double fwdD = dist * cosAng;
                const double dyEye = sy - eyeY;
                const double camSpaceZ = fwdD * cosPitch - dyEye * sinPitch;
                const double camSpaceY = fwdD * sinPitch + dyEye * cosPitch;
                const double ndcY = (camSpaceZ > 1e-3)
                    ? (camSpaceY / (camSpaceZ * tanHalfFovY))
                    : 2.0;

                if (k <= 1u &&
                    ndcY >= -0.95 && ndcY <= 0.45 &&
                    static_cast<double>(ps.boundaryDistance) >= 0.48 * wallFadeWidth &&
                    (k == 0u || ndcY >= colMaxNdcY - 0.03)) {
                    ++clearFgProbes;
                    if (probeIsDry) {
                        ++dryClearFgProbes;
                    }
                }
                if (k >= 2u &&
                    ndcY >= -0.85 && ndcY <= 0.78 &&
                    static_cast<double>(ps.boundaryDistance) < 0.55 * wallFadeWidth &&
                    ndcY >= colMaxNdcY - 0.03) {
                    ++visibleFogProbes;
                    if (probeIsDry) {
                        ++dryVisibleFogProbes;
                    }
                }
                colMaxNdcY = std::max(colMaxNdcY, ndcY);
            }

            if (colHasInterior) {
                sumColHorizonNdcY += std::max(-1.0, std::min(1.0, colMaxNdcY));
                peakNdcY = std::max(peakNdcY, colMaxNdcY);
                ++validCols;
            }
        }

        if (validCols == 0) {
            continue;
        }

        const double meanColNdcY = sumColHorizonNdcY / static_cast<double>(validCols);
        const double estCoverage = 0.5 * (meanColNdcY + 1.0);
        const double dCam = static_cast<double>(camSample.boundaryDistance);
        const double fadeFrac = dCam / wallFadeWidth;
        const double obliquity = forwardDist / std::max(dCam, 1e-6);
        const double aboveEyeNorm = maxAboveEye / scaleH;
        const double dryFgFrac =
            (fgProbes > 0) ? (static_cast<double>(dryFgProbes) / static_cast<double>(fgProbes)) : 0.0;
        const double dryAllFrac =
            (interiorProbes > 0) ? (static_cast<double>(dryProbes) / static_cast<double>(interiorProbes)) : 0.0;
        const double liquidFgFrac =
            (fgProbes > 0) ? (static_cast<double>(liquidFgProbes) / static_cast<double>(fgProbes)) : 0.0;
        const double liquidAllFrac =
            (interiorProbes > 0) ? (static_cast<double>(liquidProbes) / static_cast<double>(interiorProbes)) : 0.0;
        const double dryReliefNorm =
            (dryYCount >= 2) ? ((dryMaxY - dryMinY) / scaleH) : 0.0;
        const double fgDryReliefNorm =
            (fgDryYCount >= 2) ? ((fgDryMaxY - fgDryMinY) / scaleH) : 0.0;
        const double dryRoughness =
            (dryStepCount > 0) ? (dryAbsSlopeSum / static_cast<double>(dryStepCount)) : 0.0;
        const double clearFgFrac = static_cast<double>(clearFgProbes) / 10.0;
        const double dryClearFgFrac = static_cast<double>(dryClearFgProbes) / 10.0;
        const double visibleFogFrac = static_cast<double>(visibleFogProbes) / 15.0;
        const double dryVisibleFogFrac = static_cast<double>(dryVisibleFogProbes) / 15.0;
        const double contextFrac = static_cast<double>(interiorProbes) / 25.0;

        const double dryScore =
            (camIsLiquid ? -8.0 : 2.0) +
            10.0 * dryFgFrac +
            6.0 * dryAllFrac -
            10.0 * liquidFgFrac -
            6.0 * liquidAllFrac +
            0.6 * std::min(3.0, static_cast<double>(seenDryTextures.size()));
        const double coverageScore =
            -4.0 * std::abs(estCoverage - 0.68) -
            5.0 * std::max(0.0, peakNdcY - 0.72) -
            5.0 * std::max(0.0, meanColNdcY - 0.65);
        const double reliefScore =
            4.5 * std::min(1.0, fgDryReliefNorm / 0.12) +
            3.5 * std::min(1.0, dryReliefNorm / 0.22) +
            2.5 * std::min(1.0, dryRoughness / 0.22) +
            ((dryReliefNorm < 0.015) ? -4.0 : 0.0) -
            6.0 * std::max(0.0, aboveEyeNorm - 0.08) -
            4.0 * std::max(0.0, maxUpSlope - 0.42);
        const double compositionScore =
            2.5 * clearFgFrac +
            1.5 * dryClearFgFrac +
            3.5 * visibleFogFrac +
            1.5 * dryVisibleFogFrac +
            1.2 * contextFrac -
            (clearFgProbes == 0 ? 3.0 : 0.0) -
            (visibleFogProbes == 0 ? 4.0 : 0.0);
        const double edgeBandScore =
            -8.0 * std::abs(fadeFrac - kEdgeTargetWallFadeFraction) -
            1.5 * std::max(0.0, obliquity - 1.35);

        const double totalScore =
            dryScore + coverageScore + reliefScore + compositionScore + edgeBandScore;
        if (!foundBest || totalScore > bestScore) {
            foundBest = true;
            bestScore = totalScore;
            bestPlacement = EdgeViewPlacement{candXZ, dirX, dirZ, hitX, hitZ};
        }
    }

    if (foundBest) {
        return bestPlacement;
    }

    // Fallback: place directly on the inscribed-disk outward ray at ~0.85 * wallFadeWidth.
    double fallbackHit = computeRayPolygonHitDistance(
        polyVerts, ox, oz, anchor.outwardDirX, anchor.outwardDirZ);
    if (!(fallbackHit > targetDist) || !std::isfinite(fallbackHit)) {
        fallbackHit = anchor.inradius;
    }
    const std::optional<RayBandCandidate> fallbackCand = findRayPointAtBoundaryDistance(
        policy, ox, oz, anchor.outwardDirX, anchor.outwardDirZ,
        fallbackHit, targetDist, maxBackoffDist);
    if (fallbackCand.has_value()) {
        return EdgeViewPlacement{
            fallbackCand->camXZ,
            anchor.outwardDirX,
            anchor.outwardDirZ,
            ox + fallbackHit * anchor.outwardDirX,
            oz + fallbackHit * anchor.outwardDirZ,
        };
    }

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4)
        << "failed to locate valid edge fog-view camera inside wall fade band: "
        << "inradius=" << anchor.inradius
        << " wall_fade_width=" << wallFadeWidth
        << " target_dist=" << targetDist;
    throw std::runtime_error(oss.str());
}

FogViewState buildFogViewSetup(FogViewMode mode,
                               const pp::ZoneMap& zoneMap,
                               const pp::MeshBoundary& meshBoundary,
                               const std::vector<bool>& visibleFaceMask,
                               std::size_t uniqueVisibleFaceCount,
                               const TerrainBounds& bounds,
                               std::uint32_t width,
                               std::uint32_t height,
                               OverviewCamera& outCamera) {
    pp::BoundaryZonePolygon boundaryPolygon(meshBoundary.polygon);
    const InteriorAnchor anchor =
        locateInteriorAnchor(boundaryPolygon, zoneMap, meshBoundary.visibleFaces);

    // Explicitly illustrative fog ranges scaled solely from extracted boundary geometry.
    pp::BoundaryViewFogConfig viewConfig{};
    viewConfig.original = makeIllustrativeFogRange(
        anchor.inradius,
        kIllustrativeOrigStartRatio,
        kIllustrativeOrigEndRatio,
        kIllustrativeOrigFarRatio);
    viewConfig.custom = makeIllustrativeFogRange(
        anchor.inradius,
        kIllustrativeCustomStartRatio,
        kIllustrativeCustomEndRatio,
        kIllustrativeCustomFarRatio);
    viewConfig.color = kIllustrativeFogColor;
    viewConfig.blendWidth = makePositiveWidth(anchor.inradius, kIllustrativeViewBlendRatio);
    const float wallFadeWidth = makePositiveWidth(anchor.inradius, kIllustrativeWallFadeRatio);

    pp::BoundaryFogPolicy policy(std::move(boundaryPolygon), viewConfig, wallFadeWidth);

    constexpr double kFogFovYDeg = 55.0;
    const double pitchDownDeg = (mode == FogViewMode::Edge) ? 20.0 : 4.0;

    pp::BoundaryPoint2D camXZ = anchor.deepestPoint;
    double viewDirX = anchor.outwardDirX;
    double viewDirZ = anchor.outwardDirZ;
    double boundaryHitX = static_cast<double>(anchor.closestBoundary.x);
    double boundaryHitZ = static_cast<double>(anchor.closestBoundary.y);
    if (mode == FogViewMode::Edge) {
        const EdgeViewPlacement edge = selectEdgeViewPlacement(
            anchor, policy, zoneMap, visibleFaceMask, meshBoundary.visibleFaces,
            bounds, pitchDownDeg, kFogFovYDeg);
        camXZ = edge.camXZ;
        viewDirX = edge.viewDirX;
        viewDirZ = edge.viewDirZ;
        boundaryHitX = edge.boundaryHitX;
        boundaryHitZ = edge.boundaryHitZ;
    }

    const pp::BoundaryDistanceSample camDistSample = policy.measureDistance(camXZ);
    const pp::BoundaryViewFogResult viewFog = policy.evaluateViewFog(camXZ);
    pp::require(camDistSample.region == pp::BoundaryRegion::Interior &&
                viewFog.region == pp::BoundaryRegion::Interior,
                "fog-view camera failed strict interior placement check");
    const pp::BoundaryWallSample wallAtCam = policy.evaluateWallOpacity(camXZ);
    if (mode == FogViewMode::Edge) {
        const double actualNearestDist = static_cast<double>(camDistSample.boundaryDistance);
        const double fadeWidth = static_cast<double>(policy.wallFadeWidth());
        const double minValidDist = kEdgeMinValidWallFadeFraction * fadeWidth;
        const double maxValidDist = kEdgeMaxValidWallFadeFraction * fadeWidth;
        const double toHitX = boundaryHitX - static_cast<double>(camXZ.x);
        const double toHitZ = boundaryHitZ - static_cast<double>(camXZ.y);
        const double aheadDot = toHitX * viewDirX + toHitZ * viewDirZ;
        const bool validEdgePlacement =
            std::isfinite(actualNearestDist) &&
            actualNearestDist > 0.0 &&
            actualNearestDist < fadeWidth &&
            actualNearestDist >= minValidDist &&
            actualNearestDist <= maxValidDist &&
            wallAtCam.opacity > 0.f &&
            wallAtCam.opacity < 1.f &&
            std::isfinite(aheadDot) &&
            aheadDot > 0.0;
        if (!validEdgePlacement) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(4)
                << "edge fog-view camera failed fade-band placement verification: "
                << "region=" << boundaryRegionLabel(camDistSample.region)
                << " actual_nearest_dist=" << actualNearestDist
                << " wall_fade_width=" << fadeWidth
                << " target_dist=" << (kEdgeTargetWallFadeFraction * fadeWidth)
                << " allowed_range=[" << minValidDist << "," << maxValidDist << "]"
                << " wall_opacity=" << wallAtCam.opacity
                << " outward_ahead=" << aheadDot;
            throw std::runtime_error(oss.str());
        }
    }

    const double camX = static_cast<double>(camXZ.x);
    const double camZ = static_cast<double>(camXZ.y);
    double groundY = 0.0;
    double eyeY = 0.0;
    computeFogViewEyeHeight(
        mode, policy, zoneMap, visibleFaceMask, meshBoundary.visibleFaces, bounds,
        anchor.inradius, camX, camZ, viewDirX, viewDirZ, groundY, eyeY);
    const double actualEyeOffset = eyeY - groundY;

    const double pitchRad = pitchDownDeg * kPi / 180.0;
    const double cosPitch = std::cos(pitchRad);
    const double sinPitch = std::sin(pitchRad);
    const Vec3d lookDir = normalize3(
        Vec3d{viewDirX * cosPitch, -sinPitch, viewDirZ * cosPitch},
        Vec3d{0.0, -0.07, 1.0});

    double azimuthDeg = std::atan2(viewDirX, viewDirZ) * 180.0 / kPi;
    if (azimuthDeg < 0.0) {
        azimuthDeg += 360.0;
    }

    const double fovY = kFogFovYDeg * kPi / 180.0;
    const double aspect = static_cast<double>(width) / static_cast<double>(height);
    const double farPlane = std::max(
        static_cast<double>(viewFog.farClip) * 1.05,
        static_cast<double>(std::nextafter(viewFog.farClip, std::numeric_limits<float>::infinity())));
    const double nearPlane = std::max(
        farPlane * 1e-4,
        std::min(farPlane * 0.01, std::min(0.20 * actualEyeOffset, 0.005 * anchor.inradius)));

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

    cam.matrices = pp::buildCameraMatrices(cam.pose, cam.perspective);
    cam.basisRight = Vec3d{cam.matrices.basis.right.x, cam.matrices.basis.right.y, cam.matrices.basis.right.z};
    cam.basisUp = Vec3d{cam.matrices.basis.up.x, cam.matrices.basis.up.y, cam.matrices.basis.up.z};
    cam.basisForward = Vec3d{cam.matrices.basis.forward.x, cam.matrices.basis.forward.y, cam.matrices.basis.forward.z};

    cam.distance = std::hypot(boundaryHitX - camX, boundaryHitZ - camZ);
    cam.target = Vec3d{
        camX + cam.basisForward.x * cam.distance,
        eyeY + cam.basisForward.y * cam.distance,
        camZ + cam.basisForward.z * cam.distance,
    };
    cam.elevationDeg = pitchDownDeg;
    cam.azimuthDeg = azimuthDeg;
    cam.fovYDeg = kFogFovYDeg;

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

    outCamera = cam;
    return FogViewState{
        std::move(policy),
        camXZ,
        viewFog,
        wallAtCam.opacity,
        anchor.inradius,
        groundY,
        actualEyeOffset,
        meshBoundary.visibleFaces.size(),
        zoneMap.triangles.size() - uniqueVisibleFaceCount,
    };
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

void shadeTerrainBatches(pp::SceneBatchList& scene,
                         const std::vector<Vec3d>& vertexNormals,
                         const TerrainBounds& bounds,
                         const OverviewCamera& camera,
                         bool brightFogLighting = false) {
    // Camera-relative upper-left raking sunlight so ridges pop naturally with clear depth.
    // In fog-view mode, lift ambient/overhead front-left daylight so terrain reads brightly against fog.
    const Vec3d horizRight = normalize3(
        Vec3d{camera.basisRight.x, 0.0, camera.basisRight.z},
        Vec3d{1.0, 0.0, 0.0});
    const Vec3d horizFwd = normalize3(
        Vec3d{camera.basisForward.x, 0.0, camera.basisForward.z},
        Vec3d{0.0, 0.0, 1.0});
    const Vec3d sunDir = brightFogLighting
        ? normalize3(
              Vec3d{
                  -0.45 * horizRight.x - 0.30 * horizFwd.x,
                  0.84,
                  -0.45 * horizRight.z - 0.30 * horizFwd.z,
              },
              Vec3d{-0.45, 0.84, -0.30})
        : normalize3(
              Vec3d{
                  -0.70 * horizRight.x + 0.35 * horizFwd.x,
                  0.62,
                  -0.70 * horizRight.z + 0.35 * horizFwd.z,
              },
              Vec3d{-0.70, 0.62, 0.35});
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
            const float ndotl = clamp01(static_cast<float>(dot3(normal, sunDir)));
            const float h = clamp01(static_cast<float>(
                (static_cast<double>(batch.vertices[i].position.y) - bounds.minP.y) / ySpan));

            if (!isDiagnostic) {
                if (brightFogLighting) {
                    const float elevLift = 0.96f + 0.08f * h;
                    const float upFactor = 0.68f + 0.32f * clamp01(static_cast<float>(normal.y));
                    const float r = clamp01((0.76f * upFactor + 0.34f * ndotl) * elevLift);
                    const float g = clamp01((0.77f * upFactor + 0.33f * ndotl) * elevLift);
                    const float b = clamp01((0.79f * upFactor + 0.31f * ndotl) * elevLift);
                    batch.vertices[i].color = {
                        floatToByte(r),
                        floatToByte(g),
                        floatToByte(b),
                    };
                } else {
                    const float elevLift = 0.94f + 0.09f * h;
                    const float upFactor = 0.45f + 0.55f * clamp01(static_cast<float>(normal.y));
                    const float r = clamp01((0.60f * upFactor + 0.45f * ndotl) * elevLift);
                    const float g = clamp01((0.62f * upFactor + 0.43f * ndotl) * elevLift);
                    const float b = clamp01((0.65f * upFactor + 0.39f * ndotl) * elevLift);
                    batch.vertices[i].color = {
                        floatToByte(r),
                        floatToByte(g),
                        floatToByte(b),
                    };
                }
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

        pp::d3d11::D3D11Renderer renderer;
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
        const bool useFogView = (opts.fogView != FogViewMode::None);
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
        bool usedStillBoundaryFallback = false;
        std::vector<bool> visibleFaceMask;
        std::size_t uniqueVisibleFaceCount = 0u;

        if (useFogView) {
            try {
                meshBoundary = pp::extractMeshBoundary(zoneMap);
            } catch (const std::runtime_error& ex) {
                if (!isMissingClosedWallLoopError(ex.what())) {
                    throw;
                }
                usedStillBoundaryFallback = true;
                std::cerr << "PreyZoneCapture warning: exact closed vertical perimeter wall loop missing; "
                          << "using offline still-image boundary approximation (pp::estimateStillBoundary): "
                          << ex.what() << "\n";
                meshBoundary = pp::estimateStillBoundary(zoneMap);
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
        }

        const std::vector<bool>* faceFilter = useFogView ? &visibleFaceMask : nullptr;
        const TerrainBounds bounds = computeTerrainBounds(zoneMap, faceFilter);
        pp::require(bounds.valid, "zone contains no valid terrain bounds");

        OverviewCamera camera{};
        std::optional<FogViewState> fogViewState;
        if (useFogView) {
            fogViewState = buildFogViewSetup(
                opts.fogView,
                zoneMap,
                *meshBoundary,
                visibleFaceMask,
                uniqueVisibleFaceCount,
                bounds,
                opts.width,
                opts.height,
                camera);
        } else {
            camera = buildOverviewCamera(bounds, opts.width, opts.height);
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
        shadeTerrainBatches(scene, vertexNormals, bounds, camera, useFogView);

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

            hr = renderer.drawBoundarySky(passTarget, kIllustrativeSkyZenith);
            if (FAILED(hr)) {
                std::cerr << "drawBoundarySky failed (HRESULT 0x"
                          << std::hex << static_cast<std::uint32_t>(hr) << std::dec << ")";
                if (!renderer.lastError().empty()) {
                    std::cerr << " " << renderer.lastError();
                }
                std::cerr << "\n";
                return 3;
            }
        }

        std::size_t batchesResolved = 0u;
        std::size_t batchesDiagnostic = 0u;
        std::size_t batchesLayer0 = 0u;
        std::size_t batchesOverlay = 0u;
        std::size_t trianglesResolved = 0u;
        std::size_t trianglesDiagnostic = 0u;

        for (std::size_t b = 0u; b < scene.batches.size(); ++b) {
            const auto& batch = scene.batches[b];
            ID3D11ShaderResourceView* srv = nullptr;
            const std::size_t triCount = batch.indices.size() / 3u;

            if (batch.layerOrdinal == 0u) {
                ++batchesLayer0;
            } else {
                ++batchesOverlay;
            }

            if (batch.texture.id == kDiagnosticTextureId) {
                srv = diagnosticSrv.get();
                ++batchesDiagnostic;
                trianglesDiagnostic += triCount;
            } else {
                const auto it = uploadedByAssetId.find(batch.texture.id);
                pp::require(it != uploadedByAssetId.end() && it->second.ok && it->second.srv,
                            "missing uploaded GPU texture SRV for resolved batch");
                srv = it->second.srv.get();
                ++batchesResolved;
                trianglesResolved += triCount;
            }

            hr = renderer.submitBatch(passTarget, batch, srv);
            if (FAILED(hr)) {
                std::cerr << "submitBatch failed at batch " << b
                          << " layer " << batch.layerOrdinal
                          << " material " << batch.materialGroup
                          << " (HRESULT 0x" << std::hex << static_cast<std::uint32_t>(hr)
                          << std::dec << ")\n";
                return 3;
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

        for (std::uint32_t y = 0u; y < opts.height; ++y) {
            const auto* colorRow =
                static_cast<const std::uint8_t*>(colorMapped.pData) +
                static_cast<std::size_t>(y) * static_cast<std::size_t>(colorMapped.RowPitch);
            const float* depthRow = depthMappedOk
                ? reinterpret_cast<const float*>(
                      static_cast<const std::uint8_t*>(depthMapped.pData) +
                      static_cast<std::size_t>(y) * static_cast<std::size_t>(depthMapped.RowPitch))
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
                if (covered) {
                    ++metrics.coveredPixels;
                    sumLumaTerrain += luma;
                    minLumaTerrain = std::min(minLumaTerrain, luma);
                    maxLumaTerrain = std::max(maxLumaTerrain, luma);
                }
            }
        }

        if (metrics.totalPixels > 0u) {
            metrics.coveragePercent =
                100.0 * static_cast<double>(metrics.coveredPixels) /
                static_cast<double>(metrics.totalPixels);
            metrics.meanLumaAll = sumLumaAll / static_cast<double>(metrics.totalPixels);
        }
        if (metrics.coveredPixels > 0u) {
            metrics.meanLumaTerrain = sumLumaTerrain / static_cast<double>(metrics.coveredPixels);
            metrics.minLumaTerrain = minLumaTerrain;
            metrics.maxLumaTerrain = maxLumaTerrain;
        }

        // Unmap staging textures before PNG encoding.
        depthGuard.unmap();
        colorGuard.unmap();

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
                  << " proj_ndc_y=[" << camera.projMinNdcY << "," << camera.projMaxNdcY << "]\n";

        if (fogViewState.has_value()) {
            const auto& cfg = fogViewState->policy.viewConfig();
            std::cout << std::setprecision(4);
            std::cout << "fog_view"
                      << " mode=" << fogViewModeLabel(opts.fogView)
                      << " boundary_source="
                      << (usedStillBoundaryFallback ? "still_approximation" : "exact_wall_loop")
                      << " range_source=illustrative_scale_relative"
                      << " polygon_vertices=" << fogViewState->policy.polygon().vertices().size()
                      << " polygon_signed_area=" << fogViewState->policy.polygon().signedArea()
                      << " visible_faces=" << fogViewState->visibleFaceCount
                      << " excluded_wall_faces=" << fogViewState->excludedFaceCount
                      << " inradius=" << fogViewState->inradius
                      << " ground_y=" << fogViewState->groundY
                      << " eye_offset=" << fogViewState->eyeOffset
                      << " camera_xz=(" << fogViewState->cameraXZ.x << "," << fogViewState->cameraXZ.y << ")"
                      << " camera_region=" << boundaryRegionLabel(fogViewState->viewFog.region)
                      << " camera_boundary_dist=" << fogViewState->viewFog.boundaryDistance
                      << " blend_factor=" << fogViewState->viewFog.blendFactor
                      << " wall_opacity_at_cam=" << fogViewState->cameraWallOpacity << "\n";

            std::cout << "fog_policy"
                      << " wall_fade_width=" << fogViewState->policy.wallFadeWidth()
                      << " blend_width=" << cfg.blendWidth
                      << " orig_range=(" << cfg.original.fogStart << "," << cfg.original.fogEnd << "," << cfg.original.farClip << ")"
                      << " custom_range=(" << cfg.custom.fogStart << "," << cfg.custom.fogEnd << "," << cfg.custom.farClip << ")"
                      << " active_range=(" << fogViewState->viewFog.fog.start << "," << fogViewState->viewFog.fog.end << "," << fogViewState->viewFog.farClip << ")"
                      << " fog_rgb=(" << fogViewState->viewFog.fog.color[0] << "," << fogViewState->viewFog.fog.color[1] << "," << fogViewState->viewFog.fog.color[2] << ")"
                      << " sky_zenith_rgb=(" << kIllustrativeSkyZenith[0] << "," << kIllustrativeSkyZenith[1] << "," << kIllustrativeSkyZenith[2] << ")\n";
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
                  << " max_brightness_terrain_255=" << metrics.maxLumaTerrain << "\n";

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

        std::cout << "output_png=" << opts.outputPngPath.string() << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "PreyZoneCapture error: " << ex.what() << "\n";
        return 1;
    }
}
