#include "assets.hpp"
#include "core/materials.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

using pp::AddressMode;
using pp::AlphaMode;
using pp::ColorChannelOrder;
using pp::CullMode;
using pp::DepthMode;
using pp::DrawState;
using pp::FilterMode;
using pp::MaterialBinding;
using pp::MaterialIndex;
using pp::MaterialMatchConfidence;
using pp::MaterialReportCounts;
using pp::MaterialResolution;
using pp::MaterialResolutionReport;
using pp::MaterialResolutionStatus;
using pp::MaterialResolveOptions;
using pp::Model;
using pp::Reader;
using pp::TextureAsset;
using pp::VertexColorMode;
using pp::ZoneMap;
using pp::require;

static_assert(
    std::is_invocable_r_v<MaterialResolutionReport,
                          decltype(&pp::resolveModelMaterials),
                          const MaterialIndex&, const Model&, const MaterialResolveOptions&>,
    "resolveModelMaterials signature mismatch");
static_assert(
    std::is_invocable_r_v<MaterialResolutionReport,
                          decltype(&pp::resolveZoneMaterials),
                          const MaterialIndex&, const ZoneMap&, const MaterialResolveOptions&>,
    "resolveZoneMaterials signature mismatch");

template <class Action>
void expectRejected(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

bool sameFloatBits(float a, float b) noexcept {
    std::uint32_t ab = 0u;
    std::uint32_t bb = 0u;
    std::memcpy(&ab, &a, sizeof ab);
    std::memcpy(&bb, &b, sizeof bb);
    return ab == bb;
}

bool sameDrawState(const DrawState& a, const DrawState& b) noexcept {
    return a.addressU == b.addressU &&
           a.addressV == b.addressV &&
           a.filter == b.filter &&
           a.alpha == b.alpha &&
           sameFloatBits(a.alphaReference, b.alphaReference) &&
           a.depth == b.depth &&
           a.cull == b.cull &&
           a.frontCounterClockwise == b.frontCounterClockwise &&
           a.colorOrder == b.colorOrder &&
           a.vertexColor == b.vertexColor;
}

std::string lowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

void addCounts(MaterialReportCounts& dst, const MaterialReportCounts& src) noexcept {
    dst.total += src.total;
    dst.resolved += src.resolved;
    dst.bound += src.bound;
    dst.omittedMissingState += src.omittedMissingState;
    dst.exactMatches += src.exactMatches;
    dst.uniqueBasenameMatches += src.uniqueBasenameMatches;
    dst.unqualifiedStxMatches += src.unqualifiedStxMatches;
    dst.emptyOrNone += src.emptyOrNone;
    dst.embeddedNul += src.embeddedNul;
    dst.traversalSegment += src.traversalSegment;
    dst.unsupportedScheme += src.unsupportedScheme;
    dst.invalidPath += src.invalidPath;
    dst.ambiguousExactLabel += src.ambiguousExactLabel;
    dst.ambiguousBasename += src.ambiguousBasename;
    dst.notFound += src.notFound;
}

void verifyReportConsistency(const MaterialIndex& index,
                             const std::vector<std::string>& sourceRefs,
                             const MaterialResolutionReport& report,
                             const MaterialResolveOptions& options,
                             bool requireUniqueFlatBasename) {
    require(report.entries.size() == sourceRefs.size(), "report entries size mismatch");
    require(report.bindings.size() == sourceRefs.size(), "report bindings size mismatch");
    require(report.counts.total == sourceRefs.size(), "report total count mismatch");

    MaterialReportCounts expected{};
    for (std::size_t i = 0u; i < sourceRefs.size(); ++i) {
        const MaterialResolution& entry = report.entries[i];
        const auto& binding = report.bindings[i];

        require(entry.sourceIndex == i, "entry source index mismatch");
        require(entry.sourceReference == sourceRefs[i], "entry source reference mismatch");
        ++expected.total;

        if (entry.resolved()) {
            ++expected.resolved;
            require(entry.status == MaterialResolutionStatus::Resolved, "resolved status mismatch");
            require(entry.textureId.has_value(), "resolved missing textureId");
            require(entry.candidateCount == 1u, "resolved candidate count must be 1");
            require(entry.ambiguousCandidateIds.empty(), "resolved must have empty ambiguous IDs");

            const TextureAsset* asset = index.findById(*entry.textureId);
            require(asset != nullptr, "resolved textureId missing from index");
            require(asset->label == entry.matchedLabel, "resolved matchedLabel mismatch");

            if (requireUniqueFlatBasename) {
                require(index.basenameCandidateCount(asset->basename) == 1u,
                        "aliased resolution of ambiguous basename");
            }

            switch (entry.confidence) {
                case MaterialMatchConfidence::ExactLabel:
                    ++expected.exactMatches;
                    require(asset->normalizedLabel == entry.normalizedKey,
                            "exact match key mismatch");
                    require(index.exactCandidateCount(asset->normalizedLabel) == 1u,
                            "exact match candidate count not unique");
                    break;
                case MaterialMatchConfidence::UniqueBasename:
                    ++expected.uniqueBasenameMatches;
                    require(asset->basename == entry.normalizedBasename,
                            "unique basename key mismatch");
                    require(index.basenameCandidateCount(asset->basename) == 1u,
                            "unique basename candidate count not unique");
                    break;
                case MaterialMatchConfidence::UnqualifiedStxExtension:
                    ++expected.unqualifiedStxMatches;
                    require(options.allowUnqualifiedStxExtension,
                            "unqualified .stx match occurred when disabled");
                    require(entry.normalizedKey == entry.normalizedBasename,
                            "unqualified .stx match on qualified key");
                    require(asset->basename == entry.normalizedBasename + ".stx",
                            "unqualified .stx matched basename mismatch");
                    if (options.allowUniqueBasename) {
                        require(index.basenameCandidateCount(asset->basename) == 1u,
                                "unqualified .stx matched ambiguous basename");
                    } else {
                        require(index.exactCandidateCount(asset->normalizedLabel) == 1u,
                                "unqualified .stx matched duplicated exact label");
                    }
                    break;
                case MaterialMatchConfidence::None:
                    require(false, "resolved entry had None confidence");
                    break;
            }

            const DrawState* expectedState = nullptr;
            if (!options.perMaterialStates.empty() && options.perMaterialStates[i].has_value()) {
                expectedState = &(*options.perMaterialStates[i]);
            } else if (options.defaultState.has_value()) {
                expectedState = &(*options.defaultState);
            }

            if (expectedState != nullptr) {
                ++expected.bound;
                require(entry.bound && !entry.missingDrawState, "expected bound entry flags");
                require(binding.has_value(), "expected present MaterialBinding");
                require(binding->texture.bound, "binding texture must be bound");
                require(binding->texture.id == *entry.textureId, "binding texture ID mismatch");
                require(binding->texture.name == entry.matchedLabel, "binding texture name mismatch");
                require(sameDrawState(binding->state, *expectedState), "binding DrawState mismatch");
                pp::validateDrawState(binding->state);
            } else {
                ++expected.omittedMissingState;
                require(!entry.bound && entry.missingDrawState, "expected missing-state flags");
                require(!binding.has_value(), "binding must be omitted without caller DrawState");
            }
        } else {
            require(!entry.textureId.has_value(), "unresolved entry must not set textureId");
            require(entry.matchedLabel.empty(), "unresolved entry must have empty matchedLabel");
            require(entry.confidence == MaterialMatchConfidence::None,
                    "unresolved entry must have None confidence");
            require(!entry.bound && !entry.missingDrawState, "unresolved entry binding flags");
            require(!binding.has_value(), "unresolved entry must omit MaterialBinding");

            switch (entry.status) {
                case MaterialResolutionStatus::EmptyOrNone:
                    ++expected.emptyOrNone;
                    break;
                case MaterialResolutionStatus::EmbeddedNul:
                    ++expected.embeddedNul;
                    break;
                case MaterialResolutionStatus::TraversalSegment:
                    ++expected.traversalSegment;
                    break;
                case MaterialResolutionStatus::UnsupportedScheme:
                    ++expected.unsupportedScheme;
                    require(!entry.scheme.empty(), "unsupported scheme must record scheme name");
                    break;
                case MaterialResolutionStatus::InvalidPath:
                    ++expected.invalidPath;
                    break;
                case MaterialResolutionStatus::AmbiguousExactLabel:
                    ++expected.ambiguousExactLabel;
                    require(entry.candidateCount >= 2u &&
                                entry.ambiguousCandidateIds.size() == entry.candidateCount,
                            "ambiguous exact candidate count mismatch");
                    require(std::is_sorted(entry.ambiguousCandidateIds.begin(),
                                           entry.ambiguousCandidateIds.end()),
                            "ambiguous exact candidate IDs not sorted");
                    for (std::size_t k = 0u; k < entry.ambiguousCandidateIds.size(); ++k) {
                        const std::uint32_t cid = entry.ambiguousCandidateIds[k];
                        require(index.findById(cid) != nullptr, "ambiguous exact ID missing");
                        if (k > 0u) {
                            require(entry.ambiguousCandidateIds[k - 1u] < cid,
                                    "ambiguous exact IDs not strictly distinct");
                        }
                    }
                    break;
                case MaterialResolutionStatus::AmbiguousBasename:
                    ++expected.ambiguousBasename;
                    require(entry.candidateCount >= 2u &&
                                entry.ambiguousCandidateIds.size() == entry.candidateCount,
                            "ambiguous basename candidate count mismatch");
                    require(std::is_sorted(entry.ambiguousCandidateIds.begin(),
                                           entry.ambiguousCandidateIds.end()),
                            "ambiguous basename candidate IDs not sorted");
                    for (std::size_t k = 0u; k < entry.ambiguousCandidateIds.size(); ++k) {
                        const std::uint32_t cid = entry.ambiguousCandidateIds[k];
                        require(index.findById(cid) != nullptr, "ambiguous basename ID missing");
                        if (k > 0u) {
                            require(entry.ambiguousCandidateIds[k - 1u] < cid,
                                    "ambiguous basename IDs not strictly distinct");
                        }
                    }
                    break;
                case MaterialResolutionStatus::NotFound:
                    ++expected.notFound;
                    break;
                case MaterialResolutionStatus::Resolved:
                    require(false, "unreachable resolved status");
                    break;
            }
        }
    }

    require(report.counts.total == expected.total, "counts total mismatch");
    require(report.counts.resolved == expected.resolved, "counts resolved mismatch");
    require(report.counts.bound == expected.bound, "counts bound mismatch");
    require(report.counts.omittedMissingState == expected.omittedMissingState,
            "counts omittedMissingState mismatch");
    require(report.counts.exactMatches == expected.exactMatches, "counts exactMatches mismatch");
    require(report.counts.uniqueBasenameMatches == expected.uniqueBasenameMatches,
            "counts uniqueBasenameMatches mismatch");
    require(report.counts.unqualifiedStxMatches == expected.unqualifiedStxMatches,
            "counts unqualifiedStxMatches mismatch");
    require(report.counts.emptyOrNone == expected.emptyOrNone, "counts emptyOrNone mismatch");
    require(report.counts.embeddedNul == expected.embeddedNul, "counts embeddedNul mismatch");
    require(report.counts.traversalSegment == expected.traversalSegment,
            "counts traversalSegment mismatch");
    require(report.counts.unsupportedScheme == expected.unsupportedScheme,
            "counts unsupportedScheme mismatch");
    require(report.counts.invalidPath == expected.invalidPath, "counts invalidPath mismatch");
    require(report.counts.ambiguousExactLabel == expected.ambiguousExactLabel,
            "counts ambiguousExactLabel mismatch");
    require(report.counts.ambiguousBasename == expected.ambiguousBasename,
            "counts ambiguousBasename mismatch");
    require(report.counts.notFound == expected.notFound, "counts notFound mismatch");

    require(report.counts.resolved ==
                report.counts.exactMatches + report.counts.uniqueBasenameMatches +
                    report.counts.unqualifiedStxMatches,
            "resolved confidence sum invariant");
    require(report.counts.resolved == report.counts.bound + report.counts.omittedMissingState,
            "resolved binding sum invariant");
    require(report.counts.total ==
                report.counts.resolved + report.counts.emptyOrNone + report.counts.embeddedNul +
                    report.counts.traversalSegment + report.counts.unsupportedScheme +
                    report.counts.invalidPath + report.counts.ambiguousExactLabel +
                    report.counts.ambiguousBasename + report.counts.notFound,
            "total category sum invariant");
}

void testPathNormalizationAndConfidenceClasses() {
    MaterialIndex index;
    index.add(11u, "Foliage\\Sub\\Leaf.STX");
    index.add(22u, "Bark.stx");
    index.add(33u, "leaf..v2.stx");

    require(index.size() == 3u && !index.empty(), "index size");
    require(index.distinctExactLabelCount() == 3u && index.distinctBasenameCount() == 3u,
            "distinct counts");
    require(index.duplicateExactLabelCount() == 0u && index.ambiguousBasenameCount() == 0u,
            "no duplicates");

    // Exact match across ASCII case, slashes, repeated internal slashes, and file; prefix.
    for (const std::string& ref : {
             std::string("foliage/sub/leaf.stx"),
             std::string("FOLIAGE\\SUB\\LEAF.STX"),
             std::string("file;Foliage/Sub\\Leaf.STX"),
             std::string("FILE;foliage//sub\\\\leaf.stx"),
             std::string("File;foliage/sub/leaf.stx")}) {
        const auto r = index.resolve(ref);
        require(r.resolved() && r.confidence == MaterialMatchConfidence::ExactLabel &&
                    r.textureId == 11u && r.matchedLabel == "Foliage\\Sub\\Leaf.STX" &&
                    r.normalizedKey == "foliage/sub/leaf.stx" &&
                    r.normalizedBasename == "leaf.stx",
                "exact normalization match");
    }

    // Unique basename match for bare name, other folder, Windows drive root, and leading slash.
    for (const std::string& ref : {
             std::string("leaf.stx"),
             std::string("file;LEAF.STX"),
             std::string("other/folder/leaf.stx"),
             std::string("file;C:\\Dev\\Art\\Leaf.STX"),
             std::string("D:/Work/Leaf.stx"),
             std::string("/rooted/leaf.stx"),
             std::string("\\\\server\\share\\leaf.stx")}) {
        const auto r = index.resolve(ref);
        require(r.resolved() && r.confidence == MaterialMatchConfidence::UniqueBasename &&
                    r.textureId == 11u && r.normalizedBasename == "leaf.stx",
                "unique basename match");
    }

    // Disabling unique basename prevents fallback while preserving exact matches.
    {
        MaterialResolveOptions strictOpts{};
        strictOpts.allowUniqueBasename = false;
        const auto miss = index.resolve("other/leaf.stx", strictOpts);
        require(!miss.resolved() && miss.status == MaterialResolutionStatus::NotFound,
                "basename disabled misses scoped mismatch");
        const auto hit = index.resolve("file;foliage\\sub\\leaf.stx", strictOpts);
        require(hit.resolved() && hit.confidence == MaterialMatchConfidence::ExactLabel &&
                    hit.textureId == 11u,
                "basename disabled keeps exact match");
    }

    // Optional .stx extension for unqualified names only.
    {
        MaterialResolveOptions noExt{};
        noExt.allowUnqualifiedStxExtension = false;
        const auto missBark = index.resolve("bark", noExt);
        require(!missBark.resolved() && missBark.status == MaterialResolutionStatus::NotFound,
                "unqualified .stx disabled by default");

        MaterialResolveOptions withExt{};
        withExt.allowUniqueBasename = true;
        withExt.allowUnqualifiedStxExtension = true;

        const auto hitBark = index.resolve("BARK", withExt);
        require(hitBark.resolved() &&
                    hitBark.confidence == MaterialMatchConfidence::UnqualifiedStxExtension &&
                    hitBark.textureId == 22u && hitBark.matchedLabel == "Bark.stx",
                "unqualified .stx flat match");

        const auto hitLeaf = index.resolve("leaf", withExt);
        require(hitLeaf.resolved() &&
                    hitLeaf.confidence == MaterialMatchConfidence::UnqualifiedStxExtension &&
                    hitLeaf.textureId == 11u,
                "unqualified .stx scoped unique basename match");

        const auto hitFilePrefix = index.resolve("file;bark", withExt);
        require(hitFilePrefix.resolved() &&
                    hitFilePrefix.confidence == MaterialMatchConfidence::UnqualifiedStxExtension &&
                    hitFilePrefix.textureId == 22u,
                "file; unqualified .stx match");

        // Qualified name missing .stx must NOT trigger unqualified .stx extension.
        const auto missQualified = index.resolve("foliage/sub/leaf", withExt);
        require(!missQualified.resolved() &&
                    missQualified.status == MaterialResolutionStatus::NotFound,
                "qualified name without .stx must not guess extension");

        // Wrong extension must NEVER be rewritten to .stx.
        const auto missWrongExt = index.resolve("bark.bmp", withExt);
        require(!missWrongExt.resolved() &&
                    missWrongExt.status == MaterialResolutionStatus::NotFound,
                "different extension must not rewrite to .stx");

        // Disabling unique basename with unqualified .stx still matches flat exact .stx only.
        MaterialResolveOptions exactPlusExt{};
        exactPlusExt.allowUniqueBasename = false;
        exactPlusExt.allowUnqualifiedStxExtension = true;
        const auto hitExactBark = index.resolve("bark", exactPlusExt);
        require(hitExactBark.resolved() &&
                    hitExactBark.confidence == MaterialMatchConfidence::UnqualifiedStxExtension &&
                    hitExactBark.textureId == 22u,
                "exact+stx matches flat bark.stx");
        const auto missScopedLeaf = index.resolve("leaf", exactPlusExt);
        require(!missScopedLeaf.resolved() &&
                    missScopedLeaf.status == MaterialResolutionStatus::NotFound,
                "exact+stx does not reach scoped foliage/sub/leaf.stx");
    }

    // Internal double dots in a filename are valid, not traversal.
    const auto dotsHit = index.resolve("file;LEAF..V2.STX");
    require(dotsHit.resolved() && dotsHit.confidence == MaterialMatchConfidence::ExactLabel &&
                dotsHit.textureId == 33u,
            "filename with internal double dots resolves");
}

void testAmbiguousBasenamesAndExactScopedMatches() {
    MaterialIndex index;
    index.add(20u, "ground/leaf.stx");
    index.add(10u, "foliage/leaf.stx");
    index.add(30u, "props/rock.stx");

    require(index.size() == 3u && index.distinctExactLabelCount() == 3u &&
                index.distinctBasenameCount() == 2u && index.duplicateExactLabelCount() == 0u &&
                index.ambiguousBasenameCount() == 1u,
            "ambiguous folder counts");

    // Exact scoped matches disambiguate cleanly.
    const auto scopedA = index.resolve("foliage/leaf.stx");
    require(scopedA.resolved() && scopedA.confidence == MaterialMatchConfidence::ExactLabel &&
                scopedA.textureId == 10u,
            "exact scoped match foliage");
    const auto scopedB = index.resolve("FILE;GROUND\\LEAF.STX");
    require(scopedB.resolved() && scopedB.confidence == MaterialMatchConfidence::ExactLabel &&
                scopedB.textureId == 20u,
            "exact scoped match ground");

    // Unscoped or different-folder queries report AmbiguousBasename with sorted IDs.
    const std::vector<std::uint32_t> expectedIds{10u, 20u};
    for (const std::string& ref : {
             std::string("leaf.stx"),
             std::string("file;LEAF.STX"),
             std::string("other/leaf.stx"),
             std::string("file;C:\\Art\\leaf.stx")}) {
        const auto amb = index.resolve(ref);
        require(!amb.resolved() && amb.status == MaterialResolutionStatus::AmbiguousBasename &&
                    amb.confidence == MaterialMatchConfidence::None &&
                    amb.candidateCount == 2u && amb.ambiguousCandidateIds == expectedIds,
                "ambiguous basename rejected");
    }

    MaterialResolveOptions withExt{};
    withExt.allowUniqueBasename = true;
    withExt.allowUnqualifiedStxExtension = true;
    const auto ambUnqual = index.resolve("leaf", withExt);
    require(!ambUnqual.resolved() &&
                ambUnqual.status == MaterialResolutionStatus::AmbiguousBasename &&
                ambUnqual.ambiguousCandidateIds == expectedIds,
            "unqualified .stx rejects ambiguous basename");

    // Unique basename in another folder still resolves.
    const auto rock = index.resolve("file;C:\\Temp\\ROCK.STX");
    require(rock.resolved() && rock.confidence == MaterialMatchConfidence::UniqueBasename &&
                rock.textureId == 30u,
            "unique basename rock resolves");

    // Root label plus folder label with same basename.
    MaterialIndex mixed;
    mixed.add(1u, "leaf.stx");
    mixed.add(2u, "foliage/leaf.stx");

    const auto rootExact = mixed.resolve("leaf.stx");
    require(rootExact.resolved() && rootExact.confidence == MaterialMatchConfidence::ExactLabel &&
                rootExact.textureId == 1u,
            "root exact match succeeds");
    const auto folderExact = mixed.resolve("foliage/leaf.stx");
    require(folderExact.resolved() && folderExact.confidence == MaterialMatchConfidence::ExactLabel &&
                folderExact.textureId == 2u,
            "folder exact match succeeds");
    const auto otherAmb = mixed.resolve("other/leaf.stx");
    require(!otherAmb.resolved() &&
                otherAmb.status == MaterialResolutionStatus::AmbiguousBasename &&
                otherAmb.ambiguousCandidateIds == (std::vector<std::uint32_t>{1u, 2u}),
            "other folder ambiguous against root + folder");
    const auto unqualAmb = mixed.resolve("leaf", withExt);
    require(!unqualAmb.resolved() &&
                unqualAmb.status == MaterialResolutionStatus::AmbiguousBasename &&
                unqualAmb.ambiguousCandidateIds == (std::vector<std::uint32_t>{1u, 2u}),
            "unqualified leaf refuses to guess between root and folder");
}

void testDuplicatedExactLabels() {
    MaterialIndex index;
    index.add(200u, "DUP.STX");
    index.add(100u, "dup.stx");
    index.add(400u, "A\\SAME.STX");
    index.add(300u, "a/same.stx");

    require(index.size() == 4u && index.distinctExactLabelCount() == 2u &&
                index.distinctBasenameCount() == 2u && index.duplicateExactLabelCount() == 2u &&
                index.ambiguousBasenameCount() == 2u,
            "duplicated exact counts");

    // Duplicate opaque ID rejected.
    expectRejected([&] { index.add(100u, "unique.stx"); }, "duplicate texture ID");

    const std::vector<std::uint32_t> dupIds{100u, 200u};
    const std::vector<std::uint32_t> sameIds{300u, 400u};

    const auto flatDup = index.resolve("file;dup.stx");
    require(!flatDup.resolved() &&
                flatDup.status == MaterialResolutionStatus::AmbiguousExactLabel &&
                flatDup.candidateCount == 2u && flatDup.ambiguousCandidateIds == dupIds,
            "flat duplicated exact label rejected");

    const auto scopedFromFlat = index.resolve("file;C:\\Art\\dup.stx");
    require(!scopedFromFlat.resolved() &&
                scopedFromFlat.status == MaterialResolutionStatus::AmbiguousBasename &&
                scopedFromFlat.candidateCount == 2u &&
                scopedFromFlat.ambiguousCandidateIds == dupIds,
            "scoped query against duplicated flat label reports AmbiguousBasename");

    MaterialResolveOptions withExt{};
    withExt.allowUniqueBasename = true;
    withExt.allowUnqualifiedStxExtension = true;
    const auto unqualDup = index.resolve("dup", withExt);
    require(!unqualDup.resolved() &&
                unqualDup.status == MaterialResolutionStatus::AmbiguousExactLabel &&
                unqualDup.ambiguousCandidateIds == dupIds,
            "unqualified .stx against duplicated flat label rejected");

    const auto scopedDup = index.resolve("a/same.stx");
    require(!scopedDup.resolved() &&
                scopedDup.status == MaterialResolutionStatus::AmbiguousExactLabel &&
                scopedDup.ambiguousCandidateIds == sameIds,
            "scoped duplicated exact label rejected");

    const auto bareSame = index.resolve("same.stx");
    require(!bareSame.resolved() &&
                bareSame.status == MaterialResolutionStatus::AmbiguousBasename &&
                bareSame.ambiguousCandidateIds == sameIds,
            "bare query against duplicated scoped label rejected");
}

void testInvalidNamesAndSchemes() {
    MaterialIndex index;
    index.add(1u, "leaf.stx");

    // Empty and none forms.
    for (const std::string& ref : {
             std::string(""),
             std::string("   "),
             std::string("none"),
             std::string("NONE"),
             std::string("None"),
             std::string("file;"),
             std::string("FILE;none"),
             std::string("file;   ")}) {
        const auto r = index.resolve(ref);
        require(!r.resolved() && r.status == MaterialResolutionStatus::EmptyOrNone,
                "empty or none rejected");
    }

    // Embedded NULs.
    for (const std::string& ref : {
             std::string("\0", 1u),
             std::string("leaf\0.stx", 9u),
             std::string("file;leaf\0.stx", 14u)}) {
        const auto r = index.resolve(ref);
        require(!r.resolved() && r.status == MaterialResolutionStatus::EmbeddedNul,
                "embedded NUL rejected");
    }

    // Traversal segments.
    for (const std::string& ref : {
             std::string("."),
             std::string(".."),
             std::string("./leaf.stx"),
             std::string("../leaf.stx"),
             std::string("a/./leaf.stx"),
             std::string("a/../leaf.stx"),
             std::string("a\\..\\leaf.stx"),
             std::string("a/.."),
             std::string("file;../leaf.stx"),
             std::string("file;C:\\Art\\..\\leaf.stx")}) {
        const auto r = index.resolve(ref);
        require(!r.resolved() && r.status == MaterialResolutionStatus::TraversalSegment,
                "traversal segment rejected");
    }

    // Unsupported schemes recorded gracefully.
    struct SchemeCase {
        std::string ref;
        std::string expectedScheme;
    };
    const std::vector<SchemeCase> schemeCases{
        {"color;255,0,0", "color"},
        {"PROC;water", "proc"},
        {"http://example.com/leaf.stx", "http"},
        {"file://C:/leaf.stx", "file"},
        {"mem:leaf.stx", "mem"},
        {"file:leaf.stx", "file"},
        {"file;color;128,128,128", "color"},
        {"file;http://example.com/leaf.stx", "http"},
        {"file;file;leaf.stx", "file"},
    };
    for (const auto& sc : schemeCases) {
        const auto r = index.resolve(sc.ref);
        require(!r.resolved() && r.status == MaterialResolutionStatus::UnsupportedScheme &&
                    r.scheme == sc.expectedScheme,
                "unsupported scheme recorded");
    }

    // Invalid paths.
    for (const std::string& ref : {
             std::string(";leaf.stx"),
             std::string(":leaf.stx"),
             std::string("c:leaf.stx"),
             std::string("c:"),
             std::string("c:/"),
             std::string("/"),
             std::string("file;/"),
             std::string("dir/"),
             std::string("dir\\"),
             std::string("leaf\n.stx"),
             std::string("dir/a:b.stx")}) {
        const auto r = index.resolve(ref);
        require(!r.resolved() && r.status == MaterialResolutionStatus::InvalidPath,
                "invalid path rejected");
    }

    // Catalog registration rejects invalid labels.
    std::uint32_t nextId = 100u;
    for (const std::string& badLabel : {
             std::string(""),
             std::string("   "),
             std::string("none"),
             std::string("NONE"),
             std::string("leaf\0.stx", 9u),
             std::string("../leaf.stx"),
             std::string("./leaf.stx"),
             std::string("a/../leaf.stx"),
             std::string("file;leaf.stx"),
             std::string("color;1,2,3"),
             std::string("http://host/leaf.stx"),
             std::string("/leaf.stx"),
             std::string("\\leaf.stx"),
             std::string("C:/leaf.stx"),
             std::string("dir/"),
             std::string("leaf\n.stx"),
             std::string("dir/a:b.stx")}) {
        expectRejected([&] { index.add(nextId++, badLabel); }, "invalid catalog label");
    }
    require(index.size() == 1u, "rejected catalog additions must not mutate index");
}

void testMaterialIndexAlignmentAndMissingStates() {
    MaterialIndex index;
    index.add(10u, "foliage/leaf.stx");
    index.add(20u, "ground/leaf.stx");
    index.add(30u, "props/rock.stx");
    index.add(40u, "bark.stx");

    const std::vector<std::string> refs{
        "foliage/leaf.stx",      // 0: ExactLabel -> 10
        "missing.stx",           // 1: NotFound
        "file;C:\\Art\\rock.stx",// 2: UniqueBasename -> 30
        "file;leaf.stx",         // 3: AmbiguousBasename -> {10, 20}
        "../bad.stx",            // 4: TraversalSegment
        "bark",                  // 5: UnqualifiedStxExtension -> 40
        "none",                  // 6: EmptyOrNone
        "color;1,2,3",           // 7: UnsupportedScheme
    };

    // A. No caller DrawState selected -> all bindings omitted, resolution report intact.
    {
        MaterialResolveOptions opts{};
        opts.allowUniqueBasename = true;
        opts.allowUnqualifiedStxExtension = true;
        const auto report = index.resolveAll(refs, opts);
        verifyReportConsistency(index, refs, report, opts, false);
        require(report.counts.resolved == 3u && report.counts.bound == 0u &&
                    report.counts.omittedMissingState == 3u,
                "missing state omits all bindings");
        require(report.counts.exactMatches == 1u && report.counts.uniqueBasenameMatches == 1u &&
                    report.counts.unqualifiedStxMatches == 1u,
                "confidence breakdown");
        require(report.counts.notFound == 1u && report.counts.ambiguousBasename == 1u &&
                    report.counts.traversalSegment == 1u && report.counts.emptyOrNone == 1u &&
                    report.counts.unsupportedScheme == 1u,
                "unresolved reason breakdown");
    }

    DrawState stateA{};
    stateA.addressU = AddressMode::Clamp;
    stateA.addressV = AddressMode::Wrap;
    stateA.filter = FilterMode::Point;
    stateA.alpha = AlphaMode::AlphaTest;
    stateA.alphaReference = 0.25f;
    stateA.depth = DepthMode::ReadOnly;
    stateA.cull = CullMode::Back;
    stateA.frontCounterClockwise = true;
    stateA.colorOrder = ColorChannelOrder::Bgr;
    stateA.vertexColor = VertexColorMode::ModulateRgba;

    DrawState stateB{};
    stateB.addressU = AddressMode::Wrap;
    stateB.addressV = AddressMode::Clamp;
    stateB.filter = FilterMode::Linear;
    stateB.alpha = AlphaMode::AlphaBlend;
    stateB.alphaReference = 0.75f;
    stateB.depth = DepthMode::Disabled;
    stateB.cull = CullMode::Front;
    stateB.colorOrder = ColorChannelOrder::Rgb;
    stateB.vertexColor = VertexColorMode::AlphaOnly;

    // B. Uniform caller-selected DrawState.
    {
        MaterialResolveOptions opts{};
        opts.allowUniqueBasename = true;
        opts.allowUnqualifiedStxExtension = true;
        opts.defaultState = stateA;
        const auto report = index.resolveAll(refs, opts);
        verifyReportConsistency(index, refs, report, opts, false);
        require(report.counts.bound == 3u && report.counts.omittedMissingState == 0u,
                "uniform state binds all resolved");
        require(report.bindings[0].has_value() && report.bindings[0]->texture.id == 10u,
                "index 0 aligned");
        require(!report.bindings[1].has_value(), "index 1 unbound");
        require(report.bindings[2].has_value() && report.bindings[2]->texture.id == 30u,
                "index 2 aligned");
        require(!report.bindings[3].has_value(), "index 3 ambiguous unbound");
        require(!report.bindings[4].has_value(), "index 4 invalid unbound");
        require(report.bindings[5].has_value() && report.bindings[5]->texture.id == 40u,
                "index 5 aligned");
        require(!report.bindings[6].has_value() && !report.bindings[7].has_value(),
                "indices 6 and 7 unbound");
    }

    // C. Partial per-material states with no defaultState -> resolved index 2 omitted.
    {
        MaterialResolveOptions opts{};
        opts.allowUniqueBasename = true;
        opts.allowUnqualifiedStxExtension = true;
        opts.perMaterialStates.resize(refs.size());
        opts.perMaterialStates[0] = stateA;
        opts.perMaterialStates[5] = stateB;
        const auto report = index.resolveAll(refs, opts);
        verifyReportConsistency(index, refs, report, opts, false);
        require(report.counts.resolved == 3u && report.counts.bound == 2u &&
                    report.counts.omittedMissingState == 1u,
                "partial per-material missing state count");
        require(report.bindings[0].has_value() && sameDrawState(report.bindings[0]->state, stateA),
                "index 0 stateA");
        require(!report.bindings[2].has_value() && report.entries[2].resolved() &&
                    report.entries[2].missingDrawState,
                "index 2 omitted for missing state");
        require(report.bindings[5].has_value() && sameDrawState(report.bindings[5]->state, stateB),
                "index 5 stateB");
    }

    // D. perMaterialStates overriding defaultState.
    {
        MaterialResolveOptions opts{};
        opts.allowUniqueBasename = true;
        opts.allowUnqualifiedStxExtension = true;
        opts.defaultState = stateA;
        opts.perMaterialStates.resize(refs.size());
        opts.perMaterialStates[5] = stateB;
        const auto report = index.resolveAll(refs, opts);
        verifyReportConsistency(index, refs, report, opts, false);
        require(sameDrawState(report.bindings[0]->state, stateA) &&
                    sameDrawState(report.bindings[2]->state, stateA) &&
                    sameDrawState(report.bindings[5]->state, stateB),
                "per-material state override");
    }

    // E. Validation errors: wrong perMaterialStates length and invalid DrawStates.
    {
        MaterialResolveOptions badSize{};
        badSize.perMaterialStates = {stateA, stateB};
        expectRejected([&] { (void)index.resolveAll(refs, badSize); },
                       "perMaterialStates length mismatch");

        DrawState badState{};
        badState.alphaReference = std::numeric_limits<float>::quiet_NaN();
        MaterialResolveOptions badDefault{};
        badDefault.defaultState = badState;
        expectRejected([&] { (void)index.resolveAll(refs, badDefault); }, "NaN defaultState");

        MaterialResolveOptions badUnresolvedSlot{};
        badUnresolvedSlot.perMaterialStates.resize(refs.size());
        badUnresolvedSlot.perMaterialStates[1] = badState; // slot 1 is NotFound
        expectRejected([&] { (void)index.resolveAll(refs, badUnresolvedSlot); },
                       "invalid perMaterialStates on unresolved slot");

        const std::vector<std::string> emptyRefs;
        expectRejected([&] { (void)index.resolveAll(emptyRefs, badDefault); },
                       "invalid defaultState on empty reference list");
        MaterialResolveOptions emptyMismatch{};
        emptyMismatch.perMaterialStates = {stateA};
        expectRejected([&] { (void)index.resolveAll(emptyRefs, emptyMismatch); },
                       "non-empty perMaterialStates on empty reference list");

        MaterialResolveOptions validEmpty{};
        validEmpty.defaultState = stateA;
        const auto emptyReport = index.resolveAll(emptyRefs, validEmpty);
        verifyReportConsistency(index, emptyRefs, emptyReport, validEmpty, false);
    }
}

void runSyntheticTests() {
    testPathNormalizationAndConfidenceClasses();
    testAmbiguousBasenamesAndExactScopedMatches();
    testDuplicatedExactLabels();
    testInvalidNamesAndSchemes();
    testMaterialIndexAlignmentAndMissingStates();
}

fs::path stripTrailingSeparators(fs::path p) {
    auto s = p.native();
    const auto slash = static_cast<fs::path::value_type>('/');
    const auto colon = static_cast<fs::path::value_type>(':');
    while (s.size() > 1u && (s.back() == fs::path::preferred_separator || s.back() == slash)) {
        if (s.size() == 3u && s[1] == colon) {
            break;
        }
        s.pop_back();
    }
    return fs::path(s);
}

std::vector<fs::path> enumerateFlatFiles(const fs::path& rawRoot,
                                         std::string_view expectedExtLower,
                                         bool rejectOtherFiles) {
    const fs::path root = stripTrailingSeparators(rawRoot);
    const auto rootStatus = fs::symlink_status(root);
    require(!fs::is_symlink(rootStatus), "corpus root symlink rejected");
    require(fs::is_directory(rootStatus), "corpus root is not a directory");

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto status = fs::symlink_status(entry.path());
        require(!fs::is_symlink(status), "corpus symlink entry rejected");
        if (!fs::is_regular_file(status)) {
            if (rejectOtherFiles) {
                require(false, "corpus non-regular entry rejected");
            }
            continue;
        }
        const std::string ext = lowerAscii(entry.path().extension().string());
        if (ext != expectedExtLower) {
            if (rejectOtherFiles) {
                require(false, "corpus unexpected file extension rejected");
            }
            continue;
        }
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string stripOrdinalPrefixStrict(const fs::path& file) {
    const std::string name = file.filename().string();
    // Strict format: dddd-original.stx (4 ASCII digits + hyphen + stem + .stx).
    require(name.size() >= 10u, "STX filename shorter than dddd-x.stx");
    for (std::size_t i = 0u; i < 4u; ++i) {
        require(isAsciiDigit(name[i]), "STX filename missing 4-digit ordinal prefix");
    }
    require(name[4] == '-', "STX filename missing hyphen after 4-digit ordinal");
    const std::string stripped = name.substr(5u);
    require(stripped.size() > 4u && lowerAscii(stripped.substr(stripped.size() - 4u)) == ".stx",
            "STX stripped label must end with .stx and non-empty stem");
    return stripped;
}

void printCountsLine(const char* prefix, std::size_t files, const MaterialReportCounts& c) {
    std::cout << prefix
              << " files=" << files
              << " refs=" << c.total
              << " resolved=" << c.resolved
              << " bound=" << c.bound
              << " omitted_missing_state=" << c.omittedMissingState
              << " exact=" << c.exactMatches
              << " unique_basename=" << c.uniqueBasenameMatches
              << " unqualified_stx=" << c.unqualifiedStxMatches
              << " empty_none=" << c.emptyOrNone
              << " embedded_nul=" << c.embeddedNul
              << " traversal=" << c.traversalSegment
              << " unsupported_scheme=" << c.unsupportedScheme
              << " invalid_path=" << c.invalidPath
              << " ambig_exact=" << c.ambiguousExactLabel
              << " ambig_basename=" << c.ambiguousBasename
              << " not_found=" << c.notFound;
}

void runCorpusTest(const fs::path& modelRoot,
                   const fs::path& zoneRoot,
                   const fs::path& textureRoot) {
    const auto textureFiles = enumerateFlatFiles(textureRoot, ".stx", true);
    require(textureFiles.size() == 307u, "expected exactly 307 private STX files");

    MaterialIndex index;
    // Assign distinct opaque IDs independent of the filename's 4-digit ordinal.
    constexpr std::uint32_t kOpaqueIdBase = 100000u;
    for (std::size_t i = 0u; i < textureFiles.size(); ++i) {
        const std::string label = stripOrdinalPrefixStrict(textureFiles[i]);
        index.add(kOpaqueIdBase + static_cast<std::uint32_t>(i), label);
    }

    require(index.size() == 307u, "texture index size mismatch");
    require(index.distinctBasenameCount() == 303u,
            "expected exactly 303 distinct case-insensitive basenames");
    require(index.distinctExactLabelCount() == 303u,
            "expected exactly 303 distinct exact flat labels");
    const std::size_t dupExact = index.duplicateExactLabelCount();
    const std::size_t ambigBasenames = index.ambiguousBasenameCount();
    require(dupExact > 0u && dupExact == ambigBasenames,
            "flat corpus duplicate exact and ambiguous basename counts must match and be nonzero");

    // Verify every ambiguous basename rejects both bare and scoped lookup without aliasing.
    std::size_t ambiguousAssetEntries = 0u;
    for (const auto& asset : index.assets()) {
        if (index.basenameCandidateCount(asset.basename) > 1u) {
            ++ambiguousAssetEntries;
            const auto bareRes = index.resolve(asset.basename);
            require(!bareRes.resolved() &&
                        bareRes.status == MaterialResolutionStatus::AmbiguousExactLabel &&
                        bareRes.candidateCount >= 2u,
                    "ambiguous flat corpus basename must not resolve bare");
            const auto scopedRes = index.resolve("probe/" + asset.basename);
            require(!scopedRes.resolved() &&
                        scopedRes.status == MaterialResolutionStatus::AmbiguousBasename &&
                        scopedRes.candidateCount >= 2u,
                    "ambiguous flat corpus basename must not resolve scoped");
        }
    }
    require(ambiguousAssetEntries >= 5u, "expected at least 5 colliding entries across 307 vs 303");

    DrawState modelState{};
    modelState.addressU = AddressMode::Wrap;
    modelState.addressV = AddressMode::Wrap;
    modelState.filter = FilterMode::Linear;
    modelState.alpha = AlphaMode::Opaque;

    DrawState zoneState{};
    zoneState.addressU = AddressMode::Wrap;
    zoneState.addressV = AddressMode::Wrap;
    zoneState.filter = FilterMode::Linear;
    zoneState.alpha = AlphaMode::Opaque;
    zoneState.vertexColor = VertexColorMode::ModulateRgb;

    // Models corpus (113 SSM files).
    const auto modelFiles = enumerateFlatFiles(modelRoot, ".ssm", false);
    require(modelFiles.size() == 113u, "expected exactly 113 SSM files in PREY_MODEL_ROOT");

    MaterialResolveOptions modelOpts{};
    modelOpts.allowUniqueBasename = true;
    modelOpts.allowUnqualifiedStxExtension = false;
    modelOpts.defaultState = modelState;

    MaterialResolveOptions modelNoStateOpts = modelOpts;
    modelNoStateOpts.defaultState = std::nullopt;

    MaterialResolveOptions modelWithExtOpts = modelOpts;
    modelWithExtOpts.allowUnqualifiedStxExtension = true;

    MaterialReportCounts modelTotals{};
    MaterialReportCounts modelWithExtTotals{};
    std::size_t modelGroupSkinRefs = 0u;
    std::size_t modelGroupSkinBound = 0u;
    std::size_t modelGroupSkinUnbound = 0u;
    std::size_t modelsWithUnresolved = 0u;

    for (const auto& file : modelFiles) {
        Reader reader(file);
        const Model model(reader);

        const auto report = pp::resolveModelMaterials(index, model, modelOpts);
        verifyReportConsistency(index, model.textures, report, modelOpts, true);
        addCounts(modelTotals, report.counts);
        if (report.counts.resolved < report.counts.total) {
            ++modelsWithUnresolved;
        }

        const auto noStateReport = pp::resolveModelMaterials(index, model, modelNoStateOpts);
        verifyReportConsistency(index, model.textures, noStateReport, modelNoStateOpts, true);
        require(noStateReport.counts.resolved == report.counts.resolved &&
                    noStateReport.counts.bound == 0u &&
                    noStateReport.counts.omittedMissingState == report.counts.resolved,
                "model no-state consistency mismatch");

        const auto withExtReport = pp::resolveModelMaterials(index, model, modelWithExtOpts);
        verifyReportConsistency(index, model.textures, withExtReport, modelWithExtOpts, true);
        require(withExtReport.counts.resolved >= report.counts.resolved,
                "model with-ext resolved count must be >= without-ext");
        addCounts(modelWithExtTotals, withExtReport.counts);

        for (const auto& group : model.groupskins) {
            for (const auto& skin : group) {
                require(skin.first < report.bindings.size(), "model groupskin material out of range");
                ++modelGroupSkinRefs;
                if (report.bindings[skin.first].has_value()) {
                    ++modelGroupSkinBound;
                } else {
                    ++modelGroupSkinUnbound;
                }
            }
        }
    }

    // Zones corpus (3 ZON files).
    const auto zoneFiles = enumerateFlatFiles(zoneRoot, ".zon", false);
    require(zoneFiles.size() == 3u, "expected exactly 3 ZON files in PREY_ZONE_ROOT");

    MaterialResolveOptions zoneOpts{};
    zoneOpts.allowUniqueBasename = true;
    zoneOpts.allowUnqualifiedStxExtension = true;
    zoneOpts.defaultState = zoneState;

    MaterialResolveOptions zoneNoStateOpts = zoneOpts;
    zoneNoStateOpts.defaultState = std::nullopt;

    MaterialResolveOptions zoneNoExtOpts = zoneOpts;
    zoneNoExtOpts.allowUnqualifiedStxExtension = false;

    MaterialReportCounts zoneTotals{};
    MaterialReportCounts zoneNoExtTotals{};
    std::size_t zoneLayerRefs = 0u;
    std::size_t zoneLayerBound = 0u;
    std::size_t zoneLayerUnbound = 0u;
    std::size_t zonesWithUnresolved = 0u;

    for (const auto& file : zoneFiles) {
        Reader reader(file);
        const ZoneMap map(reader);

        const auto report = pp::resolveZoneMaterials(index, map, zoneOpts);
        verifyReportConsistency(index, map.textures, report, zoneOpts, true);
        addCounts(zoneTotals, report.counts);
        if (report.counts.resolved < report.counts.total) {
            ++zonesWithUnresolved;
        }

        const auto noStateReport = pp::resolveZoneMaterials(index, map, zoneNoStateOpts);
        verifyReportConsistency(index, map.textures, noStateReport, zoneNoStateOpts, true);
        require(noStateReport.counts.resolved == report.counts.resolved &&
                    noStateReport.counts.bound == 0u &&
                    noStateReport.counts.omittedMissingState == report.counts.resolved,
                "zone no-state consistency mismatch");

        const auto noExtReport = pp::resolveZoneMaterials(index, map, zoneNoExtOpts);
        verifyReportConsistency(index, map.textures, noExtReport, zoneNoExtOpts, true);
        require(noExtReport.counts.unqualifiedStxMatches == 0u &&
                    report.counts.resolved >= noExtReport.counts.resolved,
                "zone ext option consistency mismatch");
        addCounts(zoneNoExtTotals, noExtReport.counts);

        for (const auto& face : map.triangles) {
            for (unsigned texId : face.layers) {
                require(texId < report.bindings.size(), "zone layer texture out of range");
                ++zoneLayerRefs;
                if (report.bindings[texId].has_value()) {
                    ++zoneLayerBound;
                } else {
                    ++zoneLayerUnbound;
                }
            }
        }
    }

    // Print numeric aggregates only; never print filenames, labels, or raw bytes.
    std::cout << "materials_corpus textures=" << index.size()
              << " distinct_exact=" << index.distinctExactLabelCount()
              << " distinct_basenames=" << index.distinctBasenameCount()
              << " dup_exact=" << dupExact
              << " ambig_basenames=" << ambigBasenames
              << " ambig_entries=" << ambiguousAssetEntries << '\n';

    printCountsLine("models", modelFiles.size(), modelTotals);
    std::cout << " models_with_unresolved=" << modelsWithUnresolved
              << " groupskin_refs=" << modelGroupSkinRefs
              << " groupskin_bound=" << modelGroupSkinBound
              << " groupskin_unbound=" << modelGroupSkinUnbound << '\n';

    printCountsLine("models_with_stx_ext", modelFiles.size(), modelWithExtTotals);
    std::cout << '\n';

    printCountsLine("zones", zoneFiles.size(), zoneTotals);
    std::cout << " zones_with_unresolved=" << zonesWithUnresolved
              << " layer_refs=" << zoneLayerRefs
              << " layer_bound=" << zoneLayerBound
              << " layer_unbound=" << zoneLayerUnbound << '\n';

    printCountsLine("zones_no_stx_ext", zoneFiles.size(), zoneNoExtTotals);
    std::cout << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            return 0;
        }
        if (argc == 4) {
            runCorpusTest(fs::path(argv[1]), fs::path(argv[2]), fs::path(argv[3]));
            return 0;
        }
        throw std::runtime_error(
            "usage: PreyMaterialTests [model_root zone_root texture_root]");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
