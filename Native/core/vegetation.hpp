#pragma once

#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/zone.hpp"
#include "core/zone_placements.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pp {

// Verified Primal Prey 1.0.0.1 constants for Section 12/13 vegetation scatter
// (00532678, 005327A8, 004F6B80..004F7645, 004FD519..004FD81A) and Section 5
// actor tails (00531C14..00531F63, 0047823A, 00478666).
constexpr float kVegetationWorldScale = 16.0f;                 // 005C2A18 ([SD3D6Parser+0xA4])
constexpr double kVegetationHalfPi = 1.570795;                 // 005C5168
constexpr double kVegetationDegToRad = 0.0174532777778;        // 005C5160
constexpr float kVegetationHundredthF = 0.009999999776482582f; // 005C5170 (0x3C23D70A)
constexpr double kVegetationInv255 = 1.0 / 255.0;              // 005C50A0
constexpr std::uint8_t kZoneActorStaticPropFlag = 0x80u;       // actor+0x22 bit 7 (cleared at 4785BC/478C70)
constexpr std::uint8_t kZoneActorPlayerStartFlag = 0x01u;      // actor+0x22 on PlayerStart

// Exact VC6 MSVCRT.dll srand/rand LCG used by Parser_PopulatePlacements_240 (004F6CE9 / 004F6D5E).
struct MsvcrtLcg {
    std::uint32_t state = 1u;

    void srand(std::uint32_t seed) noexcept {
        state = seed;
    }

    std::int32_t rand() noexcept {
        state = state * 214013u + 2531011u;
        return static_cast<std::int32_t>((state >> 16u) & 0x7FFFu);
    }
};

// Decoded Section 12 placement name entry (00532678..005327A7).
// Table 0 (combinedId < placementNames[0].size()) holds direct billboard sprites
// (e.g. "SeasonalModels-seaweed01--24-0" -> kind-24 .stx).
// Table 1 (combinedId >= placementNames[0].size()) holds 3D .ssm vegetation/prop models
// (e.g. "models\\trees\\Models\\conifer.SSM").
struct VegetationModelLink {
    std::uint16_t combinedId = 0u;
    std::uint8_t tableIndex = 0u;
    std::string rawName;
    std::string ssmBasename; // Safe lowercased ".ssm" basename for direct .ssm entries; empty otherwise.
    std::string kind;        // "billboard" for table 0; "tree" or "prop" for table 1.
    bool isDirectBillboard = false;
};

struct VegetationPoint2D {
    float x = 0.f;
    float z = 0.f;
};

// Complete on-disk Section 13 placement region definition decoded from ZonLoad_Sec13_Placements
// (005327A8..00532AE6) and verified against Parser_PopulatePlacements_240 (004F6B80..004F7645).
struct VegetationRegionDef {
    std::size_t index = 0u;
    std::size_t offset = 0u;
    std::uint16_t requests = 0u;                 // def +0  (struct +0x04)
    std::uint32_t seed = 0u;                     // def +2  (struct +0x08 -> MSVCRT!srand)
    std::uint8_t sideMode = 0u;                  // def +6  (struct +0x0C: 0=both, 1=-pi/2, 2=+pi/2)
    std::array<std::uint8_t, 5> minScaleByte{};  // def +7  (struct +0x0D..+0x11)
    std::array<std::uint8_t, 5> maxScaleByte{};  // def +12 (struct +0x12..+0x16)
    std::array<std::uint16_t, 5> primaryChoice{};  // def +17 (struct +0x18..+0x21)
    std::array<std::uint16_t, 5> fallbackChoice{}; // def +27 (struct +0x22..+0x2B)
    std::array<float, 5> minYawRad{};            // def +37 (struct +0x2C..+0x3F)
    std::array<float, 5> maxYawRad{};            // def +57 (struct +0x40..+0x53)
    float maxOffsetDist = 0.f;                   // def +77 (struct +0x54)
    std::uint8_t angleJitterDeg = 0u;            // def +81 (struct +0x58)
    float minSpacingHalf = 0.f;                  // def +82 (struct +0x5C; min distance = 2 * minSpacingHalf)
    float falloffStartPct = 0.f;                 // def +86 (struct +0x60)
    float falloffPullPct = 0.f;                  // def +90 (struct +0x64)
    std::uint8_t closedLoop = 0u;                // def +94 (struct +0x68)
    std::vector<VegetationPoint2D> points;       // def +95 u16 count + def +97 (8 * count bytes)
};

// Decoded 29-byte Section 5 actor tail (ZonLoad_Sec05_Actors 00531DB5..00531F36).
// Only tail29[0..3] (actor+0x1C) is stored by the loader as uniform scale (consumed by
// SEggs SetScale at 00478586..00478590 and static prop instantiation at 004F85C8 -> obj+0x48;
// ignored by TrophyRoom 00478666 for mounted gallery trophies); tail29[4..11] are skipped
// at 00531DDE..00531E09.
// 3ds Max / zone exporter matrix-to-TRS scale decomposition on Z-rotated unit-scale actors
// can emit 0x3F7FFFFF (1.0f - 1 ULP = 0.99999994f) in tail29[0..7] while tail29[8..11] stays
// exact 0x3F800000 (1.0f) (observed on 6 rotated dinosaur trophies in trophy_gallery.ZON:
// A04, A05, A07, A08, A09, A14). decodeZoneActorTails preserves the exact on-disk tail29[0..3]
// value in rawScale / rawScaleBits and canonicalizes scale to exact 1.0f only when all three
// tail29[0..11] axes lie within +/-1 ULP of 1.0f, leaving all real non-unit scales intact.
struct ZoneActorTail {
    std::size_t actorIndex = 0u;
    float scale = 1.f;                             // canonicalized tail29[0..3] -> actor+0x1C
    std::array<float, 2> skippedScales{1.f, 1.f};  // raw tail29[4..11] -> skipped by loader
    std::uint8_t flagsByte = 0u;                   // tail29[12]    -> actor+0x22
    std::uint16_t word20 = 0u;                     // tail29[13..14]-> actor+0x20 (low u16 of u32)
    std::uint32_t dword24 = 0u;                    // tail29[17..20]-> actor+0x24
    std::uint32_t dword28 = 0u;                    // tail29[21..24]-> actor+0x28
    std::uint32_t dword2C = 0u;                    // tail29[25..28]-> actor+0x2C
    float rawScale = 1.f;                          // exact on-disk tail29[0..3] float
    std::uint32_t rawScaleBits = 0x3F800000u;      // exact on-disk IEEE-754 bits of tail29[0..3]
};

// Resolved Dino.cat SCatalogItem(kind=19) -> SModelFrame -> kind-22 SFileFinder -> .ssm link.
// authoredPath is metadata only and must never be opened directly on disk.
struct CatalogSsmLink {
    CatalogId itemId = 0u;
    CatalogId fileFinderId = 0u;
    std::string catalogKey;
    std::string authoredPath;
    std::string ssmBasename;
};

