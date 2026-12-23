#include "core/materials.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {
namespace {

char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

bool isAsciiAlpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool isAsciiControl(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return u < 0x20u || u == 0x7Fu;
}

bool isAsciiSchemeChar(char c) noexcept {
    return isAsciiAlpha(c) || isAsciiDigit(c) || c == '+' || c == '-' || c == '.' || c == '_';
}

bool isValidSchemeName(std::string_view s) noexcept {
    if (s.empty() || !isAsciiAlpha(s[0])) {
        return false;
    }
    for (std::size_t i = 1u; i < s.size(); ++i) {
        if (!isAsciiSchemeChar(s[i])) {
            return false;
        }
    }
    return true;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(asciiLower(c));
    }
    return out;
}

bool isAllSpaces(std::string_view s) noexcept {
    for (char c : s) {
        if (c != ' ') {
            return false;
        }
    }
    return true;
}

bool equalsIgnoreCaseAscii(std::string_view s, std::string_view lowerTarget) noexcept {
    if (s.size() != lowerTarget.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < s.size(); ++i) {
        if (asciiLower(s[i]) != lowerTarget[i]) {
            return false;
        }
    }
    return true;
}

bool endsWith(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.substr(s.size() - suffix.size()) == suffix;
}

bool isSlash(char c) noexcept {
    return c == '/' || c == '\\';
}

std::size_t firstSlashPos(std::string_view s) noexcept {
    for (std::size_t i = 0u; i < s.size(); ++i) {
        if (isSlash(s[i])) {
            return i;
        }
    }
    return std::string_view::npos;
}

struct ParsedReference {
    MaterialResolutionStatus status = MaterialResolutionStatus::Resolved;
    std::string normalizedKey;
    std::string basename;
    std::string scheme;
    bool isQualified = false;
};

bool isDriveRootPrefix(std::string_view s) noexcept {
    return s.size() >= 3u && isAsciiAlpha(s[0]) && s[1] == ':' && isSlash(s[2]);
}

