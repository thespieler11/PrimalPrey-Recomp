#pragma once

#include "core/catalog.hpp"
#include "core/dino_placements.hpp"
#include "core/sound_refs.hpp"
#include "core/sss.hpp"
#include "core/zone.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace pp {

// ---------------------------------------------------------------------------
// Verified Primal Prey 1.0.0.1 Hunt Spawner Constants
// ---------------------------------------------------------------------------

// Verified SAnimalHerd::PlaceFollowerNearLeader (00416DBC -> 00416C2F):
// samples follower X and Z uniformly in [leader - 10.0, leader + 10.0].
constexpr float kHuntFollowerSpread = 10.0f;

// Verified SZoneActor::GetRandomPoint (004DADFF): maximum AABB rejection attempts.
constexpr std::uint32_t kHuntMaxTerritorySampleAttempts = 1000u;

// Verified SDinosaur ground/bounds clamp thresholds & outputs (0044DE11..0044DF01,
// .rdata [0x5C1F94]=60.0f, [0x5C1F90]=720.0f, [0x5C1F8C]=190.0f, [0x5C1F88]=930.0f):
//   x clamped to [60.0f, 720.0f], z clamped to [190.0f, 930.0f].
// Followed by World_ClampOrSnapPos (004056F6) which clamps X/Z to [margin, W*scale-margin]
// (margin=[world+0xA4]=16.0f, a no-op on 1024x1024 stock hunt maps) without modifying Y.
constexpr float kHuntClampMinX = 60.0f;
constexpr float kHuntClampMaxX = 720.0f;
constexpr float kHuntClampMinZ = 190.0f;
constexpr float kHuntClampMaxZ = 930.0f;

// Verified SDinosaur::PlaceInitialPosition (0044E2BB: pos.y = 1000.0f) ->
// SurfaceQuery_Init (00403DEC: * [world+0xA4]=16.0f) -> Parser_QuerySurface_1E4
// (004E84DD: + [0x5C1708]=0.01) ray-start ceiling in raw .zon units, plus
// World_ClampOrSnapPos (004056F6) margin ([world+0xA4]=16.0f).
constexpr float kHuntGroundQueryStartY = 1000.0f;
constexpr double kHuntSurfaceRayOffsetWorld = 0.01;
constexpr double kHuntWorldUnitScale = 16.0;
constexpr float kHuntWorldMargin = static_cast<float>(kHuntWorldUnitScale);
constexpr double kHuntDefaultGroundQueryCeilingY =
    static_cast<double>(kHuntGroundQueryStartY) +
    (kHuntSurfaceRayOffsetWorld / kHuntWorldUnitScale);

// Verified SDinosaur FlightHeight constants (0044DF3A..0044E01B, 0044E2D5..0044E2FA):
//   [0x5C1638] = 0.1f (0x3DCCCCCD) flyer threshold
//   [0x5C0EE8] = 1.0f (0x3F800000) flyer minimum height above ground
//   [0x5C1674] = 5.0f (0x40A00000) flyer ceiling slack above groundY + FlightHeight
constexpr float kHuntFlightHeightThreshold = 0.1f;
constexpr float kHuntFlyerFloorOffset = 1.0f;
constexpr float kHuntFlyerCeilingSlack = 5.0f;

// Verified SActor::SetModel / SSMInst+0xB8 base scale runtime value (0040B4E6..0040B4F5
// reads writable .data [0x5ED758] and passes it to SSMInst_SetBaseScale 00517930):
//   - Static .data image at [0x5ED758] (file offset 0x1ED758) initializes to 8.0f (0x41000000).
//   - Binary-wide scan of original-1.0.0.1.bin finds exactly 8 xrefs to 0x005ED758 (1 write,
//     7 reads; zero aliased writes in [0x5ED740..0x5ED768]):
//     * Sole write (0047AF77..0047AF86 in zone load 0047AC71, called at 0047BACE): after
//       "Opening Map" / "Initializing Session" and immediately before "Loading actors"
//       (0047AF93 -> SGameWorld::vtbl[0x1C] 005C2A00/00479D71 -> SpawnHuntDinosaurs 0047820A),
//       copies [SD3D6Parser+0xA4] into [0x5ED758]. [SD3D6Parser+0xA4] is set to
//       [0x5C2A18] = 16.0f by 004812EA..004812FE -> SD3D6Parser::vtbl[0xB0] (00513920).
//     * All 7 reads (0040B4E6 SSMInst_SetBaseScale, 0040B5F7 SActor::UpdateRenderObj pos,
//       0040DEB4/0040DEEF/0040E014/0040E031/0040E04E actor world-space vectors) therefore
//       observe [0x5ED758] == [SD3D6Parser+0xA4] == 16.0f at spawn/render time.
//   - Renderer::RenderObject (00501660, 00501BA0..00501BB6) computes render-space scale
//     SSMInst+0xB4 = (SSMInst+0xB8 / anchorLen) * RenderObj+0x48 = (16.0f / anchorLen) *
//     (Size / 100.0f). Dividing out world scale [0x5ED758] == [parser+0xA4] == 16.0f gives
//     raw-.zon scale ratio kHuntRawScaleFactor == 1.0f, so HuntDinosaurSpawn::scale =
//     Size / 100.0f (before Normal-anchor division; anchorLen == 1.000f on all 9 live dinos)
//     is already exact 1.0x stock scale.
constexpr float kHuntSsmBaseScaleStaticInit = 8.0f;
constexpr float kHuntSsmBaseScale = static_cast<float>(kHuntWorldUnitScale);
constexpr float kHuntRawScaleFactor =
    kHuntSsmBaseScale / static_cast<float>(kHuntWorldUnitScale);

// Verified 1.0.0.1 initial spawn orientation (SActor_ctor 00409A16 -> SActor::Reset
// 00409C4A -> SDinosaur_ctor 00448B40 -> SActor::UpdateRenderObj 0040B584):
//   - SActor+0x4C (rot, deg) and SActor+0x94 (rotOffset, deg) initialize to (0, 0, 0)
//     (00409AB8/00409C9F, 00409B18/00409D08); zero writes across spawn/placement/brain-reset
//     (00450B86 -> 0045B590 zeroes brain state only; 0040EA7D at 00448FF7 sets SActor+0xF8 =
//     90.0f turn rate deg/s, read by 004512B0 during turning, not initial orientation).
//   - RenderObj+0x3C (yaw, rad, 0040B695..0040B6BD): (rot.y + rotOffset.y) * deg2rad via
//     00403200 (SVector::YPtr) == 0.0f.
//   - RenderObj+0x40 (roll, rad, 0040B6C0..0040B745): SDinosaur_ctor clears RollToSlope
//     (flags1 & 0x1000) via 00425A90(this, 0) at 00448FB1, so 00410DC0 == 0 and fallback
//     0040B71D computes (rot.z + rotOffset.z) * deg2rad via 00403220 (SVector::ZPtr) == 0.0f.
//   - RenderObj+0x38 (pitch, rad, 0040B684 -> 0040EFAE): SActor::Reset sets OnGround
//     (flags2 & 0x40, 00411A90 -> 00410F60) = 1 at 00409DE4 and PitchToSlope (flags1 & 0x200,
//     004113D0 -> 00410D60) = 1 at 00409DBA & 00448FA3 (while flags1 & 0x800, 00410DA0, is 0
//     and parent SActor+0x114, 00408EB0, is 0), so 0040EFAE calls SDinosaur::vtable+0x28
//     (0040C741(0.0f)) to align pitch to the slot-0 terrain normal at spawn.
constexpr float kHuntDefaultInitialPitchRadians = 0.0f;
constexpr float kHuntDefaultInitialYawRadians = 0.0f;
constexpr float kHuntDefaultInitialRollRadians = 0.0f;

// Verified SZoneActor / Section 10 classification bitmask (00475B3F..00475EA1).
constexpr std::uint32_t kHuntRegionBitFood = 0x001u;
constexpr std::uint32_t kHuntRegionBitTerritory = 0x002u;
constexpr std::uint32_t kHuntRegionBitVisibility = 0x004u;
constexpr std::uint32_t kHuntRegionBitScent = 0x008u;
constexpr std::uint32_t kHuntRegionBitSound = 0x010u;
constexpr std::uint32_t kHuntRegionBitBland = 0x020u;
constexpr std::uint32_t kHuntRegionBitNest = 0x040u;
constexpr std::uint32_t kHuntRegionBitFish = 0x080u;
constexpr std::uint32_t kHuntRegionBitDragonFly = 0x100u;

// ---------------------------------------------------------------------------
// Core Types & Explicit Policies for Unproven 1.0.0.1 Parameters
// ---------------------------------------------------------------------------

// Verified SDinosaur+0x1C0 gender values (00447A78, 0044818D..004481B9, 0044E875):
//   0 = Male, 1 = Female.
enum class DinosaurSex : std::uint8_t {
    Male = 0u,
    Female = 1u,
};

// Verified Mission_ParseTrigger (004AA9F8) gender requirement encoding:
//   "dontCare" -> 2, "female" -> 1, anything else -> 0 (male).
enum class MissionGenderReq : std::uint8_t {
    Male = 0u,
    Female = 1u,
    DontCare = 2u,
};

// Verified Section 10 region kind priority (00475F47..00476071):
// Food > Territory > Bland > Nest > Visibility > Scent > Sound > Fish > DragonFly.
enum class HuntRegionKind : std::uint8_t {
    Unknown = 0u,
    Food = 1u,
    Territory = 2u,
    Visibility = 3u,
    Scent = 4u,
    Sound = 5u,
    Bland = 6u,
    Nest = 7u,
    Fish = 8u,
    DragonFly = 9u,
};

// Verified container semantics for 004154A0 (speciesList passed to 004AB2AE, 004AB349,
// and 00447D1F): 00415A50/00415B90/00415570/004AE630/004AE6F0 prove VC6 std::list<std::string>
// with no deduplication; 00447D1F spawns one herd per list entry.
//   - DeduplicatedOrder: deduplicates preserving first-seen target-then-other order.
//   - DeduplicatedLexical: deduplicates sorted by ASCII string (std::set<std::string>).
//   - PreserveDuplicates: verified stock 1.0.0.1 std::list<std::string> behavior.
enum class HuntSpeciesListPolicy : std::uint8_t {
    DeduplicatedOrder = 0u,
    DeduplicatedLexical = 1u,
    PreserveDuplicates = 2u,
};

// Controls species spelling match against the unlock list at 0044795F (00448800):
//   - StockExactUnlockCheck: exact string match against canonical 004697BA names
//     (e.g. Mission27 "Iguanadon" fails unlock lookup and spawns 0 herds).
//   - NormalizeKnownAliases: normalizes "Iguanadon", "Styrachosaurus", "Tyrannosaurus",
//     and "T_Rex" prior to unlock/script lookup.
enum class HuntSpeciesAliasPolicy : std::uint8_t {
    StockExactUnlockCheck = 0u,
    NormalizeKnownAliases = 1u,
};

// Controls 004697BA / 004699C6 species unlock progression gate:
//   - AllUnlocked: treats all 9 species as unlocked (no hunter save required).
//   - MissionRankGate: enforces verified thresholds (Gastonia=11, Styracosaurus=11,
//     Utahraptor=13, Iguanodon=21, Troodon=23, Quetzalcoatlus=31, Triceratops=33,
//     Lambeosaurus=41, TRex=43) against hunterMissionRank (or missionRank).
enum class HuntUnlockPolicy : std::uint8_t {
    AllUnlocked = 0u,
    MissionRankGate = 1u,
};

// Insertion direction of 00479410 -> 0x59ACDE (MFC42.DLL!ord_1081; ordinal name not
// resolved in local probe) into SAnimalWorld territory list:
//   - SectionOrderAddTail: CPtrList::AddTail order (Section 10 file order; last matching
//     territory wins because 0044E19E loops without break).
//   - ReverseSectionOrderAddHead: CPtrList::AddHead order (reversed Section 10 order).
enum class HuntTerritoryOrderPolicy : std::uint8_t {
    SectionOrderAddTail = 0u,
    ReverseSectionOrderAddHead = 1u,
};

// Unproven member sort key (00418F30) and interleave predicate (0044D5C5) in 004176C4:
//   - PreserveCreationOrder: keeps creation order (member 0 is leader).
//   - SortBySizeDescendingInterleave: sorts male/female buckets by interpolatedSize
//     descending and alternates buckets starting with member 0's sex.
enum class HuntHerdOrderPolicy : std::uint8_t {
    PreserveCreationOrder = 0u,
    SortBySizeDescendingInterleave = 1u,
};

// Verified surface-code filter inside SurfaceQuery_Init(pos, 0)->GetY() (00403C99 ->
// 004E84A0 -> 00403EEF, called at 0044DF01): static .data [0x5ED5F8..0x5ED5FB]
// predModeArr[0..3] = {1, 0, 0, 1} and [0x5ED5FC..0x5ED5FF] predMaskArr[0..3] =
// {0x04, 0x43, 0x01, 0x08} (with 00403CC9 writing 0x04 when arg2 == 0). 004E8450 mode 1
// tests AllBits ((code & mask) == mask) and mode 0 tests exact equality (code == mask);
// 004E84A0 retains the highest crossing strictly below rayStartY per slot (falling back to
// global highest any when flags == 0), and 00403EEF returns slot 0 if (flags & 1) else slot 1.
//   - TerrainCode07Highest: legacy default; highest faceCode == 0x07 (< maxSurfaceY),
//     else highest (code & 0x04) == 0x04 (< maxSurfaceY), else highest any.
//   - WaterOrTerrainStock1001: water (0x43) preferred (< maxSurfaceY),
//     else (code & 0x04) == 0x04 (< maxSurfaceY), else highest any.
//   - HighestAnySurface: highest finite surface crossing of any face code (< maxSurfaceY,
//     else highest any).
//   - StockSlotZeroHighest: verified stock 1.0.0.1 0044DF01 slot-0-before-slot-1 rule;
//     highest AllBits 0x04 ((code & 0x04) == 0x04) strictly below maxSurfaceY (includes
//     both 0x07 and 0x26), else highest water (code == 0x43) strictly below maxSurfaceY,
//     else highest any.
enum class HuntGroundSurfacePolicy : std::uint8_t {
    TerrainCode07Highest = 0u,
    WaterOrTerrainStock1001 = 1u,
    HighestAnySurface = 2u,
    StockSlotZeroHighest = 3u,
};

// Controls 0044DE11 XY world-bounds clamping:
//   - Stock0044DE11Clamp: verified stock clamp X to [60, 720] and Z to [190, 930]
//     ([0x5C1F94/90/8C/88]; subsequent 004056F6 world-margin clamp is a no-op on 1024x1024 maps).
//   - MapInnerTileMargin: clamps to [scale, (width-1)*scale] x [scale, (height-1)*scale].
//   - None: no XY bounds clamping.
enum class HuntWorldBoundsClampPolicy : std::uint8_t {
    Stock0044DE11Clamp = 0u,
    MapInnerTileMargin = 1u,
    None = 2u,
};