// Explicit Y-height resolution policy for Section 13 vegetation instances.
// SD3D6Parser::vtbl+0x1D4 (004E6C50, clipToWater==true) and vtbl+0x1E4 (004E84A0,
// QuerySurface when clipToWater==false) are not yet disassembled; keep ZeroUnresolved
// as the default so unverified terrain/water surface selection is never silently assumed.
enum class VegetationHeightPolicy : std::uint8_t {
    ZeroUnresolved = 0,      // Leaves placement.y = 0.0f and hasResolvedY = false.
    TerrainCode07Lowest = 1, // Explicit heuristic: lowest code==0x07 crossing (or lowest crossing).
    TerrainCode07Highest = 2,// Explicit heuristic: highest code==0x07 crossing (or highest crossing).
    TerrainCode07OrWater = 3,// Explicit heuristic: max(code==0x07, code==0x43) when clipToWater, else code==0x07.
};

struct VegetationScatterOptions {
    // Table 0 entries (e.g. SeasonalModels-seaweed01/02--24-0) are 2D billboard sprites, not .ssm meshes.
    bool includeDirectBillboards = false;
    // When false (default), ZonePlacement::model preserves the exact lossless Section 12 string.
    // When true, 3D .ssm entries emit their safe lowercased .ssm basename (e.g. "conifer.ssm").
    bool useSsmBasenameAsModel = false;
    // Explicit vertical placement rule; defaults to ZeroUnresolved pending 004E6C50/004E84A0 trace.
    VegetationHeightPolicy heightPolicy = VegetationHeightPolicy::ZeroUnresolved;
    // Multiplier applied on top of verified normalizedScale = scaleByte / 255.0 (4FD5D4..4FD5E9).
    // Defaults to 1.0f pending 004FDCB8..004FDDF2 disassembly of 3D tree .ssm unit scale.
    float modelUnitScale = 1.f;
    // Optional per-model ClipToWater flags keyed by lowercased .ssm basename (e.g. "coral_red.ssm").
    // Populate with ssmClipsToWater(); absent entries default to true (matching 004F7197).
    std::unordered_map<std::string, bool> clipToWaterByLowerBasename;
    // Optional custom height query (raw map X, raw map Z, clipToWater) -> raw map Y.
    // When set, overrides heightPolicy.
    std::function<std::optional<float>(float, float, bool)> customHeightQuery;
};

struct VegetationInstance {
    ZonePlacement placement{};
    std::size_t defIndex = 0u;
    std::size_t acceptedIndex = 0u;
    std::uint8_t slot = 0u;
    std::uint16_t primaryId = 0u;
    std::uint16_t fallbackId = 0u;
    std::uint8_t scaleByte = 0u;
    float normalizedScale = 0.f; // scaleByte * (1.0 / 255.0) from 4FD5D4..4FD5E9
    std::int32_t cellX = 0;
    std::int32_t cellZ = 0;
    std::uint32_t densityCounter = 0u; // instance+0x00 (4F7470..4F74A3), mod 4 checked at 4FD67B..4FD6AC
    bool isDirectBillboard = false;
    bool clipToWater = true;
    bool hasResolvedY = false;
    std::string ssmBasename;
};

struct VegetationScatterResult {
    std::vector<VegetationModelLink> links;
    std::vector<VegetationRegionDef> defs;
    std::vector<VegetationInstance> instances;
    std::size_t totalRequests = 0u;
    std::size_t totalAccepted2D = 0u;
    std::size_t skippedOutOfBounds = 0u;
    std::size_t skippedDirectBillboards = 0u;
    std::size_t emittedObjects = 0u;
    std::size_t emittedBillboards = 0u;
};

namespace detail {
namespace vegetation {

inline bool isAsciiControl(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return u < 0x20u || u == 0x7Fu;
}

inline bool isSafeText(std::string_view s) noexcept {
    if (s.find('\0') != std::string_view::npos) {
        return false;
    }
    for (char ch : s) {
        if (isAsciiControl(ch)) {
            return false;
        }
    }
    return true;
}

inline std::string toLowerAscii(std::string_view s) {
    return zone_placements::toLowerAscii(s);
}

inline bool endsWithAscii(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.substr(s.size() - suffix.size()) == suffix;
}

inline bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

inline std::string_view trimSpaces(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1u);
    }
    return s;
}

inline std::string stripOptionalSsmPrefixLower(std::string_view s) {
    std::string lower = toLowerAscii(trimSpaces(s));
    if (lower.size() >= 4u && lower.compare(0u, 4u, "ssm:") == 0) {
        lower.erase(0u, 4u);
    }
    return lower;
}