ParsedReference parsePathString(std::string_view raw, bool allowSchemeAndRoot) {
    ParsedReference out{};

    if (raw.find('\0') != std::string_view::npos) {
        out.status = MaterialResolutionStatus::EmbeddedNul;
        return out;
    }
    if (raw.empty() || isAllSpaces(raw)) {
        out.status = MaterialResolutionStatus::EmptyOrNone;
        return out;
    }
    for (char c : raw) {
        if (isAsciiControl(c)) {
            out.status = MaterialResolutionStatus::InvalidPath;
            return out;
        }
    }
    if (equalsIgnoreCaseAscii(raw, "none")) {
        out.status = MaterialResolutionStatus::EmptyOrNone;
        return out;
    }

    std::string_view body = raw;

    // Inspect semicolon schemes at the start (before any path separator).
    const std::size_t slash0 = firstSlashPos(body);
    const std::size_t semi0 = body.find(';');
    if (semi0 != std::string_view::npos &&
        (slash0 == std::string_view::npos || semi0 < slash0)) {
        if (semi0 == 0u) {
            out.status = MaterialResolutionStatus::InvalidPath;
            return out;
        }
        const std::string_view prefix = body.substr(0u, semi0);
        if (!isValidSchemeName(prefix)) {
            out.status = MaterialResolutionStatus::InvalidPath;
            return out;
        }
        out.scheme = toLowerAscii(prefix);
        if (!allowSchemeAndRoot || out.scheme != "file") {
            out.status = MaterialResolutionStatus::UnsupportedScheme;
            return out;
        }
        body = body.substr(semi0 + 1u);
        if (body.empty() || isAllSpaces(body) || equalsIgnoreCaseAscii(body, "none")) {
            out.status = MaterialResolutionStatus::EmptyOrNone;
            return out;
        }
        // Reject nested semicolon schemes such as "file;color;..." or "file;file;...".
        const std::size_t slashAfter = firstSlashPos(body);
        const std::size_t semiAfter = body.find(';');
        if (semiAfter != std::string_view::npos &&
            (slashAfter == std::string_view::npos || semiAfter < slashAfter)) {
            if (semiAfter == 0u) {
                out.status = MaterialResolutionStatus::InvalidPath;
                return out;
            }
            const std::string_view nested = body.substr(0u, semiAfter);
            if (isValidSchemeName(nested)) {
                out.scheme = toLowerAscii(nested);
                out.status = MaterialResolutionStatus::UnsupportedScheme;
            } else {
                out.status = MaterialResolutionStatus::InvalidPath;
            }
            return out;
        }
    }

    // Inspect colon schemes (e.g., http://, file://, mem:) vs Windows drive prefix (e.g., C:\).
    const std::size_t slash1 = firstSlashPos(body);
    const std::size_t colon1 = body.find(':');
    bool hasDrivePrefix = false;
    if (colon1 != std::string_view::npos &&
        (slash1 == std::string_view::npos || colon1 < slash1)) {
        if (colon1 == 0u) {
            out.status = MaterialResolutionStatus::InvalidPath;
            return out;
        }
        if (colon1 == 1u && isAsciiAlpha(body[0])) {
            if (isDriveRootPrefix(body)) {
                if (!allowSchemeAndRoot) {
                    out.status = MaterialResolutionStatus::InvalidPath;
                    return out;
                }
                hasDrivePrefix = true;
            } else {
                out.status = MaterialResolutionStatus::InvalidPath;
                return out;
            }
        } else {
            const std::string_view prefix = body.substr(0u, colon1);
            if (isValidSchemeName(prefix)) {
                out.scheme = toLowerAscii(prefix);
                out.status = MaterialResolutionStatus::UnsupportedScheme;
            } else {
                out.status = MaterialResolutionStatus::InvalidPath;
            }
            return out;
        }
    }

    // Trailing slash indicates a directory path without a texture filename.
    if (isSlash(body.back())) {
        out.status = MaterialResolutionStatus::InvalidPath;
        return out;
    }

    std::size_t leadingSlashes = 0u;
    while (leadingSlashes < body.size() && isSlash(body[leadingSlashes])) {
        ++leadingSlashes;
    }
    if (leadingSlashes > 0u && !allowSchemeAndRoot) {
        out.status = MaterialResolutionStatus::InvalidPath;
        return out;
    }

    std::vector<std::string> segments;
    std::size_t pos = leadingSlashes;
    while (pos < body.size()) {
        while (pos < body.size() && isSlash(body[pos])) {
            ++pos;
        }
        if (pos >= body.size()) {
            break;
        }
        const std::size_t start = pos;
        while (pos < body.size() && !isSlash(body[pos])) {
            ++pos;
        }
        const std::string_view rawSeg = body.substr(start, pos - start);
        if (rawSeg == "." || rawSeg == "..") {
            out.status = MaterialResolutionStatus::TraversalSegment;
            return out;
        }
        // Reject colons outside an already-validated leading drive segment.
        const bool isDriveSeg = hasDrivePrefix && segments.empty();
        if (!isDriveSeg && rawSeg.find(':') != std::string_view::npos) {
            out.status = MaterialResolutionStatus::InvalidPath;
            return out;
        }
        segments.push_back(toLowerAscii(rawSeg));
    }

    if (segments.empty()) {
        out.status = MaterialResolutionStatus::InvalidPath;
        return out;
    }
    if (hasDrivePrefix && segments.size() < 2u) {
        out.status = MaterialResolutionStatus::InvalidPath;
        return out;
    }

    out.basename = segments.back();
    out.isQualified = (segments.size() > 1u) || leadingSlashes > 0u || hasDrivePrefix;

    std::string normalized;
    normalized.reserve(body.size());
    if (leadingSlashes >= 2u) {
        normalized += "//";
    } else if (leadingSlashes == 1u) {
        normalized.push_back('/');
    }
    for (std::size_t i = 0u; i < segments.size(); ++i) {
        if (i > 0u) {
            normalized.push_back('/');
        }
        normalized += segments[i];
    }
    out.normalizedKey = std::move(normalized);
    out.status = MaterialResolutionStatus::Resolved;
    return out;
}

void tallyEntry(MaterialReportCounts& counts, const MaterialResolution& entry) noexcept {
    ++counts.total;
    switch (entry.status) {
        case MaterialResolutionStatus::Resolved:
            ++counts.resolved;
            if (entry.bound) {
                ++counts.bound;
            } else if (entry.missingDrawState) {
                ++counts.omittedMissingState;
            }
            switch (entry.confidence) {
                case MaterialMatchConfidence::ExactLabel:
                    ++counts.exactMatches;
                    break;
                case MaterialMatchConfidence::UniqueBasename:
                    ++counts.uniqueBasenameMatches;
                    break;
                case MaterialMatchConfidence::UnqualifiedStxExtension:
                    ++counts.unqualifiedStxMatches;
                    break;
                case MaterialMatchConfidence::None:
                    break;
            }
            break;
        case MaterialResolutionStatus::EmptyOrNone:
            ++counts.emptyOrNone;
            break;
        case MaterialResolutionStatus::EmbeddedNul:
            ++counts.embeddedNul;
            break;
        case MaterialResolutionStatus::TraversalSegment:
            ++counts.traversalSegment;
            break;
        case MaterialResolutionStatus::UnsupportedScheme:
            ++counts.unsupportedScheme;
            break;
        case MaterialResolutionStatus::InvalidPath:
            ++counts.invalidPath;
            break;
        case MaterialResolutionStatus::AmbiguousExactLabel:
            ++counts.ambiguousExactLabel;
            break;
        case MaterialResolutionStatus::AmbiguousBasename:
            ++counts.ambiguousBasename;
            break;
        case MaterialResolutionStatus::NotFound:
            ++counts.notFound;
            break;
    }
}