// Controls vertical placement for flyers (FlightHeight > 0.1f, e.g. Quetzalcoatlus = 50):
//   - GroundPlusFlightHeight: places flyer at groundY + flightHeight (clean single offset).
//   - Stock0044E2FAPlusFlightHeight: verified stock 1.0.0.1 sequence: 0044E2BB sets y=1000,
//     0044DE11 clamps flyer y into [groundY + 1.0f, groundY + flightHeight + 5.0f]
//     ([0x5C0EE8]=1.0f, [0x5C1674]=5.0f), 004056F6 leaves y untouched, and 0044E2FA adds
//     pos.y += flightHeight (yielding groundY + 105.0f for Quetzalcoatlus when groundY < 945).
//   - GroundOnly: places all species on groundY.
enum class HuntFlightHeightPolicy : std::uint8_t {
    GroundPlusFlightHeight = 0u,
    Stock0044E2FAPlusFlightHeight = 1u,
    GroundOnly = 2u,
};

// ---------------------------------------------------------------------------
// Deterministic VC6 MSVCRT RNG (00418E90 / 00418EF0)
// ---------------------------------------------------------------------------

// Exact Visual C++ 6.0 MSVCRT.dll srand/rand LCG and Primal Prey 1.0.0.1 range helpers.
// Named HuntRng to avoid colliding with pp::MsvcrtLcg in core/vegetation.hpp.
struct HuntRng {
    std::uint32_t state = 1u;
    std::uint64_t draws = 0u;

    explicit HuntRng(std::uint32_t seed) noexcept : state(seed), draws(0u) {}

    int nextRaw() noexcept {
        state = state * 214013u + 2531011u;
        ++draws;
        return static_cast<int>((state >> 16) & 0x7FFFu);
    }

    // Verified RandFloatRange (00418E90):
    //   if (!(lo < hi)) return hi; // consumes 0 rand() draws
    //   return lo + (double(rand()) / 32767.0) * (hi - lo);
    double randFloatRange(double lo, double hi) noexcept {
        if (!(lo < hi)) {
            return hi;
        }
        const int r = nextRaw();
        return lo + (static_cast<double>(r) / 32767.0) * (hi - lo);
    }

    // Verified RandIntRange (00418EF0):
    //   if (lo >= hi) return hi; // consumes 0 rand() draws
    //   return lo + (rand() % (hi - lo + 1));
    int randIntRange(int lo, int hi) noexcept {
        if (lo >= hi) {
            return hi;
        }
        const int r = nextRaw();
        const std::int64_t span = static_cast<std::int64_t>(hi) - static_cast<std::int64_t>(lo) + 1;
        return static_cast<int>(static_cast<std::int64_t>(lo) + (static_cast<std::int64_t>(r) % span));
    }
};

// ---------------------------------------------------------------------------
// Internal Parsing & String Helpers
// ---------------------------------------------------------------------------

namespace detail {
namespace hunt {

inline std::string toLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

inline std::string_view trimAscii(std::string_view text) noexcept {
    std::size_t first = 0u;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) {
        --last;
    }
    return text.substr(first, last - first);
}

inline bool startsWithAscii(std::string_view text, std::string_view prefix) noexcept {
    return text.size() >= prefix.size() &&
           text.compare(0u, prefix.size(), prefix) == 0;
}

inline bool iequalsAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

inline std::pair<std::string, std::string> splitObjectHeader(std::string_view rawName) {
    const std::size_t colon = rawName.find(':');
    if (colon == std::string_view::npos) {
        return {std::string(trimAscii(rawName)), {}};
    }
    return {
        std::string(trimAscii(rawName.substr(0u, colon))),
        std::string(trimAscii(rawName.substr(colon + 1u))),
    };
}

inline std::string sssValueToString(const sss::Value& value) {
    if (const auto* s = std::get_if<std::string>(&value)) {
        return *s;
    }
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*i);
    }
    if (const auto* d = std::get_if<double>(&value)) {
        std::ostringstream oss;
        oss << *d;
        return oss.str();
    }
    if (const auto* b = std::get_if<bool>(&value)) {
        return *b ? "yes" : "no";
    }
    if (const auto* p = std::get_if<sss::ColonPair>(&value)) {
        return std::to_string(p->first) + ":" + std::to_string(p->second);
    }
    return {};
}

inline bool sssValueToBool(const sss::Value& value, bool fallback = false) {
    if (const auto* b = std::get_if<bool>(&value)) {
        return *b;
    }
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return *i != 0;
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        const std::string lower = toLowerAscii(trimAscii(*s));
        if (lower == "yes" || lower == "true" || lower == "1") return true;
        if (lower == "no" || lower == "false" || lower == "0") return false;
    }
    return fallback;
}

inline std::optional<std::int64_t> parseStrictInt64(std::string_view text) noexcept {
    const std::string_view trimmed = trimAscii(text);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    std::string copy(trimmed);
    char* end = nullptr;
    const long long val = std::strtoll(copy.c_str(), &end, 10);
    if (end == copy.c_str() || *end != '\0') {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(val);
}

inline std::optional<double> parseStrictDouble(std::string_view text) noexcept {
    const std::string_view trimmed = trimAscii(text);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    std::string copy(trimmed);
    char* end = nullptr;
    const double val = std::strtod(copy.c_str(), &end);
    if (end == copy.c_str() || *end != '\0' || !std::isfinite(val)) {
        return std::nullopt;
    }
    return val;
}

inline std::optional<std::int64_t> sssValueToInt(const sss::Value& value) noexcept {
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return *i;
    }
    if (const auto* d = std::get_if<double>(&value)) {
        if (std::isfinite(*d)) {
            return static_cast<std::int64_t>(*d);
        }
        return std::nullopt;
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        return parseStrictInt64(*s);
    }
    return std::nullopt;
}

inline std::optional<double> sssValueToDouble(const sss::Value& value) noexcept {
    if (const auto* d = std::get_if<double>(&value)) {
        return std::isfinite(*d) ? std::optional<double>(*d) : std::nullopt;
    }
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*i);
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        return parseStrictDouble(*s);
    }
    return std::nullopt;
}

inline std::optional<sss::ColonPair> sssValueToStrictColonPair(const sss::Value& value) noexcept {
    if (const auto* p = std::get_if<sss::ColonPair>(&value)) {
        return *p;
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        const std::string_view trimmed = trimAscii(*s);
        const std::size_t colon = trimmed.find(':');
        if (colon == std::string_view::npos) {
            return std::nullopt;
        }
        const auto a = parseStrictInt64(trimmed.substr(0u, colon));
        const auto b = parseStrictInt64(trimmed.substr(colon + 1u));
        if (a.has_value() && b.has_value()) {
            return sss::ColonPair{*a, *b};
        }
    }
    return std::nullopt;
}

inline std::optional<sss::ColonPair> sssValueToColonPair(const sss::Value& value) noexcept {
    if (const auto strict = sssValueToStrictColonPair(value); strict.has_value()) {
        return strict;
    }
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return sss::ColonPair{*i, *i};
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        const std::string_view trimmed = trimAscii(*s);
        if (trimmed.find(':') == std::string_view::npos) {
            if (const auto single = parseStrictInt64(trimmed); single.has_value()) {
                return sss::ColonPair{*single, *single};
            }
        }
    }
    return std::nullopt;
}

// Resolves Object:Parent inheritance with last-wins duplicate key semantics
// matching ScriptObj+0x90 (00575E00: finds existing key index via vtbl+0x84 and overwrites).
struct ResolvedSssObject {
    std::string name;
    std::string parent;
    std::map<std::string, sss::Value> fieldsLower;
};

inline std::vector<ResolvedSssObject> resolveSssInheritance(const sss::Document& doc) {
    struct RawNode {
        std::string name;
        std::string nameLower;
        std::string parent;
        std::string parentLower;
        const sss::Object* obj = nullptr;
    };

    std::vector<RawNode> nodes;
    nodes.reserve(doc.objects().size());
    std::map<std::string, std::size_t> byNameLower;

    for (const auto& obj : doc.objects()) {
        auto [name, parent] = splitObjectHeader(obj.name);
        require(!name.empty(), "empty sss object name");
        RawNode node{};
        node.name = std::move(name);
        node.nameLower = toLowerAscii(node.name);
        node.parent = std::move(parent);
        node.parentLower = toLowerAscii(node.parent);
        node.obj = &obj;
        const auto [it, inserted] = byNameLower.emplace(node.nameLower, nodes.size());
        (void)it;
        require(inserted, "duplicate sss object name");
        nodes.push_back(std::move(node));
    }

    std::vector<ResolvedSssObject> resolved;
    resolved.reserve(nodes.size());

    for (std::size_t idx = 0u; idx < nodes.size(); ++idx) {
        std::vector<std::size_t> chain;
        std::unordered_set<std::size_t> visited;
        std::optional<std::size_t> cur = idx;
        while (cur.has_value()) {
            require(visited.insert(*cur).second, "cyclic sss object inheritance");
            chain.push_back(*cur);
            const std::string& pLower = nodes[*cur].parentLower;
            if (pLower.empty()) {
                cur = std::nullopt;
            } else {
                const auto it = byNameLower.find(pLower);
                require(it != byNameLower.end(), "missing sss parent object");
                cur = it->second;
            }
        }

        ResolvedSssObject out{};
        out.name = nodes[idx].name;
        out.parent = nodes[idx].parent;
        // Apply base-most ancestor first, then derived objects; within each object
        // iterate fields in file order so later duplicate keys overwrite earlier ones.
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            for (const auto& field : nodes[*it].obj->fields) {
                out.fieldsLower[toLowerAscii(field.key)] = field.value;
            }
        }
        resolved.push_back(std::move(out));
    }

    return resolved;
}

inline std::optional<int> parseMissionRankFromObjectName(std::string_view objectName) noexcept {
    if (objectName.size() <= 7u) {
        return std::nullopt;
    }
    if (!iequalsAscii(objectName.substr(0u, 7u), "mission")) {
        return std::nullopt;
    }
    const std::string_view suffix = objectName.substr(7u);
    for (unsigned char c : suffix) {
        if (!std::isdigit(c)) {
            return std::nullopt;
        }
    }
    const auto parsed = parseStrictInt64(suffix);
    if (!parsed.has_value() || *parsed < 0 || *parsed > 10000) {
        return std::nullopt;
    }
    return static_cast<int>(*parsed);
}

inline bool isNoneOrEmpty(std::string_view value) noexcept {
    const std::string_view trimmed = trimAscii(value);
    return trimmed.empty() || iequalsAscii(trimmed, "none");
}

// Parses a species name including verified SDinosaur::Init (00447EEA) alias "Tyrannosaurus".
inline DinosaurSpecies parseHuntSpeciesWithAliases(std::string_view name) {
    const std::string lower = toLowerAscii(trimAscii(name));
    if (lower == "tyrannosaurus") {
        return DinosaurSpecies::TRex;
    }
    return parseDinosaurSpecies(lower);
}

// Exact case-sensitive canonical check against 004697BA GetUnlockedSpeciesList strings.
inline DinosaurSpecies parseHuntSpeciesStockExact(std::string_view name) noexcept {
    if (name == "Gastonia") return DinosaurSpecies::Gastonia;
    if (name == "Utahraptor") return DinosaurSpecies::Utahraptor;
    if (name == "Styracosaurus") return DinosaurSpecies::Styracosaurus;
    if (name == "Iguanodon") return DinosaurSpecies::Iguanodon;
    if (name == "Troodon") return DinosaurSpecies::Troodon;
    if (name == "Triceratops") return DinosaurSpecies::Triceratops;
    if (name == "Quetzalcoatlus") return DinosaurSpecies::Quetzalcoatlus;
    if (name == "Lambeosaurus") return DinosaurSpecies::Lambeosaurus;
    if (name == "TRex") return DinosaurSpecies::TRex;
    return DinosaurSpecies::Unknown;
}

inline std::vector<std::string> splitWhitespace(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t i = 0u;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        if (i >= text.size()) {
            break;
        }
        const std::size_t start = i;
        while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        tokens.emplace_back(text.substr(start, i - start));
    }
    return tokens;
}

inline std::array<DinosaurSpecies, 9> canonicalBitmaskOrder() noexcept {
    return {
        DinosaurSpecies::Gastonia,
        DinosaurSpecies::Utahraptor,
        DinosaurSpecies::Styracosaurus,
        DinosaurSpecies::Iguanodon,
        DinosaurSpecies::Troodon,
        DinosaurSpecies::Triceratops,
        DinosaurSpecies::Quetzalcoatlus,
        DinosaurSpecies::Lambeosaurus,
        DinosaurSpecies::TRex,
    };
}

} // namespace hunt
} // namespace detail

// ---------------------------------------------------------------------------
// Verified Species Unlock Thresholds & Bitmask Decoding
// ---------------------------------------------------------------------------

// Verified GetUnlockedSpeciesList (004697BA) + IsMissionUnlocked (004699C6) mission ranks.
// Returns 0 for Unknown.
inline int dinosaurSpeciesUnlockRank(DinosaurSpecies species) noexcept {
    switch (species) {
        case DinosaurSpecies::Gastonia: return 11;
        case DinosaurSpecies::Styracosaurus: return 11;
        case DinosaurSpecies::Utahraptor: return 13;
        case DinosaurSpecies::Iguanodon: return 21;
        case DinosaurSpecies::Troodon: return 23;
        case DinosaurSpecies::Quetzalcoatlus: return 31;
        case DinosaurSpecies::Triceratops: return 33;
        case DinosaurSpecies::Lambeosaurus: return 41;
        case DinosaurSpecies::TRex: return 43;
        case DinosaurSpecies::Unknown: break;
    }
    return 0;
}