// Extracts a safe lowercased ".ssm" basename from an authored path or "file;..." reference.
// Rejects NUL/control bytes, "." / ".." traversal segments, trailing slashes, and non-.ssm names.
inline std::optional<std::string> extractSafeLowerSsmBasename(std::string_view raw) {
    if (raw.empty() || !isSafeText(raw)) {
        return std::nullopt;
    }
    std::string_view body = trimSpaces(raw);
    if (body.empty()) {
        return std::nullopt;
    }
    if (body.size() >= 5u && equalsIgnoreCaseAscii(body.substr(0u, 5u), "file;")) {
        body.remove_prefix(5u);
        body = trimSpaces(body);
        if (body.empty()) {
            return std::nullopt;
        }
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
    if (lastSegment.size() <= 4u || !endsWithAscii(lastSegment, ".ssm")) {
        return std::nullopt;
    }
    return lastSegment;
}

inline std::uint8_t readU8(const std::vector<char>& bytes, std::size_t& pos, std::size_t end, const char* msg) {
    require(pos <= end && 1u <= end - pos, msg);
    const auto v = static_cast<std::uint8_t>(bytes[pos]);
    pos += 1u;
    return v;
}

inline std::uint16_t readU16(const std::vector<char>& bytes, std::size_t& pos, std::size_t end, const char* msg) {
    require(pos <= end && 2u <= end - pos, msg);
    std::uint16_t v = 0u;
    std::memcpy(&v, bytes.data() + pos, sizeof v);
    pos += 2u;
    return v;
}

inline std::uint32_t readU32(const std::vector<char>& bytes, std::size_t& pos, std::size_t end, const char* msg) {
    require(pos <= end && 4u <= end - pos, msg);
    std::uint32_t v = 0u;
    std::memcpy(&v, bytes.data() + pos, sizeof v);
    pos += 4u;
    return v;
}

inline std::uint32_t readFiniteF32Bits(const std::vector<char>& bytes,
                                       std::size_t& pos,
                                       std::size_t end,
                                       const char* msg) {
    const std::uint32_t bits = readU32(bytes, pos, end, msg);
    require((bits & 0x7F800000u) != 0x7F800000u, msg);
    float v = 0.f;
    std::memcpy(&v, &bits, sizeof v);
    require(std::isfinite(v), msg);
    return bits;
}

inline float readFiniteF32(const std::vector<char>& bytes, std::size_t& pos, std::size_t end, const char* msg) {
    const std::uint32_t bits = readFiniteF32Bits(bytes, pos, end, msg);
    float v = 0.f;
    std::memcpy(&v, &bits, sizeof v);
    return v;
}

inline bool isWithinOneUlpOfOne(std::uint32_t bits) noexcept {
    // IEEE-754 binary32 1.0f is 0x3F800000:
    //   0x3F7FFFFF = 1.0f - 2^-24 (0.9999999403953552f, -1 ULP)
    //   0x3F800000 = 1.0f (exact)
    //   0x3F800001 = 1.0f + 2^-23 (1.0000001192092896f, +1 ULP)
    return bits == 0x3F7FFFFFu || bits == 0x3F800000u || bits == 0x3F800001u;
}

inline std::string readU16String(const std::vector<char>& bytes, std::size_t& pos, std::size_t end, const char* msg) {
    const std::size_t len = readU16(bytes, pos, end, msg);
    require(pos <= end && len <= end - pos, msg);
    std::string out(bytes.data() + pos, len);
    pos += len;
    return out;
}

inline const ZoneMap::Section* findSection(const ZoneMap& map, unsigned type) noexcept {
    for (const auto& sec : map.sections) {
        if (sec.type == type) {
            return &sec;
        }
    }
    return nullptr;
}

inline bool isValidHeightPolicy(VegetationHeightPolicy policy) noexcept {
    return policy == VegetationHeightPolicy::ZeroUnresolved ||
           policy == VegetationHeightPolicy::TerrainCode07Lowest ||
           policy == VegetationHeightPolicy::TerrainCode07Highest ||
           policy == VegetationHeightPolicy::TerrainCode07OrWater;
}

inline std::optional<float> resolveHeuristicHeight(const ZoneMap& map,
                                                   float x,
                                                   float z,
                                                   bool clipToWater,
                                                   VegetationHeightPolicy policy) {
    if (policy == VegetationHeightPolicy::ZeroUnresolved) {
        return std::nullopt;
    }
    const auto crossings = map.surfaces(static_cast<double>(x), static_cast<double>(z));
    if (crossings.empty()) {
        return std::nullopt;
    }

    constexpr unsigned kCodeTerrain = 0x07u;
    constexpr unsigned kCodeWater = 0x43u;

    if (policy == VegetationHeightPolicy::TerrainCode07Lowest) {
        bool foundTerrain = false;
        double bestTerrain = 0.0;
        double bestAny = crossings.front().y;
        for (const auto& c : crossings) {
            if (c.y < bestAny) {
                bestAny = c.y;
            }
            if (c.code == kCodeTerrain && (!foundTerrain || c.y < bestTerrain)) {
                bestTerrain = c.y;
                foundTerrain = true;
            }
        }
        const double chosen = foundTerrain ? bestTerrain : bestAny;
        const float out = static_cast<float>(chosen);
        return std::isfinite(out) ? std::optional<float>(out) : std::nullopt;
    }

    if (policy == VegetationHeightPolicy::TerrainCode07Highest) {
        bool foundTerrain = false;
        double bestTerrain = 0.0;
        double bestAny = crossings.front().y;
        for (const auto& c : crossings) {
            if (c.y > bestAny) {
                bestAny = c.y;
            }
            if (c.code == kCodeTerrain && (!foundTerrain || c.y > bestTerrain)) {
                bestTerrain = c.y;
                foundTerrain = true;
            }
        }
        const double chosen = foundTerrain ? bestTerrain : bestAny;
        const float out = static_cast<float>(chosen);
        return std::isfinite(out) ? std::optional<float>(out) : std::nullopt;
    }

    // VegetationHeightPolicy::TerrainCode07OrWater
    bool foundTerrain = false;
    double bestTerrain = 0.0;
    bool foundWater = false;
    double bestWater = 0.0;
    double bestAny = crossings.front().y;
    for (const auto& c : crossings) {
        if (c.y > bestAny) {
            bestAny = c.y;
        }
        if (c.code == kCodeTerrain && (!foundTerrain || c.y > bestTerrain)) {
            bestTerrain = c.y;
            foundTerrain = true;
        } else if (c.code == kCodeWater && (!foundWater || c.y > bestWater)) {
            bestWater = c.y;
            foundWater = true;
        }
    }
    double chosen = bestAny;
    if (clipToWater && foundWater && foundTerrain) {
        chosen = (bestWater > bestTerrain) ? bestWater : bestTerrain;
    } else if (clipToWater && foundWater) {
        chosen = bestWater;
    } else if (foundTerrain) {
        chosen = bestTerrain;
    }
    const float out = static_cast<float>(chosen);
    return std::isfinite(out) ? std::optional<float>(out) : std::nullopt;
}

} // namespace vegetation
} // namespace detail

// ---------------------------------------------------------------------------
// 1. Section 12 Model Link Table & Dino.cat Kind-19 -> SSM Resolution
// ---------------------------------------------------------------------------

// Decodes Section 12 placementNames[0] (direct billboards) and placementNames[1] (3D .ssm objects)
// into a unified indexed link table matching 00532678..005327A7 and [SD3D6Parser+0x472EC].
inline std::vector<VegetationModelLink> decodeZoneVegetationLinks(const ZoneMap& map) {
    const std::size_t total = map.placementNames[0].size() + map.placementNames[1].size();
    require(total <= 0xFFFFu, "section 12 placement name count exceeds u16");

    std::vector<VegetationModelLink> links;
    links.reserve(total);

    for (std::size_t i = 0u; i < map.placementNames[0].size(); ++i) {
        const std::string& name = map.placementNames[0][i];
        require(name.find('\0') == std::string::npos, "embedded NUL in section 12 table 0 name");
        VegetationModelLink link{};
        link.combinedId = static_cast<std::uint16_t>(links.size());
        link.tableIndex = 0u;
        link.rawName = name;
        link.isDirectBillboard = true;
        link.kind = "billboard";
        if (const auto ssm = detail::vegetation::extractSafeLowerSsmBasename(name); ssm.has_value()) {
            link.ssmBasename = *ssm;
        }
        links.push_back(std::move(link));
    }

    for (std::size_t i = 0u; i < map.placementNames[1].size(); ++i) {
        const std::string& name = map.placementNames[1][i];
        require(name.find('\0') == std::string::npos, "embedded NUL in section 12 table 1 name");
        VegetationModelLink link{};
        link.combinedId = static_cast<std::uint16_t>(links.size());
        link.tableIndex = 1u;
        link.rawName = name;
        link.isDirectBillboard = false;
        if (const auto ssm = detail::vegetation::extractSafeLowerSsmBasename(name); ssm.has_value()) {
            link.ssmBasename = *ssm;
        }
        if (const auto ssmKind = detail::zone_placements::classifyDirectSsmReference(name);
            ssmKind.has_value()) {
            link.kind = *ssmKind;
        } else if (const auto parsed = detail::zone_placements::parseCatalogCompositeKey(name);
                   parsed.has_value()) {
            link.kind = detail::zone_placements::classifyCatalogKind19(parsed->category);
        } else {
            link.kind = "prop";
        }
        links.push_back(std::move(link));
    }

    return links;
}

