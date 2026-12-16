#pragma once
#include "assets.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pp {

enum class MaterialMatchConfidence : std::uint8_t {
    None = 0,
    ExactLabel = 1,
    UniqueBasename = 2,
    UnqualifiedStxExtension = 3,
};

enum class MaterialResolutionStatus : std::uint8_t {
    Resolved = 0,
    EmptyOrNone = 1,
    EmbeddedNul = 2,
    TraversalSegment = 3,
    UnsupportedScheme = 4,
    InvalidPath = 5,
    AmbiguousExactLabel = 6,
    AmbiguousBasename = 7,
    NotFound = 8,
};

struct TextureAsset {
    std::uint32_t id = 0;
    std::string label;
    std::string normalizedLabel;
    std::string basename;
};

struct MaterialResolveOptions {
    bool allowUniqueBasename = true;
    bool allowUnqualifiedStxExtension = false;
    // Caller-selected DrawState. Leaving both unset produces candidate reports
    // with std::nullopt bindings rather than inventing a default DrawState.
    std::optional<DrawState> defaultState;
    // Optional per-material DrawState overrides aligned to input reference count.
    std::vector<std::optional<DrawState>> perMaterialStates;
};

struct MaterialResolution {
    std::size_t sourceIndex = 0;
    std::string sourceReference;
    std::string normalizedKey;
    std::string normalizedBasename;
    std::string scheme;
    MaterialResolutionStatus status = MaterialResolutionStatus::NotFound;
    MaterialMatchConfidence confidence = MaterialMatchConfidence::None;
    std::optional<std::uint32_t> textureId;
    std::string matchedLabel;
    std::size_t candidateCount = 0;
    std::vector<std::uint32_t> ambiguousCandidateIds;
    bool bound = false;
    bool missingDrawState = false;

    bool resolved() const noexcept {
        return status == MaterialResolutionStatus::Resolved && textureId.has_value();
    }
};

struct MaterialReportCounts {
    std::size_t total = 0;
    std::size_t resolved = 0;
    std::size_t bound = 0;
    std::size_t omittedMissingState = 0;
    std::size_t exactMatches = 0;
    std::size_t uniqueBasenameMatches = 0;
    std::size_t unqualifiedStxMatches = 0;
    std::size_t emptyOrNone = 0;
    std::size_t embeddedNul = 0;
    std::size_t traversalSegment = 0;
    std::size_t unsupportedScheme = 0;
    std::size_t invalidPath = 0;
    std::size_t ambiguousExactLabel = 0;
    std::size_t ambiguousBasename = 0;
    std::size_t notFound = 0;
};

struct MaterialResolutionReport {
    std::vector<MaterialResolution> entries;
    std::vector<std::optional<MaterialBinding>> bindings;
    MaterialReportCounts counts{};
};

// Deterministic in-memory texture label index with no filesystem I/O.
class MaterialIndex {
public:
    void add(std::uint32_t id, std::string_view label);

    MaterialResolution resolve(std::string_view reference,
                               const MaterialResolveOptions& options = {}) const;

    MaterialResolutionReport resolveAll(const std::vector<std::string>& references,
                                        const MaterialResolveOptions& options = {}) const;

    std::size_t size() const noexcept { return assets_.size(); }
    bool empty() const noexcept { return assets_.empty(); }
    std::size_t distinctExactLabelCount() const noexcept { return exactMap_.size(); }
    std::size_t distinctBasenameCount() const noexcept { return basenameMap_.size(); }
    std::size_t duplicateExactLabelCount() const noexcept;
    std::size_t ambiguousBasenameCount() const noexcept;
    std::size_t exactCandidateCount(const std::string& normalizedLabel) const noexcept;
    std::size_t basenameCandidateCount(const std::string& normalizedBasename) const noexcept;

    const TextureAsset* findById(std::uint32_t id) const noexcept;
    const std::vector<TextureAsset>& assets() const noexcept { return assets_; }

private:
    std::vector<TextureAsset> assets_;
    std::unordered_map<std::uint32_t, std::size_t> idToIndex_;
    std::map<std::string, std::vector<std::size_t>> exactMap_;
    std::map<std::string, std::vector<std::size_t>> basenameMap_;

    std::vector<std::uint32_t> sortedIdsFor(const std::vector<std::size_t>& indices) const;
};

MaterialResolutionReport resolveModelMaterials(const MaterialIndex& index,
                                               const Model& model,
                                               const MaterialResolveOptions& options = {});

MaterialResolutionReport resolveZoneMaterials(const MaterialIndex& index,
                                              const ZoneMap& map,
                                              const MaterialResolveOptions& options = {});

} // namespace pp