void validateResolveOptions(const MaterialResolveOptions& options, std::size_t referenceCount) {
    require(options.perMaterialStates.empty() ||
                options.perMaterialStates.size() == referenceCount,
            "material perMaterialStates size mismatch");
    if (options.defaultState.has_value()) {
        validateDrawState(*options.defaultState);
    }
    for (const auto& state : options.perMaterialStates) {
        if (state.has_value()) {
            validateDrawState(*state);
        }
    }
}

} // namespace

void MaterialIndex::add(std::uint32_t id, std::string_view label) {
    require(idToIndex_.find(id) == idToIndex_.end(), "duplicate material texture ID");

    const ParsedReference parsed = parsePathString(label, false);
    require(parsed.status == MaterialResolutionStatus::Resolved, "invalid material catalog label");

    const std::size_t index = assets_.size();
    TextureAsset asset{};
    asset.id = id;
    asset.label = std::string(label);
    asset.normalizedLabel = parsed.normalizedKey;
    asset.basename = parsed.basename;

    exactMap_[asset.normalizedLabel].push_back(index);
    basenameMap_[asset.basename].push_back(index);
    idToIndex_.emplace(id, index);
    assets_.push_back(std::move(asset));
}

std::vector<std::uint32_t> MaterialIndex::sortedIdsFor(
    const std::vector<std::size_t>& indices) const {
    std::vector<std::uint32_t> ids;
    ids.reserve(indices.size());
    for (std::size_t idx : indices) {
        ids.push_back(assets_[idx].id);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

MaterialResolution MaterialIndex::resolve(std::string_view reference,
                                          const MaterialResolveOptions& options) const {
    MaterialResolution result{};
    result.sourceReference = std::string(reference);

    const ParsedReference parsed = parsePathString(reference, true);
    result.scheme = parsed.scheme;
    if (parsed.status != MaterialResolutionStatus::Resolved) {
        result.status = parsed.status;
        result.confidence = MaterialMatchConfidence::None;
        return result;
    }

    result.normalizedKey = parsed.normalizedKey;
    result.normalizedBasename = parsed.basename;

    // 1. Exact full supplied-label match.
    if (const auto it = exactMap_.find(parsed.normalizedKey); it != exactMap_.end()) {
        const auto& matches = it->second;
        result.candidateCount = matches.size();
        if (matches.size() == 1u) {
            const auto& asset = assets_[matches[0]];
            result.status = MaterialResolutionStatus::Resolved;
            result.confidence = MaterialMatchConfidence::ExactLabel;
            result.textureId = asset.id;
            result.matchedLabel = asset.label;
            return result;
        }
        result.status = MaterialResolutionStatus::AmbiguousExactLabel;
        result.confidence = MaterialMatchConfidence::None;
        result.ambiguousCandidateIds = sortedIdsFor(matches);
        return result;
    }

    // 2. Unique basename match across supplied labels.
    if (options.allowUniqueBasename) {
        if (const auto it = basenameMap_.find(parsed.basename); it != basenameMap_.end()) {
            const auto& matches = it->second;
            result.candidateCount = matches.size();
            if (matches.size() == 1u) {
                const auto& asset = assets_[matches[0]];
                result.status = MaterialResolutionStatus::Resolved;
                result.confidence = MaterialMatchConfidence::UniqueBasename;
                result.textureId = asset.id;
                result.matchedLabel = asset.label;
                return result;
            }
            result.status = MaterialResolutionStatus::AmbiguousBasename;
            result.confidence = MaterialMatchConfidence::None;
            result.ambiguousCandidateIds = sortedIdsFor(matches);
            return result;
        }
    }

    // 3. Optional explicit .stx extension for unqualified names.
    if (options.allowUnqualifiedStxExtension &&
        !parsed.isQualified &&
        !endsWith(parsed.normalizedKey, ".stx") &&
        parsed.normalizedKey.back() != '.') {
        const std::string stxCandidate = parsed.normalizedKey + ".stx";
        const auto exactIt = exactMap_.find(stxCandidate);
        const auto baseIt = basenameMap_.find(stxCandidate);

        if (exactIt != exactMap_.end() && exactIt->second.size() > 1u) {
            result.status = MaterialResolutionStatus::AmbiguousExactLabel;
            result.confidence = MaterialMatchConfidence::None;
            result.candidateCount = exactIt->second.size();
            result.ambiguousCandidateIds = sortedIdsFor(exactIt->second);
            return result;
        }

        if (options.allowUniqueBasename) {
            if (baseIt != basenameMap_.end()) {
                const auto& matches = baseIt->second;
                result.candidateCount = matches.size();
                if (matches.size() == 1u) {
                    const auto& asset = assets_[matches[0]];
                    result.status = MaterialResolutionStatus::Resolved;
                    result.confidence = MaterialMatchConfidence::UnqualifiedStxExtension;
                    result.textureId = asset.id;
                    result.matchedLabel = asset.label;
                    return result;
                }
                result.status = MaterialResolutionStatus::AmbiguousBasename;
                result.confidence = MaterialMatchConfidence::None;
                result.ambiguousCandidateIds = sortedIdsFor(matches);
                return result;
            }
        } else if (exactIt != exactMap_.end()) {
            const auto& asset = assets_[exactIt->second[0]];
            result.status = MaterialResolutionStatus::Resolved;
            result.confidence = MaterialMatchConfidence::UnqualifiedStxExtension;
            result.candidateCount = 1u;
            result.textureId = asset.id;
            result.matchedLabel = asset.label;
            return result;
        }
    }

    result.status = MaterialResolutionStatus::NotFound;
    result.confidence = MaterialMatchConfidence::None;
    return result;
}

MaterialResolutionReport MaterialIndex::resolveAll(
    const std::vector<std::string>& references,
    const MaterialResolveOptions& options) const {
    validateResolveOptions(options, references.size());

    MaterialResolutionReport report{};
    report.entries.reserve(references.size());
    report.bindings.resize(references.size());

    for (std::size_t i = 0u; i < references.size(); ++i) {
        MaterialResolution entry = resolve(references[i], options);
        entry.sourceIndex = i;

        if (entry.resolved()) {
            const DrawState* selectedState = nullptr;
            if (!options.perMaterialStates.empty() && options.perMaterialStates[i].has_value()) {
                selectedState = &(*options.perMaterialStates[i]);
            } else if (options.defaultState.has_value()) {
                selectedState = &(*options.defaultState);
            }

            if (selectedState != nullptr) {
                report.bindings[i] = MaterialBinding{
                    TextureRef{*entry.textureId, true, entry.matchedLabel},
                    *selectedState,
                };
                entry.bound = true;
                entry.missingDrawState = false;
            } else {
                entry.bound = false;
                entry.missingDrawState = true;
            }
        }

        tallyEntry(report.counts, entry);
        report.entries.push_back(std::move(entry));
    }

    return report;
}

std::size_t MaterialIndex::duplicateExactLabelCount() const noexcept {
    std::size_t count = 0u;
    for (const auto& kv : exactMap_) {
        if (kv.second.size() > 1u) {
            ++count;
        }
    }
    return count;
}

std::size_t MaterialIndex::ambiguousBasenameCount() const noexcept {
    std::size_t count = 0u;
    for (const auto& kv : basenameMap_) {
        if (kv.second.size() > 1u) {
            ++count;
        }
    }
    return count;
}

std::size_t MaterialIndex::exactCandidateCount(const std::string& normalizedLabel) const noexcept {
    const auto it = exactMap_.find(normalizedLabel);
    return it == exactMap_.end() ? 0u : it->second.size();
}

std::size_t MaterialIndex::basenameCandidateCount(
    const std::string& normalizedBasename) const noexcept {
    const auto it = basenameMap_.find(normalizedBasename);
    return it == basenameMap_.end() ? 0u : it->second.size();
}

const TextureAsset* MaterialIndex::findById(std::uint32_t id) const noexcept {
    const auto it = idToIndex_.find(id);
    if (it == idToIndex_.end()) {
        return nullptr;
    }
    return &assets_[it->second];
}

MaterialResolutionReport resolveModelMaterials(const MaterialIndex& index,
                                               const Model& model,
                                               const MaterialResolveOptions& options) {
    return index.resolveAll(model.textures, options);
}

MaterialResolutionReport resolveZoneMaterials(const MaterialIndex& index,
                                              const ZoneMap& map,
                                              const MaterialResolveOptions& options) {
    return index.resolveAll(map.textures, options);
}

} // namespace pp