// Resolves a Dino.cat kind-19 composite key (e.g. "Ambient-Haystack_rock--19-0") via its
// authored SCatalogItem(kind=19) -> SModelFrame -> dependency SCatalogItem(kind=22) ->
// SFileFinder link chain. Performs zero filesystem I/O and fails closed on ambiguity.
inline std::optional<CatalogSsmLink> resolveCatalogKind19SsmLink(const Catalog& catalog,
                                                                 std::string_view compositeKey) {
    if (compositeKey.empty() || !detail::vegetation::isSafeText(compositeKey)) {
        return std::nullopt;
    }
    const std::string targetKey =
        detail::vegetation::toLowerAscii(detail::vegetation::trimSpaces(compositeKey));
    if (targetKey.empty()) {
        return std::nullopt;
    }

    std::optional<CatalogSsmLink> matched;
    for (const auto& kv : catalog.records) {
        const CatalogId itemId = kv.first;
        const CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 19u || rec.strings.size() < 3u) {
            continue;
        }
        if (!detail::vegetation::isSafeText(rec.strings[0]) ||
            !detail::vegetation::isSafeText(rec.strings[1]) ||
            !detail::vegetation::isSafeText(rec.strings[2])) {
            continue;
        }
        const std::string recKey = detail::vegetation::toLowerAscii(
            rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + "-19-0");
        if (recKey != targetKey) {
            continue;
        }

        for (CatalogId frameId : rec.children) {
            const auto frameIt = catalog.records.find(frameId);
            if (frameIt == catalog.records.end() ||
                frameIt->second.className != "SModelFrame" ||
                frameIt->second.strings.size() < 2u ||
                !detail::vegetation::isSafeText(frameIt->second.strings[0]) ||
                !detail::vegetation::isSafeText(frameIt->second.strings[1])) {
                continue;
            }
            const std::string targetContainer =
                detail::vegetation::toLowerAscii(detail::vegetation::trimSpaces(frameIt->second.strings[0]));
            const std::string targetFinder =
                detail::vegetation::stripOptionalSsmPrefixLower(frameIt->second.strings[1]);
            if (targetFinder.empty()) {
                continue;
            }

            bool ambiguous = false;
            auto inspectKind22 = [&](const CatalogRecord& dep) -> bool {
                if (dep.className != "SCatalogItem" ||
                    dep.kind != 22u ||
                    dep.strings.size() < 3u ||
                    !detail::vegetation::isSafeText(dep.strings[0]) ||
                    !detail::vegetation::isSafeText(dep.strings[1]) ||
                    !detail::vegetation::isSafeText(dep.strings[2])) {
                    return false;
                }
                const std::string depKey = detail::vegetation::toLowerAscii(
                    dep.strings[0] + "-" + dep.strings[1] + "-" + dep.strings[2] + "-22-0");
                if (!targetContainer.empty() && depKey != targetContainer) {
                    return false;
                }

                for (CatalogId ffId : dep.children) {
                    const auto ffIt = catalog.records.find(ffId);
                    if (ffIt == catalog.records.end() ||
                        ffIt->second.className != "SFileFinder" ||
                        ffIt->second.strings.size() < 2u ||
                        !detail::vegetation::isSafeText(ffIt->second.strings[0]) ||
                        !detail::vegetation::isSafeText(ffIt->second.strings[1])) {
                        continue;
                    }
                    const std::string ffKey =
                        detail::vegetation::stripOptionalSsmPrefixLower(ffIt->second.strings[0]);
                    if (ffKey != targetFinder) {
                        continue;
                    }
                    const auto basename =
                        detail::vegetation::extractSafeLowerSsmBasename(ffIt->second.strings[1]);
                    if (!basename.has_value()) {
                        continue;
                    }
                    if (matched.has_value()) {
                        if (matched->ssmBasename != *basename) {
                            ambiguous = true;
                            return true;
                        }
                        continue;
                    }
                    CatalogSsmLink link{};
                    link.itemId = itemId;
                    link.fileFinderId = ffId;
                    link.catalogKey = recKey;
                    link.authoredPath = ffIt->second.strings[1];
                    link.ssmBasename = *basename;
                    matched = std::move(link);
                }
                return true;
            };

            bool matchedTargetContainerInDeps = false;
            for (CatalogId depId : rec.dependencies) {
                const auto depIt = catalog.records.find(depId);
                if (depIt != catalog.records.end() && depIt->second.kind == 22u) {
                    if (inspectKind22(depIt->second)) {
                        matchedTargetContainerInDeps = true;
                        if (ambiguous) {
                            return std::nullopt; // Ambiguous distinct .ssm targets: fail closed.
                        }
                    }
                }
            }
            if (!matchedTargetContainerInDeps && !targetContainer.empty()) {
                for (const auto& depKv : catalog.records) {
                    if (depKv.second.kind == 22u) {
                        inspectKind22(depKv.second);
                        if (ambiguous) {
                            return std::nullopt; // Ambiguous distinct .ssm targets: fail closed.
                        }
                    }
                }
            }
        }
    }
    return matched;
}

// ---------------------------------------------------------------------------
// 2. Section 13 Full Definition Decoder & Section 5 Tail Decoder
// ---------------------------------------------------------------------------