// Verified Mission_ParseTrigger / Mission_GetOtherSpecies (004AAC7F..004AAEE7) bitmask decoding.
inline std::vector<DinosaurSpecies> decodeOtherDinosMask(std::uint32_t mask) {
    std::vector<DinosaurSpecies> out;
    for (DinosaurSpecies sp : detail::hunt::canonicalBitmaskOrder()) {
        if ((mask & dinosaurSpeciesMissionBit(sp)) != 0u) {
            out.push_back(sp);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Typed Missions.sss Reader (via pp::sss)
// ---------------------------------------------------------------------------

// Verified Missions.sss special flag values (lines 8-9):
//   0 = normal mission trigger
//   1 = egg mission (e.g. Mission15 "Styracosaurus Eggs")
//   4 = pay-by-the-pound special
enum class MissionSpecialKind : std::int32_t {
    None = 0,
    EggMission = 1,
    PayByPound = 4,
};

inline constexpr MissionSpecialKind missionSpecialKindFromFlag(std::int32_t flag) noexcept {
    switch (flag) {
        case 0: return MissionSpecialKind::None;
        case 1: return MissionSpecialKind::EggMission;
        case 4: return MissionSpecialKind::PayByPound;
        default: return MissionSpecialKind::None;
    }
}

// Verified stock Missions.sss species weight ranges (pounds) and OtherDinos bitmask
// (H:\PP-scratch\native\verify-1215\corpus\scripts\Missions.sss lines 19-29).
struct MissionSpeciesWeightRange {
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    std::uint32_t otherDinosBit = 0u;
    std::int32_t femaleMinLbs = 0;
    std::int32_t femaleMaxLbs = 0;
    std::int32_t maleMinLbs = 0;
    std::int32_t maleMaxLbs = 0;
};

inline constexpr std::array<MissionSpeciesWeightRange, 9> kMissionSpeciesWeightRanges{{
    {DinosaurSpecies::Gastonia,        1u,   3500,  4500,  3500,  4500},
    {DinosaurSpecies::Utahraptor,      2u,    400,   600,   400,   600},
    {DinosaurSpecies::Styracosaurus,   4u,   5500,  6500,  4500,  5500},
    {DinosaurSpecies::Iguanodon,       8u,   9500, 10500,  9500, 10500},
    {DinosaurSpecies::Troodon,        16u,     60,    80,    60,    80},
    {DinosaurSpecies::Triceratops,    32u,  11500, 12500,  9500, 10500},
    {DinosaurSpecies::Quetzalcoatlus, 64u,    200,   300,   200,   300},
    {DinosaurSpecies::Lambeosaurus,  128u,  15500, 16500, 15500, 16500},
    {DinosaurSpecies::TRex,          256u,   9000, 11000, 13000, 15000},
}};

inline constexpr const MissionSpeciesWeightRange* findMissionSpeciesWeightRange(
    DinosaurSpecies species) noexcept {
    for (const auto& entry : kMissionSpeciesWeightRanges) {
        if (entry.species == species) {
            return &entry;
        }
    }
    return nullptr;
}

// Verified 12-token Missions.sss trigger string parsed by Mission_ParseTrigger (004AA9F8).
struct MissionTrigger {
    std::string key;
    std::string rawValue;
    std::string targetSpeciesRaw;
    DinosaurSpecies targetSpecies = DinosaurSpecies::Unknown;
    std::int32_t pay = 0;
    MissionGenderReq gender = MissionGenderReq::Male;
    std::int32_t aliveFlag = 0;
    std::int32_t quantity = 0;
    std::uint32_t otherDinosMask = 0u;
    std::int32_t timeLimit = 0;
    std::int32_t param7 = 0;
    std::int32_t param8 = 0;
    std::int32_t special = 0;
    std::int32_t missionId = 0;
    std::int32_t weightReq = 0;
};

struct MissionNeedGroup {
    int needIndex = 0; // 1..numNeed
    std::string needText;
    std::vector<MissionTrigger> triggers;
};

struct MissionSpec {
    std::string objectName;
    std::string parentName;
    std::optional<int> missionRank;
    std::string displayName;
    std::string description;        // Missions.sss "desc"
    std::string dinoDescription;    // Missions.sss "dinodesc" (exe string 0x005EEA48 / 0x005FA890)
    std::string imageName;          // Missions.sss "image"
    std::string mapName;
    int timeOfDayHour = 12;
    int timeOfDayMinute = 0;
    int timeOfDaySeconds = 12 * 3600;
    std::int32_t winWeightLbs = 0;   // Missions.sss "winweight" (pounds)
    std::int32_t winTimeSeconds = 0; // Missions.sss "wintime" (seconds)
    bool isRandom = false;
    bool isTrophyHunt = false;
    int numNeed = 0;
    std::vector<MissionTrigger> triggers;      // standard missions: trigger1..triggerN
    std::vector<MissionNeedGroup> needGroups;  // random/trophy missions: need1..numNeed
    std::map<std::string, std::string> resolvedFields;

    bool usesNeedGroups() const noexcept {
        return isRandom || numNeed > 0;
    }

    bool hasPlayableTriggers() const noexcept {
        if (usesNeedGroups()) {
            for (const auto& group : needGroups) {
                if (!group.triggers.empty()) {
                    return true;
                }
            }
            return false;
        }
        return !triggers.empty();
    }
};

struct MissionScript {
    std::vector<MissionSpec> missions;
    std::vector<sss::Diagnostic> diagnostics;

    const MissionSpec* findMission(std::string_view objectName) const noexcept {
        for (const auto& m : missions) {
            if (detail::hunt::iequalsAscii(m.objectName, objectName)) {
                return &m;
            }
        }
        return nullptr;
    }
};

// Parses a single Missions.sss trigger string (12 whitespace-separated tokens, 004AA9F8).
inline MissionTrigger parseMissionTrigger(std::string_view key, std::string_view rawValue) {
    const auto tokens = detail::hunt::splitWhitespace(rawValue);
    require(tokens.size() >= 12u, "mission trigger requires 12 whitespace-separated tokens");

    auto parseI32 = [](const std::string& tok, const char* msg) -> std::int32_t {
        const auto v = detail::hunt::parseStrictInt64(tok);
        require(v.has_value(), msg);
        return static_cast<std::int32_t>(*v);
    };

    MissionTrigger trig{};
    trig.key = std::string(key);
    trig.rawValue = std::string(rawValue);
    trig.targetSpeciesRaw = tokens[0];
    trig.targetSpecies = detail::hunt::parseHuntSpeciesWithAliases(tokens[0]);
    trig.pay = parseI32(tokens[1], "invalid mission trigger pay");
    if (tokens[2] == "dontCare") {
        trig.gender = MissionGenderReq::DontCare;
    } else if (tokens[2] == "female") {
        trig.gender = MissionGenderReq::Female;
    } else {
        trig.gender = MissionGenderReq::Male;
    }
    trig.aliveFlag = parseI32(tokens[3], "invalid mission trigger alive flag");
    trig.quantity = parseI32(tokens[4], "invalid mission trigger quantity");
    const auto maskVal = detail::hunt::parseStrictInt64(tokens[5]);
    require(maskVal.has_value() && *maskVal >= 0, "invalid mission trigger otherDinos bitmask");
    trig.otherDinosMask = static_cast<std::uint32_t>(*maskVal);
    trig.timeLimit = parseI32(tokens[6], "invalid mission trigger timeLimit");
    trig.param7 = parseI32(tokens[7], "invalid mission trigger param7");
    trig.param8 = parseI32(tokens[8], "invalid mission trigger param8");
    trig.special = parseI32(tokens[9], "invalid mission trigger special");
    trig.missionId = parseI32(tokens[10], "invalid mission trigger missionId");
    trig.weightReq = parseI32(tokens[11], "invalid mission trigger weightReq");
    return trig;
}

inline MissionScript parseMissionScript(const sss::Document& doc) {
    MissionScript script{};
    script.diagnostics = doc.diagnostics();
    const auto resolved = detail::hunt::resolveSssInheritance(doc);
    script.missions.reserve(resolved.size());

    for (const auto& obj : resolved) {
        MissionSpec spec{};
        spec.objectName = obj.name;
        spec.parentName = obj.parent;
        spec.missionRank = detail::hunt::parseMissionRankFromObjectName(obj.name);

        for (const auto& kv : obj.fieldsLower) {
            spec.resolvedFields[kv.first] = detail::hunt::sssValueToString(kv.second);
        }

        if (const auto it = obj.fieldsLower.find("name"); it != obj.fieldsLower.end()) {
            spec.displayName = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("desc"); it != obj.fieldsLower.end()) {
            spec.description = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("dinodesc"); it != obj.fieldsLower.end()) {
            spec.dinoDescription = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("image"); it != obj.fieldsLower.end()) {
            spec.imageName = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("mapname"); it != obj.fieldsLower.end()) {
            spec.mapName = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("winweight"); it != obj.fieldsLower.end()) {
            const std::string raw = detail::hunt::sssValueToString(it->second);
            if (!detail::hunt::trimAscii(raw).empty()) {
                const auto w = detail::hunt::parseStrictInt64(raw);
                require(w.has_value() && *w >= 0, "invalid mission winweight");
                spec.winWeightLbs = static_cast<std::int32_t>(*w);
            }
        }
        if (const auto it = obj.fieldsLower.find("wintime"); it != obj.fieldsLower.end()) {
            const std::string raw = detail::hunt::sssValueToString(it->second);
            if (!detail::hunt::trimAscii(raw).empty()) {
                const auto t = detail::hunt::parseStrictInt64(raw);
                require(t.has_value() && *t >= 0, "invalid mission wintime");
                spec.winTimeSeconds = static_cast<std::int32_t>(*t);
            }
        }
        if (const auto it = obj.fieldsLower.find("timeofday"); it != obj.fieldsLower.end()) {
            const auto pair = detail::hunt::sssValueToStrictColonPair(it->second);
            require(pair.has_value(), "invalid mission timeofday (expected HH:MM)");
            require(pair->first >= 0 && pair->first <= 23 &&
                        pair->second >= 0 && pair->second <= 59,
                    "mission timeofday out of 00:00..23:59 range");
            spec.timeOfDayHour = static_cast<int>(pair->first);
            spec.timeOfDayMinute = static_cast<int>(pair->second);
            spec.timeOfDaySeconds = spec.timeOfDayHour * 3600 + spec.timeOfDayMinute * 60;
        }
        if (const auto it = obj.fieldsLower.find("random"); it != obj.fieldsLower.end()) {
            spec.isRandom = detail::hunt::sssValueToBool(it->second, false);
        }
        if (const auto it = obj.fieldsLower.find("trophyhunt"); it != obj.fieldsLower.end()) {
            spec.isTrophyHunt = detail::hunt::sssValueToBool(it->second, false);
        }
        if (const auto it = obj.fieldsLower.find("numneed"); it != obj.fieldsLower.end()) {
            const auto n = detail::hunt::sssValueToInt(it->second);
            require(n.has_value() && *n >= 0 && *n <= 1000, "invalid mission numneed");
            spec.numNeed = static_cast<int>(*n);
        }

        if (spec.numNeed > 0) {
            // Only read need1..numNeed so derived missions with smaller numNeed
            // (e.g. Mission48:Mission18 with numNeed=4) ignore inherited higher slots.
            spec.needGroups.reserve(static_cast<std::size_t>(spec.numNeed));
            for (int needIdx = 1; needIdx <= spec.numNeed; ++needIdx) {
                MissionNeedGroup group{};
                group.needIndex = needIdx;
                const std::string needKey = "need" + std::to_string(needIdx);
                if (const auto nit = obj.fieldsLower.find(needKey); nit != obj.fieldsLower.end()) {
                    group.needText = detail::hunt::sssValueToString(nit->second);
                }
                for (int sub = 1; sub <= 9; ++sub) {
                    const std::string trigKey =
                        "trigger" + std::to_string(needIdx) + std::to_string(sub);
                    const auto tit = obj.fieldsLower.find(trigKey);
                    if (tit == obj.fieldsLower.end()) {
                        break;
                    }
                    const std::string raw = detail::hunt::sssValueToString(tit->second);
                    if (!detail::hunt::trimAscii(raw).empty()) {
                        group.triggers.push_back(parseMissionTrigger(trigKey, raw));
                    }
                }
                spec.needGroups.push_back(std::move(group));
            }
        } else {
            for (int trigIdx = 1; trigIdx <= 64; ++trigIdx) {
                const std::string trigKey = "trigger" + std::to_string(trigIdx);
                const auto tit = obj.fieldsLower.find(trigKey);
                if (tit == obj.fieldsLower.end()) {
                    break;
                }
                const std::string raw = detail::hunt::sssValueToString(tit->second);
                if (!detail::hunt::trimAscii(raw).empty()) {
                    spec.triggers.push_back(parseMissionTrigger(trigKey, raw));
                }
            }
        }

        script.missions.push_back(std::move(spec));
    }

    return script;
}

inline MissionScript parseMissionScript(std::string_view text) {
    return parseMissionScript(sss::parse(text));
}

// ---------------------------------------------------------------------------
// Typed Dinosaurs.sss Reader (via pp::sss)
// ---------------------------------------------------------------------------

// Verified 8-slot stat string interpolated by SDinosaur::GetInterpolatedStat (0044E875..0044EBE7):
//   hour <= 18 (day):   Female -> slots[0..1], Male -> slots[2..3]
//   hour >  18 (night): Female -> slots[4..5], Male -> slots[6..7]
//   value = min + (max - min) * randFactor
struct DinosaurStatRange {
    std::array<float, 8> slots{};
    bool valid = false;

    float interpolate(int hour, DinosaurSex sex, float randFactor) const noexcept {
        const bool isNight = (hour > 18);
        const std::size_t base =
            (isNight ? 4u : 0u) + (sex == DinosaurSex::Female ? 0u : 2u);
        const float lo = slots[base];
        const float hi = slots[base + 1u];
        return lo + (hi - lo) * randFactor;
    }
};

// Per-group skin override mapping (00449933 -> 00449A84 -> 00517840 case-insensitive group match).
struct HuntSkinOverride {
    std::string groupName;  // SkinGroup00..02
    std::string textureKey; // FemaleSkin00..02 (or Corpse/Holo equivalent)
};

struct DinosaurSpec {
    std::string objectName;
    std::string parentName;
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    bool isCarnivore = false;
    int herdSizeMin = 1;
    int herdSizeMax = 1;
    float flightHeight = 0.0f;
    float herdRadius = 0.0f;          // Legacy summary (slot[0] of 8-slot HerdRadius or scalar fallback)
    int ageMin = 0;                   // Legacy summary (min across 8-slot Age or ColonPair.first)
    int ageMax = 0;                   // Legacy summary (max across 8-slot Age or ColonPair.second)
    DinosaurStatRange age{};          // Full 8-slot Age stat string from Dinosaurs.sss
    DinosaurStatRange herdRadiusRange{}; // Full 8-slot HerdRadius stat string from Dinosaurs.sss
    DinosaurStatRange size{};
    DinosaurStatRange weight{};
    DinosaurStatRange hitPoints{};
    DinosaurStatRange tranqPoints{};         // Full 8-slot TranqPoints stat string from Dinosaurs.sss
    DinosaurStatRange foamPoints{};          // Full 8-slot FoamPoints stat string from Dinosaurs.sss
    DinosaurStatRange shrinkPct{};           // Full 8-slot ShrinkPct stat string (%) from Dinosaurs.sss
    DinosaurStatRange stunDelayTimeMs{};     // Full 8-slot StunDelayTime stat string (ms) from Dinosaurs.sss
    DinosaurStatRange minBloodDropRateMs{};  // Full 8-slot MinBloodDropRate stat string (ms) from Dinosaurs.sss
    DinosaurStatRange maxBloodDropRateMs{};  // Full 8-slot MaxBloodDropRate stat string (ms) from Dinosaurs.sss
    DinosaurStatRange minBloodDropTimeMs{};  // Full 8-slot MinBloodDropTime stat string (ms) from Dinosaurs.sss
    DinosaurStatRange maxBloodDropTimeMs{};  // Full 8-slot MaxBloodDropTime stat string (ms) from Dinosaurs.sss
    DinosaurStatRange bloodSize{};           // Full 8-slot BloodSize stat string (100 = full size) from Dinosaurs.sss
    DinosaurStatRange footPrintScale{};      // Full 8-slot FootPrintScale stat string (100 = full size) from Dinosaurs.sss
    DinosaurStatRange attackDamage{};        // Full 8-slot AttackDamage stat string from Dinosaurs.sss
    DinosaurStatRange fearPain{};            // Full 8-slot FearPain stat string from Dinosaurs.sss
    DinosaurStatRange angerPain{};           // Full 8-slot AngerPain stat string from Dinosaurs.sss
    DinosaurStatRange fearAnyGun{};          // Dinosaurs.sss FearAnyGun
    DinosaurStatRange fearTranqPistol{};     // Dinosaurs.sss FearTranqPistol
    DinosaurStatRange fearShotgun{};         // Dinosaurs.sss FearShotgun
    DinosaurStatRange fearSonicGun{};        // Dinosaurs.sss FearSonicGun
    DinosaurStatRange fearElectronRod{};     // Dinosaurs.sss FearElectronRod
    DinosaurStatRange fearTranqRifle{};      // Dinosaurs.sss FearTranqRifle
    DinosaurStatRange fearShrinkRay{};       // Dinosaurs.sss FearShrinkRay
    DinosaurStatRange fearFoamGun{};         // Dinosaurs.sss FearFoamGun
    DinosaurStatRange fearRifle{};           // Dinosaurs.sss FearRifle
    DinosaurStatRange fearStasisGun{};       // Dinosaurs.sss FearStasisGun
    DinosaurStatRange fearRailGun{};         // Dinosaurs.sss FearRailGun
    DinosaurStatRange angerAnyGun{};         // Dinosaurs.sss AngerAnyGun
    DinosaurStatRange angerTranqPistol{};    // Dinosaurs.sss AngerTranqPistol
    DinosaurStatRange angerShotgun{};        // Dinosaurs.sss AngerShotgun
    DinosaurStatRange angerSonicGun{};       // Dinosaurs.sss AngerSonicGun
    DinosaurStatRange angerElectronRod{};    // Dinosaurs.sss AngerElectronRod
    DinosaurStatRange angerTranqRifle{};     // Dinosaurs.sss AngerTranqRifle
    DinosaurStatRange angerShrinkRay{};      // Dinosaurs.sss AngerShrinkRay
    DinosaurStatRange angerFoamGun{};        // Dinosaurs.sss AngerFoamGun
    DinosaurStatRange angerRifle{};          // Dinosaurs.sss AngerRifle
    DinosaurStatRange angerStasisGun{};      // Dinosaurs.sss AngerStasisGun
    DinosaurStatRange angerRailGun{};        // Dinosaurs.sss AngerRailGun
    std::vector<std::string> angerReactions; // Dinosaurs.sss AngerReaction ("Action:Action")
    std::vector<std::string> waryReactions;  // Dinosaurs.sss WaryReaction ("Action:Action")
    std::vector<std::string> hungerReactions;// Dinosaurs.sss HungerReaction ("Action:Action")
    std::vector<std::string> parentReactions;// Dinosaurs.sss ParentReaction ("Action:Action")
    DinosaurStatRange minHearingRange{};     // Full 8-slot MinHearingRange stat string from Dinosaurs.sss
    DinosaurStatRange maxHearingRange{};     // Full 8-slot MaxHearingRange stat string from Dinosaurs.sss
    DinosaurStatRange minSightRange{};       // Full 8-slot MinSightRange stat string from Dinosaurs.sss
    DinosaurStatRange maxSightRange{};       // Full 8-slot MaxSightRange stat string from Dinosaurs.sss
    DinosaurStatRange minScentRange{};       // Full 8-slot MinScentRange stat string from Dinosaurs.sss
    DinosaurStatRange maxScentRange{};       // Full 8-slot MaxScentRange stat string from Dinosaurs.sss
    float walkSpeed = 0.0f;                  // WalkSpeed from Dinosaurs.sss
    bool hasWalkSpeed = false;
    float runSpeed = 0.0f;                   // RunSpeed from Dinosaurs.sss
    bool hasRunSpeed = false;
    float walkTurnRateDeg = 0.0f;            // WalkTurnRate (deg/s) from Dinosaurs.sss
    bool hasWalkTurnRate = false;
    float runTurnRateDeg = 0.0f;             // RunTurnRate (deg/s) from Dinosaurs.sss
    bool hasRunTurnRate = false;
    float attackTurnRateDeg = 0.0f;          // AttackTurnRate (deg/s) from Dinosaurs.sss
    bool hasAttackTurnRate = false;
    float damageRange = 0.0f;                // DamageRange (meters) from Dinosaurs.sss
    bool hasDamageRange = false;
    float deathDropSoundDelay = 0.0f;        // DeathDropSoundDelay (seconds) from Dinosaurs.sss
    bool hasDeathDropSoundDelay = false;
    float treeColDistance = 0.0f;            // TreeColDistance (meters) from Dinosaurs.sss
    bool hasTreeColDistance = false;
    std::array<std::string, 3> skinGroups{};   // SkinGroup00..02 (note: base Dinosaur typo SkinGroup03 is ignored)
    std::array<std::string, 3> femaleSkins{};  // FemaleSkin00..02
    std::array<std::string, 3> corpseSkins{};  // CorpseSkin00..02
    std::array<std::string, 3> holoSkins{};    // HoloSkin00..02
    // SDinosaur FootSound loader (0x0044A430..0x0044A5F7, 0x0044A4B6: cmp [ebp-0x18], 4):
    // FootSound00..03 capped at kOriginalSoundMaxDinoFootSounds (4).
    std::array<std::string, kOriginalSoundMaxDinoFootSounds> footSounds{};
    std::array<std::string, kOriginalSoundMaxDinoSplashSounds> splashSounds{}; // SplashSound00..01 from Dinosaurs.sss
    std::string standAnim;                     // Animstand
    std::map<std::string, std::string> resolvedFields;

    // Verified SDinosaur::ApplyFemaleSkins (00449933): loops slots 0..2,
    // applying (SkinGroup0i, FemaleSkin0i) when neither is empty or "none".
    std::vector<HuntSkinOverride> resolveFemaleSkinOverrides() const {
        return resolveSkinOverrides(femaleSkins);
    }

    std::vector<HuntSkinOverride> resolveCorpseSkinOverrides() const {
        return resolveSkinOverrides(corpseSkins);
    }

    std::vector<HuntSkinOverride> resolveHoloSkinOverrides() const {
        return resolveSkinOverrides(holoSkins);
    }

    // Returns non-empty, non-"none" FootSound00..03 names in slot order (max 4).
    std::vector<std::string> resolveFootSounds() const {
        std::vector<std::string> out;
        out.reserve(kOriginalSoundMaxDinoFootSounds);
        for (const auto& name : footSounds) {
            if (!detail::hunt::isNoneOrEmpty(name)) {
                out.push_back(name);
            }
        }
        return out;
    }

    // Returns non-empty, non-"none" SplashSound00..01 names in slot order.
    std::vector<std::string> resolveSplashSounds() const {
        std::vector<std::string> out;
        out.reserve(splashSounds.size());
        for (const auto& name : splashSounds) {
            if (!detail::hunt::isNoneOrEmpty(name)) {
                out.push_back(name);
            }
        }
        return out;
    }

private:
    std::vector<HuntSkinOverride> resolveSkinOverrides(
        const std::array<std::string, 3>& textures) const {
        std::vector<HuntSkinOverride> out;
        for (std::size_t i = 0u; i < 3u; ++i) {
            if (!detail::hunt::isNoneOrEmpty(skinGroups[i]) &&
                !detail::hunt::isNoneOrEmpty(textures[i])) {
                out.push_back(HuntSkinOverride{skinGroups[i], textures[i]});
            }
        }
        return out;
    }
};

struct DinosaurScript {
    std::vector<DinosaurSpec> dinosaurs;
    std::vector<sss::Diagnostic> diagnostics;

    const DinosaurSpec* findSpecies(DinosaurSpecies species) const noexcept {
        if (species == DinosaurSpecies::Unknown) {
            return nullptr;
        }
        for (const auto& d : dinosaurs) {
            if (d.species == species) {
                return &d;
            }
        }
        return nullptr;
    }

    const DinosaurSpec* findByName(std::string_view name) const noexcept {
        for (const auto& d : dinosaurs) {
            if (detail::hunt::iequalsAscii(d.objectName, name)) {
                return &d;
            }
        }
        return nullptr;
    }
};

inline DinosaurStatRange parseDinosaurStatRange(std::string_view raw) {
    DinosaurStatRange out{};
    std::size_t pos = 0u;
    std::size_t count = 0u;
    while (pos <= raw.size() && count < 8u) {
        const std::size_t colon = raw.find(':', pos);
        const std::string_view part = (colon == std::string_view::npos)
                                          ? raw.substr(pos)
                                          : raw.substr(pos, colon - pos);
        const auto parsed = detail::hunt::parseStrictDouble(part);
        if (!parsed.has_value()) {
            return DinosaurStatRange{};
        }
        const float slotValue = static_cast<float>(*parsed);
        if (!std::isfinite(slotValue)) {
            return DinosaurStatRange{};
        }
        out.slots[count++] = slotValue;
        if (colon == std::string_view::npos) {
            pos = raw.size() + 1u;
        } else {
            pos = colon + 1u;
        }
    }
    if (count == 8u && pos > raw.size()) {
        out.valid = true;
    }
    return out;
}

inline DinosaurScript parseDinosaurScript(const sss::Document& doc) {
    DinosaurScript script{};
    script.diagnostics = doc.diagnostics();
    const auto resolved = detail::hunt::resolveSssInheritance(doc);
    script.dinosaurs.reserve(resolved.size());

    for (const auto& obj : resolved) {
        DinosaurSpec spec{};
        spec.objectName = obj.name;
        spec.parentName = obj.parent;
        spec.species = detail::hunt::parseHuntSpeciesWithAliases(obj.name);

        for (const auto& kv : obj.fieldsLower) {
            spec.resolvedFields[kv.first] = detail::hunt::sssValueToString(kv.second);
        }

        if (const auto it = obj.fieldsLower.find("carnivore"); it != obj.fieldsLower.end()) {
            spec.isCarnivore = detail::hunt::sssValueToBool(it->second, false);
        }
        if (const auto it = obj.fieldsLower.find("herdsize"); it != obj.fieldsLower.end()) {
            if (const auto pair = detail::hunt::sssValueToColonPair(it->second); pair.has_value()) {
                spec.herdSizeMin = static_cast<int>(pair->first);
                spec.herdSizeMax = static_cast<int>(pair->second);
            }
        }
        if (const auto it = obj.fieldsLower.find("age"); it != obj.fieldsLower.end()) {
            const DinosaurStatRange range =
                parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
            if (range.valid) {
                spec.age = range;
                const auto [minIt, maxIt] =
                    std::minmax_element(range.slots.begin(), range.slots.end());
                constexpr double kIntMin = static_cast<double>((std::numeric_limits<int>::min)());
                constexpr double kIntMax = static_cast<double>((std::numeric_limits<int>::max)());
                const double minRounded = std::round(static_cast<double>(*minIt));
                const double maxRounded = std::round(static_cast<double>(*maxIt));
                if (minRounded >= kIntMin && minRounded <= kIntMax &&
                    maxRounded >= kIntMin && maxRounded <= kIntMax) {
                    spec.ageMin = static_cast<int>(minRounded);
                    spec.ageMax = static_cast<int>(maxRounded);
                }
            } else if (const auto pair = detail::hunt::sssValueToColonPair(it->second);
                       pair.has_value()) {
                spec.ageMin = static_cast<int>(pair->first);
                spec.ageMax = static_cast<int>(pair->second);
            }
        }
        if (const auto it = obj.fieldsLower.find("flightheight"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value()) {
                spec.flightHeight = static_cast<float>(*v);
            }
        }
        if (const auto it = obj.fieldsLower.find("herdradius"); it != obj.fieldsLower.end()) {
            const DinosaurStatRange range =
                parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
            if (range.valid) {
                spec.herdRadiusRange = range;
                spec.herdRadius = range.slots[0];
            } else if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value()) {
                spec.herdRadius = static_cast<float>(*v);
            }
        }
        if (const auto it = obj.fieldsLower.find("size"); it != obj.fieldsLower.end()) {
            spec.size = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("weight"); it != obj.fieldsLower.end()) {
            spec.weight = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("hitpoints"); it != obj.fieldsLower.end()) {
            spec.hitPoints = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("tranqpoints"); it != obj.fieldsLower.end()) {
            spec.tranqPoints = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("foampoints"); it != obj.fieldsLower.end()) {
            spec.foamPoints = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("shrinkpct"); it != obj.fieldsLower.end()) {
            spec.shrinkPct = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        auto parseReactionList = [](std::string_view raw) {
            std::vector<std::string> out;
            std::size_t start = 0u;
            while (start <= raw.size()) {
                const std::size_t sep = raw.find(':', start);
                const std::string_view tok = detail::hunt::trimAscii(
                    sep == std::string_view::npos ? raw.substr(start) : raw.substr(start, sep - start));
                if (!tok.empty() && !detail::hunt::iequalsAscii(tok, "none")) {
                    out.emplace_back(tok);
                }
                if (sep == std::string_view::npos) break;
                start = sep + 1u;
            }
            return out;
        };
        if (const auto it = obj.fieldsLower.find("angerreaction"); it != obj.fieldsLower.end()) {
            spec.angerReactions = parseReactionList(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("waryreaction"); it != obj.fieldsLower.end()) {
            spec.waryReactions = parseReactionList(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("hungerreaction"); it != obj.fieldsLower.end()) {
            spec.hungerReactions = parseReactionList(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("parentreaction"); it != obj.fieldsLower.end()) {
            spec.parentReactions = parseReactionList(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("stundelaytime"); it != obj.fieldsLower.end()) {
            spec.stunDelayTimeMs = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("attackdamage"); it != obj.fieldsLower.end()) {
            spec.attackDamage = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("fearpain"); it != obj.fieldsLower.end()) {
            spec.fearPain = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("angerpain"); it != obj.fieldsLower.end()) {
            spec.angerPain = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        auto parseRangeField = [&](const char* key, DinosaurStatRange& dst) {
            if (const auto it = obj.fieldsLower.find(key); it != obj.fieldsLower.end()) {
                dst = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
            }
        };
        parseRangeField("minblooddroprate", spec.minBloodDropRateMs);
        parseRangeField("maxblooddroprate", spec.maxBloodDropRateMs);
        parseRangeField("minblooddroptime", spec.minBloodDropTimeMs);
        parseRangeField("maxblooddroptime", spec.maxBloodDropTimeMs);
        parseRangeField("bloodsize", spec.bloodSize);
        parseRangeField("footprintscale", spec.footPrintScale);
        parseRangeField("fearanygun", spec.fearAnyGun);
        parseRangeField("feartranqpistol", spec.fearTranqPistol);
        parseRangeField("fearshotgun", spec.fearShotgun);
        parseRangeField("fearsonicgun", spec.fearSonicGun);
        parseRangeField("fearelectronrod", spec.fearElectronRod);
        parseRangeField("feartranqrifle", spec.fearTranqRifle);
        parseRangeField("fearshrinkray", spec.fearShrinkRay);
        parseRangeField("fearfoamgun", spec.fearFoamGun);
        parseRangeField("fearrifle", spec.fearRifle);
        parseRangeField("fearstasisgun", spec.fearStasisGun);
        parseRangeField("fearrailgun", spec.fearRailGun);
        parseRangeField("angeranygun", spec.angerAnyGun);
        parseRangeField("angertranqpistol", spec.angerTranqPistol);
        parseRangeField("angershotgun", spec.angerShotgun);
        parseRangeField("angersonicgun", spec.angerSonicGun);
        parseRangeField("angerelectronrod", spec.angerElectronRod);
        parseRangeField("angertranqrifle", spec.angerTranqRifle);
        parseRangeField("angershrinkray", spec.angerShrinkRay);
        parseRangeField("angerfoamgun", spec.angerFoamGun);
        parseRangeField("angerrifle", spec.angerRifle);
        parseRangeField("angerstasisgun", spec.angerStasisGun);
        parseRangeField("angerrailgun", spec.angerRailGun);
        if (const auto it = obj.fieldsLower.find("deathdropsounddelay"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.deathDropSoundDelay = static_cast<float>(*v);
                spec.hasDeathDropSoundDelay = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("treecoldistance"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.treeColDistance = static_cast<float>(*v);
                spec.hasTreeColDistance = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("minhearingrange"); it != obj.fieldsLower.end()) {
            spec.minHearingRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("maxhearingrange"); it != obj.fieldsLower.end()) {
            spec.maxHearingRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("minsightrange"); it != obj.fieldsLower.end()) {
            spec.minSightRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("maxsightrange"); it != obj.fieldsLower.end()) {
            spec.maxSightRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("minscentrange"); it != obj.fieldsLower.end()) {
            spec.minScentRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("maxscentrange"); it != obj.fieldsLower.end()) {
            spec.maxScentRange = parseDinosaurStatRange(detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("walkspeed"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.walkSpeed = static_cast<float>(*v);
                spec.hasWalkSpeed = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("runspeed"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.runSpeed = static_cast<float>(*v);
                spec.hasRunSpeed = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("walkturnrate"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.walkTurnRateDeg = static_cast<float>(*v);
                spec.hasWalkTurnRate = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("runturnrate"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.runTurnRateDeg = static_cast<float>(*v);
                spec.hasRunTurnRate = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("attackturnrate"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.attackTurnRateDeg = static_cast<float>(*v);
                spec.hasAttackTurnRate = true;
            }
        }
        if (const auto it = obj.fieldsLower.find("damagerange"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value() && std::isfinite(*v)) {
                spec.damageRange = static_cast<float>(*v);
                spec.hasDamageRange = true;
            }
        }

        constexpr std::array<const char*, 3> kSkinGroupKeys = {
            "skingroup00", "skingroup01", "skingroup02"};
        constexpr std::array<const char*, 3> kFemaleSkinKeys = {
            "femaleskin00", "femaleskin01", "femaleskin02"};
        constexpr std::array<const char*, 3> kCorpseSkinKeys = {
            "corpseskin00", "corpseskin01", "corpseskin02"};
        constexpr std::array<const char*, 3> kHoloSkinKeys = {
            "holoskin00", "holoskin01", "holoskin02"};

        for (std::size_t i = 0u; i < 3u; ++i) {
            if (const auto it = obj.fieldsLower.find(kSkinGroupKeys[i]); it != obj.fieldsLower.end()) {
                spec.skinGroups[i] = detail::hunt::sssValueToString(it->second);
            }
            if (const auto it = obj.fieldsLower.find(kFemaleSkinKeys[i]); it != obj.fieldsLower.end()) {
                spec.femaleSkins[i] = detail::hunt::sssValueToString(it->second);
            }
            if (const auto it = obj.fieldsLower.find(kCorpseSkinKeys[i]); it != obj.fieldsLower.end()) {
                spec.corpseSkins[i] = detail::hunt::sssValueToString(it->second);
            }
            if (const auto it = obj.fieldsLower.find(kHoloSkinKeys[i]); it != obj.fieldsLower.end()) {
                spec.holoSkins[i] = detail::hunt::sssValueToString(it->second);
            }
        }
        constexpr std::array<const char*, kOriginalSoundMaxDinoFootSounds> kFootSoundKeys = {
            "footsound00", "footsound01", "footsound02", "footsound03"};
        for (std::size_t i = 0u; i < kOriginalSoundMaxDinoFootSounds; ++i) {
            if (const auto it = obj.fieldsLower.find(kFootSoundKeys[i]); it != obj.fieldsLower.end()) {
                spec.footSounds[i] = detail::hunt::sssValueToString(it->second);
            }
        }
        constexpr std::array<const char*, kOriginalSoundMaxDinoSplashSounds> kSplashSoundKeys = {
            "splashsound00", "splashsound01"};
        for (std::size_t i = 0u; i < kSplashSoundKeys.size(); ++i) {
            if (const auto it = obj.fieldsLower.find(kSplashSoundKeys[i]); it != obj.fieldsLower.end()) {
                spec.splashSounds[i] = detail::hunt::sssValueToString(it->second);
            }
        }
        if (const auto it = obj.fieldsLower.find("animstand"); it != obj.fieldsLower.end()) {
            spec.standAnim = detail::hunt::sssValueToString(it->second);
        }

        script.dinosaurs.push_back(std::move(spec));
    }

    return script;
}

inline DinosaurScript parseDinosaurScript(std::string_view text) {
    return parseDinosaurScript(sss::parse(text));
}

// ---------------------------------------------------------------------------
// Zone Section 10 Region Classification & Polygon Sampling
// ---------------------------------------------------------------------------

struct HuntRegion {
    std::size_t regionIndex = 0u;
    std::string name;
    HuntRegionKind kind = HuntRegionKind::Unknown;
    std::uint32_t kindBitmask = 0u;
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    std::string speciesRaw;
    std::vector<ZoneMap::RegionPoint> polygon;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
    bool hasValidPolygon = false;

    // Verified SZoneActor::ContainsXZ (004DB0EF):
    // AABB guard followed by division-free vertical-X ray-cast (Bob Stein algorithm):
    // for each edge (xold,zold)->(xnew,znew), order endpoints so x1 <= x2, and toggle
    // when (xnew < x) == (x <= xold) and (z - z1)*(x2 - x1) < (z2 - z1)*(x - x1).
    bool containsXZ(float x, float z) const noexcept {
        if (!hasValidPolygon || !std::isfinite(x) || !std::isfinite(z)) {
            return false;
        }
        if (x < minX || x > maxX || z < minZ || z > maxZ) {
            return false;
        }
        const std::size_t n = polygon.size();
        float xold = polygon[n - 1u].x;
        float zold = polygon[n - 1u].z;
        bool inside = false;
        for (std::size_t i = 0u; i < n; ++i) {
            const float xnew = polygon[i].x;
            const float znew = polygon[i].z;
            float x1 = 0.0f;
            float z1 = 0.0f;
            float x2 = 0.0f;
            float z2 = 0.0f;
            if (xnew > xold) {
                x1 = xold;
                z1 = zold;
                x2 = xnew;
                z2 = znew;
            } else {
                x1 = xnew;
                z1 = znew;
                x2 = xold;
                z2 = zold;
            }
            if ((xnew < x) == (x <= xold)) {
                const double lhs =
                    (static_cast<double>(z) - static_cast<double>(z1)) *
                    (static_cast<double>(x2) - static_cast<double>(x1));
                const double rhs =
                    (static_cast<double>(z2) - static_cast<double>(z1)) *
                    (static_cast<double>(x) - static_cast<double>(x1));
                if (lhs < rhs) {
                    inside = !inside;
                }
            }
            xold = xnew;
            zold = znew;
        }
        return inside;
    }

    // Verified SZoneActor::GetRandomPoint (004DADFF):
    // Up to 1000 (0x3E8) AABB rejection attempts sampling X then Z via RandFloatRange.
    std::optional<ZoneMap::RegionPoint> sampleRandomPoint(
        HuntRng& rng,
        std::uint32_t maxAttempts = kHuntMaxTerritorySampleAttempts) const noexcept {
        if (!hasValidPolygon) {
            return std::nullopt;
        }
        for (std::uint32_t attempt = 0u; attempt < maxAttempts; ++attempt) {
            const float x = static_cast<float>(
                rng.randFloatRange(static_cast<double>(minX), static_cast<double>(maxX)));
            const float z = static_cast<float>(
                rng.randFloatRange(static_cast<double>(minZ), static_cast<double>(maxZ)));
            if (containsXZ(x, z)) {
                return ZoneMap::RegionPoint{x, z};
            }
        }
        return std::nullopt;
    }
};

// Decodes ZoneMap::regions (Section 10) into classified HuntRegions matching
// SGameWorld_LoadRegions (00475B3F..00476071) and SZoneActor::Init (004DA9E9..004DAB57).
inline std::vector<HuntRegion> decodeHuntRegions(const ZoneMap& map) {
    std::vector<HuntRegion> out;
    out.reserve(map.regions.size());

    for (std::size_t i = 0u; i < map.regions.size(); ++i) {
        const ZoneMap::Region& src = map.regions[i];
        HuntRegion reg{};
        reg.regionIndex = i;
        reg.name = src.name;
        reg.polygon = src.polygon;

        std::string territorySpeciesRaw;
        std::string nestSpeciesRaw;

        for (const auto& kv : src.pairs) {
            const std::string keyLower = detail::hunt::toLowerAscii(detail::hunt::trimAscii(kv.first));
            if (detail::hunt::startsWithAscii(keyLower, "food")) {
                reg.kindBitmask |= kHuntRegionBitFood;
            }
            if (detail::hunt::startsWithAscii(keyLower, "territory")) {
                reg.kindBitmask |= kHuntRegionBitTerritory;
                territorySpeciesRaw = kv.second;
            }
            if (detail::hunt::startsWithAscii(keyLower, "visibility")) {
                reg.kindBitmask |= kHuntRegionBitVisibility;
            }
            if (detail::hunt::startsWithAscii(keyLower, "scent")) {
                reg.kindBitmask |= kHuntRegionBitScent;
            }
            if (detail::hunt::startsWithAscii(keyLower, "sound")) {
                reg.kindBitmask |= kHuntRegionBitSound;
            }
            if (detail::hunt::startsWithAscii(keyLower, "bland")) {
                reg.kindBitmask |= kHuntRegionBitBland;
            }
            if (detail::hunt::startsWithAscii(keyLower, "nest")) {
                reg.kindBitmask |= kHuntRegionBitNest;
                nestSpeciesRaw = kv.second;
            }
            if (detail::hunt::startsWithAscii(keyLower, "fish")) {
                reg.kindBitmask |= kHuntRegionBitFish;
            }
            if (detail::hunt::startsWithAscii(keyLower, "dragonfly")) {
                reg.kindBitmask |= kHuntRegionBitDragonFly;
            }
        }

        // Exact 00475F47..00476071 if/else-if priority chain:
        // Food (0x01) > Territory (0x02) > Bland (0x20) > Nest (0x40) >
        // Visibility (0x04) > Scent (0x08) > Sound (0x10) > Fish (0x80) > DragonFly (0x100).
        // A region carrying both Food and Territory is classified as Food and is NOT
        // registered in SAnimalWorld::GetTerritoryList() (00451380).
        if ((reg.kindBitmask & kHuntRegionBitFood) != 0u) {
            reg.kind = HuntRegionKind::Food;
        } else if ((reg.kindBitmask & kHuntRegionBitTerritory) != 0u) {
            reg.kind = HuntRegionKind::Territory;
            reg.speciesRaw = territorySpeciesRaw;
            reg.species = detail::hunt::parseHuntSpeciesWithAliases(territorySpeciesRaw);
        } else if ((reg.kindBitmask & kHuntRegionBitBland) != 0u) {
            reg.kind = HuntRegionKind::Bland;
        } else if ((reg.kindBitmask & kHuntRegionBitNest) != 0u) {
            reg.kind = HuntRegionKind::Nest;
            reg.speciesRaw = nestSpeciesRaw;
            reg.species = detail::hunt::parseHuntSpeciesWithAliases(nestSpeciesRaw);
        } else if ((reg.kindBitmask & kHuntRegionBitVisibility) != 0u) {
            reg.kind = HuntRegionKind::Visibility;
        } else if ((reg.kindBitmask & kHuntRegionBitScent) != 0u) {
            reg.kind = HuntRegionKind::Scent;
        } else if ((reg.kindBitmask & kHuntRegionBitSound) != 0u) {
            reg.kind = HuntRegionKind::Sound;
        } else if ((reg.kindBitmask & kHuntRegionBitFish) != 0u) {
            reg.kind = HuntRegionKind::Fish;
        } else if ((reg.kindBitmask & kHuntRegionBitDragonFly) != 0u) {
            reg.kind = HuntRegionKind::DragonFly;
        }

        if (reg.polygon.size() >= 3u) {
            bool allFinite = true;
            float minX = reg.polygon[0].x;
            float maxX = reg.polygon[0].x;
            float minZ = reg.polygon[0].z;
            float maxZ = reg.polygon[0].z;
            for (const auto& pt : reg.polygon) {
                if (!std::isfinite(pt.x) || !std::isfinite(pt.z)) {
                    allFinite = false;
                    break;
                }
                if (pt.x < minX) minX = pt.x;
                if (pt.x > maxX) maxX = pt.x;
                if (pt.z < minZ) minZ = pt.z;
                if (pt.z > maxZ) maxZ = pt.z;
            }
            if (allFinite) {
                reg.minX = minX;
                reg.maxX = maxX;
                reg.minZ = minZ;
                reg.maxZ = maxZ;
                reg.hasValidPolygon = true;
            }
        }

        out.push_back(std::move(reg));
    }

    return out;
}

// ---------------------------------------------------------------------------
// Ground Height Query (ZoneMap::surfaces -> 0044DF21)
// ---------------------------------------------------------------------------

struct HuntGroundQueryResult {
    bool hasGround = false;
    float groundY = 0.0f;
    unsigned surfaceCode = 0u;
    std::optional<std::uint32_t> faceIndex;
};

inline HuntGroundQueryResult queryHuntGroundHeight(
    const ZoneMap& map,
    float x,
    float z,
    HuntGroundSurfacePolicy policy = HuntGroundSurfacePolicy::TerrainCode07Highest,
    std::optional<double> maxSurfaceY = std::nullopt) {
    HuntGroundQueryResult res{};
    if (!std::isfinite(x) || !std::isfinite(z)) {
        return res;
    }
    if (maxSurfaceY.has_value() && !std::isfinite(*maxSurfaceY)) {
        return res;
    }
    const auto crossings = map.surfaces(static_cast<double>(x), static_cast<double>(z));
    if (crossings.empty()) {
        return res;
    }

    constexpr unsigned kCodeTerrain = 0x07u;
    constexpr unsigned kCodeTerrainBit = 0x04u;
    constexpr unsigned kCodeWater = 0x43u;

    bool foundAny = false;
    double bestAnyY = 0.0;
    unsigned bestAnyCode = 0u;
    unsigned bestAnyFace = 0u;

    bool foundAnyBelow = false;
    double bestAnyBelowY = 0.0;
    unsigned bestAnyBelowCode = 0u;
    unsigned bestAnyBelowFace = 0u;

    bool foundTerrain07 = false;
    double bestTerrain07Y = 0.0;
    unsigned bestTerrain07Code = 0u;
    unsigned bestTerrain07Face = 0u;

    bool foundTerrainBit = false;
    double bestTerrainBitY = 0.0;
    unsigned bestTerrainBitCode = 0u;
    unsigned bestTerrainBitFace = 0u;

    bool foundWater = false;
    double bestWaterY = 0.0;
    unsigned bestWaterCode = 0u;
    unsigned bestWaterFace = 0u;

    for (const auto& c : crossings) {
        if (!std::isfinite(c.y)) {
            continue;
        }
        const unsigned code8 = c.code & 0xFFu;
        // Verified 004E84A0 (4E8672/4E880C/4E89A6/4E8B7A): bestAnyY tracks the globally
        // highest surface crossing without rayStartY filtering, used as fallback when flags == 0.
        if (!foundAny || c.y > bestAnyY) {
            bestAnyY = c.y;
            bestAnyCode = c.code;
            bestAnyFace = c.face;
            foundAny = true;
        }
        // Verified 004E84A0 (4E8714/4E873E/4E88AF/4E88D9/4E8A43/4E8A6D/4E8C14/4E8C3E):
        // predicate-filtered slots only accept crossings strictly below rayStartY.
        if (maxSurfaceY.has_value() && !(c.y < *maxSurfaceY)) {
            continue;
        }
        if (!foundAnyBelow || c.y > bestAnyBelowY) {
            bestAnyBelowY = c.y;
            bestAnyBelowCode = c.code;
            bestAnyBelowFace = c.face;
            foundAnyBelow = true;
        }
        if (code8 == kCodeTerrain && (!foundTerrain07 || c.y > bestTerrain07Y)) {
            bestTerrain07Y = c.y;
            bestTerrain07Code = c.code;
            bestTerrain07Face = c.face;
            foundTerrain07 = true;
        }
        if ((code8 & kCodeTerrainBit) == kCodeTerrainBit &&
            (!foundTerrainBit || c.y > bestTerrainBitY)) {
            bestTerrainBitY = c.y;
            bestTerrainBitCode = c.code;
            bestTerrainBitFace = c.face;
            foundTerrainBit = true;
        }
        if (code8 == kCodeWater && (!foundWater || c.y > bestWaterY)) {
            bestWaterY = c.y;
            bestWaterCode = c.code;
            bestWaterFace = c.face;
            foundWater = true;
        }
    }

    if (!foundAny) {
        return res;
    }

    double chosenY = bestAnyY;
    unsigned chosenCode = bestAnyCode;
    unsigned chosenFace = bestAnyFace;

    if (policy == HuntGroundSurfacePolicy::TerrainCode07Highest) {
        if (foundTerrain07) {
            chosenY = bestTerrain07Y;
            chosenCode = bestTerrain07Code;
            chosenFace = bestTerrain07Face;
        } else if (foundTerrainBit) {
            chosenY = bestTerrainBitY;
            chosenCode = bestTerrainBitCode;
            chosenFace = bestTerrainBitFace;
        }
    } else if (policy == HuntGroundSurfacePolicy::WaterOrTerrainStock1001) {
        if (foundWater) {
            chosenY = bestWaterY;
            chosenCode = bestWaterCode;
            chosenFace = bestWaterFace;
        } else if (foundTerrainBit) {
            chosenY = bestTerrainBitY;
            chosenCode = bestTerrainBitCode;
            chosenFace = bestTerrainBitFace;
        }
    } else if (policy == HuntGroundSurfacePolicy::HighestAnySurface) {
        if (foundAnyBelow) {
            chosenY = bestAnyBelowY;
            chosenCode = bestAnyBelowCode;
            chosenFace = bestAnyBelowFace;
        }
    } else if (policy == HuntGroundSurfacePolicy::StockSlotZeroHighest) {
        if (foundTerrainBit) {
            chosenY = bestTerrainBitY;
            chosenCode = bestTerrainBitCode;
            chosenFace = bestTerrainBitFace;
        } else if (foundWater) {
            chosenY = bestWaterY;
            chosenCode = bestWaterCode;
            chosenFace = bestWaterFace;
        }
    }

    const float outY = static_cast<float>(chosenY);
    if (!std::isfinite(outY)) {
        return res;
    }
    res.hasGround = true;
    res.groundY = (outY == 0.0f) ? 0.0f : outY;
    res.surfaceCode = chosenCode;
    res.faceIndex = static_cast<std::uint32_t>(chosenFace);
    return res;
}

// ---------------------------------------------------------------------------
// Initial Spawn Orientation / Terrain Slope Pitch (0040B684 -> 0040EFAE -> 0040C741)
// ---------------------------------------------------------------------------

// Computes a unit Section 23 triangle normal matching 004F5152 -> 004F44E0:
// normalize((v1 - v0) x (v1 - v2)). Returns nullopt for invalid or degenerate triangles.
inline std::optional<std::array<float, 3>> computeZoneTriangleNormal(
    const ZoneMap& map,
    std::size_t faceIndex) noexcept {
    if (faceIndex >= map.triangles.size()) {
        return std::nullopt;
    }
    const ZoneMap::Triangle& tri = map.triangles[faceIndex];
    const std::size_t i0 = tri.vertices[0];
    const std::size_t i1 = tri.vertices[1];
    const std::size_t i2 = tri.vertices[2];
    if (i0 >= map.vertices.size() || i1 >= map.vertices.size() || i2 >= map.vertices.size()) {
        return std::nullopt;
    }
    const Point& p0 = map.vertices[i0].position;
    const Point& p1 = map.vertices[i1].position;
    const Point& p2 = map.vertices[i2].position;
    if (!std::isfinite(p0.x) || !std::isfinite(p0.y) || !std::isfinite(p0.z) ||
        !std::isfinite(p1.x) || !std::isfinite(p1.y) || !std::isfinite(p1.z) ||
        !std::isfinite(p2.x) || !std::isfinite(p2.y) || !std::isfinite(p2.z)) {
        return std::nullopt;
    }
    const double e1x = static_cast<double>(p1.x) - static_cast<double>(p0.x);
    const double e1y = static_cast<double>(p1.y) - static_cast<double>(p0.y);
    const double e1z = static_cast<double>(p1.z) - static_cast<double>(p0.z);
    const double e2x = static_cast<double>(p1.x) - static_cast<double>(p2.x);
    const double e2y = static_cast<double>(p1.y) - static_cast<double>(p2.y);
    const double e2z = static_cast<double>(p1.z) - static_cast<double>(p2.z);

    const double nx = e1y * e2z - e1z * e2y;
    const double ny = e1z * e2x - e1x * e2z;
    const double nz = e1x * e2y - e1y * e2x;
    const double lenSq = nx * nx + ny * ny + nz * nz;
    if (!std::isfinite(lenSq) || lenSq <= 0.0) {
        return std::nullopt;
    }
    const double invLen = 1.0 / std::sqrt(lenSq);
    const float fnx = static_cast<float>(nx * invLen);
    const float fny = static_cast<float>(ny * invLen);
    const float fnz = static_cast<float>(nz * invLen);
    if (!std::isfinite(fnx) || !std::isfinite(fny) || !std::isfinite(fnz)) {
        return std::nullopt;
    }
    return std::array<float, 3>{
        (fnx == 0.0f) ? 0.0f : fnx,
        (fny == 0.0f) ? 0.0f : fny,
        (fnz == 0.0f) ? 0.0f : fnz,
    };
}

// Verified SActor::GetTerrainSlopeAngle (0040C741, SDinosaur::vtable+0x28) -> 0040EFAE:
//   1. Heading unit vector dir = (sin(yaw), 0, cos(yaw)) (00572620).
//   2. side = normal x dir; slopeDir = side x normal = (normal x dir) x normal
//      (005BB280 / [0x79E0AC]; invariant to +/-normal sign).
//   3. Signed slope pitch atan2(slopeDir.y, hypot(slopeDir.x, slopeDir.z)) in [-pi/2, +pi/2],
//      trig-identical to 00572680 -> 00572700 -> 0040EFAE's [0, 2*pi) wrapped pitch consumed
//      by MatRotEuler (+pitch, -yaw, -roll) at 00501A43..00501A5E / 005BCD90.
// Returns 0.0f for degenerate or non-finite inputs.
inline float computeHuntTerrainSlopePitchRadians(
    const std::array<float, 3>& surfaceNormal,
    float yawRadians = kHuntDefaultInitialYawRadians) noexcept {
    if (!std::isfinite(surfaceNormal[0]) || !std::isfinite(surfaceNormal[1]) ||
        !std::isfinite(surfaceNormal[2]) || !std::isfinite(yawRadians)) {
        return kHuntDefaultInitialPitchRadians;
    }
    const double nLenSq =
        static_cast<double>(surfaceNormal[0]) * static_cast<double>(surfaceNormal[0]) +
        static_cast<double>(surfaceNormal[1]) * static_cast<double>(surfaceNormal[1]) +
        static_cast<double>(surfaceNormal[2]) * static_cast<double>(surfaceNormal[2]);
    if (!std::isfinite(nLenSq) || nLenSq <= 0.0) {
        return kHuntDefaultInitialPitchRadians;
    }
    const double invNLen = 1.0 / std::sqrt(nLenSq);
    const double nx = static_cast<double>(surfaceNormal[0]) * invNLen;
    const double ny = static_cast<double>(surfaceNormal[1]) * invNLen;
    const double nz = static_cast<double>(surfaceNormal[2]) * invNLen;

    const double dx = std::sin(static_cast<double>(yawRadians));
    const double dz = std::cos(static_cast<double>(yawRadians));

    // side = normal x dir (with dir.y == 0)
    const double sx = ny * dz;
    const double sy = nz * dx - nx * dz;
    const double sz = -ny * dx;

    // slopeDir = side x normal = (normal x dir) x normal
    const double rx = sy * nz - sz * ny;
    const double ry = sz * nx - sx * nz;
    const double rz = sx * ny - sy * nx;

    const double slopeLenSq = rx * rx + ry * ry + rz * rz;
    if (!std::isfinite(slopeLenSq) || slopeLenSq <= 1e-18) {
        return kHuntDefaultInitialPitchRadians;
    }
    const double horiz = std::hypot(rx, rz);
    const double pitch = std::atan2(ry, horiz);
    const float out = static_cast<float>(pitch);
    if (!std::isfinite(out) || out == 0.0f) {
        return 0.0f;
    }
    return out;
}

struct HuntSlopePitchQueryResult {
    bool hasSurfaceNormal = false;
    unsigned surfaceCode = 0u;
    std::optional<std::uint32_t> faceIndex;
    std::array<float, 3> surfaceNormal{0.0f, 1.0f, 0.0f};
    float pitchRadians = kHuntDefaultInitialPitchRadians;
};

// Verified SDinosaur::vtable+0x28 (0040C741(0.0f)) -> SurfaceQuery_Init(&pos, 0) (00403C99) ->
// Parser_QuerySurface_1E4 (004E84A0) -> GetNormal(0) (00403FD7; ClipToWater 00408F10 == 0):
// queries slot-0 surface normal (highest (code & 0x04) == 0x04 strictly below posY + 0.01/16.0;
// or global highest any when all 4 stock slots {0x04, 0x43, 0x01, 0x08} miss at 004E8CC9).
// Fails safe to hasSurfaceNormal=false / pitchRadians=0.0f when flags != 0 and bit 0 is clear.
inline HuntSlopePitchQueryResult queryHuntInitialSlopePitch(
    const ZoneMap& map,
    float x,
    float posY,
    float z,
    float yawRadians = kHuntDefaultInitialYawRadians) {
    HuntSlopePitchQueryResult res{};
    if (!std::isfinite(x) || !std::isfinite(posY) || !std::isfinite(z) ||
        !std::isfinite(yawRadians)) {
        return res;
    }
    const auto crossings = map.surfaces(static_cast<double>(x), static_cast<double>(z));
    if (crossings.empty()) {
        return res;
    }

    const double rayCeilingY =
        static_cast<double>(posY) + (kHuntSurfaceRayOffsetWorld / kHuntWorldUnitScale);
    if (!std::isfinite(rayCeilingY)) {
        return res;
    }

    constexpr unsigned kMaskSlot0 = 0x04u; // predModeArr[0]=1 (AllBits)
    constexpr unsigned kMaskSlot1 = 0x43u; // predModeArr[1]=0 (Exact)
    constexpr unsigned kMaskSlot2 = 0x01u; // predModeArr[2]=0 (Exact)
    constexpr unsigned kMaskSlot3 = 0x08u; // predModeArr[3]=1 (AllBits)

    bool foundAny = false;
    double bestAnyY = 0.0;
    unsigned bestAnyCode = 0u;
    unsigned bestAnyFace = 0u;

    bool foundSlot0 = false;
    double bestSlot0Y = 0.0;
    unsigned bestSlot0Code = 0u;
    unsigned bestSlot0Face = 0u;

    std::uint32_t slotFlags = 0u;

    for (const auto& c : crossings) {
        if (!std::isfinite(c.y)) {
            continue;
        }
        const unsigned code8 = c.code & 0xFFu;
        if (!foundAny || c.y > bestAnyY) {
            bestAnyY = c.y;
            bestAnyCode = c.code;
            bestAnyFace = c.face;
            foundAny = true;
        }
        if (!(c.y < rayCeilingY)) {
            continue;
        }
        if ((code8 & kMaskSlot0) == kMaskSlot0) {
            slotFlags |= 0x1u;
            if (!foundSlot0 || c.y > bestSlot0Y) {
                bestSlot0Y = c.y;
                bestSlot0Code = c.code;
                bestSlot0Face = c.face;
                foundSlot0 = true;
            }
        }
        if (code8 == kMaskSlot1) {
            slotFlags |= 0x2u;
        }
        if (code8 == kMaskSlot2) {
            slotFlags |= 0x4u;
        }
        if ((code8 & kMaskSlot3) == kMaskSlot3) {
            slotFlags |= 0x8u;
        }
    }

    unsigned chosenCode = 0u;
    unsigned chosenFace = 0u;
    bool haveChoice = false;
    if ((slotFlags & 0x1u) != 0u && foundSlot0) {
        chosenCode = bestSlot0Code;
        chosenFace = bestSlot0Face;
        haveChoice = true;
    } else if (slotFlags == 0u && foundAny) {
        // Verified 004E8CC9..004E8D12: when flags == 0, bestAny normal is copied to all slots.
        chosenCode = bestAnyCode;
        chosenFace = bestAnyFace;
        haveChoice = true;
    }
    if (!haveChoice) {
        return res;
    }

    const auto normal = computeZoneTriangleNormal(map, chosenFace);
    if (!normal.has_value()) {
        return res;
    }
    res.hasSurfaceNormal = true;
    res.surfaceCode = chosenCode;
    res.faceIndex = static_cast<std::uint32_t>(chosenFace);
    res.surfaceNormal = *normal;
    res.pitchRadians = computeHuntTerrainSlopePitchRadians(*normal, yawRadians);
    return res;
}

// ---------------------------------------------------------------------------
// Frame-Zero Hunt Spawner Options & Independent Output Records
// ---------------------------------------------------------------------------

struct HuntSpawnOptions {
    // Required for random/trophy missions (numNeed > 0): explicit 1..numNeed selection.
    // Never invented; omitting or passing an out-of-range index throws.
    std::optional<int> needIndex;

    // Optional override for time-of-day hour (0..23) used in 0044E875 stat interpolation.
    // Defaults to MissionSpec::timeOfDayHour.
    std::optional<int> timeOfDayHourOverride;

    // Optional hunter progression rank used when unlockPolicy == MissionRankGate.
    // Defaults to MissionSpec::missionRank.
    std::optional<int> hunterMissionRank;

    // Optional Dino.cat catalog used to resolve canonical .ssm paths via resolveDinosaurAnimalModel.
    // When nullptr, model is populated with the 00447EEA lookup key "ModelFiles/Animals/<Species>".
    const Catalog* catalog = nullptr;

    // Initial value for global actor name counter [0x70ECE0] ("Dino-<Species><N>").
    std::uint32_t initialActorCounter = 0u;

    // Explicit policies (defaults match proven 1.0.0.1 behavior where verified):
    HuntSpeciesListPolicy speciesListPolicy = HuntSpeciesListPolicy::PreserveDuplicates;
    HuntSpeciesAliasPolicy speciesAliasPolicy = HuntSpeciesAliasPolicy::StockExactUnlockCheck;
    HuntUnlockPolicy unlockPolicy = HuntUnlockPolicy::AllUnlocked;
    HuntTerritoryOrderPolicy territoryOrderPolicy = HuntTerritoryOrderPolicy::SectionOrderAddTail;
    HuntHerdOrderPolicy herdOrderPolicy = HuntHerdOrderPolicy::PreserveCreationOrder;
    HuntGroundSurfacePolicy groundSurfacePolicy = HuntGroundSurfacePolicy::TerrainCode07Highest;
    HuntWorldBoundsClampPolicy worldBoundsClampPolicy = HuntWorldBoundsClampPolicy::Stock0044DE11Clamp;
    HuntFlightHeightPolicy flightHeightPolicy = HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight;

    // Verified .rdata constants at 0044DF46/0044E2DB ([0x5C1638]=0.1f) and 0044DFEB ([0x5C1674]=5.0f).
    float flightHeightThreshold = kHuntFlightHeightThreshold;
    float flyerCeilingSlack = kHuntFlyerCeilingSlack;
};

// Independent frame-zero dinosaur spawn record for downstream renderer/simulation integration.
struct HuntDinosaurSpawn {
    std::string actorName;                // "Dino-<Species><counter>" (004480B2..0044816F)
    std::size_t herdIndex = 0u;
    std::size_t memberIndexInHerd = 0u;
    bool isLeader = false;

    DinosaurSpecies species = DinosaurSpecies::Unknown;
    std::string speciesName;              // Canonical Dinosaurs.sss species name
    std::string model;                    // Resolved .ssm path (with Catalog) or "ModelFiles/Animals/<Species>"
    bool modelResolvedFromCatalog = false;

    DinosaurSex sex = DinosaurSex::Male;
    std::vector<HuntSkinOverride> skinOverrides; // Empty for Male; SkinGroup0i -> FemaleSkin0i for Female (00449933)
    std::string standAnim;                // Animstand from Dinosaurs.sss

    float scale = 1.0f;                   // SActor+0xE4 = interpolatedSize / 100.0f (00449F63..00449F86 -> 0040E986 -> 0040B899); exact 1.0x raw-.zon scale since [0x5ED758] == [parser+0xA4] == 16.0f
    float ssmBaseScale = kHuntSsmBaseScale; // SSMInst+0xB8 = [0x5ED758] = 16.0f at spawn/render (overwritten from static 8.0f by 0047AF77..0047AF86 from [parser+0xA4] = [0x5C2A18] = 16.0f)

    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float pitchRadians = kHuntDefaultInitialPitchRadians; // Proven 0040B684 -> 0040EFAE -> SDinosaur::vtable+0x28 (0040C741(0.0f)) slot-0 terrain slope pitch at spawn (OnGround=1, PitchToSlope=1)
    float yawRadians = kHuntDefaultInitialYawRadians;     // Proven 0.0f at spawn (SActor_ctor 00409A16 -> 00409C4A, SActor::UpdateRenderObj 0040B695..0040B6BD via 00403200)
    float rollRadians = kHuntDefaultInitialRollRadians;   // Proven 0.0f at spawn (SDinosaur_ctor 00448FB1 clears RollToSlope 00425A90(this, 0) -> 00410DC0==0 -> 0040B71D via 00403220)
    bool hasInitialSlopePitch = false;                    // True iff 0040C741 slot-0 (or flags==0 bestAny) surface normal resolved at spawn

    // Provenance & diagnostics:
    float groundY = 0.0f;
    bool hasResolvedGround = false;
    unsigned groundSurfaceCode = 0u;
    float flightHeight = 0.0f;
    float randFactor = 0.0f;              // SDinosaur+0x1D4 in [0, 1] (00449BF6)
    float interpolatedSize = 100.0f;
    float interpolatedWeight = 0.0f;
    std::optional<std::size_t> sourceRegionIndex; // Winning Section 10 region index, if any
    std::string sourceRegionName;
    bool usedMapFallback = false;
    bool territorySampleExhausted = false;
    bool clampedToWorldBounds = false;
};

struct HuntHerdSummary {
    std::size_t herdIndex = 0u;
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    std::string speciesName;
    std::size_t memberCount = 0u;
    std::size_t matchingTerritoryCount = 0u;
    std::optional<std::size_t> winningRegionIndex;
    bool usedMapFallback = false;
    bool territorySampleExhausted = false;
};

struct HuntSpawnResult {
    std::string missionName;
    std::string mapName;
    std::uint32_t seed = 0u;
    int timeOfDayHour = 12;
    int timeOfDayMinute = 0;
    int timeOfDaySeconds = 12 * 3600;
    std::optional<int> selectedNeedIndex;
    std::vector<std::string> requestedSpeciesRaw;
    std::vector<DinosaurSpecies> spawnedSpecies;
    std::vector<HuntHerdSummary> herds;
    std::vector<HuntDinosaurSpawn> spawns;
    std::uint64_t rngDraws = 0u;
    std::uint32_t finalRngState = 0u;
    std::vector<std::string> diagnostics;
};

// Assembles the ordered species list for a mission (00478352 -> 004AB2AE then 0047835E -> 004AB349).
// Requires an explicit needIndex (1..numNeed) for random/trophy missions (never invents one).
inline std::vector<std::string> collectMissionSpeciesNames(
    const MissionSpec& mission,
    std::optional<int> needIndex = std::nullopt,
    HuntSpeciesListPolicy listPolicy = HuntSpeciesListPolicy::PreserveDuplicates,
    HuntSpeciesAliasPolicy aliasPolicy = HuntSpeciesAliasPolicy::StockExactUnlockCheck) {
    const std::vector<MissionTrigger>* activeTriggers = nullptr;
    if (mission.usesNeedGroups()) {
        require(needIndex.has_value(),
                "random/trophy mission requires an explicit needIndex (1..numNeed)");
        require(*needIndex >= 1 && *needIndex <= static_cast<int>(mission.needGroups.size()),
                "mission needIndex out of range");
        activeTriggers = &mission.needGroups[static_cast<std::size_t>(*needIndex - 1)].triggers;
    } else {
        require(!needIndex.has_value(),
                "non-random mission does not accept a needIndex");
        activeTriggers = &mission.triggers;
    }
    require(!activeTriggers->empty(),
            "mission has no active triggers (non-playable template object)");

    std::vector<std::string> rawNames;
    // 00478352: Mission_GetTargetSpecies (004AB2AE)
    for (const auto& trig : *activeTriggers) {
        if (!trig.targetSpeciesRaw.empty()) {
            rawNames.push_back(trig.targetSpeciesRaw);
        }
    }
    // 0047835E: Mission_GetOtherSpecies (004AB349)
    for (const auto& trig : *activeTriggers) {
        for (DinosaurSpecies sp : decodeOtherDinosMask(trig.otherDinosMask)) {
            const std::string_view canonical = dinosaurSpeciesName(sp);
            if (!canonical.empty()) {
                rawNames.emplace_back(canonical);
            }
        }
    }

    if (aliasPolicy == HuntSpeciesAliasPolicy::NormalizeKnownAliases) {
        for (std::string& name : rawNames) {
            const DinosaurSpecies sp = detail::hunt::parseHuntSpeciesWithAliases(name);
            const std::string_view canonical = dinosaurSpeciesName(sp);
            if (!canonical.empty()) {
                name = std::string(canonical);
            }
        }
    }

    if (listPolicy == HuntSpeciesListPolicy::PreserveDuplicates) {
        return rawNames;
    }

    std::vector<std::string> deduped;
    deduped.reserve(rawNames.size());
    std::unordered_set<std::string> seen;
    for (const std::string& name : rawNames) {
        if (seen.insert(name).second) {
            deduped.push_back(name);
        }
    }
    if (listPolicy == HuntSpeciesListPolicy::DeduplicatedLexical) {
        std::sort(deduped.begin(), deduped.end());
    }
    return deduped;
}

// Deterministic frame-zero dinosaur hunt spawner (Primal Prey 1.0.0.1).
//
// Pipeline (verified VAs):
//   1. Resolve explicit mission from Missions.sss and active triggers (004AA9F8, 004AB2AE, 004AB349).
//   2. Decode Section 10 regions into classified Territory polygons (00475B3F..00476071, 004DA9E9).
//   3. For each species entry passing unlock gate (0044795F, 004697BA, 004699C6):
//      a. Member 0 gender: RandIntRange(0, 100) < 50 ? Male : Female (00447A78).
//      b. Member 0 stats: randFactor = float(RandFloatRange(0.0, 1.0)) (00449BF6);
//         scale = GetInterpStat("Size") / 100.0f (00449F63..00449F86).
//      c. Herd size: RandIntRange(HerdSize.min, HerdSize.max) (00447AD3 -> 0044D63A).
//      d. Members 1..N-1: member 1 forced opposite sex; members 2+ RandIntRange(0, 1) (0044818D);
//         each draws randFactor = float(RandFloatRange(0.0, 1.0)).
//      e. Herd ordering & leader selection (004176C4; see HuntHerdOrderPolicy).
//      f. Initial placement in herd order (0041793B -> 0044E083):
//         - Leader: loops ALL matching Territory regions (no break, 0044E19E) calling
//           GetRandomPoint (004DADFF, 1000 attempts, ContainsXZ 004DB0EF), or map-wide
//           fallback sampling Z FIRST then X (0044E22E..0044E263).
//         - Followers: X then Z in [leader - 10.0, leader + 10.0] (00416DBC -> 00416C2F).
//         - XY bounds clamp (0044DE11), ZoneMap::surfaces ground query (0044DF21),
//           FlightHeight vertical placement (0044DF3E..0044E313).
inline HuntSpawnResult spawnHuntDinosaurs(
    const MissionScript& missions,
    const DinosaurScript& dinosaurs,
    const ZoneMap& map,
    std::string_view missionName,
    std::uint32_t seed,
    const HuntSpawnOptions& options = {}) {
    require(!missionName.empty(), "explicit missionName is required");
    const MissionSpec* mission = missions.findMission(missionName);
    require(mission != nullptr, "unknown missionName in MissionScript");

    const int hour = options.timeOfDayHourOverride.value_or(mission->timeOfDayHour);
    require(hour >= 0 && hour <= 23, "timeOfDayHour out of 0..23 range");
    require(std::isfinite(options.flightHeightThreshold),
            "non-finite flightHeightThreshold in HuntSpawnOptions");
    require(std::isfinite(options.flyerCeilingSlack),
            "non-finite flyerCeilingSlack in HuntSpawnOptions");

    HuntSpawnResult result{};
    result.missionName = mission->objectName;
    result.mapName = mission->mapName;
    result.seed = seed;
    result.timeOfDayHour = hour;
    result.timeOfDayMinute = mission->timeOfDayMinute;
    result.timeOfDaySeconds = hour * 3600 + mission->timeOfDayMinute * 60;
    result.selectedNeedIndex = options.needIndex;

    result.requestedSpeciesRaw = collectMissionSpeciesNames(
        *mission,
        options.needIndex,
        options.speciesListPolicy,
        options.speciesAliasPolicy);

    const std::vector<HuntRegion> regions = decodeHuntRegions(map);

    HuntRng rng(seed);
    std::uint32_t actorCounter = options.initialActorCounter;
    std::size_t herdIndex = 0u;

    const std::optional<int> effectiveRank = options.hunterMissionRank.has_value()
                                                 ? options.hunterMissionRank
                                                 : mission->missionRank;

    for (const std::string& rawSpeciesName : result.requestedSpeciesRaw) {
        const DinosaurSpecies species =
            (options.speciesAliasPolicy == HuntSpeciesAliasPolicy::StockExactUnlockCheck)
                ? detail::hunt::parseHuntSpeciesStockExact(rawSpeciesName)
                : detail::hunt::parseHuntSpeciesWithAliases(rawSpeciesName);

        if (species == DinosaurSpecies::Unknown) {
            result.diagnostics.push_back(
                "skipped unrecognized/unnormalized species '" + rawSpeciesName + "'");
            continue;
        }

        if (options.unlockPolicy == HuntUnlockPolicy::MissionRankGate) {
            const int requiredRank = dinosaurSpeciesUnlockRank(species);
            require(effectiveRank.has_value(),
                    "MissionRankGate requires hunterMissionRank or numeric MissionNN name");
            if (*effectiveRank < requiredRank) {
                result.diagnostics.push_back(
                    "skipped locked species '" + std::string(dinosaurSpeciesName(species)) +
                    "' (rank " + std::to_string(*effectiveRank) + " < " +
                    std::to_string(requiredRank) + ")");
                continue;
            }
        }

        const DinosaurSpec* spec = dinosaurs.findSpecies(species);
        require(spec != nullptr, "missing dinosaur definition in DinosaurScript");
        require(spec->size.valid, "missing or invalid 8-slot Size stat in DinosaurScript");
        require(std::isfinite(spec->flightHeight),
                "non-finite FlightHeight in DinosaurScript");

        const std::string canonicalName(dinosaurSpeciesName(species));
        std::string resolvedModel = "ModelFiles/Animals/" + canonicalName;
        bool modelFromCatalog = false;
        if (options.catalog != nullptr) {
            auto catPath = resolveDinosaurAnimalModel(*options.catalog, species);
            require(catPath.has_value(),
                    "catalog did not resolve ModelFiles/Animals for dinosaur species");
            resolvedModel = std::move(*catPath);
            modelFromCatalog = true;
        }

        const std::vector<HuntSkinOverride> femaleOverrides = spec->resolveFemaleSkinOverrides();

        struct DraftMember {
            std::string actorName;
            DinosaurSex sex = DinosaurSex::Male;
            float randFactor = 0.0f;
            float interpolatedSize = 100.0f;
            float interpolatedWeight = 0.0f;
            float scale = 1.0f;
        };

        auto makeMember = [&](DinosaurSex sex) -> DraftMember {
            DraftMember m{};
            m.actorName = "Dino-" + canonicalName + std::to_string(actorCounter++);
            m.sex = sex;
            // Verified 00449BF6: randFactor = float(RandFloatRange(0.0, 1.0))
            m.randFactor = static_cast<float>(rng.randFloatRange(0.0, 1.0));
            m.interpolatedSize = spec->size.interpolate(hour, sex, m.randFactor);
            if (spec->weight.valid) {
                m.interpolatedWeight = spec->weight.interpolate(hour, sex, m.randFactor);
            }
            const auto scaleOpt = dinosaurScaleFromSize(m.interpolatedSize);
            require(scaleOpt.has_value(), "invalid interpolated dinosaur Size for scale");
            m.scale = *scaleOpt;
            return m;
        };

        // 00447A78: First member gender via RandIntRange(0, 100) < 50 ? Male : Female.
        const DinosaurSex firstSex =
            (rng.randIntRange(0, 100) < 50) ? DinosaurSex::Male : DinosaurSex::Female;

        std::vector<DraftMember> members;
        members.push_back(makeMember(firstSex));

        // 00447AD3 -> 0044D63A: Roll herd size from Dinosaurs.sss HerdSize (min:max).
        int herdSize = rng.randIntRange(spec->herdSizeMin, spec->herdSizeMax);
        if (herdSize < 1) {
            herdSize = 1;
        }
        members.reserve(static_cast<std::size_t>(herdSize));

        // 00447AED..00447B8C: Remaining herdSize - 1 members.
        for (int i = 0; i < herdSize - 1; ++i) {
            DinosaurSex sex = DinosaurSex::Male;
            if (i == 0) {
                // Member 1 is forced opposite sex with 0 gender RNG calls.
                sex = (firstSex == DinosaurSex::Male) ? DinosaurSex::Female : DinosaurSex::Male;
            } else {
                // Members 2+ pass gender=2 -> 0044818D calls RandIntRange(0, 1).
                sex = (rng.randIntRange(0, 1) == 0) ? DinosaurSex::Male : DinosaurSex::Female;
            }
            members.push_back(makeMember(sex));
        }

        // 004176C4: Optional herd ordering (sort key 00418F30 & interleave 0044D5C5 unproven).
        if (options.herdOrderPolicy == HuntHerdOrderPolicy::SortBySizeDescendingInterleave &&
            members.size() > 1u) {
            std::vector<DraftMember> males;
            std::vector<DraftMember> females;
            for (auto& m : members) {
                if (m.sex == DinosaurSex::Male) {
                    males.push_back(std::move(m));
                } else {
                    females.push_back(std::move(m));
                }
            }
            auto bySizeDesc = [](const DraftMember& a, const DraftMember& b) {
                return a.interpolatedSize > b.interpolatedSize;
            };
            std::stable_sort(males.begin(), males.end(), bySizeDesc);
            std::stable_sort(females.begin(), females.end(), bySizeDesc);

            std::vector<DraftMember> ordered;
            ordered.reserve(males.size() + females.size());
            std::size_t mi = 0u;
            std::size_t fi = 0u;
            bool takeMale = (firstSex == DinosaurSex::Male);
            while (mi < males.size() || fi < females.size()) {
                if (takeMale && mi < males.size()) {
                    ordered.push_back(std::move(males[mi++]));
                } else if (!takeMale && fi < females.size()) {
                    ordered.push_back(std::move(females[fi++]));
                } else if (mi < males.size()) {
                    ordered.push_back(std::move(males[mi++]));
                } else if (fi < females.size()) {
                    ordered.push_back(std::move(females[fi++]));
                }
                takeMale = !takeMale;
            }
            members = std::move(ordered);
        }

        // Collect matching Section 10 Territory regions for this species.
        std::vector<const HuntRegion*> territories;
        for (const auto& reg : regions) {
            if (reg.kind == HuntRegionKind::Territory && reg.species == species) {
                territories.push_back(&reg);
            }
        }
        if (options.territoryOrderPolicy == HuntTerritoryOrderPolicy::ReverseSectionOrderAddHead) {
            std::reverse(territories.begin(), territories.end());
        }

        float leaderX = 0.0f;
        float leaderZ = 0.0f;
        std::optional<std::size_t> herdRegionIndex;
        std::string herdRegionName;
        bool herdUsedFallback = false;
        bool herdSampleExhausted = false;

        // 0041793B -> 0044E083: Initial placement in herd order (leader first, then followers).
        for (std::size_t idx = 0u; idx < members.size(); ++idx) {
            const DraftMember& m = members[idx];
            float posX = 0.0f;
            float posZ = 0.0f;

            if (idx == 0u) {
                if (!territories.empty()) {
                    // Verified 0044E123..0044E19E + 004DADFF (SZoneActor::GetRandomPoint):
                    // iterates ALL matching Territory regions WITHOUT breaking; each calls
                    // GetRandomPoint (which initializes output SVector to (0,0,0) at 004DAE47
                    // and returns (0,0,0) on exhaustion / <3 vertices) and unconditionally
                    // overwrites pos (0044E186).
                    bool lastRegionHadValidPolygon = true;
                    for (const HuntRegion* reg : territories) {
                        lastRegionHadValidPolygon = reg->hasValidPolygon;
                        const auto pt = reg->sampleRandomPoint(rng, kHuntMaxTerritorySampleAttempts);
                        if (pt.has_value()) {
                            posX = pt->x;
                            posZ = pt->z;
                            herdSampleExhausted = false;
                        } else {
                            posX = 0.0f;
                            posZ = 0.0f;
                            herdSampleExhausted = true;
                        }
                        herdRegionIndex = reg->regionIndex;
                        herdRegionName = reg->name;
                    }
                    if (herdSampleExhausted) {
                        result.diagnostics.push_back(
                            lastRegionHadValidPolygon
                                ? ("territory sample exhausted 1000 attempts for '" + canonicalName +
                                   "' in region '" + herdRegionName + "'")
                                : ("territory has invalid polygon for '" + canonicalName +
                                   "' in region '" + herdRegionName + "'"));
                    }
                } else {
                    // Verified 0044E1A0..0044E2AC map-wide fallback:
                    // margin = 1 tile; Z is sampled FIRST (0044E240), then X (0044E263).
                    require(std::isfinite(map.header.scale) && map.header.scale > 0.0f,
                            "invalid map tile scale for hunt map-wide fallback");
                    const double tileScale = static_cast<double>(map.header.scale);
                    const double minX = tileScale;
                    const double maxX =
                        static_cast<double>(map.header.width > 1u ? map.header.width - 1u : 1u) *
                        tileScale;
                    const double minZ = tileScale;
                    const double maxZ =
                        static_cast<double>(map.header.height > 1u ? map.header.height - 1u : 1u) *
                        tileScale;
                    posZ = static_cast<float>(rng.randFloatRange(minZ, maxZ));
                    posX = static_cast<float>(rng.randFloatRange(minX, maxX));
                    herdUsedFallback = true;
                    result.diagnostics.push_back(
                        "no matching Territory region for '" + canonicalName +
                        "'; used map-wide fallback");
                }
            } else {
                // Verified 00416DBC -> 00416C2F: follower X then Z within leader +/- 10.0.
                posX = static_cast<float>(rng.randFloatRange(
                    static_cast<double>(leaderX) - static_cast<double>(kHuntFollowerSpread),
                    static_cast<double>(leaderX) + static_cast<double>(kHuntFollowerSpread)));
                posZ = static_cast<float>(rng.randFloatRange(
                    static_cast<double>(leaderZ) - static_cast<double>(kHuntFollowerSpread),
                    static_cast<double>(leaderZ) + static_cast<double>(kHuntFollowerSpread)));
            }

            // 0044DE11 XY world-bounds clamp ([60, 720] x [190, 930]) followed by
            // World_ClampOrSnapPos (004056F6: [margin, W*scale-margin] x [margin, H*scale-margin],
            // margin=[world+0xA4]=16.0f). On stock 1024x1024 hunt maps [60..720]x[190..930] lies
            // strictly inside [16..1008]x[16..1008] (004056F6 is a no-op); applying 004056F6 here
            // keeps smaller zones inside valid map bounds before queryHuntGroundHeight.
            const float rawX = posX;
            const float rawZ = posZ;
            if (options.worldBoundsClampPolicy == HuntWorldBoundsClampPolicy::Stock0044DE11Clamp) {
                if (posX < kHuntClampMinX) posX = kHuntClampMinX;
                if (posX > kHuntClampMaxX) posX = kHuntClampMaxX;
                if (posZ < kHuntClampMinZ) posZ = kHuntClampMinZ;
                if (posZ > kHuntClampMaxZ) posZ = kHuntClampMaxZ;
                if (map.header.width > 0u && map.header.height > 0u &&
                    std::isfinite(map.header.scale) && map.header.scale > 0.0f) {
                    const float worldMaxX =
                        static_cast<float>(map.header.width) * map.header.scale;
                    const float worldMaxZ =
                        static_cast<float>(map.header.height) * map.header.scale;
                    if (std::isfinite(worldMaxX) && worldMaxX > 0.0f) {
                        const float marginX = (worldMaxX > 2.0f * kHuntWorldMargin)
                                                  ? kHuntWorldMargin
                                                  : (0.5f * worldMaxX);
                        const float maxX = worldMaxX - marginX;
                        if (posX > maxX) posX = maxX;
                        if (posX < marginX) posX = marginX;
                    }
                    if (std::isfinite(worldMaxZ) && worldMaxZ > 0.0f) {
                        const float marginZ = (worldMaxZ > 2.0f * kHuntWorldMargin)
                                                  ? kHuntWorldMargin
                                                  : (0.5f * worldMaxZ);
                        const float maxZ = worldMaxZ - marginZ;
                        if (posZ > maxZ) posZ = maxZ;
                        if (posZ < marginZ) posZ = marginZ;
                    }
                }
            } else if (options.worldBoundsClampPolicy ==
                       HuntWorldBoundsClampPolicy::MapInnerTileMargin) {
                if (map.header.width >= 2u && map.header.height >= 2u &&
                    std::isfinite(map.header.scale) && map.header.scale > 0.0f) {
                    const float minX = map.header.scale;
                    const float maxX = static_cast<float>(map.header.width - 1u) * map.header.scale;
                    const float minZ = map.header.scale;
                    const float maxZ = static_cast<float>(map.header.height - 1u) * map.header.scale;
                    if (posX < minX) posX = minX;
                    if (posX > maxX) posX = maxX;
                    if (posZ < minZ) posZ = minZ;
                    if (posZ > maxZ) posZ = maxZ;
                }
            }
            const bool clamped = (posX != rawX) || (posZ != rawZ);

            // 0044E2BB sets pos.y = 1000.0f before 0044DF21 -> 00403C99 -> 004E84A0,
            // which accepts predicate-matched crossings strictly below 1000.0 + 0.01/16.0.
            const HuntGroundQueryResult ground = queryHuntGroundHeight(
                map, posX, posZ, options.groundSurfacePolicy, kHuntDefaultGroundQueryCeilingY);
            if (!ground.hasGround) {
                result.diagnostics.push_back(
                    "unresolved ground surface for '" + m.actorName + "'");
            }

            // 0044DF3E..0044E313 vertical grounding & FlightHeight handling.
            const float baseGroundY = ground.hasGround ? ground.groundY : 0.0f;
            float posY = baseGroundY;
            const bool isFlyer = (spec->flightHeight > options.flightHeightThreshold);
            if (isFlyer) {
                if (options.flightHeightPolicy == HuntFlightHeightPolicy::GroundPlusFlightHeight) {
                    posY = baseGroundY + spec->flightHeight;
                } else if (options.flightHeightPolicy ==
                           HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight) {
                    float yStart = kHuntGroundQueryStartY; // 0044E2B6
                    if (yStart < baseGroundY) {
                        yStart = baseGroundY;
                    }
                    if (yStart < baseGroundY + kHuntFlyerFloorOffset) {
                        yStart = baseGroundY + kHuntFlyerFloorOffset; // 0044DF53..0044DF82 ([0x5C0EE8]=1.0f)
                    }
                    const float ceiling =
                        baseGroundY + spec->flightHeight + options.flyerCeilingSlack;
                    if (yStart > ceiling) {
                        yStart = ceiling; // 0044DFBB..0044E01B
                    }
                    posY = yStart + spec->flightHeight; // 0044E2FA
                }
            }

            if (idx == 0u) {
                leaderX = posX;
                leaderZ = posZ;
            }

            // Verified 1.0.0.1 initial spawn orientation (0040B584 -> 0040EFAE -> 0040C741(0.0f)):
            // yaw=0.0f (00403200), roll=0.0f (00410DC0==0 via 00448FB1 -> 00403220), and
            // pitch=slopePitch(pos, yaw=0) (00410F60==1 & 00410D60==1 -> SDinosaur::vtable+0x28).
            const HuntSlopePitchQueryResult initialSlopePitch =
                ground.hasGround
                    ? queryHuntInitialSlopePitch(map, posX, posY, posZ, kHuntDefaultInitialYawRadians)
                    : HuntSlopePitchQueryResult{};

            HuntDinosaurSpawn rec{};
            rec.actorName = m.actorName;
            rec.herdIndex = herdIndex;
            rec.memberIndexInHerd = idx;
            rec.isLeader = (idx == 0u);
            rec.species = species;
            rec.speciesName = canonicalName;
            rec.model = resolvedModel;
            rec.modelResolvedFromCatalog = modelFromCatalog;
            rec.sex = m.sex;
            if (m.sex == DinosaurSex::Female) {
                rec.skinOverrides = femaleOverrides;
            }
            rec.standAnim = spec->standAnim;
            rec.scale = m.scale;
            rec.ssmBaseScale = kHuntSsmBaseScale;
            rec.x = (posX == 0.0f) ? 0.0f : posX;
            rec.y = (posY == 0.0f) ? 0.0f : posY;
            rec.z = (posZ == 0.0f) ? 0.0f : posZ;
            rec.pitchRadians = initialSlopePitch.pitchRadians;
            rec.yawRadians = kHuntDefaultInitialYawRadians;
            rec.rollRadians = kHuntDefaultInitialRollRadians;
            rec.hasInitialSlopePitch = initialSlopePitch.hasSurfaceNormal;
            rec.groundY = baseGroundY;
            rec.hasResolvedGround = ground.hasGround;
            rec.groundSurfaceCode = ground.surfaceCode;
            rec.flightHeight = spec->flightHeight;
            rec.randFactor = m.randFactor;
            rec.interpolatedSize = m.interpolatedSize;
            rec.interpolatedWeight = m.interpolatedWeight;
            rec.sourceRegionIndex = herdRegionIndex;
            rec.sourceRegionName = herdRegionName;
            rec.usedMapFallback = herdUsedFallback;
            rec.territorySampleExhausted = herdSampleExhausted;
            rec.clampedToWorldBounds = clamped;
            result.spawns.push_back(std::move(rec));
        }

        HuntHerdSummary summary{};
        summary.herdIndex = herdIndex;
        summary.species = species;
        summary.speciesName = canonicalName;
        summary.memberCount = members.size();
        summary.matchingTerritoryCount = territories.size();
        summary.winningRegionIndex = herdRegionIndex;
        summary.usedMapFallback = herdUsedFallback;
        summary.territorySampleExhausted = herdSampleExhausted;
        result.herds.push_back(std::move(summary));
        result.spawnedSpecies.push_back(species);
        ++herdIndex;
    }

    result.rngDraws = rng.draws;
    result.finalRngState = rng.state;
    return result;
}

} // namespace pp