// Decodes all 97 prefix bytes and all point pairs of every Section 13 placement definition
// from the matching raw .zon byte buffer without modifying ZoneMap.
inline std::vector<VegetationRegionDef> decodeZoneVegetationDefs(
    const ZoneMap& map,
    const std::vector<char>& zoneBytes) {
    const ZoneMap::Section* sec13 = detail::vegetation::findSection(map, 13u);
    require(sec13 != nullptr, "zone section 13 metadata missing");
    require(sec13->offset <= sec13->end && sec13->end <= zoneBytes.size(),
            "zone section 13 bounds exceed buffer");

    const std::size_t totalNames = map.placementNames[0].size() + map.placementNames[1].size();
    std::vector<VegetationRegionDef> defs;
    defs.reserve(map.placements.size());

    for (std::size_t i = 0u; i < map.placements.size(); ++i) {
        const auto& summary = map.placements[i];
        require(summary.offset >= sec13->offset && summary.offset <= sec13->end,
                "zone section 13 record offset out of section bounds");
        require(97u <= sec13->end - summary.offset, "truncated zone section 13 prefix");

        std::size_t pos = summary.offset;
        VegetationRegionDef def{};
        def.index = i;
        def.offset = summary.offset;
        def.requests = detail::vegetation::readU16(zoneBytes, pos, sec13->end, "truncated section 13 requests");
        require(def.requests == summary.requests, "zone buffer does not match ZoneMap section 13 requests");

        def.seed = detail::vegetation::readU32(zoneBytes, pos, sec13->end, "truncated section 13 seed");
        def.sideMode = detail::vegetation::readU8(zoneBytes, pos, sec13->end, "truncated section 13 sideMode");
        for (std::size_t k = 0u; k < 5u; ++k) {
            def.minScaleByte[k] =
                detail::vegetation::readU8(zoneBytes, pos, sec13->end, "truncated section 13 minScaleByte");
        }
        for (std::size_t k = 0u; k < 5u; ++k) {
            def.maxScaleByte[k] =
                detail::vegetation::readU8(zoneBytes, pos, sec13->end, "truncated section 13 maxScaleByte");
        }
        for (std::size_t k = 0u; k < 5u; ++k) {
            const std::uint16_t id =
                detail::vegetation::readU16(zoneBytes, pos, sec13->end, "truncated section 13 primaryChoice");
            require(id == summary.choices[k] && id < totalNames, "section 13 primaryChoice mismatch");
            def.primaryChoice[k] = id;
        }
        for (std::size_t k = 0u; k < 5u; ++k) {
            const std::uint16_t id =
                detail::vegetation::readU16(zoneBytes, pos, sec13->end, "truncated section 13 fallbackChoice");
            require(id == summary.choices[5u + k] && id < totalNames, "section 13 fallbackChoice mismatch");
            def.fallbackChoice[k] = id;
        }
        for (std::size_t k = 0u; k < 5u; ++k) {
            def.minYawRad[k] =
                detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 minYawRad");
        }
        for (std::size_t k = 0u; k < 5u; ++k) {
            def.maxYawRad[k] =
                detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 maxYawRad");
        }
        def.maxOffsetDist =
            detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 maxOffsetDist");
        def.angleJitterDeg =
            detail::vegetation::readU8(zoneBytes, pos, sec13->end, "truncated section 13 angleJitterDeg");
        def.minSpacingHalf =
            detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 minSpacingHalf");
        def.falloffStartPct =
            detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 falloffStartPct");
        def.falloffPullPct =
            detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 falloffPullPct");
        def.closedLoop =
            detail::vegetation::readU8(zoneBytes, pos, sec13->end, "truncated section 13 closedLoop");

        const std::uint16_t pointCount =
            detail::vegetation::readU16(zoneBytes, pos, sec13->end, "truncated section 13 pointCount");
        require(pointCount == summary.points, "zone buffer does not match ZoneMap section 13 pointCount");
        require(pos == summary.offset + 97u, "internal section 13 prefix length mismatch");
        require(static_cast<std::size_t>(pointCount) <= (sec13->end - pos) / 8u,
                "truncated zone section 13 point array");

        def.points.reserve(pointCount);
        for (std::uint16_t p = 0u; p < pointCount; ++p) {
            const float px =
                detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 point X");
            const float pz =
                detail::vegetation::readFiniteF32(zoneBytes, pos, sec13->end, "invalid section 13 point Z");
            def.points.push_back(VegetationPoint2D{px, pz});
        }
        defs.push_back(std::move(def));
    }

    return defs;
}

inline std::vector<VegetationRegionDef> decodeZoneVegetationDefs(const ZoneMap& map,
                                                                 const Reader& zoneReader) {
    return decodeZoneVegetationDefs(map, zoneReader.bytes);
}

// Decodes the 29-byte trailing payload of every Section 5 actor from the matching raw .zon buffer.
inline std::vector<ZoneActorTail> decodeZoneActorTails(const ZoneMap& map,
                                                       const std::vector<char>& zoneBytes) {
    const ZoneMap::Section* sec5 = detail::vegetation::findSection(map, 5u);
    require(sec5 != nullptr, "zone section 5 metadata missing");
    require(sec5->offset <= sec5->end && sec5->end <= zoneBytes.size(),
            "zone section 5 bounds exceed buffer");

    std::vector<ZoneActorTail> tails;
    tails.reserve(map.actors.size());

    for (std::size_t i = 0u; i < map.actors.size(); ++i) {
        const auto& actor = map.actors[i];
        require(actor.offset >= sec5->offset && actor.offset <= sec5->end,
                "zone section 5 actor offset out of section bounds");

        std::size_t pos = actor.offset;
        const std::string name =
            detail::vegetation::readU16String(zoneBytes, pos, sec5->end, "truncated section 5 actor name");
        require(name == actor.name, "zone buffer does not match ZoneMap section 5 actor name");

        // Skip verified 6 binary32 position/rotation fields (24 bytes) to reach tail29.
        require(24u + 29u <= sec5->end - pos, "truncated section 5 actor payload");
        pos += 24u;

        const std::uint32_t scaleBits =
            detail::vegetation::readFiniteF32Bits(zoneBytes, pos, sec5->end, "invalid section 5 actor scale");
        const std::uint32_t skipped0Bits =
            detail::vegetation::readFiniteF32Bits(zoneBytes, pos, sec5->end, "invalid section 5 actor skipped scale 1");
        const std::uint32_t skipped1Bits =
            detail::vegetation::readFiniteF32Bits(zoneBytes, pos, sec5->end, "invalid section 5 actor skipped scale 2");

        float rawScale = 0.f;
        std::memcpy(&rawScale, &scaleBits, sizeof rawScale);
        float skipped0 = 0.f;
        std::memcpy(&skipped0, &skipped0Bits, sizeof skipped0);
        float skipped1 = 0.f;
        std::memcpy(&skipped1, &skipped1Bits, sizeof skipped1);

        ZoneActorTail tail{};
        tail.actorIndex = i;
        tail.rawScale = rawScale;
        tail.rawScaleBits = scaleBits;
        tail.scale = (detail::vegetation::isWithinOneUlpOfOne(scaleBits) &&
                      detail::vegetation::isWithinOneUlpOfOne(skipped0Bits) &&
                      detail::vegetation::isWithinOneUlpOfOne(skipped1Bits))
                         ? 1.f
                         : rawScale;
        tail.skippedScales[0] = skipped0;
        tail.skippedScales[1] = skipped1;
        tail.flagsByte = detail::vegetation::readU8(zoneBytes, pos, sec5->end, "truncated section 5 flagsByte");
        const std::uint32_t rawWord20 =
            detail::vegetation::readU32(zoneBytes, pos, sec5->end, "truncated section 5 dword20");
        tail.word20 = static_cast<std::uint16_t>(rawWord20 & 0xFFFFu);
        tail.dword24 = detail::vegetation::readU32(zoneBytes, pos, sec5->end, "truncated section 5 dword24");
        tail.dword28 = detail::vegetation::readU32(zoneBytes, pos, sec5->end, "truncated section 5 dword28");
        tail.dword2C = detail::vegetation::readU32(zoneBytes, pos, sec5->end, "truncated section 5 dword2C");
        tails.push_back(tail);
    }

    return tails;
}

inline std::vector<ZoneActorTail> decodeZoneActorTails(const ZoneMap& map,
                                                       const Reader& zoneReader) {
    return decodeZoneActorTails(map, zoneReader.bytes);
}

// Decodes Section 5 prop/object placements with verified actor+0x1C uniform scale from tail29[0..3]
// (and optional Dino.cat kind-19 -> .ssm basename resolution).
inline std::vector<ZonePlacement> decodeZonePropPlacements(
    const ZoneMap& map,
    const std::vector<char>& zoneBytes,
    const Catalog* catalog = nullptr,
    bool resolveModelToSsmBasename = false) {
    const auto tails = decodeZoneActorTails(map, zoneBytes);
    std::vector<ZonePlacement> out;
    out.reserve(map.actors.size());

    for (std::size_t i = 0u; i < map.actors.size(); ++i) {
        const auto& actor = map.actors[i];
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

        require(tails[i].scale > 0.f && std::isfinite(tails[i].scale),
                "non-positive section 5 actor scale");

        ZonePlacement placement{};
        placement.model = actor.name;
        if (resolveModelToSsmBasename) {
            if (isCatalogKind19 && catalog != nullptr) {
                if (const auto link = resolveCatalogKind19SsmLink(*catalog, actor.name); link.has_value()) {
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
        out.push_back(std::move(placement));
    }

    return out;
}

inline std::vector<ZonePlacement> decodeZonePropPlacements(
    const ZoneMap& map,
    const Reader& zoneReader,
    const Catalog* catalog = nullptr,
    bool resolveModelToSsmBasename = false) {
    return decodeZonePropPlacements(map, zoneReader.bytes, catalog, resolveModelToSsmBasename);
}

// ---------------------------------------------------------------------------
// 3. SSM Model Tag Reader for "ClipToWater" (004F71B0..004F7296)
// ---------------------------------------------------------------------------

// Reads a model-level tag from an SSMO v1 buffer (matching Native/assets.cpp:15-69).
// Performs zero filesystem I/O and validates exact file extent.
inline std::optional<std::string> readSsmModelTag(const std::vector<char>& ssmBytes,
                                                  std::string_view tagKey) {
    const std::size_t end = ssmBytes.size();
    std::size_t pos = 0u;
    require(4u <= end, "truncated SSM signature");
    require(std::memcmp(ssmBytes.data(), "SSMO", 4u) == 0, "wrong SSM signature");
    pos = 4u;
    require(detail::vegetation::readU32(ssmBytes, pos, end, "truncated SSM version") == 1u,
            "unknown SSM version");

    const std::uint16_t vertices = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t triangles = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t materials = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t frameCount = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t animations = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t groups = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");
    const std::uint16_t modelTags = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM header");

    require(vertices > 0u && triangles > 0u && frameCount > 0u, "invalid SSM counts");

    const std::size_t triBytes = static_cast<std::size_t>(triangles) * 36u;
    require(triBytes <= end - pos, "truncated SSM triangles");
    pos += triBytes;

    for (std::uint16_t m = 0u; m < materials; ++m) {
        require(4u <= end - pos, "truncated SSM material");
        pos += 4u;
        (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM material name");
    }

    const std::size_t vertexFrameBytes = static_cast<std::size_t>(vertices) * 12u;
    for (std::uint16_t f = 0u; f < frameCount; ++f) {
        require(8u <= end - pos, "truncated SSM frame prefix");
        pos += 8u;
        (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM frame name");
        require(static_cast<std::size_t>(groups) <= end - pos, "truncated SSM frame groupBytes");
        pos += static_cast<std::size_t>(groups);
        require(vertexFrameBytes <= end - pos, "truncated SSM frame vertices");
        pos += vertexFrameBytes;
    }

    for (std::uint16_t a = 0u; a < animations; ++a) {
        require(8u <= end - pos, "truncated SSM clip prefix");
        pos += 8u;
        const std::uint16_t keyCount = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM clip count");
        (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM clip name");
        const std::size_t keyBytes = static_cast<std::size_t>(keyCount) * 6u;
        require(keyBytes <= end - pos, "truncated SSM clip keys");
        pos += keyBytes;
    }

    for (std::uint16_t g = 0u; g < groups; ++g) {
        require(8u <= end - pos, "truncated SSM group prefix");
        pos += 8u;
        (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM group name");
        const std::uint16_t skinCount = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM skin count");
        for (std::uint16_t s = 0u; s < skinCount; ++s) {
            (void)detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM skin id");
            (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM skin name");
        }
        const std::uint16_t groupTags = detail::vegetation::readU16(ssmBytes, pos, end, "truncated SSM group tags");
        if (groupTags > 0u) {
            (void)detail::vegetation::readU8(ssmBytes, pos, end, "truncated SSM group tag marker");
            for (std::uint16_t t = 0u; t < groupTags; ++t) {
                (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM group tag key");
                (void)detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM group tag value");
            }
        }
    }

    std::optional<std::string> found;
    if (modelTags > 0u) {
        (void)detail::vegetation::readU8(ssmBytes, pos, end, "truncated SSM model tag marker");
        for (std::uint16_t t = 0u; t < modelTags; ++t) {
            const std::string k =
                detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM model tag key");
            const std::string v =
                detail::vegetation::readU16String(ssmBytes, pos, end, "truncated SSM model tag value");
            if (!found.has_value() && detail::vegetation::equalsIgnoreCaseAscii(k, tagKey)) {
                found = v;
            }
        }
    }
    require(pos == end, "SSM trailing bytes");
    return found;
}

inline std::optional<std::string> readSsmModelTag(const Reader& ssmReader, std::string_view tagKey) {
    return readSsmModelTag(ssmReader.bytes, tagKey);
}

// Mirrors Parser_PopulatePlacements_240 (004F71B0..004F7296):
// defaults to true when "ClipToWater" is absent; false iff present and != "True" (case-insensitive).
inline bool ssmClipsToWater(const std::vector<char>& ssmBytes) {
    const auto tag = readSsmModelTag(ssmBytes, "ClipToWater");
    if (!tag.has_value()) {
        return true;
    }
    return detail::vegetation::equalsIgnoreCaseAscii(*tag, "True");
}

inline bool ssmClipsToWater(const Reader& ssmReader) {
    return ssmClipsToWater(ssmReader.bytes);
}

// ---------------------------------------------------------------------------
// 4. Deterministic Section 13 Vegetation Scatter (004F6B80..004F7645)
// ---------------------------------------------------------------------------

// Runs the verified Primal Prey 1.0.0.1 Parser_PopulatePlacements_240 (004F6B80..004F7645)
// deterministic scatter algorithm over Section 12 + Section 13 of a ZoneMap + raw .zon buffer.
inline VegetationScatterResult decodeZoneVegetation(
    const ZoneMap& map,
    const std::vector<char>& zoneBytes,
    const VegetationScatterOptions& options = {}) {
    require(detail::vegetation::isValidHeightPolicy(options.heightPolicy),
            "invalid VegetationHeightPolicy");
    require(std::isfinite(options.modelUnitScale) && options.modelUnitScale > 0.f,
            "invalid VegetationScatterOptions::modelUnitScale");
    require(map.header.width > 0u && map.header.height > 0u &&
                std::isfinite(map.header.scale) && map.header.scale > 0.f,
            "invalid zone grid dimensions");

    VegetationScatterResult result{};
    result.links = decodeZoneVegetationLinks(map);
    result.defs = decodeZoneVegetationDefs(map, zoneBytes);

    const std::size_t directCount = map.placementNames[0].size();
    const float cellStepWorld = map.header.scale * kVegetationWorldScale;
    const float mapMaxWorldX = static_cast<float>(map.header.width) * cellStepWorld;
    const float mapMaxWorldZ = static_cast<float>(map.header.height) * cellStepWorld;

    std::uint32_t objectCounter = 0u;    // [esp+0x4C] at 4F7481..4F748D
    std::uint32_t billboardCounter = 0u; // [esp+0x58] at 4F7493..4F749F

    for (const auto& def : result.defs) {
        result.totalRequests += def.requests;
        if (def.points.size() <= 1u || def.requests == 0u) {
            continue;
        }

        MsvcrtLcg rng{};
        rng.srand(def.seed); // 4F6CE9

        const float minSpacing = def.minSpacingHalf + def.minSpacingHalf; // 4F6CB5..4F6CE5
        const float falloffComplement = 100.0f - def.falloffStartPct;     // 4F6D42..4F6D57
        const std::int32_t segCount = static_cast<std::int32_t>(def.points.size() - 1u);

        std::vector<VegetationPoint2D> accepted;
        accepted.reserve(def.requests);

        for (std::uint16_t req = 0u; req < def.requests; ++req) {
            int attempts = 0;
            while (true) {
                const std::int32_t tPct = rng.rand() % 100; // 4F6D64..73

                std::int32_t distInt = 0;
                if (def.maxOffsetDist > 0.0f) { // 4F6D67..84
                    const std::int32_t rDist = rng.rand(); // 4F6D86
                    require(def.maxOffsetDist < 2147483520.0f, "section 13 maxOffsetDist overflow");
                    const std::int32_t maxDistInt = static_cast<std::int32_t>(def.maxOffsetDist);
                    if (maxDistInt > 0) {
                        distInt = rDist % maxDistInt; // 4F6D9A..9D
                    }
                }

                // 4F6DAB..4F6E11: first rand() checks closedLoop==1 && segProbe==segCount (unreachable
                // for segCount >= 1 because 0 <= segProbe < segCount); else branch consumes a second rand().
                const std::int32_t segProbe = rng.rand() % segCount;
                (void)segProbe;
                const std::int32_t segIdx = rng.rand() % segCount;
                const VegetationPoint2D p0 = def.points[static_cast<std::size_t>(segIdx)];
                const VegetationPoint2D p1 = def.points[static_cast<std::size_t>(segIdx + 1)];

                // 4F6E15..4F6E7A: radial falloff pull.
                const float distF0 = static_cast<float>(distInt);
                const std::int32_t falloffRoll = rng.rand() % 100;
                if (def.maxOffsetDist > 0.0f) {
                    const float prob = (distF0 / def.maxOffsetDist) * 100.0f - falloffComplement;
                    if (static_cast<float>(falloffRoll) < prob) {
                        const float pulled = (1.0f - def.falloffPullPct * kVegetationHundredthF) * distF0;
                        if (std::isfinite(pulled) && std::abs(pulled) < 2147483520.0f) {
                            distInt = static_cast<std::int32_t>(pulled);
                        }
                    }
                }

                // 4F6E7E..4F6EFC: base point along chosen polyline segment.
                const std::int32_t revDir = rng.rand() & 1;
                const float tF = static_cast<float>(tPct);
                float bx = 0.f;
                float bz = 0.f;
                if (revDir != 0) {
                    bx = (p0.x - p1.x) * tF * kVegetationHundredthF + p1.x;
                    bz = (p0.z - p1.z) * tF * kVegetationHundredthF + p1.z;
                } else {
                    bx = (p1.x - p0.x) * tF * kVegetationHundredthF + p0.x;
                    bz = (p1.z - p0.z) * tF * kVegetationHundredthF + p0.z;
                }

                // 4F6F00..4F6F58: perpendicular angle atan2(dz, dx) +/- 1.570795.
                const float dx = p1.x - p0.x;
                const float dz = p1.z - p0.z;
                bool addHalfPi = false;
                if (def.sideMode == 2u) {
                    addHalfPi = true;
                } else if (def.sideMode == 1u) {
                    addHalfPi = false;
                } else {
                    addHalfPi = ((rng.rand() & 1) != 0);
                }
                const double baseTheta = std::atan2(static_cast<double>(dz), static_cast<double>(dx));
                float angle = static_cast<float>(
                    addHalfPi ? (baseTheta + kVegetationHalfPi) : (baseTheta - kVegetationHalfPi));

                // 4F6F58..4F6FA9: angle jitter +/- (rand() % angleJitterDeg) * 0.0174532777778.
                float jitter = 0.f;
                if (def.angleJitterDeg != 0u) {
                    const std::int32_t jDeg = rng.rand() % static_cast<std::int32_t>(def.angleJitterDeg);
                    jitter = static_cast<float>(static_cast<double>(jDeg) * kVegetationDegToRad);
                }
                if ((rng.rand() & 1) != 0) {
                    angle = angle + jitter;
                } else {
                    angle = angle - jitter;
                }

                // 4F6FAD..4F6FEE: offset along (cos(angle), sin(angle)) * distInt.
                const float distF = static_cast<float>(distInt);
                const float candX = bx + static_cast<float>(std::cos(static_cast<double>(angle))) * distF;
                const float candZ = bz + static_cast<float>(std::sin(static_cast<double>(angle))) * distF;

                // 4F6FF5..4F7042: min-spacing check against previously accepted points in this def.
                bool ok = true;
                for (const auto& prev : accepted) {
                    const float ex = prev.x - candX;
                    const float ez = prev.z - candZ;
                    const float dist = std::sqrt(ex * ex + ez * ez);
                    if (dist < minSpacing) {
                        ok = false;
                        break;
                    }
                }

                // 4F7049..4F708E: exact 3-attempt logic (attempts incremented prior to <3 check;
                // attempt 3 consumes RNG but is never accepted because cmp eax, 3 / jge drops it).
                ++attempts;
                if (!ok) {
                    if (attempts < 3) {
                        continue;
                    }
                    break;
                }
                if (attempts < 3) {
                    accepted.push_back(VegetationPoint2D{candX, candZ});
                }
                break;
            }
        }

        result.totalAccepted2D += accepted.size();

        // Second loop (4F709D..4F7530): bounds check, slot, height, scaleByte, yaw, cell & density counter.
        for (std::size_t aIdx = 0u; aIdx < accepted.size(); ++aIdx) {
            const float rawX = accepted[aIdx].x;
            const float rawZ = accepted[aIdx].z;
            const std::uint8_t slot = static_cast<std::uint8_t>(rng.rand() % 5); // 4F70B5..F4

            const float worldX = rawX * kVegetationWorldScale; // 4F70BC..CB
            const float worldZ = rawZ * kVegetationWorldScale; // 4F70D2..DB
            if (!(worldX >= 0.f && worldX < mapMaxWorldX &&
                  worldZ >= 0.f && worldZ < mapMaxWorldZ)) { // 4F70E2..4F717B
                ++result.skippedOutOfBounds;
                continue;
            }

            const std::uint16_t primaryId = def.primaryChoice[slot];
            const std::uint16_t fallbackId = def.fallbackChoice[slot];
            const auto& link = result.links[primaryId];
            const bool isDirectBillboard = (static_cast<std::size_t>(primaryId) < directCount);

            bool clipToWater = true; // 4F7197
            if (!isDirectBillboard && !link.ssmBasename.empty()) {
                if (const auto it = options.clipToWaterByLowerBasename.find(link.ssmBasename);
                    it != options.clipToWaterByLowerBasename.end()) {
                    clipToWater = it->second;
                }
            }

            // 4F734F..4F73A0: scaleByte generation.
            const std::uint8_t minB = def.minScaleByte[slot];
            const std::uint8_t maxB = def.maxScaleByte[slot];
            std::uint8_t scaleByte = minB;
            if (maxB != minB) {
                const std::int32_t span = static_cast<std::int32_t>(maxB) - static_cast<std::int32_t>(minB);
                scaleByte = static_cast<std::uint8_t>((rng.rand() % span) + static_cast<std::int32_t>(minB));
            }

            // 4F73D5..4F742A: yawRadians = (rand() % (trunc(maxYaw - minYaw) * 100)) * 0.01 + minYaw.
            const std::int32_t rYaw = rng.rand();
            const float minY = def.minYawRad[slot];
            const float maxY = def.maxYawRad[slot];
            const double spanD = static_cast<double>(maxY) - static_cast<double>(minY);
            require(std::isfinite(spanD) && std::abs(spanD) < 20000000.0,
                    "section 13 yaw span out of range");
            const std::int32_t divisor = static_cast<std::int32_t>(spanD) * 100;
            float yaw = minY;
            if (divisor != 0) {
                yaw = static_cast<float>(static_cast<double>(rYaw % divisor) * 0.01 +
                                         static_cast<double>(minY));
            }
            if (yaw == 0.f) {
                yaw = 0.f;
            }

            // 4F7431..4F74A3: cell coordinates and monotonic per-bucket density counter.
            const std::int32_t cellX = static_cast<std::int32_t>(worldX / cellStepWorld);
            const std::int32_t cellZ = static_cast<std::int32_t>(worldZ / cellStepWorld);
            const std::uint32_t densityCounter = isDirectBillboard ? billboardCounter++ : objectCounter++;

            if (isDirectBillboard && !options.includeDirectBillboards) {
                ++result.skippedDirectBillboards;
                continue;
            }

            std::optional<float> resolvedY;
            if (options.customHeightQuery) {
                resolvedY = options.customHeightQuery(rawX, rawZ, clipToWater);
            } else {
                resolvedY = detail::vegetation::resolveHeuristicHeight(
                    map, rawX, rawZ, clipToWater, options.heightPolicy);
            }

            const float normalizedScale =
                static_cast<float>(static_cast<double>(scaleByte) * kVegetationInv255);
            const float finalScale = normalizedScale * options.modelUnitScale;

            VegetationInstance inst{};
            inst.defIndex = def.index;
            inst.acceptedIndex = aIdx;
            inst.slot = slot;
            inst.primaryId = primaryId;
            inst.fallbackId = fallbackId;
            inst.scaleByte = scaleByte;
            inst.normalizedScale = normalizedScale;
            inst.cellX = cellX;
            inst.cellZ = cellZ;
            inst.densityCounter = densityCounter;
            inst.isDirectBillboard = isDirectBillboard;
            inst.clipToWater = clipToWater;
            inst.hasResolvedY = resolvedY.has_value();
            inst.ssmBasename = link.ssmBasename;

            inst.placement.model =
                (options.useSsmBasenameAsModel && !link.ssmBasename.empty()) ? link.ssmBasename : link.rawName;
            inst.placement.skin.clear();
            inst.placement.kind = link.kind;
            inst.placement.x = (rawX == 0.f) ? 0.f : rawX;
            inst.placement.y = (resolvedY.has_value() && *resolvedY != 0.f) ? *resolvedY : 0.f;
            inst.placement.z = (rawZ == 0.f) ? 0.f : rawZ;
            inst.placement.yawRadians = yaw;
            inst.placement.scale = finalScale;

            if (isDirectBillboard) {
                ++result.emittedBillboards;
            } else {
                ++result.emittedObjects;
            }
            result.instances.push_back(std::move(inst));
        }
    }

    return result;
}

inline VegetationScatterResult decodeZoneVegetation(const ZoneMap& map,
                                                    const Reader& zoneReader,
                                                    const VegetationScatterOptions& options = {}) {
    return decodeZoneVegetation(map, zoneReader.bytes, options);
}

// Convenience wrapper emitting Section 13 vegetation/prop instances directly as ZonePlacement.
inline std::vector<ZonePlacement> zoneVegetationPlacements(
    const ZoneMap& map,
    const std::vector<char>& zoneBytes,
    const VegetationScatterOptions& options = {}) {
    auto scatter = decodeZoneVegetation(map, zoneBytes, options);
    std::vector<ZonePlacement> out;
    out.reserve(scatter.instances.size());
    for (auto& inst : scatter.instances) {
        out.push_back(std::move(inst.placement));
    }
    return out;
}

inline std::vector<ZonePlacement> zoneVegetationPlacements(
    const ZoneMap& map,
    const Reader& zoneReader,
    const VegetationScatterOptions& options = {}) {
    return zoneVegetationPlacements(map, zoneReader.bytes, options);
}

// Combines verified Section 5 scaled props + Section 13 scattered vegetation/props in
// deterministic order (Section 5 props first, then Section 13 instances).
inline std::vector<ZonePlacement> zoneAllWorldPlacements(
    const ZoneMap& map,
    const std::vector<char>& zoneBytes,
    const VegetationScatterOptions& vegOptions = {},
    const Catalog* catalog = nullptr,
    bool resolvePropModelToSsmBasename = false) {
    auto props = decodeZonePropPlacements(map, zoneBytes, catalog, resolvePropModelToSsmBasename);
    auto veg = zoneVegetationPlacements(map, zoneBytes, vegOptions);
    props.reserve(props.size() + veg.size());
    for (auto& item : veg) {
        props.push_back(std::move(item));
    }
    return props;
}

inline std::vector<ZonePlacement> zoneAllWorldPlacements(
    const ZoneMap& map,
    const Reader& zoneReader,
    const VegetationScatterOptions& vegOptions = {},
    const Catalog* catalog = nullptr,
    bool resolvePropModelToSsmBasename = false) {
    return zoneAllWorldPlacements(
        map, zoneReader.bytes, vegOptions, catalog, resolvePropModelToSsmBasename);
}

} // namespace pp
