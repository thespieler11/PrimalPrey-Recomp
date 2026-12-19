#define PP_EXTERNAL_IMAGES_CPU_ONLY 1
#define PP_PLACED_MODELS_CPU_ONLY 1

#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/dino_placements.hpp"
#include "core/hunt.hpp"
#include "core/sss.hpp"
#include "core/stex.hpp"
#include "core/vegetation.hpp"
#include "core/zone.hpp"
#include "renderer/placed_models.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include <type_traits>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Compile-time API surface checks for core/hunt.hpp & renderer/placed_models.hpp
// ---------------------------------------------------------------------------

static_assert(pp::kHuntFollowerSpread == 10.0f &&
                  pp::kHuntMaxTerritorySampleAttempts == 1000u &&
                  pp::kHuntClampMinX == 60.0f &&
                  pp::kHuntClampMaxX == 720.0f &&
                  pp::kHuntClampMinZ == 190.0f &&
                  pp::kHuntClampMaxZ == 930.0f &&
                  pp::kHuntFlightHeightThreshold == 0.1f &&
                  pp::kHuntFlyerFloorOffset == 1.0f &&
                  pp::kHuntFlyerCeilingSlack == 5.0f &&
                  pp::kHuntSsmBaseScaleStaticInit == 8.0f &&
                  pp::kHuntSsmBaseScale == 16.0f &&
                  pp::kHuntSsmBaseScale == static_cast<float>(pp::kHuntWorldUnitScale) &&
                  pp::kHuntRawScaleFactor == 1.0f &&
                  pp::kHuntDefaultInitialPitchRadians == 0.0f &&
                  pp::kHuntDefaultInitialYawRadians == 0.0f &&
                  pp::kHuntDefaultInitialRollRadians == 0.0f,
              "hunt.hpp verified constants mismatch");

static_assert(std::is_same_v<decltype(pp::parseMissionScript(std::string_view{})),
                             pp::MissionScript>,
              "parseMissionScript return type");
static_assert(std::is_same_v<decltype(pp::parseDinosaurScript(std::string_view{})),
                             pp::DinosaurScript>,
              "parseDinosaurScript return type");
static_assert(std::is_same_v<decltype(pp::decodeHuntRegions(std::declval<const pp::ZoneMap&>())),
                             std::vector<pp::HuntRegion>>,
              "decodeHuntRegions return type");
static_assert(std::is_same_v<decltype(pp::spawnHuntDinosaurs(
                                 std::declval<const pp::MissionScript&>(),
                                 std::declval<const pp::DinosaurScript&>(),
                                 std::declval<const pp::ZoneMap&>(),
                                 std::string_view{},
                                 std::uint32_t{})),
                             pp::HuntSpawnResult>,
              "spawnHuntDinosaurs return type");
static_assert(std::is_same_v<decltype(pp::HuntGroundSurfacePolicy::StockSlotZeroHighest),
                             pp::HuntGroundSurfacePolicy>,
              "HuntGroundSurfacePolicy::StockSlotZeroHighest enum value required");
static_assert(std::is_same_v<decltype(pp::computeZoneTriangleNormal(
                                 std::declval<const pp::ZoneMap&>(), std::size_t{})),
                             std::optional<std::array<float, 3>>>,
              "computeZoneTriangleNormal return type");
static_assert(std::is_same_v<decltype(pp::computeHuntTerrainSlopePitchRadians(
                                 std::declval<const std::array<float, 3>&>(), float{})),
                             float>,
              "computeHuntTerrainSlopePitchRadians return type");
static_assert(std::is_same_v<decltype(pp::queryHuntInitialSlopePitch(
                                 std::declval<const pp::ZoneMap&>(), float{}, float{}, float{}, float{})),
                             pp::HuntSlopePitchQueryResult>,
              "queryHuntInitialSlopePitch return type");
static_assert(std::is_same_v<decltype(pp::PlacedModelSpec::groupSkinOverrides),
                             std::vector<pp::PlacedModelGroupSkinOverride>>,
              "PlacedModelSpec::groupSkinOverrides type mismatch");
static_assert(std::is_same_v<decltype(pp::PlacedModelSpec::groupVisibilityOverrides),
                             std::vector<pp::PlacedModelGroupVisibilityOverride>>,
              "PlacedModelSpec::groupVisibilityOverrides type mismatch");
static_assert(std::is_same_v<decltype(pp::findSsmGroupByName(
                                 std::declval<const pp::Model&>(), std::string_view{})),
                             std::optional<std::size_t>>,
              "findSsmGroupByName return type");
static_assert(std::is_same_v<decltype(pp::summarizePlacedModelMissedBindings(
                                 std::declval<const pp::PlacedModelScene&>())),
                             pp::PlacedModelMissedBindingsSummary>,
              "summarizePlacedModelMissedBindings return type");

namespace {

namespace fs = std::filesystem;

std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

bool nearFloat(float a, float b, float tol = 1e-4f) noexcept {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

template <class Fn>
void expectThrowsRuntime(Fn&& fn, const char* label) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    pp::require(threw, label);
}

std::string readTextFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    pp::require(static_cast<bool>(in), "failed to open text file");
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

void writeBinaryFile(const fs::path& filePath, const std::vector<char>& bytes) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(filePath.parent_path(), ec);
        pp::require(!ec, "failed to create parent directory for synthetic test file");
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    pp::require(static_cast<bool>(out), "failed to open synthetic test file for write");
    if (!bytes.empty()) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        pp::require(static_cast<bool>(out), "failed to write synthetic test file bytes");
    }
}

class TempDirGuard {
public:
    explicit TempDirGuard(std::string_view tag) {
        const fs::path base = fs::temp_directory_path();
        const auto stamp = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        const auto salt = reinterpret_cast<std::uintptr_t>(this);
        for (std::uint32_t attempt = 0u; attempt < 1024u; ++attempt) {
            const std::string name =
                "pp_hunt_" + std::string(tag) + "_" +
                std::to_string(stamp) + "_" +
                std::to_string(salt) + "_" +
                std::to_string(attempt);
            const fs::path candidate = base / name;
            std::error_code ec;
            if (fs::create_directory(candidate, ec) && !ec) {
                path_ = candidate;
                return;
            }
        }
        throw std::runtime_error("failed to create unique temporary test directory");
    }

    ~TempDirGuard() noexcept {
        if (!path_.empty()) {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }

    TempDirGuard(const TempDirGuard&) = delete;
    TempDirGuard& operator=(const TempDirGuard&) = delete;

    const fs::path& path() const noexcept { return path_; }

private:
    fs::path path_;
};

// ---------------------------------------------------------------------------
// Exact Bitwise Equality Helpers for HuntSpawnResult Determinism Checks
// ---------------------------------------------------------------------------

bool sameSkinOverrides(const std::vector<pp::HuntSkinOverride>& a,
                       const std::vector<pp::HuntSkinOverride>& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        if (a[i].groupName != b[i].groupName || a[i].textureKey != b[i].textureKey) {
            return false;
        }
    }
    return true;
}

bool sameHuntSpawnExact(const pp::HuntDinosaurSpawn& a,
                        const pp::HuntDinosaurSpawn& b) noexcept {
    return a.actorName == b.actorName &&
           a.herdIndex == b.herdIndex &&
           a.memberIndexInHerd == b.memberIndexInHerd &&
           a.isLeader == b.isLeader &&
           a.species == b.species &&
           a.speciesName == b.speciesName &&
           a.model == b.model &&
           a.modelResolvedFromCatalog == b.modelResolvedFromCatalog &&
           a.sex == b.sex &&
           sameSkinOverrides(a.skinOverrides, b.skinOverrides) &&
           a.standAnim == b.standAnim &&
           floatBits(a.scale) == floatBits(b.scale) &&
           floatBits(a.ssmBaseScale) == floatBits(b.ssmBaseScale) &&
           floatBits(a.x) == floatBits(b.x) &&
           floatBits(a.y) == floatBits(b.y) &&
           floatBits(a.z) == floatBits(b.z) &&
           floatBits(a.pitchRadians) == floatBits(b.pitchRadians) &&
           floatBits(a.yawRadians) == floatBits(b.yawRadians) &&
           floatBits(a.rollRadians) == floatBits(b.rollRadians) &&
           a.hasInitialSlopePitch == b.hasInitialSlopePitch &&
           floatBits(a.groundY) == floatBits(b.groundY) &&
           a.hasResolvedGround == b.hasResolvedGround &&
           a.groundSurfaceCode == b.groundSurfaceCode &&
           floatBits(a.flightHeight) == floatBits(b.flightHeight) &&
           floatBits(a.randFactor) == floatBits(b.randFactor) &&
           floatBits(a.interpolatedSize) == floatBits(b.interpolatedSize) &&
           floatBits(a.interpolatedWeight) == floatBits(b.interpolatedWeight) &&
           a.sourceRegionIndex == b.sourceRegionIndex &&
           a.sourceRegionName == b.sourceRegionName &&
           a.usedMapFallback == b.usedMapFallback &&
           a.territorySampleExhausted == b.territorySampleExhausted &&
           a.clampedToWorldBounds == b.clampedToWorldBounds;
}

bool sameHuntResultExact(const pp::HuntSpawnResult& a,
                         const pp::HuntSpawnResult& b) noexcept {
    if (a.missionName != b.missionName ||
        a.mapName != b.mapName ||
        a.seed != b.seed ||
        a.timeOfDayHour != b.timeOfDayHour ||
        a.timeOfDayMinute != b.timeOfDayMinute ||
        a.timeOfDaySeconds != b.timeOfDaySeconds ||
        a.selectedNeedIndex != b.selectedNeedIndex ||
        a.requestedSpeciesRaw != b.requestedSpeciesRaw ||
        a.spawnedSpecies != b.spawnedSpecies ||
        a.herds.size() != b.herds.size() ||
        a.spawns.size() != b.spawns.size() ||
        a.rngDraws != b.rngDraws ||
        a.finalRngState != b.finalRngState ||
        a.diagnostics != b.diagnostics) {
        return false;
    }
    for (std::size_t i = 0u; i < a.herds.size(); ++i) {
        const auto& ha = a.herds[i];
        const auto& hb = b.herds[i];
        if (ha.herdIndex != hb.herdIndex ||
            ha.species != hb.species ||
            ha.speciesName != hb.speciesName ||
            ha.memberCount != hb.memberCount ||
            ha.matchingTerritoryCount != hb.matchingTerritoryCount ||
            ha.winningRegionIndex != hb.winningRegionIndex ||
            ha.usedMapFallback != hb.usedMapFallback) {
            return false;
        }
    }
    for (std::size_t i = 0u; i < a.spawns.size(); ++i) {
        if (!sameHuntSpawnExact(a.spawns[i], b.spawns[i])) {
            return false;
        }
    }
    return true;
}

pp::PlacedModelSpec toPlacedModelSpecFromHuntSpawn(const pp::HuntDinosaurSpawn& spawn) {
    pp::PlacedModelSpec spec{};
    spec.model = spawn.model;
    spec.skin.clear();
    spec.kind = "dinosaur";
    spec.x = spawn.x;
    spec.y = spawn.y;
    spec.z = spawn.z;
    spec.yawRadians = spawn.yawRadians;
    spec.scale = spawn.scale;
    spec.groupSkinOverrides.reserve(spawn.skinOverrides.size());
    for (const pp::HuntSkinOverride& ov : spawn.skinOverrides) {
        spec.groupSkinOverrides.push_back(
            pp::PlacedModelGroupSkinOverride{ov.groupName, ov.textureKey});
    }
    return spec;
}

// ---------------------------------------------------------------------------
// Synthetic Binary Fixture Builders (Zone / SSM / STEX / Catalog)
// ---------------------------------------------------------------------------

struct ByteBuilder {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void patchU32(std::size_t offset, std::uint32_t v) {
        data.at(offset + 0u) = static_cast<char>(v & 0xFFu);
        data.at(offset + 1u) = static_cast<char>((v >> 8u) & 0xFFu);
        data.at(offset + 2u) = static_cast<char>((v >> 16u) & 0xFFu);
        data.at(offset + 3u) = static_cast<char>((v >> 24u) & 0xFFu);
    }
    void f32(float v) { u32(floatBits(v)); }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
    void ascii(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
    void fill(std::size_t n, std::uint8_t val = 0u) {
        data.insert(data.end(), n, static_cast<char>(val));
    }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
    void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
        u16(type);
        u32(declared);
        raw(payload);
    }
};

struct SyntheticRegionSpec {
    std::string name;
    std::vector<std::pair<std::string, std::string>> pairs;
    std::vector<pp::ZoneMap::RegionPoint> polygon;
};

struct SyntheticSurfaceLayer {
    std::uint8_t code = 0x07u;
    float y = 0.0f;
    float slopeX = 0.0f;
    float slopeZ = 0.0f;
};

std::vector<char> buildSyntheticZone(
    std::uint32_t gridWidth,
    std::uint32_t gridHeight,
    float gridScale,
    const std::vector<SyntheticRegionSpec>& regions,
    const std::vector<SyntheticSurfaceLayer>& fullMapLayers) {
    ByteBuilder b;
    b.ascii("SMAP");
    b.u8(2u);
    b.u8(2u);
    b.u32(gridWidth);
    b.u32(gridHeight);
    b.f32(gridScale);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.fill(14u);
    b.u32(0u);

    // Section 5: PlayerStart actor
    ByteBuilder s5;
    s5.u32(1u);
    s5.str("PlayerStart");
    s5.f32(500.0f);
    s5.f32(500.0f);
    s5.f32(20.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.fill(29u);
    b.section(5u, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    // Section 7: empty
    ByteBuilder zero4;
    zero4.u32(0u);
    b.section(7u, 4u, zero4.data);

    // Section 10: regions
    ByteBuilder s10;
    s10.u32(static_cast<std::uint32_t>(regions.size()));
    for (const auto& reg : regions) {
        s10.str(reg.name);
        s10.u16(static_cast<std::uint16_t>(reg.pairs.size()));
        for (const auto& kv : reg.pairs) {
            s10.u16(static_cast<std::uint16_t>(kv.first.size()));
            s10.u16(static_cast<std::uint16_t>(kv.second.size()));
            s10.ascii(kv.first);
            s10.ascii(kv.second);
        }
        s10.u32(1u);
        s10.u32(0u);
        s10.u16(static_cast<std::uint16_t>(reg.polygon.size()));
        for (const auto& pt : reg.polygon) {
            s10.f32(pt.x);
            s10.f32(pt.z);
        }
    }
    b.section(10u, static_cast<std::uint32_t>(s10.data.size()), s10.data);

    // Sections 12, 13, 15: empty
    ByteBuilder s12;
    s12.u32(0u);
    s12.u32(0u);
    b.section(12u, static_cast<std::uint32_t>(s12.data.size()), s12.data);
    b.section(13u, 4u, zero4.data);
    ByteBuilder zero2;
    zero2.u16(0u);
    b.section(15u, 4u, zero2.data);

    // Section 16: full-map quads for every surface layer
    const float maxX = static_cast<float>(gridWidth) * gridScale;
    const float maxZ = static_cast<float>(gridHeight) * gridScale;
    ByteBuilder s16;
    s16.u32(static_cast<std::uint32_t>(fullMapLayers.size() * 4u));
    for (const auto& layer : fullMapLayers) {
        auto evalLayerY = [&](float px, float pz) -> float {
            return layer.y + layer.slopeX * px + layer.slopeZ * pz;
        };
        const std::array<pp::Point, 4> quad{{
            {0.0f, evalLayerY(0.0f, 0.0f), 0.0f},
            {maxX, evalLayerY(maxX, 0.0f), 0.0f},
            {maxX, evalLayerY(maxX, maxZ), maxZ},
            {0.0f, evalLayerY(0.0f, maxZ), maxZ},
        }};
        for (const pp::Point& pt : quad) {
            s16.f32(pt.x);
            s16.f32(pt.y);
            s16.f32(pt.z);
            s16.fill(12u);
        }
    }
    b.section(16u, static_cast<std::uint32_t>(s16.data.size()), s16.data);

    // Section 18: every cell references all full-map layer triangles
    const std::uint32_t totalCells = gridWidth * gridHeight;
    const std::uint32_t faceCount = static_cast<std::uint32_t>(fullMapLayers.size() * 2u);
    ByteBuilder s18;
    s18.u32(totalCells);
    for (std::uint32_t c = 0u; c < totalCells; ++c) {
        s18.u16(static_cast<std::uint16_t>(faceCount));
        for (std::uint32_t f = 0u; f < faceCount; ++f) {
            s18.u32(f);
        }
    }
    b.section(18u, static_cast<std::uint32_t>(s18.data.size()), s18.data);

    // Sections 20, 21, 22: empty
    const std::vector<char> emptySingle{0};
    b.section(20u, 1u, emptySingle);
    b.section(21u, 1u, emptySingle);
    b.section(22u, 0u, zero4.data);

    // Section 23: two triangles per full-map layer
    ByteBuilder s23;
    s23.u32(faceCount);
    for (std::size_t li = 0u; li < fullMapLayers.size(); ++li) {
        const std::uint32_t base = static_cast<std::uint32_t>(li * 4u);
        const std::array<std::array<std::uint32_t, 3>, 2> tris{{
            {base + 0u, base + 1u, base + 3u},
            {base + 1u, base + 2u, base + 3u},
        }};
        for (const auto& tri : tris) {
            s23.u8(0u);
            s23.u8(fullMapLayers[li].code);
            s23.u32(3u);
            for (std::uint32_t v : tri) {
                s23.u32(v);
                s23.u8(255u);
                s23.u8(255u);
                s23.u8(255u);
            }
            s23.u8(0u);
        }
    }
    b.section(23u, static_cast<std::uint32_t>(s23.data.size()), s23.data);
    b.u8(2u);
    return b.data;
}

struct SyntheticSsmTri {
    std::array<std::uint16_t, 3> idx{0u, 1u, 2u};
    std::uint16_t group = 0u;
};

struct SyntheticSsmGroup {
    std::uint32_t flags0 = 0x02u;
    std::uint32_t flags1 = 0u;
    std::string name;
    std::uint8_t frame0GroupByte = 1u;
    std::vector<std::pair<std::uint16_t, std::string>> skins;
};

struct SyntheticSsmSpec {
    std::vector<pp::Point> vertices;
    std::vector<SyntheticSsmTri> tris;
    std::vector<std::string> materials;
    std::vector<SyntheticSsmGroup> groups;
};

std::vector<char> buildSyntheticSsm(const SyntheticSsmSpec& spec) {
    ByteBuilder b;
    b.ascii("SSMO");
    b.u32(1u);
    b.u16(static_cast<std::uint16_t>(spec.vertices.size()));
    b.u16(static_cast<std::uint16_t>(spec.tris.size()));
    b.u16(static_cast<std::uint16_t>(spec.materials.size()));
    b.u16(1u); // frameCount
    b.u16(0u); // animations
    b.u16(static_cast<std::uint16_t>(spec.groups.size()));
    b.u16(0u); // modelTags

    for (const auto& t : spec.tris) {
        b.u16(t.idx[0]);
        b.u16(t.idx[1]);
        b.u16(t.idx[2]);
        b.u16(0u);
        for (float uv : std::array<float, 6>{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f}) {
            b.f32(uv);
        }
        b.u16(t.group);
        b.u16(0u);
    }

    for (const std::string& mat : spec.materials) {
        b.u32(0u);
        b.str(mat);
    }

    // Frame 0
    b.fill(8u);
    b.str("Frame-0");
    for (const auto& g : spec.groups) {
        b.u8(g.frame0GroupByte);
    }
    for (const pp::Point& v : spec.vertices) {
        b.f32(v.x);
        b.f32(v.y);
        b.f32(v.z);
    }

    for (const auto& g : spec.groups) {
        b.u32(g.flags0);
        b.u32(g.flags1);
        b.str(g.name);
        b.u16(static_cast<std::uint16_t>(g.skins.size()));
        for (const auto& s : g.skins) {
            b.u16(s.first);
            b.str(s.second);
        }
        b.u16(0u); // groupTags
    }
    return b.data;
}

std::vector<char> buildSyntheticStex4x4(
    std::string_view format,
    const std::vector<std::pair<std::string, std::string>>& headerTags = {},
    std::uint8_t baseAlphaByte = 255u) {
    const bool hasAlpha = (format == "8888" || format == "5551");
    const bool packed = (format == "555" || format == "5551");
    const std::uint32_t bpp = packed ? 2u : 3u;
    constexpr std::uint32_t kWidth = 4u;
    constexpr std::uint32_t kHeight = 4u;
    const std::uint32_t rowStride = kWidth * bpp;

    ByteBuilder b;
    b.ascii("STEX");
    b.u32(1u);
    b.fill(8u);
    b.u32(kWidth);
    b.u32(kHeight);
    b.u32(1u);
    b.fill(4u);
    b.u32(static_cast<std::uint32_t>(headerTags.size()));
    b.u32(0u);
    b.ascii("STEX");

    for (const auto& kv : headerTags) {
        b.str(kv.first);
        b.str(kv.second);
    }

    b.str(format);
    b.u32(kWidth);
    b.u32(kHeight);
    b.fill(1104u);
    b.u16(0u); // descriptorTags

    const std::size_t mipEntryOffset = b.data.size();
    b.u32(kWidth);
    b.u32(kHeight);
    b.u32(rowStride);
    b.fill(16u);
    b.u32(0u); // colorOffset
    b.u32(0u); // alphaOffset

    const std::uint32_t colorOffset = static_cast<std::uint32_t>(b.data.size());
    b.fill(static_cast<std::size_t>(kHeight) * static_cast<std::size_t>(rowStride), 0x80u);

    std::uint32_t alphaOffset = 0u;
    if (hasAlpha) {
        alphaOffset = static_cast<std::uint32_t>(b.data.size());
        b.fill(static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight), baseAlphaByte);
    }

    b.patchU32(mipEntryOffset + 28u, colorOffset);
    b.patchU32(mipEntryOffset + 32u, alphaOffset);
    return b.data;
}

struct SyntheticCatalogBuilder {
    ByteBuilder b;
    std::map<std::string, std::uint16_t> classSlots;
    std::uint16_t nextSlot = 1u;

    void text(std::string_view s) {
        pp::require(s.size() < 255u, "synthetic catalog text too long");
        b.u8(static_cast<std::uint8_t>(s.size()));
        b.ascii(s);
    }

    void begin(std::uint16_t rootCount) {
        b.fill(4u);
        b.u32(2u);
        b.u8(0u);
        text("Dino");
        text("1.0");
        text("");
        b.u16(0u);
        b.u16(rootCount);
    }

    std::uint16_t emitObjectHeader(const std::string& className) {
        const auto it = classSlots.find(className);
        if (it == classSlots.end()) {
            b.u16(0xFFFFu);
            const std::uint16_t schema =
                (className == "SCatalogItem" || className == "SFrame") ? 3u : 1u;
            b.u16(schema);
            b.u16(static_cast<std::uint16_t>(className.size()));
            b.ascii(className);
            classSlots[className] = nextSlot++;
        } else {
            b.u16(static_cast<std::uint16_t>(0x8000u | it->second));
        }
        return nextSlot++;
    }

    std::uint16_t emitKind22(
        std::string_view cat,
        std::string_view group,
        std::string_view subdir,
        const std::vector<std::pair<std::string, std::string>>& finders) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(22u);
        text(cat);
        text(group);
        text(subdir);
        b.fill(14u);
        b.u32(1u);
        b.fill(4u); // kind-22 opaque(4)
        b.u16(static_cast<std::uint16_t>(finders.size()));
        for (const auto& kv : finders) {
            (void)emitObjectHeader("SFileFinder");
            text(kv.first);
            text(kv.second);
            b.fill(12u);
        }
        b.fill(2u); // kind-22 opaque(2)
        b.u16(0u);  // dependencies = 0
        return id;
    }

    std::uint16_t emitKind24(
        std::string_view cat,
        std::string_view item,
        std::string_view subdir,
        const std::vector<std::string>& texturePaths) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(24u);
        text(cat);
        text(item);
        text(subdir);
        b.fill(14u);
        b.u32(1u);
        b.u16(static_cast<std::uint16_t>(texturePaths.size()));
        for (const std::string& texPath : texturePaths) {
            (void)emitObjectHeader("STextureData");
            text(texPath);
            b.fill(16u);
        }
        b.u32(0u); // tags = 0
        b.fill(6u);
        b.u16(0u); // dependencies = 0
        return id;
    }

    pp::Catalog finish() const {
        pp::Reader reader(b.data);
        return pp::Catalog(reader);
    }
};

// ---------------------------------------------------------------------------
// Synthetic Test 1: VC6 MSVCRT LCG RNG & 8-Slot Dinosaur Stat Interpolation
// ---------------------------------------------------------------------------

void testHuntRngAndStatRanges() {
    // 1. Exact VC6 MSVCRT LCG sequence for seed=1 (41, 18467, 6334, 26500, 19169).
    pp::HuntRng rng(1u);
    const std::array<int, 5> expectedRaw{{41, 18467, 6334, 26500, 19169}};
    for (std::size_t i = 0u; i < expectedRaw.size(); ++i) {
        pp::require(rng.nextRaw() == expectedRaw[i], "VC6 MSVCRT LCG raw sequence mismatch");
        pp::require(rng.draws == static_cast<std::uint64_t>(i + 1u), "HuntRng draw counter mismatch");
    }

    // 2. Degenerate ranges return hi without consuming any RNG draws (00418E90 / 00418EF0).
    pp::HuntRng degen(42u);
    pp::require(degen.randFloatRange(5.0, 5.0) == 5.0, "degenerate equal randFloatRange");
    pp::require(degen.randFloatRange(9.0, 2.0) == 2.0, "degenerate inverted randFloatRange");
    pp::require(degen.randIntRange(4, 4) == 4, "degenerate equal randIntRange");
    pp::require(degen.randIntRange(7, 3) == 3, "degenerate inverted randIntRange");
    pp::require(degen.draws == 0u && degen.state == 42u,
                "degenerate RNG ranges must consume 0 draws");

    // 3. Normal float/int range outputs stay bounded and deterministic.
    pp::HuntRng r1(0x12345678u);
    pp::HuntRng r2(0x12345678u);
    for (int i = 0; i < 64; ++i) {
        const double f1 = r1.randFloatRange(10.0, 20.0);
        const double f2 = r2.randFloatRange(10.0, 20.0);
        pp::require(f1 == f2 && f1 >= 10.0 && f1 <= 20.0, "randFloatRange determinism/bounds");
        const int n1 = r1.randIntRange(3, 7);
        const int n2 = r2.randIntRange(3, 7);
        pp::require(n1 == n2 && n1 >= 3 && n1 <= 7, "randIntRange determinism/bounds");
    }

    // 4. 8-slot stat parsing & day/night + male/female interpolation (0044E875).
    const pp::DinosaurStatRange stat =
        pp::parseDinosaurStatRange("100:120:140:180:200:220:240:280");
    pp::require(stat.valid, "valid 8-slot stat string must parse");
    pp::require(nearFloat(stat.interpolate(12, pp::DinosaurSex::Female, 0.25f), 105.0f),
                "day female interpolation (hour=12)");
    pp::require(nearFloat(stat.interpolate(18, pp::DinosaurSex::Female, 0.50f), 110.0f),
                "day boundary hour=18 uses day slots [0..1]");
    pp::require(nearFloat(stat.interpolate(18, pp::DinosaurSex::Male, 0.50f), 160.0f),
                "day boundary hour=18 male uses day slots [2..3]");
    pp::require(nearFloat(stat.interpolate(19, pp::DinosaurSex::Female, 0.50f), 210.0f),
                "night hour=19 female uses night slots [4..5]");
    pp::require(nearFloat(stat.interpolate(23, pp::DinosaurSex::Male, 0.75f), 270.0f),
                "night hour=23 male uses night slots [6..7]");

    pp::require(!pp::parseDinosaurStatRange("100:120:140:180").valid, "4-slot stat must fail");
    pp::require(!pp::parseDinosaurStatRange("1:2:3:4:5:6:7:8:9").valid, "9-slot stat must fail");
    pp::require(!pp::parseDinosaurStatRange("1:2:3:abc:5:6:7:8").valid, "non-numeric stat must fail");
    pp::require(!pp::parseDinosaurStatRange("").valid, "empty stat must fail");

    // 5. Verified species unlock ranks (004697BA / 004699C6) & bitmask decoding (004AAC7F).
    pp::require(pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Gastonia) == 11 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Styracosaurus) == 11 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Utahraptor) == 13 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Iguanodon) == 21 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Troodon) == 23 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Quetzalcoatlus) == 31 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Triceratops) == 33 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Lambeosaurus) == 41 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::TRex) == 43 &&
                    pp::dinosaurSpeciesUnlockRank(pp::DinosaurSpecies::Unknown) == 0,
                "species unlock ranks mismatch");

    const auto all9 = pp::decodeOtherDinosMask(511u);
    pp::require(all9.size() == 9u &&
                    all9[0] == pp::DinosaurSpecies::Gastonia &&
                    all9[1] == pp::DinosaurSpecies::Utahraptor &&
                    all9[2] == pp::DinosaurSpecies::Styracosaurus &&
                    all9[3] == pp::DinosaurSpecies::Iguanodon &&
                    all9[4] == pp::DinosaurSpecies::Troodon &&
                    all9[5] == pp::DinosaurSpecies::Triceratops &&
                    all9[6] == pp::DinosaurSpecies::Quetzalcoatlus &&
                    all9[7] == pp::DinosaurSpecies::Lambeosaurus &&
                    all9[8] == pp::DinosaurSpecies::TRex,
                "511 bitmask decode order mismatch");
    pp::require(pp::decodeOtherDinosMask(0u).empty(), "zero bitmask must decode empty");
}

// ---------------------------------------------------------------------------
// Synthetic Test 2: Typed Missions.sss & Dinosaurs.sss Parsing & Inheritance
// ---------------------------------------------------------------------------

std::string buildSyntheticMissionsSss() {
    return R"(OBJECT Mission
{
    set name "Base Mission"
    set mapname "cretaceous13.zon"
    set timeofday 12:00
    set random no
    set trophyhunt no
}

OBJECT Mission11:Mission
{
    set name "Hunt 11"
    set trigger1 "Gastonia 300 dontCare 1 1 13 0 0 0 0 1 0"
}

OBJECT Mission21:Mission
{
    set name "Hunt 21"
    set mapname "cretaceous24.zon"
    set timeofday 18:00
    set trigger1 "Iguanodon 1000 dontCare 1 1 21 0 0 0 0 1 0"
}

OBJECT Mission27:Mission
{
    set name "Hunt 27"
    set mapname "cretaceous24.zon"
    set timeofday 00:00
    set numneed 2
    set need1 "Troodon need"
    set trigger11 "Troodon 500 dontCare 1 2 13 0 0 0 0 2 0"
    set need2 "Iguanadon typo need"
    set trigger21 "Iguanadon 400 dontCare 2 2 7 0 0 0 0 2 0"
}

OBJECT Mission31:Mission
{
    set name "Hunt 31"
    set timeofday 19:00
    set trigger1 "Quetzalcoatlus 1300 dontCare 2 1 259 0 0 0 0 1 0"
}

OBJECT Mission37:Mission
{
    set name "Duplicate NumNeed"
    set numneed 7
    set need1 "One"
    set trigger11 "Quetzalcoatlus 800 dontCare 1 1 259 0 0 0 0 2 0"
    set need2 "Two"
    set trigger21 "TRex 1500 female 1 1 1 0 0 0 0 2 0"
    set numneed 2
    set need3 "Should Be Ignored"
    set trigger31 "Gastonia 500 male 1 1 0 0 0 0 0 2 0"
}

OBJECT Mission47:Mission
{
    set name "Unterminated Quote Need"
    set mapname "cretaceous24.zon"
    set numneed 2
    set need1 "Clean Need
    set trigger11 "TRex 3500 male 1 1 18 0 0 0 0 2 0"
    set need2 "Second Need"
    set trigger21 "Gastonia 900 female 2 1 1 0 0 0 0 2 0"
}

OBJECT Mission18:Mission
{
    set name "Base Trophy"
    set trophyhunt yes
    set numneed 3
    set need1 "N1"
    set trigger11 "Utahraptor 0 dontCare 2 1 1 0 0 0 0 2 0"
    set need2 "N2"
    set trigger21 "Styracosaurus 0 dontCare 2 1 1 0 0 0 0 2 0"
    set need3 "N3"
    set trigger31 "Gastonia 0 dontCare 2 1 1 0 0 0 0 2 0"
}

OBJECT Mission48:Mission18
{
    set name "Derived Smaller NumNeed"
    set mapname "cretaceous24.zon"
    set numneed 1
    set need1 "Derived Only"
    set trigger11 "TRex 0 dontCare 2 1 16 0 0 0 0 2 0"
}
)";
}

std::string buildSyntheticDinosaursSss() {
    return R"(OBJECT Dinosaur
{
    set Carnivore no
    set HerdSize 2:3
    set FlightHeight 0
    set HerdRadius 30
    set Age 1:5
    set SkinGroup00 "none"
    set SkinGroup01 "none"
    set SkinGroup03 "none"
    set FemaleSkin00 "none"
    set FemaleSkin01 "none"
    set FemaleSkin02 "none"
    set Animstand "stand"
}

OBJECT Herbivore:Dinosaur
{
    set Carnivore no
    set HerdSize 3:4
}

OBJECT Carnivore:Dinosaur
{
    set Carnivore yes
    set HerdSize 2:3
}

OBJECT Gastonia:Herbivore
{
    set Size "00090:00130:00090:00130:00090:00130:00090:00130"
    set Weight "00500:00700:00500:00700:00500:00700:00500:00700"
    set SkinGroup00 "shell"
    set SkinGroup01 "body"
    set SkinGroup02 "spikes"
    set FemaleSkin00 "FemaleDinos-gas_f_shell--24-0"
    set FemaleSkin01 "FemaleDinos-gas_f_body--24-0"
    set FemaleSkin02 "FemaleDinos-gas_f_shell_a--24-0"
    set CorpseSkin00 "CorpseDinos-gas_c_shell--24-0"
    set HoloSkin00 "HologramDinos-gas_h_shell--24-0"
}

OBJECT Styracosaurus:Herbivore
{
    set Size "00120:00160:00120:00160:00120:00160:00120:00160"
    set Weight "02000:03000:02000:03000:02000:03000:02000:03000"
    set SkinGroup00 "body"
    set SkinGroup01 "frills"
    set SkinGroup02 "frills_alpha"
    set FemaleSkin00 "FemaleDinos-sty_f--24-0"
    set FemaleSkin01 "FemaleDinos-sty_f--24-0"
    set FemaleSkin02 "FemaleDinos-sty_f_a--24-0"
}

OBJECT Iguanodon:Herbivore
{
    set Size "00120:00160:00120:00160:00120:00160:00120:00160"
    set Weight "04000:05000:04000:05000:04000:05000:04000:05000"
    set SkinGroup00 "body"
    set SkinGroup01 "frill"
    set FemaleSkin00 "FemaleDinos-igu_f--24-0"
    set FemaleSkin01 "FemaleDinos-igu_f_a--24-0"
}

OBJECT Utahraptor:Carnivore
{
    set Size "00100:00120:00100:00120:00100:00120:00100:00120"
    set Weight "01000:01500:01000:01500:01000:01500:01000:01500"
    set SkinGroup00 "head"
    set SkinGroup01 "body"
    set SkinGroup02 "frills"
    set FemaleSkin00 "FemaleDinos-uta_f_head--24-0"
    set FemaleSkin01 "FemaleDinos-uta_f_body--24-0"
    set FemaleSkin02 "FemaleDinos-uta_f_head_a--24-0"
}

OBJECT Troodon:Carnivore
{
    set HerdSize 4:6
    set Size "00100:00120:00100:00120:00100:00120:00100:00120"
    set Weight "00100:00150:00100:00150:00100:00150:00100:00150"
    set SkinGroup00 "body"
    set SkinGroup01 "Teeth & Claws"
    set FemaleSkin00 "FemaleDinos-tro_f--24-0"
    set FemaleSkin01 "FemaleDinos-uta_m_head_a--24-0"
}

OBJECT Quetzalcoatlus:Herbivore
{
    set HerdSize 2:3
    set FlightHeight 50
    set Size "00080:00120:00080:00120:00080:00120:00080:00120"
    set Weight "00200:00300:00200:00300:00200:00300:00200:00300"
    set SkinGroup00 "wings"
    set SkinGroup01 "body"
    set FemaleSkin00 "FemaleDinos-que_f_wings--24-0"
    set FemaleSkin01 "FemaleDinos-que_f_body--24-0"
    set Animstand "fly"
}

OBJECT TRex:Carnivore
{
    set HerdSize 1:2
    set Size "00080:00120:00080:00120:00080:00120:00080:00120"
    set Size "00150:00170:00170:00190:00150:00170:00170:00190"
    set Weight "08000:10000:10000:12000:08000:10000:10000:12000"
    set SkinGroup00 "head"
    set SkinGroup01 "body"
    set SkinGroup02 "frills"
    set FemaleSkin00 "FemaleDinos-trex_f_head--24-0"
    set FemaleSkin01 "FemaleDinos-trex_f_body--24-0"
    set FemaleSkin02 "FemaleDinos-trex_f_head_a--24-0"
}
)";
}

void testSyntheticSssParsingAndInheritance() {
    const pp::MissionScript missions = pp::parseMissionScript(buildSyntheticMissionsSss());
    const pp::DinosaurScript dinos = pp::parseDinosaurScript(buildSyntheticDinosaursSss());

    // Mission inheritance & case-insensitive lookup.
    const pp::MissionSpec* m31 = missions.findMission("mission31");
    pp::require(m31 != nullptr && m31->mapName == "cretaceous13.zon" &&
                    m31->timeOfDayHour == 19 && m31->missionRank == 31,
                "Mission31 inheritance and rank");

    // Verify new Missions.sss metadata & win-threshold bindings (desc/dinodesc/image/winweight/wintime).
    {
        const pp::MissionScript meta = pp::parseMissionScript(
            "object Mission {\n"
            "  set desc \"Base desc\"\n"
            "  set dinodesc \"Base dino\"\n"
            "  set image \"base.bmp\"\n"
            "  set winweight \"0\"\n"
            "  set wintime \"0\"\n"
            "}\n"
            "object Mission99:Mission {\n"
            "  set name \"Test Hunt\"\n"
            "  set winweight \"4000\"\n"
            "  set wintime \"200\"\n"
            "  set dinodesc \"Shell protection.\"\n"
            "}\n");
        const pp::MissionSpec* m99 = meta.findMission("Mission99");
        pp::require(m99 != nullptr && m99->description == "Base desc" &&
                        m99->dinoDescription == "Shell protection." &&
                        m99->imageName == "base.bmp" &&
                        m99->winWeightLbs == 4000 && m99->winTimeSeconds == 200,
                    "MissionSpec metadata & winweight/wintime bindings");
        bool rejectedNegWeight = false;
        try {
            (void)pp::parseMissionScript("object Bad { set winweight \"-1\" }\n");
        } catch (const std::exception&) {
            rejectedNegWeight = true;
        }
        pp::require(rejectedNegWeight, "negative winweight must be rejected");
        bool rejectedNegTime = false;
        try {
            (void)pp::parseMissionScript("object Bad { set wintime \"-5\" }\n");
        } catch (const std::exception&) {
            rejectedNegTime = true;
        }
        pp::require(rejectedNegTime, "negative wintime must be rejected");
    }

    // Duplicate key last-wins (Mission37 numneed: 7 overwritten by 2).
    const pp::MissionSpec* m37 = missions.findMission("Mission37");
    pp::require(m37 != nullptr && m37->numNeed == 2 && m37->needGroups.size() == 2u,
                "Mission37 duplicate numneed must be last-wins");
    pp::require(m37->needGroups[1].triggers.size() == 1u &&
                    m37->needGroups[1].triggers[0].gender == pp::MissionGenderReq::Female,
                "Mission37 need2 trigger gender");

    // Derived Mission48:Mission18 with smaller numNeed ignores inherited need2..3.
    const pp::MissionSpec* m48 = missions.findMission("Mission48");
    pp::require(m48 != nullptr && m48->isTrophyHunt && m48->numNeed == 1 &&
                    m48->needGroups.size() == 1u &&
                    m48->needGroups[0].triggers[0].targetSpecies == pp::DinosaurSpecies::TRex,
                "Mission48 smaller numneed overrides inherited slots");

    // Unterminated quote confined to 1 line; trigger11 still parses; diagnostics surfaced.
    const pp::MissionSpec* m47 = missions.findMission("Mission47");
    pp::require(m47 != nullptr && m47->needGroups.size() == 2u &&
                    m47->needGroups[0].triggers.size() == 1u &&
                    m47->needGroups[0].triggers[0].gender == pp::MissionGenderReq::Male,
                "Mission47 trigger survives unterminated quote on preceding line");
    bool sawDup = false;
    bool sawUnterm = false;
    for (const auto& d : missions.diagnostics) {
        if (d.reason == pp::sss::Warning::duplicateKey) sawDup = true;
        if (d.reason == pp::sss::Warning::unterminatedQuote) sawUnterm = true;
    }
    pp::require(sawDup && sawUnterm, "expected duplicateKey and unterminatedQuote diagnostics");

    // collectMissionSpeciesNames policies (default is proven 1.0.0.1 PreserveDuplicates) & needIndex validation.
    const pp::MissionSpec* m11 = missions.findMission("Mission11");
    pp::require(m11 != nullptr, "Mission11 missing");
    const auto m11Default = pp::collectMissionSpeciesNames(*m11);
    pp::require(m11Default == std::vector<std::string>(
                                  {"Gastonia", "Gastonia", "Styracosaurus", "Iguanodon"}),
                "Mission11 default collectMissionSpeciesNames must use PreserveDuplicates");
    const auto m11Order = pp::collectMissionSpeciesNames(
        *m11, std::nullopt, pp::HuntSpeciesListPolicy::DeduplicatedOrder);
    pp::require(m11Order == std::vector<std::string>({"Gastonia", "Styracosaurus", "Iguanodon"}),
                "Mission11 DeduplicatedOrder mismatch");
    const auto m11Lex = pp::collectMissionSpeciesNames(
        *m11, std::nullopt, pp::HuntSpeciesListPolicy::DeduplicatedLexical);
    pp::require(m11Lex == std::vector<std::string>({"Gastonia", "Iguanodon", "Styracosaurus"}),
                "Mission11 DeduplicatedLexical mismatch");
    const auto m11Preserve = pp::collectMissionSpeciesNames(
        *m11, std::nullopt, pp::HuntSpeciesListPolicy::PreserveDuplicates);
    pp::require(m11Preserve == std::vector<std::string>(
                                   {"Gastonia", "Gastonia", "Styracosaurus", "Iguanodon"}),
                "Mission11 PreserveDuplicates mismatch");

    // Mission27 needIndex=2 alias handling.
    const pp::MissionSpec* m27 = missions.findMission("Mission27");
    pp::require(m27 != nullptr, "Mission27 missing");
    const auto m27Exact = pp::collectMissionSpeciesNames(
        *m27, 2, pp::HuntSpeciesListPolicy::DeduplicatedOrder,
        pp::HuntSpeciesAliasPolicy::StockExactUnlockCheck);
    pp::require(m27Exact == std::vector<std::string>(
                                {"Iguanadon", "Gastonia", "Utahraptor", "Styracosaurus"}),
                "Mission27 StockExactUnlockCheck must preserve 'Iguanadon'");
    const auto m27Norm = pp::collectMissionSpeciesNames(
        *m27, 2, pp::HuntSpeciesListPolicy::DeduplicatedOrder,
        pp::HuntSpeciesAliasPolicy::NormalizeKnownAliases);
    pp::require(m27Norm == std::vector<std::string>(
                               {"Iguanodon", "Gastonia", "Utahraptor", "Styracosaurus"}),
                "Mission27 NormalizeKnownAliases must canonicalize 'Iguanadon'");

    expectThrowsRuntime([&] { (void)pp::collectMissionSpeciesNames(*m27, std::nullopt); },
                        "missing needIndex on random/need mission must throw");
    expectThrowsRuntime([&] { (void)pp::collectMissionSpeciesNames(*m27, 0); },
                        "needIndex=0 must throw");
    expectThrowsRuntime([&] { (void)pp::collectMissionSpeciesNames(*m27, 3); },
                        "out-of-range needIndex must throw");
    expectThrowsRuntime([&] { (void)pp::collectMissionSpeciesNames(*m11, 1); },
                        "needIndex on non-random mission must throw");

    // Malformed mission triggers throw.
    expectThrowsRuntime([&] { (void)pp::parseMissionTrigger("trigger1", "Gastonia 300 dontCare"); },
                        "trigger with < 12 tokens must throw");
    expectThrowsRuntime([&] {
        (void)pp::parseMissionTrigger("trigger1", "Gastonia 300 dontCare 1 1 -1 0 0 0 0 1 0");
    }, "trigger with negative otherDinosMask must throw");

    // Dinosaurs.sss duplicate Size last-wins, skin overrides, and base typo SkinGroup03 skipped.
    const pp::DinosaurSpec* trex = dinos.findSpecies(pp::DinosaurSpecies::TRex);
    pp::require(trex != nullptr && trex->size.valid &&
                    nearFloat(trex->size.slots[0], 150.0f) &&
                    nearFloat(trex->size.slots[1], 170.0f) &&
                    nearFloat(trex->size.slots[2], 170.0f) &&
                    nearFloat(trex->size.slots[3], 190.0f) &&
                    trex->isCarnivore && trex->herdSizeMin == 1 && trex->herdSizeMax == 2,
                "TRex duplicate Size last-wins and herd stats");
    const pp::DinosaurSpec* gas = dinos.findSpecies(pp::DinosaurSpecies::Gastonia);
    pp::require(gas != nullptr && gas->resolveFemaleSkinOverrides().size() == 3u &&
                    gas->resolveCorpseSkinOverrides().size() == 1u &&
                    gas->resolveHoloSkinOverrides().size() == 1u,
                "Gastonia female/corpse/holo skin override resolution");
    const pp::DinosaurSpec* igu = dinos.findSpecies(pp::DinosaurSpecies::Iguanodon);
    pp::require(igu != nullptr && igu->resolveFemaleSkinOverrides().size() == 2u,
                "Iguanodon skips empty slot 2 cleanly");

    // Cyclic, missing inheritance, and bare field without mandatory 'set' verb throw.
    expectThrowsRuntime([] {
        (void)pp::parseDinosaurScript("OBJECT A:B\n{\n}\nOBJECT B:A\n{\n}\n");
    }, "cyclic SSS inheritance must throw");
    expectThrowsRuntime([] {
        (void)pp::parseMissionScript("OBJECT Child:MissingParent\n{\n}\n");
    }, "missing SSS parent must throw");
    expectThrowsRuntime([] {
        (void)pp::parseMissionScript("OBJECT Bad\n{\n    name \"Missing Set\"\n}\n");
    }, "SSS field missing mandatory 'set' verb must throw");
}

// ---------------------------------------------------------------------------
// Synthetic Test 3: Section 10 Region Decoding, Concave Poly & Ground Queries
// ---------------------------------------------------------------------------

std::vector<SyntheticRegionSpec> buildSyntheticHuntRegions() {
    std::vector<SyntheticRegionSpec> regs;

    // 0: Dual-tagged Food + Territory -> MUST classify as Food (not Territory) per 00475F47.
    regs.push_back(SyntheticRegionSpec{
        "Dual Food+Territory Gastonia",
        {{"Food", "Grass"}, {"Territory", "Gastonia"}},
        {{100.0f, 200.0f}, {200.0f, 200.0f}, {200.0f, 300.0f}, {100.0f, 300.0f}},
    });

    // 1: Valid Gastonia Territory inside bounds [220..320] x [250..350].
    regs.push_back(SyntheticRegionSpec{
        "Territory Gastonia",
        {{"Territory", "Gastonia"}},
        {{220.0f, 250.0f}, {320.0f, 250.0f}, {320.0f, 350.0f}, {220.0f, 350.0f}},
    });

    // 2: Concave L-shaped Styracosaurus Territory (notch at [410..460] x [410..460]).
    regs.push_back(SyntheticRegionSpec{
        "Territory Styracosaurus",
        {{"Territory", "Styracosaurus"}},
        {{360.0f, 360.0f}, {460.0f, 360.0f}, {460.0f, 410.0f},
         {410.0f, 410.0f}, {410.0f, 460.0f}, {360.0f, 460.0f}},
    });

    // 3: Troodon Territory #1 (S10[3]).
    regs.push_back(SyntheticRegionSpec{
        "Territory TroodonA",
        {{"Territory", "Troodon"}},
        {{120.0f, 520.0f}, {220.0f, 520.0f}, {220.0f, 620.0f}, {120.0f, 620.0f}},
    });

    // 4: Troodon Territory #2 (S10[4]) -> wins under SectionOrderAddTail.
    regs.push_back(SyntheticRegionSpec{
        "Territory TroodonB",
        {{"Territory", "Troodon"}},
        {{500.0f, 520.0f}, {600.0f, 520.0f}, {600.0f, 620.0f}, {500.0f, 620.0f}},
    });

    // 5: Utahraptor Territory inside bounds.
    regs.push_back(SyntheticRegionSpec{
        "Territory Utahraptor",
        {{"Territory", "Utahraptor"}},
        {{260.0f, 700.0f}, {360.0f, 700.0f}, {360.0f, 800.0f}, {260.0f, 800.0f}},
    });

    // 6: Quetzalcoatlus Territory extending outside Stock0044DE11Clamp X > 720 (tests clamping!).
    regs.push_back(SyntheticRegionSpec{
        "Territory Quetzal OutOfClamp",
        {{"Territory", "Quetzalcoatlus"}},
        {{780.0f, 250.0f}, {860.0f, 250.0f}, {860.0f, 350.0f}, {780.0f, 350.0f}},
    });

    // 7: TRex Territory inside bounds.
    regs.push_back(SyntheticRegionSpec{
        "Territory TRex",
        {{"Territory", "TRex"}},
        {{140.0f, 720.0f}, {220.0f, 720.0f}, {220.0f, 820.0f}, {140.0f, 820.0f}},
    });

    // 8: Nest-only Iguanodon region (excluded from Territory spawn -> triggers map-wide fallback).
    regs.push_back(SyntheticRegionSpec{
        "Nest Iguanodon",
        {{"Nest", "Iguanodon"}},
        {{400.0f, 250.0f}, {450.0f, 250.0f}, {450.0f, 300.0f}, {400.0f, 300.0f}},
    });

    return regs;
}

void testSyntheticRegionDecodingAndGroundQueries() {
    const std::vector<SyntheticSurfaceLayer> layers{
        {0x07u, 20.0f}, // terrain
        {0x43u, 25.0f}, // water above terrain
        {0x01u, 30.0f}, // non-terrain/non-water surface above both
    };
    const auto zoneBytes = buildSyntheticZone(10u, 10u, 100.0f, buildSyntheticHuntRegions(), layers);
    pp::Reader reader(zoneBytes);
    const pp::ZoneMap map(reader);

    const auto decoded = pp::decodeHuntRegions(map);
    pp::require(decoded.size() == 9u, "expected 9 decoded synthetic regions");

    // Food beats Territory on dual-tagged region 0.
    pp::require(decoded[0].kind == pp::HuntRegionKind::Food &&
                    (decoded[0].kindBitmask & pp::kHuntRegionBitFood) != 0u &&
                    (decoded[0].kindBitmask & pp::kHuntRegionBitTerritory) != 0u &&
                    decoded[0].species == pp::DinosaurSpecies::Unknown,
                "dual Food+Territory region must classify as Food");
    pp::require(decoded[1].kind == pp::HuntRegionKind::Territory &&
                    decoded[1].species == pp::DinosaurSpecies::Gastonia,
                "Gastonia territory classification");
    pp::require(decoded[8].kind == pp::HuntRegionKind::Nest &&
                    decoded[8].species == pp::DinosaurSpecies::Iguanodon,
                "Iguanodon nest classification");

    // Concave L-shaped polygon containment checks.
    const pp::HuntRegion& concave = decoded[2];
    pp::require(concave.hasValidPolygon, "concave region must have valid polygon");
    pp::require(concave.containsXZ(380.0f, 380.0f), "point in lower-left arm must be inside");
    pp::require(concave.containsXZ(440.0f, 380.0f), "point in lower-right arm must be inside");
    pp::require(concave.containsXZ(380.0f, 440.0f), "point in upper-left arm must be inside");
    pp::require(!concave.containsXZ(440.0f, 440.0f), "point in concave notch must be outside");
    pp::require(!concave.containsXZ(300.0f, 380.0f), "point outside AABB must be outside");

    // Verified SZoneActor::ContainsXZ (004DB0EF) boundary-edge parity on [220..320] x [250..350]:
    // vertical-X ray-cast (xnew < x) == (x <= xold) with (z - z1)*(x2 - x1) < (z2 - z1)*(x - x1)
    // includes right (x == maxX) and bottom (z == minZ) edges and excludes left (x == minX) and top (z == maxZ).
    const pp::HuntRegion& rect = decoded[1];
    pp::require(rect.containsXZ(270.0f, 300.0f), "rect interior point must be inside");
    pp::require(rect.containsXZ(320.0f, 300.0f), "004DB0EF right edge (x==maxX) must be inside");
    pp::require(rect.containsXZ(270.0f, 250.0f), "004DB0EF bottom edge (z==minZ) must be inside");
    pp::require(rect.containsXZ(320.0f, 250.0f), "004DB0EF bottom-right corner must be inside");
    pp::require(!rect.containsXZ(220.0f, 300.0f), "004DB0EF left edge (x==minX) must be outside");
    pp::require(!rect.containsXZ(270.0f, 350.0f), "004DB0EF top edge (z==maxZ) must be outside");
    pp::require(!rect.containsXZ(220.0f, 250.0f), "004DB0EF bottom-left corner must be outside");
    pp::require(!rect.containsXZ(220.0f, 350.0f), "004DB0EF top-left corner must be outside");
    pp::require(!rect.containsXZ(320.0f, 350.0f), "004DB0EF top-right corner must be outside");
    pp::require(!rect.containsXZ(std::numeric_limits<float>::quiet_NaN(), 300.0f),
                "non-finite containsXZ coordinate must be outside");

    // Verified SGameWorld_LoadRegions (00475F47..00476071) multi-tag priority regression:
    // Food (0x01) > Territory (0x02) > Bland (0x20) > Nest (0x40) >
    // Visibility (0x04) > Scent (0x08) > Sound (0x10) > Fish (0x80) > DragonFly (0x100).
    {
        const std::vector<pp::ZoneMap::RegionPoint> quad{
            {100.0f, 100.0f}, {200.0f, 100.0f}, {200.0f, 200.0f}, {100.0f, 200.0f}};
        const std::vector<SyntheticRegionSpec> prioRegs{
            {"Bland+Visibility", {{"Visibility", "1"}, {"Bland", "1"}}, quad},
            {"Nest+Sensory", {{"Visibility", "1"}, {"Scent", "1"}, {"Sound", "1"}, {"Nest", "Iguanodon"}}, quad},
            {"Bland+Nest", {{"Nest", "Iguanodon"}, {"Bland", "1"}}, quad},
            {"Territory+Bland", {{"Bland", "1"}, {"Territory", "Troodon"}}, quad},
            {"Visibility+Scent", {{"Scent", "1"}, {"Visibility", "1"}}, quad},
            {"Sound+Fish", {{"Fish", "1"}, {"Sound", "1"}}, quad},
        };
        const auto prioZoneBytes = buildSyntheticZone(4u, 4u, 100.0f, prioRegs, layers);
        pp::Reader prioReader(prioZoneBytes);
        const pp::ZoneMap prioMap(prioReader);
        const auto prioDecoded = pp::decodeHuntRegions(prioMap);
        pp::require(prioDecoded.size() == 6u, "expected 6 priority regression regions");
        pp::require(prioDecoded[0].kind == pp::HuntRegionKind::Bland,
                    "00475F8B: Bland (0x20) must beat Visibility (0x04)");
        pp::require(prioDecoded[1].kind == pp::HuntRegionKind::Nest &&
                        prioDecoded[1].species == pp::DinosaurSpecies::Iguanodon,
                    "00475FAD: Nest (0x40) must beat Visibility/Scent/Sound and preserve species");
        pp::require(prioDecoded[2].kind == pp::HuntRegionKind::Bland &&
                        prioDecoded[2].species == pp::DinosaurSpecies::Unknown,
                    "00475F8B: Bland (0x20) must beat Nest (0x40)");
        pp::require(prioDecoded[3].kind == pp::HuntRegionKind::Territory &&
                        prioDecoded[3].species == pp::DinosaurSpecies::Troodon,
                    "00475F69: Territory (0x02) must beat Bland (0x20)");
        pp::require(prioDecoded[4].kind == pp::HuntRegionKind::Visibility,
                    "00475FCF: Visibility (0x04) must beat Scent (0x08)");
        pp::require(prioDecoded[5].kind == pp::HuntRegionKind::Sound,
                    "00476010: Sound (0x10) must beat Fish (0x80)");
    }

    // Ground height query policies on stacked layers.
    const auto gTerrain = pp::queryHuntGroundHeight(
        map, 300.0f, 300.0f, pp::HuntGroundSurfacePolicy::TerrainCode07Highest);
    const auto gWater = pp::queryHuntGroundHeight(
        map, 300.0f, 300.0f, pp::HuntGroundSurfacePolicy::WaterOrTerrainStock1001);
    const auto gAny = pp::queryHuntGroundHeight(
        map, 300.0f, 300.0f, pp::HuntGroundSurfacePolicy::HighestAnySurface);
    pp::require(gTerrain.hasGround && nearFloat(gTerrain.groundY, 20.0f) && gTerrain.surfaceCode == 0x07u,
                "TerrainCode07Highest must pick terrain 0x07 at y=20");
    pp::require(gWater.hasGround && nearFloat(gWater.groundY, 25.0f) && gWater.surfaceCode == 0x43u,
                "WaterOrTerrainStock1001 must pick water 0x43 at y=25");
    pp::require(gAny.hasGround && nearFloat(gAny.groundY, 30.0f) && gAny.surfaceCode == 0x01u,
                "HighestAnySurface must pick highest surface 0x01 at y=30");

    const auto gOutside = pp::queryHuntGroundHeight(map, -5.0f, 300.0f);
    pp::require(!gOutside.hasGround, "out-of-bounds ground query must report hasGround=false");
}

// ---------------------------------------------------------------------------
// Synthetic Test 4: Hunt Spawner Determinism, Policies & Edge Cases
// ---------------------------------------------------------------------------

void testSyntheticHuntSpawnerCoreAndPolicies() {
    const pp::MissionScript missions = pp::parseMissionScript(buildSyntheticMissionsSss());
    const pp::DinosaurScript dinos = pp::parseDinosaurScript(buildSyntheticDinosaursSss());
    const std::vector<SyntheticSurfaceLayer> layers{{0x07u, 20.0f}, {0x43u, 25.0f}};
    const auto zoneBytes = buildSyntheticZone(10u, 10u, 100.0f, buildSyntheticHuntRegions(), layers);
    pp::Reader zoneReader(zoneBytes);
    const pp::ZoneMap map(zoneReader);

    SyntheticCatalogBuilder catB;
    catB.begin(1u);
    catB.emitKind22("ModelFiles", "Animals", "", {
        {"Gastonia", "models\\animals\\gastonia.SSM"},
        {"Styracosaurus", "models\\animals\\styrachosaurus.SSM"},
        {"Iguanodon", "models\\animals\\iguanadon.SSM"},
        {"Utahraptor", "models\\animals\\utahraptor.ssm"},
        {"Troodon", "models\\animals\\troodon.SSM"},
        {"Quetzalcoatlus", "models\\animals\\quetzalcoatlus.SSM"},
        {"TRex", "models\\animals\\t_rex.SSM"},
    });
    const pp::Catalog catalog = catB.finish();

    // 1. Determinism & core spawn invariants on Mission11.
    //    Default HuntSpawnOptions uses proven 1.0.0.1 PreserveDuplicates (4 herds:
    //    Gastonia, Gastonia, Styracosaurus, Iguanodon) and Stock0044E2FAPlusFlightHeight.
    pp::HuntSpawnOptions opts{};
    pp::require(opts.speciesListPolicy == pp::HuntSpeciesListPolicy::PreserveDuplicates &&
                    opts.flightHeightPolicy == pp::HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight &&
                    opts.flightHeightThreshold == pp::kHuntFlightHeightThreshold &&
                    opts.flyerCeilingSlack == pp::kHuntFlyerCeilingSlack,
                "HuntSpawnOptions defaults must match proven 1.0.0.1 policies/constants");
    opts.catalog = &catalog;
    opts.initialActorCounter = 10u;

    const pp::HuntSpawnResult runA =
        pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 0xCAFEBABEu, opts);
    const pp::HuntSpawnResult runB =
        pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 0xCAFEBABEu, opts);
    const pp::HuntSpawnResult runDiff =
        pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 0xCAFEBABFu, opts);

    pp::require(sameHuntResultExact(runA, runB),
                "identical (mission, seed, opts) must produce bit-identical HuntSpawnResult");
    pp::require(runA.finalRngState != runDiff.finalRngState || !sameHuntResultExact(runA, runDiff),
                "different seed must produce different HuntSpawnResult");
    pp::require(runA.herds.size() == 4u && runA.spawns.size() >= 12u &&
                    runA.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Iguanodon}),
                "Mission11 must spawn 4 nonempty herds under default PreserveDuplicates");

    // Verify both Gastonia herds used region 1 (NOT dual Food+Territory region 0),
    // Styracosaurus used concave region 2, and Iguanodon used map fallback.
    pp::require(runA.herds[0].species == pp::DinosaurSpecies::Gastonia &&
                    runA.herds[0].matchingTerritoryCount == 1u &&
                    runA.herds[0].winningRegionIndex == 1u &&
                    !runA.herds[0].usedMapFallback,
                "Gastonia herd 0 must spawn in Territory region 1 (skipping dual Food+Territory region 0)");
    pp::require(runA.herds[1].species == pp::DinosaurSpecies::Gastonia &&
                    runA.herds[1].matchingTerritoryCount == 1u &&
                    runA.herds[1].winningRegionIndex == 1u &&
                    !runA.herds[1].usedMapFallback,
                "duplicate Gastonia herd 1 must also spawn in Territory region 1");
    pp::require(runA.herds[2].species == pp::DinosaurSpecies::Styracosaurus &&
                    runA.herds[2].matchingTerritoryCount == 1u &&
                    runA.herds[2].winningRegionIndex == 2u &&
                    !runA.herds[2].usedMapFallback,
                "Styracosaurus must spawn in concave Territory region 2");
    pp::require(runA.herds[3].species == pp::DinosaurSpecies::Iguanodon &&
                    runA.herds[3].matchingTerritoryCount == 0u &&
                    !runA.herds[3].winningRegionIndex.has_value() &&
                    runA.herds[3].usedMapFallback,
                "Iguanodon (Nest-only) must use map-wide fallback");

    // Explicit opt-in DeduplicatedOrder collapses Mission11 to 3 herds (Gastonia, Styracosaurus, Iguanodon).
    pp::HuntSpawnOptions dedupOpts = opts;
    dedupOpts.speciesListPolicy = pp::HuntSpeciesListPolicy::DeduplicatedOrder;
    const pp::HuntSpawnResult dedupRun =
        pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 0xCAFEBABEu, dedupOpts);
    pp::require(dedupRun.herds.size() == 3u && dedupRun.spawns.size() >= 9u &&
                    dedupRun.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Iguanodon}) &&
                    dedupRun.herds[0].winningRegionIndex == 1u &&
                    dedupRun.herds[1].winningRegionIndex == 2u &&
                    dedupRun.herds[2].usedMapFallback,
                "Mission11 DeduplicatedOrder opt-in must spawn 3 herds");

    // Verify per-member invariants: actor counter, sex rule, skinOverrides, scale, follower spread.
    std::uint32_t expectedCounter = 10u;
    std::map<std::size_t, const pp::HuntDinosaurSpawn*> leadersByHerd;
    for (std::size_t i = 0u; i < runA.spawns.size(); ++i) {
        const auto& s = runA.spawns[i];
        pp::require(s.actorName == "Dino-" + s.speciesName + std::to_string(expectedCounter++),
                    "actorName counter sequence mismatch");
        pp::require(s.modelResolvedFromCatalog && toLowerAscii(s.model).find(".ssm") != std::string::npos,
                    "catalog must resolve live dinosaur .ssm path");
        pp::require(nearFloat(s.scale, s.interpolatedSize / 100.0f, 1e-6f) &&
                        s.ssmBaseScale == pp::kHuntSsmBaseScale &&
                        s.yawRadians == pp::kHuntDefaultInitialYawRadians,
                    "scale, ssmBaseScale, and default yaw invariants");
        pp::require(s.hasResolvedGround && nearFloat(s.groundY, 20.0f) && nearFloat(s.y, 20.0f),
                    "non-flyer ground height mismatch");
        pp::require(s.x >= pp::kHuntClampMinX && s.x <= pp::kHuntClampMaxX &&
                        s.z >= pp::kHuntClampMinZ && s.z <= pp::kHuntClampMaxZ,
                    "Stock0044DE11Clamp bounds violation");
        if (s.sex == pp::DinosaurSex::Female) {
            pp::require(!s.skinOverrides.empty(), "female spawn must carry skinOverrides");
        } else {
            pp::require(s.skinOverrides.empty(), "male spawn must have empty skinOverrides");
        }
        if (s.isLeader) {
            leadersByHerd[s.herdIndex] = &s;
        } else {
            const auto* leader = leadersByHerd.at(s.herdIndex);
            pp::require(std::abs(s.x - leader->x) <= pp::kHuntFollowerSpread + 1e-3f &&
                            std::abs(s.z - leader->z) <= pp::kHuntFollowerSpread + 1e-3f,
                        "follower must stay within +/-10.0 of post-clamp leader");
            if (s.memberIndexInHerd == 1u) {
                pp::require(s.sex != leader->sex, "member 1 must be forced opposite sex of leader");
            }
        }
    }

    // Without Catalog, model falls back to "ModelFiles/Animals/<Species>".
    pp::HuntSpawnOptions noCatOpts{};
    const auto noCatRun = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 0xCAFEBABEu, noCatOpts);
    pp::require(!noCatRun.spawns.empty() && !noCatRun.spawns[0].modelResolvedFromCatalog &&
                    noCatRun.spawns[0].model == "ModelFiles/Animals/Gastonia",
                "without catalog model must fall back to ModelFiles/Animals/<Species>");

    // 2. Multi-territory Troodon: SectionOrderAddTail vs ReverseSectionOrderAddHead.
    pp::HuntSpawnOptions addTailOpts{};
    addTailOpts.territoryOrderPolicy = pp::HuntTerritoryOrderPolicy::SectionOrderAddTail;
    pp::HuntSpawnOptions addHeadOpts{};
    addHeadOpts.territoryOrderPolicy = pp::HuntTerritoryOrderPolicy::ReverseSectionOrderAddHead;

    const auto m21Tail = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, addTailOpts);
    const auto m21Head = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, addHeadOpts);
    // Mission21 species order: Iguanodon, Gastonia, Styracosaurus, Troodon (herdIndex=3).
    pp::require(m21Tail.herds.size() == 4u && m21Tail.herds[3].species == pp::DinosaurSpecies::Troodon &&
                    m21Tail.herds[3].matchingTerritoryCount == 2u &&
                    m21Tail.herds[3].winningRegionIndex == 4u,
                "Troodon must select last matching territory (region 4) under SectionOrderAddTail");
    pp::require(m21Head.herds.size() == 4u && m21Head.herds[3].species == pp::DinosaurSpecies::Troodon &&
                    m21Head.herds[3].matchingTerritoryCount == 2u &&
                    m21Head.herds[3].winningRegionIndex == 3u,
                "Troodon must select region 3 under ReverseSectionOrderAddHead");
    // Verify leader coordinates match the winning territory AABB!
    for (const auto& s : m21Tail.spawns) {
        if (s.species == pp::DinosaurSpecies::Troodon && s.isLeader) {
            pp::require(s.x >= 500.0f && s.x <= 600.0f && s.z >= 520.0f && s.z <= 620.0f,
                        "Troodon AddTail leader must lie inside TroodonB [500..600]x[520..620]");
        }
    }
    for (const auto& s : m21Head.spawns) {
        if (s.species == pp::DinosaurSpecies::Troodon && s.isLeader) {
            pp::require(s.x >= 120.0f && s.x <= 220.0f && s.z >= 520.0f && s.z <= 620.0f,
                        "Troodon AddHead leader must lie inside TroodonA [120..220]x[520..620]");
        }
    }

    // 3. Flyer FlightHeight policies & WorldBoundsClampPolicy on Mission31 (Quetzalcoatlus at X[780..860]).
    {
        // Default options: Stock0044DE11Clamp + Stock0044E2FAPlusFlightHeight (groundY + 50 + 5 + 50 = groundY + 105).
        const pp::HuntSpawnOptions defaultFlyerOpts{};
        const auto rDefault = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, defaultFlyerOpts);
        const auto& qDefault = rDefault.spawns.at(0u);
        pp::require(qDefault.species == pp::DinosaurSpecies::Quetzalcoatlus &&
                        qDefault.clampedToWorldBounds &&
                        nearFloat(qDefault.x, pp::kHuntClampMaxX) &&
                        nearFloat(qDefault.y, qDefault.groundY + 105.0f),
                    "default options must clamp Quetzalcoatlus to X=720 and raise by +105 under Stock0044E2FAPlusFlightHeight");

        pp::HuntSpawnOptions clampOpts{};
        clampOpts.worldBoundsClampPolicy = pp::HuntWorldBoundsClampPolicy::Stock0044DE11Clamp;
        clampOpts.flightHeightPolicy = pp::HuntFlightHeightPolicy::GroundPlusFlightHeight;
        const auto rClamp = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, clampOpts);
        const auto& qLeader = rClamp.spawns.at(0u);
        pp::require(qLeader.species == pp::DinosaurSpecies::Quetzalcoatlus &&
                        qLeader.clampedToWorldBounds &&
                        nearFloat(qLeader.x, pp::kHuntClampMaxX) &&
                        nearFloat(qLeader.y, qLeader.groundY + 50.0f),
                    "Quetzalcoatlus clamped to X=720 and raised by +50 under GroundPlusFlightHeight");

        pp::HuntSpawnOptions noClampOpts = clampOpts;
        noClampOpts.worldBoundsClampPolicy = pp::HuntWorldBoundsClampPolicy::None;
        noClampOpts.flightHeightPolicy = pp::HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight;
        noClampOpts.flyerCeilingSlack = 5.0f;
        const auto rStock = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, noClampOpts);
        const auto& qStock = rStock.spawns.at(0u);
        pp::require(!qStock.clampedToWorldBounds && qStock.x >= 780.0f && qStock.x <= 860.0f &&
                        nearFloat(qStock.y, qStock.groundY + 50.0f + 5.0f + 50.0f),
                    "unclamped Quetzalcoatlus + Stock0044E2FAPlusFlightHeight ceiling math");

        pp::HuntSpawnOptions groundOnlyOpts = clampOpts;
        groundOnlyOpts.flightHeightPolicy = pp::HuntFlightHeightPolicy::GroundOnly;
        const auto rGround = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, groundOnlyOpts);
        pp::require(nearFloat(rGround.spawns.at(0u).y, rGround.spawns.at(0u).groundY),
                    "GroundOnly policy must keep flyer on groundY");
    }

    // 4. MissionRankGate & SpeciesAliasPolicy & HerdOrderPolicy.
    {
        // Mission31 species: Quetzalcoatlus(31), Gastonia(11), Utahraptor(13), TRex(43).
        // With hunterMissionRank=13, only Gastonia and Utahraptor spawn (no invented placements).
        pp::HuntSpawnOptions rankOpts{};
        rankOpts.unlockPolicy = pp::HuntUnlockPolicy::MissionRankGate;
        rankOpts.hunterMissionRank = 13;
        const auto rRank = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x999u, rankOpts);
        pp::require(rRank.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Gastonia, pp::DinosaurSpecies::Utahraptor}),
                    "MissionRankGate rank=13 must allow only Gastonia and Utahraptor");
        pp::require(rRank.diagnostics.size() >= 2u, "skipped locked species must emit diagnostics");

        // Mission27 needIndex=2: "Iguanadon" skipped under StockExactUnlockCheck, spawned under NormalizeKnownAliases.
        pp::HuntSpawnOptions m27StockOpts{};
        m27StockOpts.needIndex = 2;
        m27StockOpts.speciesAliasPolicy = pp::HuntSpeciesAliasPolicy::StockExactUnlockCheck;
        const auto rM27Stock = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission27", 0x2727u, m27StockOpts);
        pp::require(rM27Stock.herds.size() == 3u && !rM27Stock.diagnostics.empty(),
                    "Mission27 StockExactUnlockCheck must skip 'Iguanadon' with diagnostic");

        pp::HuntSpawnOptions m27NormOpts = m27StockOpts;
        m27NormOpts.speciesAliasPolicy = pp::HuntSpeciesAliasPolicy::NormalizeKnownAliases;
        const auto rM27Norm = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission27", 0x2727u, m27NormOpts);
        pp::require(rM27Norm.herds.size() == 4u &&
                        rM27Norm.herds[0].species == pp::DinosaurSpecies::Iguanodon,
                    "Mission27 NormalizeKnownAliases must spawn Iguanodon");

        // SortBySizeDescendingInterleave: leader has max size in its sex bucket.
        pp::HuntSpawnOptions sortOpts{};
        sortOpts.herdOrderPolicy = pp::HuntHerdOrderPolicy::SortBySizeDescendingInterleave;
        const auto rSorted = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x5555u, sortOpts);
        for (const auto& herd : rSorted.herds) {
            float leaderSize = -1.0f;
            pp::DinosaurSex leaderSex = pp::DinosaurSex::Male;
            for (const auto& s : rSorted.spawns) {
                if (s.herdIndex != herd.herdIndex) continue;
                if (s.isLeader) {
                    leaderSize = s.interpolatedSize;
                    leaderSex = s.sex;
                } else if (s.sex == leaderSex) {
                    pp::require(leaderSize >= s.interpolatedSize - 1e-6f,
                                "SortBySizeDescendingInterleave leader must be largest of its sex");
                }
            }
        }
    }

    // 5. Negative error handling: empty/unknown mission, bad hour override, missing needIndex.
    expectThrowsRuntime([&] {
        (void)pp::spawnHuntDinosaurs(missions, dinos, map, "", 1u);
    }, "empty missionName must throw");
    expectThrowsRuntime([&] {
        (void)pp::spawnHuntDinosaurs(missions, dinos, map, "Mission99", 1u);
    }, "unknown missionName must throw");
    expectThrowsRuntime([&] {
        pp::HuntSpawnOptions bad{};
        bad.timeOfDayHourOverride = 24;
        (void)pp::spawnHuntDinosaurs(missions, dinos, map, "Mission11", 1u, bad);
    }, "hour override 24 must throw");
    expectThrowsRuntime([&] {
        (void)pp::spawnHuntDinosaurs(missions, dinos, map, "Mission27", 1u);
    }, "Mission27 without needIndex must throw");
}

// ---------------------------------------------------------------------------
// Synthetic Test 5: Per-Group Skin & Visibility Overrides (placed_models.hpp)
// ---------------------------------------------------------------------------

void testSyntheticPerGroupSkinAndVisibilityOverrides() {
    TempDirGuard tmp("group_skins");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "textures";

    // Build a 4-group synthetic animal SSM:
    //   G0: "Body" (flags0=0x02, 1 tri, skins [0]"male"->syn_m_body.stx, [1]"female"->syn_f_body.stx)
    //   G1: "Teeth & Claws" (flags0=0x02, 1 tri, skins [0]"male"->syn_m_claws.stx)
    //   G2: "Normal" (flags0=0x08, 2 tris, 0 skins -> anchor hidden by SsmVisibleFlagAndFrame0GroupBytes)
    //   G3: "empty_frill" (flags0=0x02, 0 tris, 1 skin -> syn_m_frill.stx must never be queued)
    SyntheticSsmSpec ssm{};
    ssm.vertices = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f},
        {-0.05f, 0.0f, 0.0f}, {0.05f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.05f, -1.0f, 0.0f},
    };
    ssm.tris = {
        {{0u, 1u, 2u}, 0u},
        {{3u, 4u, 5u}, 1u},
        {{6u, 7u, 8u}, 2u},
        {{7u, 9u, 8u}, 2u},
    };
    ssm.materials = {
        "file;syn_m_body.stx",
        "file;syn_f_body.stx",
        "file;syn_m_claws.stx",
        "file;syn_m_frill.stx",
    };
    ssm.groups = {
        {0x02u, 0u, "Body", 1u, {{0u, "male"}, {1u, "female"}}},
        {0x02u, 0u, "Teeth & Claws", 1u, {{2u, "male"}}},
        {0x08u, 0u, "Normal", 1u, {}},
        {0x02u, 0u, "empty_frill", 1u, {{3u, "male"}}},
    };

    const std::vector<char> ssmBytes = buildSyntheticSsm(ssm);
    writeBinaryFile(modelDir / "syn_dino.ssm", ssmBytes);

    // Write STX files (opaque body, alpha-test/blend claws, additive no-fog holo, unused frill).
    writeBinaryFile(stxDir / "syn_m_body.stx", buildSyntheticStex4x4("888"));
    writeBinaryFile(stxDir / "syn_f_body.stx", buildSyntheticStex4x4("888"));
    writeBinaryFile(stxDir / "syn_m_claws.stx", buildSyntheticStex4x4("8888", {
        {"TXT-RSAlphaTest", "Yes"}, {"TXT-RSAlphaFunc", "Greater"}, {"TXT-RSAlphaRef", "128"},
    }, 200u));
    writeBinaryFile(stxDir / "syn_f_claws.stx", buildSyntheticStex4x4("8888", {
        {"TXT-RSAlphaBlend", "Yes"}, {"TXT-RSAlphaTest", "Yes"},
        {"TXT-RSAlphaFunc", "Greater"}, {"TXT-RSAlphaRef", "128"},
        {"TXT-RSZWrite", "No"}, {"TXT-RSCull", "None"},
    }, 200u));
    writeBinaryFile(stxDir / "syn_h_body.stx", buildSyntheticStex4x4("888", {
        {"TXT-RSAlphaBlend", "Yes"}, {"TXT-RSSrcBlend", "One"}, {"TXT-RSDstBlend", "One"},
        {"TXT-RSZWrite", "No"}, {"TXT-RSFog", "No"},
    }));
    writeBinaryFile(stxDir / "syn_m_frill.stx", buildSyntheticStex4x4("888"));

    // Build synthetic Catalog mapping kind-22 animal + kind-24 female/holo textures.
    SyntheticCatalogBuilder catB;
    catB.begin(4u);
    catB.emitKind22("ModelFiles", "Animals", "", {{"Troodon", "models\\animals\\syn_dino.ssm"}});
    catB.emitKind24("FemaleDinos", "syn_f_body", "models\\animals", {"models\\animals\\syn_f_body.stx"});
    catB.emitKind24("FemaleDinos", "syn_f_claws", "models\\animals", {"models\\animals\\syn_f_claws.stx"});
    catB.emitKind24("HologramDinos", "syn_h_body", "models\\animals", {"models\\animals\\syn_h_body.stx"});
    const pp::Catalog catalog = catB.finish();

    const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    // 1. Direct findSsmGroupByName case-insensitive checks (00517840).
    {
        pp::Reader mr(ssmBytes);
        const pp::Model parsed(mr);
        pp::require(pp::findSsmGroupByName(parsed, "body") == 0u &&
                        pp::findSsmGroupByName(parsed, "BODY") == 0u &&
                        pp::findSsmGroupByName(parsed, "teeth & claws") == 1u &&
                        pp::findSsmGroupByName(parsed, "normal") == 2u &&
                        !pp::findSsmGroupByName(parsed, "none").has_value() &&
                        !pp::findSsmGroupByName(parsed, "").has_value() &&
                        !pp::findSsmGroupByName(parsed, "missing").has_value(),
                    "findSsmGroupByName case-insensitive matching failed");
    }

    pp::PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.missingMaterial = pp::MissingMaterialPolicy::Skip;

    // 2. Male default placement: Normal hidden, empty_frill skipped without queuing syn_m_frill.stx.
    {
        pp::PlacedModelSpec male{};
        male.model = "Troodon"; // resolves via CatalogModelIndex ModelFiles-Animals--22-0!
        male.kind = "dinosaur";
        male.scale = 1.1f;

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{male}, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(scene.stats.assembledPlacements == 1u &&
                        scene.instances.size() == 1u &&
                        scene.instances[0].status == pp::PlacedModelStatus::Assembled &&
                        scene.instances[0].emittedBatches == 2u &&
                        scene.instances[0].hiddenGroups == 1u &&
                        scene.instances[0].explicitGroupSkinOverridesApplied == 0u,
                    "synthetic male assembly invariants");
        std::map<std::uint32_t, std::string> texByGroup;
        for (const auto& pmb : scene.batches) {
            texByGroup[pmb.batch.materialGroup] = toLowerAscii(pmb.batch.texture.name);
        }
        pp::require(texByGroup[0u] == "syn_m_body.stx" && texByGroup[1u] == "syn_m_claws.stx",
                    "male default group textures mismatch");
        for (const auto& req : scene.textureRequests) {
            pp::require(toLowerAscii(req.label) != "syn_m_frill.stx",
                        "empty 0-face group texture must not be queued");
        }
    }

    // 3. Female per-group kind-24 overrides (case-insensitive group + alpha DrawState).
    {
        pp::PlacedModelSpec female{};
        female.model = "models\\animals\\syn_dino.ssm";
        female.kind = "dinosaur";
        female.scale = 1.1f;
        female.groupSkinOverrides = {
            {"body", "FemaleDinos-syn_f_body--24-0"},
            {"Teeth & Claws", "FemaleDinos-syn_f_claws--24-0"},
        };

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{female}, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(scene.instances.size() == 1u &&
                        scene.instances[0].status == pp::PlacedModelStatus::Assembled &&
                        scene.instances[0].emittedBatches == 2u &&
                        scene.instances[0].explicitGroupSkinOverridesApplied == 2u &&
                        scene.instances[0].explicitGroupSkinOverridesMissedGroup == 0u &&
                        scene.instances[0].explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                        scene.stats.explicitGroupSkinOverridesApplied == 2u,
                    "female per-group kind-24 override stats mismatch");
        std::map<std::uint32_t, const pp::PlacedModelBatch*> batchByGroup;
        for (const auto& pmb : scene.batches) {
            batchByGroup[pmb.batch.materialGroup] = &pmb;
        }
        pp::require(toLowerAscii(batchByGroup[0u]->batch.texture.name) == "syn_f_body.stx" &&
                        batchByGroup[0u]->pass == pp::ModelRenderPass::Opaque,
                    "female G0 Body must bind syn_f_body.stx opaque");
        pp::require(toLowerAscii(batchByGroup[1u]->batch.texture.name) == "syn_f_claws.stx" &&
                        batchByGroup[1u]->batch.state.alpha == pp::AlphaMode::AlphaTestAndBlend &&
                        batchByGroup[1u]->batch.state.depth == pp::DepthMode::ReadOnly,
                    "female G1 Teeth & Claws must bind syn_f_claws.stx with STEX alpha/depth state");
        // Superseded male default textures must NOT be queued when overridden.
        for (const auto& req : scene.textureRequests) {
            pp::require(toLowerAscii(req.label) != "syn_m_body.stx" &&
                            toLowerAscii(req.label) != "syn_m_claws.stx",
                        "overridden default textures must not be queued");
        }
    }

    // 4. Last-valid-wins + failed lookup fallback + missed/empty group + "none" ignored.
    {
        pp::PlacedModelSpec spec{};
        spec.model = "syn_dino.ssm";
        spec.kind = "dinosaur";
        spec.groupSkinOverrides = {
            {"none", "FemaleDinos-syn_f_body--24-0"},         // ignored
            {"body", "none"},                                 // ignored
            {"body", "HologramDinos-syn_h_body--24-0"},       // superseded by next valid
            {"BODY", "FemaleDinos-syn_f_body--24-0"},         // wins!
            {"body", "FemaleDinos-does_not_exist--24-0"},     // unresolved -> falls back to previous valid
            {"frills_missing", "FemaleDinos-syn_f_body--24-0"}, // missed group
            {"empty_frill", "FemaleDinos-syn_f_body--24-0"},  // hidden/empty group
        };

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts, &catalog);
        const auto& rep = scene.instances.at(0u);
        pp::require(rep.explicitGroupSkinOverridesApplied == 1u &&
                        rep.explicitGroupSkinOverridesMissedGroup == 1u &&
                        rep.explicitGroupSkinOverridesUnresolvedTexture == 1u &&
                        rep.explicitGroupSkinOverridesHiddenOrEmptyGroup == 1u,
                    "last-valid-wins and diagnostic counters mismatch");
        std::map<std::uint32_t, std::string> texByGroup;
        for (const auto& pmb : scene.batches) {
            texByGroup[pmb.batch.materialGroup] = toLowerAscii(pmb.batch.texture.name);
        }
        pp::require(texByGroup[0u] == "syn_f_body.stx" && texByGroup[1u] == "syn_m_claws.stx",
                    "G0 must select last valid override syn_f_body.stx and G1 keep default");
        for (const auto& req : scene.textureRequests) {
            pp::require(toLowerAscii(req.label) != "syn_h_body.stx",
                        "superseded earlier override syn_h_body.stx must not be queued");
        }
    }

    // 5. Embedded group skin label fallback ("female") & per-group visibility override.
    {
        pp::PlacedModelSpec spec{};
        spec.model = "syn_dino.ssm";
        spec.kind = "dinosaur";
        spec.groupSkinOverrides = {{"body", "female"}};
        spec.groupVisibilityOverrides = {
            {"Teeth & Claws", false},
            {"nonexistent_vis_group", false},
        };

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts, nullptr);
        const auto& rep = scene.instances.at(0u);
        pp::require(rep.emittedBatches == 1u &&
                        rep.explicitGroupSkinOverridesApplied == 1u &&
                        rep.explicitGroupSkinOverridesEmbeddedMatched == 1u &&
                        rep.groupVisibilityOverridesApplied == 1u &&
                        rep.groupVisibilityOverridesMissedGroup == 1u &&
                        rep.hiddenGroups == 2u,
                    "embedded group skin fallback + visibility toggle mismatch");
        pp::require(scene.batches.size() == 1u &&
                        scene.batches[0].batch.materialGroup == 0u &&
                        toLowerAscii(scene.batches[0].batch.texture.name) == "syn_f_body.stx",
                    "embedded female skin label must resolve G0 to syn_f_body.stx");
    }
}

// ---------------------------------------------------------------------------
// Synthetic Test 6: Frills Non-Aliasing & Missed Binding Accounting
// ---------------------------------------------------------------------------

void testSyntheticFrillsMismatchAndMissedBindingAccounting() {
    TempDirGuard tmp("frills_missed_accounting");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "textures";

    // 1. Modelled directly on stock styrachosaurus.SSM (groups {"body", "Normal", "frills_alpha"})
    //    and Dinosaurs.sss Styracosaurus (SkinGroup00="body"->sty_f, SkinGroup01="frills"->sty_f,
    //    SkinGroup02="frills_alpha"->sty_f_a): verify strict _stricmp (00517840) never invents a
    //    "frills" -> "frills_alpha" or "body" alias, both visible groups bind female skins, and
    //    summarizePlacedModelMissedBindings surfaces the missed explicit group binding.
    SyntheticSsmSpec sty{};
    sty.vertices = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        {-0.05f, 0.0f, 0.0f}, {0.05f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.05f, -1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f},
    };
    sty.tris = {
        {{0u, 1u, 2u}, 0u}, // body
        {{3u, 4u, 5u}, 1u}, // Normal anchor tri 0
        {{4u, 6u, 5u}, 1u}, // Normal anchor tri 1
        {{7u, 8u, 9u}, 2u}, // frills_alpha
    };
    sty.materials = {
        "file;syn_sty_m.stx",
        "file;syn_sty_m_a.stx",
    };
    sty.groups = {
        {0xB2u, 0u, "body", 1u, {{0u, "male"}}},
        {0x08u, 0u, "Normal", 1u, {}},
        {0x02u, 0u, "frills_alpha", 1u, {{1u, "male"}}},
    };
    const std::vector<char> styBytes = buildSyntheticSsm(sty);
    writeBinaryFile(modelDir / "syn_styrachosaurus.ssm", styBytes);

    // Second synthetic SSM with an unbound visible group, a bound visible group (externalized stub),
    // a hidden Normal group, and a 0-face empty group (like lambeosaurus.SSM G3 'frill').
    SyntheticSsmSpec mixed{};
    mixed.vertices = sty.vertices;
    mixed.tris = {
        {{0u, 1u, 2u}, 0u}, // bound_body (externalized 4x4 stub)
        {{7u, 8u, 9u}, 1u}, // unbound_crest (missing STX -> skippedUnboundGroups=1)
        {{3u, 4u, 5u}, 2u}, // Normal
        {{4u, 6u, 5u}, 2u}, // Normal
    };
    mixed.materials = {
        "file;syn_stub_body.stx",
        "file;syn_missing_crest.stx",
    };
    mixed.groups = {
        {0x02u, 0u, "bound_body", 1u, {{0u, "male"}}},
        {0x02u, 0u, "unbound_crest", 1u, {{1u, "male"}}},
        {0x08u, 0u, "Normal", 1u, {}},
        {0x02u, 0u, "empty_frill", 1u, {{0u, "male"}}},
    };
    writeBinaryFile(modelDir / "syn_mixed_misses.ssm", buildSyntheticSsm(mixed));

    writeBinaryFile(stxDir / "syn_sty_m.stx", buildSyntheticStex4x4("888"));
    writeBinaryFile(stxDir / "syn_sty_f.stx", buildSyntheticStex4x4("888"));
    writeBinaryFile(stxDir / "syn_sty_m_a.stx", buildSyntheticStex4x4("8888", {
        {"TXT-RSAlphaTest", "Yes"}, {"TXT-RSAlphaFunc", "Greater"}, {"TXT-RSAlphaRef", "128"},
    }, 200u));
    writeBinaryFile(stxDir / "syn_sty_f_a.stx", buildSyntheticStex4x4("8888", {
        {"TXT-RSAlphaTest", "Yes"}, {"TXT-RSAlphaFunc", "Greater"}, {"TXT-RSAlphaRef", "128"},
    }, 200u));
    writeBinaryFile(stxDir / "syn_stub_body.stx", buildSyntheticStex4x4("888", {
        {"Externalized", "Yes"},
    }));

    SyntheticCatalogBuilder catB;
    catB.begin(2u);
    catB.emitKind24("FemaleDinos", "syn_sty_f", "models\\animals", {"models\\animals\\syn_sty_f.stx"});
    catB.emitKind24("FemaleDinos", "syn_sty_f_a", "models\\animals", {"models\\animals\\syn_sty_f_a.stx"});
    const pp::Catalog catalog = catB.finish();

    const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    // Direct SSMInst::FindGroupByName (00517840) strict _stricmp non-aliasing check.
    {
        pp::Reader mr(styBytes);
        const pp::Model parsed(mr);
        pp::require(pp::findSsmGroupByName(parsed, "body") == 0u &&
                        pp::findSsmGroupByName(parsed, "Normal") == 1u &&
                        pp::findSsmGroupByName(parsed, "frills_alpha") == 2u &&
                        !pp::findSsmGroupByName(parsed, "frills").has_value() &&
                        !pp::findSsmGroupByName(parsed, "frill").has_value(),
                    "findSsmGroupByName must not invent aliases for absent 'frills' group");
    }

    pp::PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.missingMaterial = pp::MissingMaterialPolicy::Skip;

    // 1a. Female Styracosaurus pattern: 'frills' misses cleanly without clobbering 'frills_alpha'.
    {
        pp::PlacedModelSpec femaleSty{};
        femaleSty.model = "syn_styrachosaurus.ssm";
        femaleSty.kind = "dinosaur";
        femaleSty.groupSkinOverrides = {
            {"body", "FemaleDinos-syn_sty_f--24-0"},
            {"frills", "FemaleDinos-syn_sty_f--24-0"},        // stock authoring miss (opaque!)
            {"frills_alpha", "FemaleDinos-syn_sty_f_a--24-0"}, // distinct alpha frill group
        };

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{femaleSty}, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(scene.instances.size() == 1u &&
                        scene.instances[0].status == pp::PlacedModelStatus::Assembled &&
                        scene.instances[0].emittedBatches == 2u &&
                        scene.instances[0].skippedUnboundGroups == 0u &&
                        scene.instances[0].explicitGroupSkinOverridesApplied == 2u &&
                        scene.instances[0].explicitGroupSkinOverridesMissedGroup == 1u &&
                        scene.instances[0].explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                        scene.instances[0].explicitGroupSkinOverridesHiddenOrEmptyGroup == 0u,
                    "synthetic Styracosaurus female instance counts mismatch");
        pp::require(scene.stats.skippedUnboundGroups == 0u &&
                        scene.stats.explicitGroupSkinOverridesApplied == 2u &&
                        scene.stats.explicitGroupSkinOverridesEmbeddedMatched == 0u &&
                        scene.stats.explicitGroupSkinOverridesMissedGroup == 1u &&
                        scene.stats.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                        scene.stats.explicitGroupSkinOverridesHiddenOrEmptyGroup == 0u,
                    "synthetic Styracosaurus aggregate stats mismatch");

        std::map<std::uint32_t, std::string> texByGroup;
        for (const auto& pmb : scene.batches) {
            texByGroup[pmb.batch.materialGroup] = toLowerAscii(pmb.batch.texture.name);
        }
        pp::require(texByGroup[0u] == "syn_sty_f.stx" && texByGroup[2u] == "syn_sty_f_a.stx",
                    "Styracosaurus female body/frills_alpha must bind distinct opaque/alpha female skins");

        const pp::PlacedModelMissedBindingsSummary missed =
            pp::summarizePlacedModelMissedBindings(scene);
        pp::require(missed.missedModelPlacements == 0u &&
                        missed.skippedZeroBatchInstances == 0u &&
                        missed.skippedUnboundGroups == 0u &&
                        missed.explicitSkinOverridesMissedGroup == 1u &&
                        missed.explicitSkinOverridesUnresolvedTexture == 0u &&
                        missed.explicitSkinOverridesHiddenOrEmptyGroup == 0u &&
                        missed.missedExplicitSkinBindings == 1u &&
                        missed.missedSkinGroups == 1u &&
                        missed.externalSkinStubFallbacks == 0u,
                    "summarizePlacedModelMissedBindings must propagate explicit missed_group");

        const pp::PlacedModelScene merged = pp::mergeStaticPlacedModelBatches(scene);
        const pp::PlacedModelMissedBindingsSummary mergedMissed =
            pp::summarizePlacedModelMissedBindings(merged);
        pp::require(mergedMissed.skippedUnboundGroups == missed.skippedUnboundGroups &&
                        mergedMissed.explicitSkinOverridesMissedGroup == missed.explicitSkinOverridesMissedGroup &&
                        mergedMissed.missedExplicitSkinBindings == missed.missedExplicitSkinBindings &&
                        mergedMissed.missedSkinGroups == missed.missedSkinGroups,
                    "mergeStaticPlacedModelBatches must preserve missed binding accounting");
    }

    // 1b. Combined accounting: skippedUnboundGroups + missedGroup + unresolvedTexture +
    //     hiddenOrEmpty (excluded from misses) + 4x4 externalized stub fallback + external counts.
    {
        pp::PlacedModelSpec spec{};
        spec.model = "syn_mixed_misses.ssm";
        spec.kind = "dinosaur";
        spec.groupSkinOverrides = {
            {"frills", "FemaleDinos-syn_sty_f--24-0"},               // missed group (+1)
            {"bound_body", "FemaleDinos-does_not_exist--24-0"},      // unresolved tex (+1), falls back to stub
            {"empty_frill", "FemaleDinos-syn_sty_f--24-0"},          // hidden/empty (+1, NOT a miss)
        };

        // Without externalImages root -> externalImageNoRootRequests == 1.
        const pp::PlacedModelScene noRootScene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(noRootScene.instances.size() == 1u &&
                        noRootScene.instances[0].skippedUnboundGroups == 1u &&
                        noRootScene.stats.skippedUnboundGroups == 1u &&
                        noRootScene.stats.explicitGroupSkinOverridesMissedGroup == 1u &&
                        noRootScene.stats.explicitGroupSkinOverridesUnresolvedTexture == 1u &&
                        noRootScene.stats.explicitGroupSkinOverridesHiddenOrEmptyGroup == 1u &&
                        noRootScene.stats.externalImageNoRootRequests == 1u,
                    "mixed-miss assembly stats without external image root mismatch");
        const pp::PlacedModelMissedBindingsSummary noRootSummary =
            pp::summarizePlacedModelMissedBindings(noRootScene, 2u, 1u, 3u, 4u);
        pp::require(noRootSummary.missedModelPlacements == 2u &&
                        noRootSummary.skippedUnboundGroups == 1u &&
                        noRootSummary.explicitSkinOverridesMissedGroup == 1u &&
                        noRootSummary.explicitSkinOverridesUnresolvedTexture == 1u &&
                        noRootSummary.explicitSkinOverridesHiddenOrEmptyGroup == 1u &&
                        noRootSummary.missedExplicitSkinBindings == 2u &&
                        noRootSummary.missedSkinGroups == 3u &&
                        noRootSummary.externalSkinStubFallbacks == 5u && // 1 no_root + 4 decode fallbacks
                        noRootSummary.failedGpuSkinUploads == 1u &&
                        noRootSummary.skippedMissingSrvBatches == 3u,
                    "combined summarizePlacedModelMissedBindings totals mismatch");

        // With empty ExternalImageCorpus -> externalImageMissingRgbRequests == 1.
        pp::ExternalImageCorpus emptyImages{};
        pp::PlacedModelAssemblyOptions extOpts = opts;
        extOpts.externalImages = &emptyImages;
        const pp::PlacedModelScene missingRgbScene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, extOpts, &catalog);
        pp::require(missingRgbScene.stats.externalImageMissingRgbRequests == 1u &&
                        missingRgbScene.stats.externalImageNoRootRequests == 0u,
                    "empty external image corpus must record missing_rgb stub fallback");
        const pp::PlacedModelMissedBindingsSummary missingRgbSummary =
            pp::summarizePlacedModelMissedBindings(missingRgbScene);
        pp::require(missingRgbSummary.externalSkinStubFallbacks == 1u &&
                        missingRgbSummary.missedSkinGroups == 3u &&
                        missingRgbSummary.missedExplicitSkinBindings == 2u &&
                        missingRgbSummary.skippedUnboundGroups == 1u,
                    "summarizePlacedModelMissedBindings must surface missing_rgb external stub fallback");
    }
}

void testSyntheticFrame0TransformBoundsNormalsAndVisibility() {
    TempDirGuard tmp("frame0_normal_winding");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "textures";

    // Horizontal top face (CW in D3D LH after ZUpToYUpRemap120NegYZX -> outward +Y normal)
    // plus a canonical 2-triangle "Normal" anchor group (flags0=0x08 -> hidden).
    SyntheticSsmSpec remapSsm{};
    remapSsm.vertices = {
        {0.0f, 0.0f, 2.0f},   // 0 -> (0, 2, 0)
        {1.0f, 0.0f, 2.0f},   // 1 -> (0, 2, 1)
        {0.0f, -1.0f, 2.0f},  // 2 -> (1, 2, 0)
        {0.0f, -0.05f, 0.0f}, // 3 -> (0.05, 0, 0) wing0
        {0.0f, 0.0f, 0.0f},   // 4 -> (0, 0, 0) tail
        {1.0f, 0.0f, 0.0f},   // 5 -> (0, 0, 1) tip
        {0.0f, 0.05f, 0.0f},  // 6 -> (-0.05, 0, 0) wing1
    };
    remapSsm.tris = {
        {{0u, 1u, 2u}, 0u}, // top (+Y outward CW)
        {{4u, 5u, 3u}, 1u}, // Normal anchor tri 0 (+Y)
        {{4u, 6u, 5u}, 1u}, // Normal anchor tri 1
    };
    remapSsm.materials = {
        "file;syn_cull_ccw.stx",
        "file;syn_cull_cw.stx",
    };
    remapSsm.groups = {
        {0x02u, 0u, "top", 1u, {{0u, "ccw"}, {1u, "cw"}}},
        {0x08u, 0u, "Normal", 1u, {}},
    };
    const std::vector<char> remapBytes = buildSyntheticSsm(remapSsm);
    writeBinaryFile(modelDir / "syn_remap_tri.ssm", remapBytes);

    // Horizontal face whose ZUpToYUpSwapYZ image is CCW (frontCounterClockwise flipped true).
    SyntheticSsmSpec swapSsm{};
    swapSsm.vertices = {
        {0.0f, 0.0f, 2.0f},  // 0 -> (0, 2, 0)
        {0.0f, -1.0f, 2.0f}, // 1 -> (0, 2, -1)
        {1.0f, 0.0f, 2.0f},  // 2 -> (1, 2, 0)
    };
    swapSsm.tris = {
        {{0u, 1u, 2u}, 0u},
    };
    swapSsm.materials = {
        "file;syn_cull_ccw.stx",
    };
    swapSsm.groups = {
        {0x02u, 0u, "top", 1u, {{0u, "ccw"}}},
    };
    writeBinaryFile(modelDir / "syn_swap_tri.ssm", buildSyntheticSsm(swapSsm));

    writeBinaryFile(stxDir / "syn_cull_ccw.stx", buildSyntheticStex4x4("888", {
        {"TXT-RSCull", "CCW"}, {"TXT-Light", "Yes"},
    }));
    writeBinaryFile(stxDir / "syn_cull_cw.stx", buildSyntheticStex4x4("888", {
        {"TXT-RSCull", "CW"}, {"TXT-Light", "Yes"},
    }));

    // 1. Frame-0 anchor extraction, oriented bounds, and world transform invariants.
    {
        pp::Reader mr(remapBytes);
        const pp::Model parsed(mr);
        const auto anchor = pp::extractFrame0NormalAnchor(
            parsed, pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX);
        pp::require(anchor.has_value() && anchor->valid && anchor->groupIndex == 1u &&
                        nearFloat(anchor->origin.x, 0.0f) && nearFloat(anchor->origin.y, 0.0f) &&
                        nearFloat(anchor->origin.z, 0.0f) &&
                        nearFloat(anchor->right.x, 1.0f) && nearFloat(anchor->up.y, 1.0f) &&
                        nearFloat(anchor->forward.z, 1.0f) && nearFloat(anchor->length, 1.0f),
                    "frame-0 Normal anchor basis mismatch");

        const pp::Bounds bounds = pp::computeFrame0OrientedBounds(
            parsed, pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX, &(*anchor));
        pp::require(nearFloat(bounds.min.x, -0.05f) && nearFloat(bounds.max.x, 1.0f) &&
                        nearFloat(bounds.min.y, 0.0f) && nearFloat(bounds.max.y, 2.0f) &&
                        nearFloat(bounds.min.z, 0.0f) && nearFloat(bounds.max.z, 1.0f),
                    "frame-0 oriented bounds mismatch");

        pp::PlacedModelSpec spec{};
        spec.model = "syn_remap_tri.ssm";
        spec.x = 10.0f;
        spec.y = 20.0f;
        spec.z = 30.0f;
        spec.scale = 2.0f;
        pp::ModelTransformOptions xform{};
        xform.axisConvention = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        xform.applyNormalAnchorTransform = true;
        const pp::Matrix world = pp::makePlacementWorldMatrix(spec, xform, &bounds, &(*anchor));
        const pp::Point wpTop = pp::transformPoint(remapSsm.vertices[0], world);
        const pp::Point wpTail = pp::transformPoint(remapSsm.vertices[4], world);
        const pp::Point wpTip = pp::transformPoint(remapSsm.vertices[5], world);
        pp::require(nearFloat(wpTop.x, 10.0f) && nearFloat(wpTop.y, 24.0f) && nearFloat(wpTop.z, 30.0f) &&
                        nearFloat(wpTail.x, 10.0f) && nearFloat(wpTail.y, 20.0f) && nearFloat(wpTail.z, 30.0f) &&
                        nearFloat(wpTip.x, 10.0f) && nearFloat(wpTip.y, 20.0f) && nearFloat(wpTip.z, 32.0f),
                    "frame-0 placement world matrix transform mismatch");
    }

    const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    const std::array<float, 3> diffuseRgb{1.0f, 1.0f, 1.0f};
    const std::array<float, 3> ambientRgb{0.2f, 0.2f, 0.2f};
    constexpr float kDiffuseWeight = 0.8f;

    // 2. ZUpToYUpRemap120NegYZX (det < 0, frontCounterClockwise=false) + CullMode::Back:
    //    outward normal must point +Y (lit by sun above, shaded dark by sun below).
    {
        pp::PlacedModelAssemblyOptions opts{};
        opts.defaultState.vertexColor = pp::VertexColorMode::ModulateRgb;
        opts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        opts.transform.applyNormalAnchorTransform = true;
        opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.missingMaterial = pp::MissingMaterialPolicy::Reject;

        pp::PlacedModelSpec spec{};
        spec.model = "syn_remap_tri.ssm";
        spec.skin = "ccw";

        pp::PlacedModelScene litAbove = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts);
        pp::require(litAbove.batches.size() == 1u &&
                        litAbove.instances.size() == 1u &&
                        litAbove.instances[0].hiddenGroups == 1u &&
                        litAbove.instances[0].appliedNormalAnchor &&
                        litAbove.batches[0].batch.state.cull == pp::CullMode::Back &&
                        !litAbove.batches[0].batch.state.frontCounterClockwise,
                    "remap CCW cull assembly invariants");

        pp::PlacedModelScene litBelow = litAbove;
        pp::shadePlacedModelScene(litAbove, pp::Point{0.0f, 1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        pp::shadePlacedModelScene(litBelow, pp::Point{0.0f, -1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        for (std::size_t i = 0u; i < litAbove.batches[0].batch.vertices.size(); ++i) {
            pp::require(litAbove.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{255u, 255u, 255u},
                        "remap CullMode::Back +Y face must be fully lit by overhead sun");
            pp::require(litBelow.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{51u, 51u, 51u},
                        "remap CullMode::Back +Y face must stay ambient-only under sun below");
        }
    }

    // 3. ZUpToYUpRemap120NegYZX + CullMode::Front (TXT-RSCull="CW"): visible face is CCW (-Y).
    {
        pp::PlacedModelAssemblyOptions opts{};
        opts.defaultState.vertexColor = pp::VertexColorMode::ModulateRgb;
        opts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        opts.transform.applyNormalAnchorTransform = true;
        opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.missingMaterial = pp::MissingMaterialPolicy::Reject;

        pp::PlacedModelSpec spec{};
        spec.model = "syn_remap_tri.ssm";
        spec.skin = "cw";

        pp::PlacedModelScene litAbove = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts);
        pp::require(litAbove.batches.size() == 1u &&
                        litAbove.batches[0].batch.state.cull == pp::CullMode::Front &&
                        !litAbove.batches[0].batch.state.frontCounterClockwise,
                    "remap CW cull assembly invariants");

        pp::PlacedModelScene litBelow = litAbove;
        pp::shadePlacedModelScene(litAbove, pp::Point{0.0f, 1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        pp::shadePlacedModelScene(litBelow, pp::Point{0.0f, -1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        for (std::size_t i = 0u; i < litAbove.batches[0].batch.vertices.size(); ++i) {
            pp::require(litAbove.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{43u, 43u, 43u},
                        "remap CullMode::Front visible -Y face must stay dark under overhead sun");
            pp::require(litBelow.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{247u, 247u, 247u},
                        "remap CullMode::Front visible -Y face must be lit by sun below");
        }
    }

    // 4. ZUpToYUpSwapYZ (frontCounterClockwise=true) + CullMode::Back: preserved both before
    //    and after mergeStaticPlacedModelBatches (where batch.world resets to identity).
    {
        pp::PlacedModelAssemblyOptions opts{};
        opts.defaultState.vertexColor = pp::VertexColorMode::ModulateRgb;
        opts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpSwapYZ;
        opts.transform.applyNormalAnchorTransform = false;
        opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.missingMaterial = pp::MissingMaterialPolicy::Reject;

        pp::PlacedModelSpec spec{};
        spec.model = "syn_swap_tri.ssm";
        spec.skin = "ccw";

        pp::PlacedModelScene direct = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{spec}, modelCorpus, stxCorpus, opts);
        pp::require(direct.batches.size() == 1u &&
                        direct.batches[0].batch.state.cull == pp::CullMode::Back &&
                        direct.batches[0].batch.state.frontCounterClockwise,
                    "swapYZ CCW cull must flip frontCounterClockwise=true");

        pp::PlacedModelScene merged = pp::mergeStaticPlacedModelBatches(direct);
        pp::shadePlacedModelScene(direct, pp::Point{0.0f, 1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        pp::shadePlacedModelScene(merged, pp::Point{0.0f, 1.0f, 0.0f}, diffuseRgb, ambientRgb, kDiffuseWeight);
        for (std::size_t i = 0u; i < direct.batches[0].batch.vertices.size(); ++i) {
            pp::require(direct.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{255u, 255u, 255u},
                        "swapYZ frontCounterClockwise=true +Y face must be lit by overhead sun");
            pp::require(merged.batches[0].batch.vertices[i].color == std::array<std::uint8_t, 3>{255u, 255u, 255u},
                        "merged swapYZ batch must preserve normal orientation when world=identity");
        }
    }
}

// ---------------------------------------------------------------------------
// Synthetic Test 8: Stock 0044DF01 Slot-0 Ground Policy (StockSlotZeroHighest)
// ---------------------------------------------------------------------------

void testSyntheticStockSlotZeroHighestGroundPolicy() {
    // 1. Legacy HuntSpawnOptions default must remain TerrainCode07Highest unchanged.
    const pp::HuntSpawnOptions defaultOpts{};
    pp::require(defaultOpts.groundSurfacePolicy == pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
                "legacy default HuntSpawnOptions::groundSurfacePolicy must remain TerrainCode07Highest");

    // 2. Deep-pond Mission21-like stack: 0x07 (79.5) < 0x26 (83.7) < 0x43 water (85.355) < 0x01 (90.0),
    //    plus an out-of-ceiling 0x26 (1001.0) above kHuntDefaultGroundQueryCeilingY.
    {
        const std::vector<SyntheticSurfaceLayer> deepPondLayers{
            {0x07u, 79.5f},
            {0x26u, 83.7f},
            {0x43u, 85.355f},
            {0x01u, 90.0f},
            {0x26u, 1001.0f},
        };
        const auto zoneBytes =
            buildSyntheticZone(10u, 10u, 100.0f, buildSyntheticHuntRegions(), deepPondLayers);
        pp::Reader reader(zoneBytes);
        const pp::ZoneMap map(reader);

        const auto gDefault = pp::queryHuntGroundHeight(map, 300.0f, 300.0f);
        const auto gTerrain07 = pp::queryHuntGroundHeight(
            map, 300.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gSlot0 = pp::queryHuntGroundHeight(
            map, 300.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gSlot0Unbounded = pp::queryHuntGroundHeight(
            map, 300.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest);
        const auto gWater = pp::queryHuntGroundHeight(
            map, 300.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::WaterOrTerrainStock1001,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gAny = pp::queryHuntGroundHeight(
            map, 300.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::HighestAnySurface,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gOutside = pp::queryHuntGroundHeight(
            map, -5.0f, 300.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);

        pp::require(gDefault.hasGround && nearFloat(gDefault.groundY, 79.5f) &&
                        gDefault.surfaceCode == 0x07u,
                    "default 3-arg queryHuntGroundHeight must remain TerrainCode07Highest");
        pp::require(gTerrain07.hasGround && nearFloat(gTerrain07.groundY, 79.5f) &&
                        gTerrain07.surfaceCode == 0x07u,
                    "TerrainCode07Highest must keep exact 0x07 at y=79.5 over higher 0x26");
        pp::require(gSlot0.hasGround && nearFloat(gSlot0.groundY, 83.7f) &&
                        gSlot0.surfaceCode == 0x26u,
                    "StockSlotZeroHighest must pick highest AllBits 0x04 below ray origin (0x26 at y=83.7), rejecting water 0x43, 0x01, and >ceiling 0x26");
        pp::require(gSlot0Unbounded.hasGround && nearFloat(gSlot0Unbounded.groundY, 1001.0f) &&
                        gSlot0Unbounded.surfaceCode == 0x26u,
                    "unbounded StockSlotZeroHighest must accept highest AllBits 0x04 crossing (y=1001.0)");
        pp::require(gWater.hasGround && nearFloat(gWater.groundY, 85.355f) &&
                        gWater.surfaceCode == 0x43u,
                    "WaterOrTerrainStock1001 must pick water 0x43 at y=85.355");
        pp::require(gAny.hasGround && nearFloat(gAny.groundY, 90.0f) &&
                        gAny.surfaceCode == 0x01u,
                    "HighestAnySurface below ceiling must pick 0x01 at y=90.0");
        pp::require(!gOutside.hasGround,
                    "StockSlotZeroHighest out-of-bounds query must report hasGround=false");

        // End-to-end spawnHuntDinosaurs comparison: identical RNG & bit-exact XZ; terrestrial
        // spawns move from 0x07 (79.5) to 0x26 (83.7), flyers retain +105 offset above groundY.
        const pp::MissionScript missions = pp::parseMissionScript(buildSyntheticMissionsSss());
        const pp::DinosaurScript dinos = pp::parseDinosaurScript(buildSyntheticDinosaursSss());

        pp::HuntSpawnOptions slot0Opts{};
        slot0Opts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;

        const auto m21Legacy =
            pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, defaultOpts);
        const auto m21Slot0 =
            pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, slot0Opts);
        const auto m21Slot0Repeat =
            pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, slot0Opts);
        pp::require(sameHuntResultExact(m21Slot0, m21Slot0Repeat),
                    "synthetic Mission21 StockSlotZeroHighest determinism failed");
        pp::require(!m21Legacy.spawns.empty() &&
                        m21Legacy.spawns.size() == m21Slot0.spawns.size() &&
                        m21Legacy.herds.size() == m21Slot0.herds.size() &&
                        m21Legacy.rngDraws == m21Slot0.rngDraws &&
                        m21Legacy.finalRngState == m21Slot0.finalRngState,
                    "StockSlotZeroHighest must not alter herd counts or RNG consumption");
        for (std::size_t i = 0u; i < m21Legacy.spawns.size(); ++i) {
            const auto& leg = m21Legacy.spawns[i];
            const auto& s0 = m21Slot0.spawns[i];
            pp::require(s0.actorName == leg.actorName &&
                            s0.species == leg.species &&
                            s0.sex == leg.sex &&
                            floatBits(s0.x) == floatBits(leg.x) &&
                            floatBits(s0.z) == floatBits(leg.z) &&
                            floatBits(s0.scale) == floatBits(leg.scale) &&
                            floatBits(s0.yawRadians) == floatBits(leg.yawRadians),
                        "synthetic Mission21 StockSlotZeroHighest must keep XZ and non-Y metadata bit-identical");
            pp::require(leg.hasResolvedGround && leg.groundSurfaceCode == 0x07u &&
                            nearFloat(leg.groundY, 79.5f) && nearFloat(leg.y, 79.5f),
                        "synthetic Mission21 legacy default must remain on 0x07 y=79.5");
            pp::require(s0.hasResolvedGround && s0.groundSurfaceCode == 0x26u &&
                            nearFloat(s0.groundY, 83.7f) && nearFloat(s0.y, 83.7f),
                        "synthetic Mission21 StockSlotZeroHighest must place spawns on 0x26 y=83.7");
        }

        const auto m31Legacy =
            pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, defaultOpts);
        const auto m31Slot0 =
            pp::spawnHuntDinosaurs(missions, dinos, map, "Mission31", 0x3131u, slot0Opts);
        pp::require(!m31Legacy.spawns.empty() && m31Legacy.spawns.size() == m31Slot0.spawns.size() &&
                        m31Slot0.spawns[0].species == pp::DinosaurSpecies::Quetzalcoatlus &&
                        floatBits(m31Slot0.spawns[0].x) == floatBits(m31Legacy.spawns[0].x) &&
                        floatBits(m31Slot0.spawns[0].z) == floatBits(m31Legacy.spawns[0].z) &&
                        m31Slot0.spawns[0].groundSurfaceCode == 0x26u &&
                        nearFloat(m31Legacy.spawns[0].y, 79.5f + 105.0f) &&
                        nearFloat(m31Slot0.spawns[0].groundY, 83.7f) &&
                        nearFloat(m31Slot0.spawns[0].y, 83.7f + 105.0f),
                    "synthetic Mission31 flyer must preserve XZ and Stock0044E2FAPlusFlightHeight offset above StockSlotZeroHighest groundY");
    }

    // 3. Shallow shoreline / bank stack: 0x26 (83.7) < 0x07 (85.1) < 0x43 water (85.355).
    //    Proves StockSlotZeroHighest selects highest AllBits 0x04 (0x07 at 85.1), not 0x26 or water.
    {
        const std::vector<SyntheticSurfaceLayer> shorelineLayers{
            {0x26u, 83.7f},
            {0x07u, 85.1f},
            {0x43u, 85.355f},
        };
        const auto zoneBytes = buildSyntheticZone(4u, 4u, 100.0f, {}, shorelineLayers);
        pp::Reader reader(zoneBytes);
        const pp::ZoneMap map(reader);

        const auto gSlot0 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gTerrain07 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
            pp::kHuntDefaultGroundQueryCeilingY);
        pp::require(gSlot0.hasGround && nearFloat(gSlot0.groundY, 85.1f) &&
                        gSlot0.surfaceCode == 0x07u &&
                        floatBits(gSlot0.groundY) == floatBits(gTerrain07.groundY),
                    "StockSlotZeroHighest must pick higher 0x07 over lower 0x26 while rejecting water 0x43");
    }

    // 4. General AllBits 0x04 predicate check (004E8450 mode=1, mask=0x04):
    //    0x6F has bit 0x04 set and beats 0x04 and 0x07, while higher 0x43, 0x08, and 0x01 are rejected.
    {
        const std::vector<SyntheticSurfaceLayer> allBitsLayers{
            {0x07u, 79.5f},
            {0x04u, 81.0f},
            {0x6Fu, 84.2f},
            {0x43u, 85.355f},
            {0x08u, 92.0f},
            {0x01u, 95.0f},
        };
        const auto zoneBytes = buildSyntheticZone(4u, 4u, 100.0f, {}, allBitsLayers);
        pp::Reader reader(zoneBytes);
        const pp::ZoneMap map(reader);

        const auto gSlot0 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        const auto gTerrain07 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
            pp::kHuntDefaultGroundQueryCeilingY);
        pp::require(gSlot0.hasGround && nearFloat(gSlot0.groundY, 84.2f) &&
                        gSlot0.surfaceCode == 0x6Fu,
                    "StockSlotZeroHighest must match general (code & 0x04) == 0x04 (0x6F) and reject 0x43/0x08/0x01");
        pp::require(gTerrain07.hasGround && nearFloat(gTerrain07.groundY, 79.5f) &&
                        gTerrain07.surfaceCode == 0x07u,
                    "TerrainCode07Highest must still prioritize exact 0x07 over 0x6F");
    }

    // 5. Strict ray-origin ceiling (< maxSurfaceY) boundary test (004E84A0):
    //    crossings at y == maxSurfaceY and y > maxSurfaceY must be excluded.
    {
        const std::vector<SyntheticSurfaceLayer> ceilingLayers{
            {0x07u, 20.0f},
            {0x26u, 50.0f},
            {0x07u, 100.0f},
            {0x26u, 100.0f},
            {0x26u, 120.0f},
        };
        const auto zoneBytes = buildSyntheticZone(4u, 4u, 100.0f, {}, ceilingLayers);
        pp::Reader reader(zoneBytes);
        const pp::ZoneMap map(reader);

        const auto gAt100 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            100.0);
        const auto gTerrainAt100 = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
            100.0);
        const auto gAt100Plus = pp::queryHuntGroundHeight(
            map, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            100.01);
        pp::require(gAt100.hasGround && nearFloat(gAt100.groundY, 50.0f) &&
                        gAt100.surfaceCode == 0x26u,
                    "StockSlotZeroHighest must enforce strict < maxSurfaceY (excluding y == 100.0 and y == 120.0)");
        pp::require(gTerrainAt100.hasGround && nearFloat(gTerrainAt100.groundY, 20.0f) &&
                        gTerrainAt100.surfaceCode == 0x07u,
                    "TerrainCode07Highest must enforce strict < maxSurfaceY (excluding 0x07 at y == 100.0)");
        pp::require(gAt100Plus.hasGround && nearFloat(gAt100Plus.groundY, 100.0f) &&
                        (gAt100Plus.surfaceCode & 0x04u) == 0x04u,
                    "StockSlotZeroHighest with maxSurfaceY=100.01 must admit y=100.0 while excluding y=120.0");
    }

    // 6. Fallback when no AllBits 0x04 surface exists below ray origin: water-only and non-0x04-only.
    {
        const auto waterOnlyBytes =
            buildSyntheticZone(4u, 4u, 100.0f, {}, std::vector<SyntheticSurfaceLayer>{{0x43u, 25.0f}});
        pp::Reader waterReader(waterOnlyBytes);
        const pp::ZoneMap waterMap(waterReader);
        const auto gWaterOnly = pp::queryHuntGroundHeight(
            waterMap, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        pp::require(gWaterOnly.hasGround && nearFloat(gWaterOnly.groundY, 25.0f) &&
                        gWaterOnly.surfaceCode == 0x43u,
                    "StockSlotZeroHighest water-only fallback must resolve 0x43 at y=25");

        const auto otherOnlyBytes =
            buildSyntheticZone(4u, 4u, 100.0f, {}, std::vector<SyntheticSurfaceLayer>{{0x01u, 30.0f}});
        pp::Reader otherReader(otherOnlyBytes);
        const pp::ZoneMap otherMap(otherReader);
        const auto gOtherOnly = pp::queryHuntGroundHeight(
            otherMap, 150.0f, 150.0f,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        pp::require(gOtherOnly.hasGround && nearFloat(gOtherOnly.groundY, 30.0f) &&
                        gOtherOnly.surfaceCode == 0x01u,
                    "StockSlotZeroHighest non-0x04 fallback must resolve 0x01 at y=30");
    }
}

// ---------------------------------------------------------------------------
// Synthetic Test 9: Initial Spawn Orientation (0040B584 -> 0040EFAE -> 0040C741)
// ---------------------------------------------------------------------------

void testSyntheticInitialSpawnOrientation() {
    constexpr double kPi = 3.14159265358979323846;
    constexpr float kQuarterPi = static_cast<float>(kPi * 0.25);
    constexpr float kHalfPi = static_cast<float>(kPi * 0.5);
    const float invSqrt2 = static_cast<float>(1.0 / std::sqrt(2.0));

    // 1. Direct computeHuntTerrainSlopePitchRadians checks (0040C741 -> 00572620 ->
    //    005BB280 -> 00572680 -> 00572700 -> 0040EFAE):
    pp::require(pp::computeHuntTerrainSlopePitchRadians({0.0f, 1.0f, 0.0f}, 0.0f) == 0.0f,
                "flat terrain normal must yield 0.0f slope pitch");
    // Uphill 45 deg along +Z (y = +z -> normal (0, +1/sqrt2, -1/sqrt2)): nose pitches UP (+pi/4).
    const float uphillPitch =
        pp::computeHuntTerrainSlopePitchRadians({0.0f, invSqrt2, -invSqrt2}, 0.0f);
    pp::require(nearFloat(uphillPitch, kQuarterPi, 1e-5f),
                "45 deg uphill +Z slope must yield +pi/4 pitch at yaw=0");
    // Downhill 45 deg along +Z (y = -z -> normal (0, +1/sqrt2, +1/sqrt2)): nose pitches DOWN (-pi/4).
    const float downhillPitch =
        pp::computeHuntTerrainSlopePitchRadians({0.0f, invSqrt2, invSqrt2}, 0.0f);
    pp::require(nearFloat(downhillPitch, -kQuarterPi, 1e-5f),
                "45 deg downhill +Z slope must yield -pi/4 pitch at yaw=0");
    // Pure cross-slope along X (y = +x -> normal (-1/sqrt2, +1/sqrt2, 0)) at yaw=0: 0 pitch.
    pp::require(nearFloat(pp::computeHuntTerrainSlopePitchRadians({-invSqrt2, invSqrt2, 0.0f}, 0.0f),
                          0.0f, 1e-5f),
                "pure lateral cross-slope must yield 0.0f pitch at yaw=0");
    // Sign invariance: (normal x dir) x normal == ((-normal) x dir) x (-normal).
    pp::require(nearFloat(pp::computeHuntTerrainSlopePitchRadians({0.0f, -invSqrt2, invSqrt2}, 0.0f),
                          uphillPitch, 1e-6f),
                "slope pitch must be invariant to surface normal sign flip");
    // Non-zero heading yaw: facing +X (yaw=+pi/2) on y=+x slope pitches UP (+pi/4),
    // facing -X (yaw=-pi/2) pitches DOWN (-pi/4).
    pp::require(nearFloat(pp::computeHuntTerrainSlopePitchRadians({-invSqrt2, invSqrt2, 0.0f}, kHalfPi),
                          kQuarterPi, 1e-5f),
                "yaw=+pi/2 facing uphill +X must yield +pi/4 pitch");
    pp::require(nearFloat(pp::computeHuntTerrainSlopePitchRadians({-invSqrt2, invSqrt2, 0.0f}, -kHalfPi),
                          -kQuarterPi, 1e-5f),
                "yaw=-pi/2 facing downhill -X must yield -pi/4 pitch");
    // Degenerate / non-finite fail-safe checks.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    pp::require(pp::computeHuntTerrainSlopePitchRadians({0.0f, 0.0f, 0.0f}, 0.0f) == 0.0f &&
                    pp::computeHuntTerrainSlopePitchRadians({0.0f, 0.0f, 1.0f}, 0.0f) == 0.0f &&
                    pp::computeHuntTerrainSlopePitchRadians({nanVal, 1.0f, 0.0f}, 0.0f) == 0.0f &&
                    pp::computeHuntTerrainSlopePitchRadians({0.0f, 1.0f, 0.0f}, infVal) == 0.0f,
                "degenerate or non-finite slope pitch inputs must fail-safe to 0.0f");

    const pp::MissionScript missions = pp::parseMissionScript(buildSyntheticMissionsSss());
    const pp::DinosaurScript dinos = pp::parseDinosaurScript(buildSyntheticDinosaursSss());

    // 2. Direct computeZoneTriangleNormal & queryHuntInitialSlopePitch on sloped + stacked zone:
    //    - 0x07 uphill plane y = 20 + 0.5*z -> pitch = +atan(0.5)
    //    - 0x26 flat plane at y = 550       -> pitch = 0.0f
    //    - 0x43 water plane at y = 600      -> excluded from slot 0 (ClipToWater == 0)
    {
        const float expectedPitch = static_cast<float>(std::atan(0.5));
        const std::vector<SyntheticSurfaceLayer> slopedStack{
            {0x07u, 20.0f, 0.0f, 0.5f},
            {0x26u, 550.0f, 0.0f, 0.0f},
            {0x43u, 600.0f, 0.0f, 0.0f},
        };
        const auto zoneBytes =
            buildSyntheticZone(10u, 10u, 100.0f, buildSyntheticHuntRegions(), slopedStack);
        pp::Reader reader(zoneBytes);
        const pp::ZoneMap map(reader);

        const auto tri0Normal = pp::computeZoneTriangleNormal(map, 0u);
        const float invSqrt5 = static_cast<float>(1.0 / std::sqrt(5.0));
        pp::require(tri0Normal.has_value() &&
                        nearFloat((*tri0Normal)[0], 0.0f, 1e-5f) &&
                        nearFloat((*tri0Normal)[1], 2.0f * invSqrt5, 1e-5f) &&
                        nearFloat((*tri0Normal)[2], -1.0f * invSqrt5, 1e-5f),
                    "computeZoneTriangleNormal must match 004F5152 -> 004F44E0 unit normal");
        pp::require(!pp::computeZoneTriangleNormal(map, map.triangles.size()).has_value(),
                    "out-of-range computeZoneTriangleNormal must return nullopt");

        // At posY=170 (on 0x07 at z=300), ray ceiling 170.000625 excludes overhead 0x26 at y=550.
        const auto qOn07 = pp::queryHuntInitialSlopePitch(map, 300.0f, 170.0f, 300.0f, 0.0f);
        pp::require(qOn07.hasSurfaceNormal && qOn07.surfaceCode == 0x07u &&
                        qOn07.faceIndex.has_value() &&
                        nearFloat(qOn07.pitchRadians, expectedPitch, 1e-4f),
                    "queryHuntInitialSlopePitch on sloped 0x07 must resolve +atan(0.5)");

        // At posY=550 (on flat 0x26), slot 0 selects flat 0x26 and returns 0.0f pitch.
        const auto qOn26 = pp::queryHuntInitialSlopePitch(map, 300.0f, 550.0f, 300.0f, 0.0f);
        pp::require(qOn26.hasSurfaceNormal && qOn26.surfaceCode == 0x26u &&
                        nearFloat(qOn26.pitchRadians, 0.0f, 1e-5f),
                    "queryHuntInitialSlopePitch on flat 0x26 must resolve 0.0f pitch");

        // Out-of-bounds or non-finite inputs fail-safe cleanly.
        const auto qOut = pp::queryHuntInitialSlopePitch(map, -5.0f, 170.0f, 300.0f, 0.0f);
        const auto qNan = pp::queryHuntInitialSlopePitch(map, 300.0f, nanVal, 300.0f, 0.0f);
        pp::require(!qOut.hasSurfaceNormal && qOut.pitchRadians == 0.0f &&
                        !qNan.hasSurfaceNormal && qNan.pitchRadians == 0.0f,
                    "out-of-bounds or non-finite queryHuntInitialSlopePitch must fail-safe to 0.0f");
    }

    // 3. Slot-0 miss semantics in 0040C741 -> 00403C99 -> 004E84A0 (flags != 0 vs flags == 0):
    {
        // Water-only (0x43): slot 1 sets flags=2 while slot 0 misses -> fail-safe 0.0f (no uninit read).
        const auto waterOnlyBytes = buildSyntheticZone(
            4u, 4u, 100.0f, {}, std::vector<SyntheticSurfaceLayer>{{0x43u, 25.0f, 0.0f, 0.5f}});
        pp::Reader waterReader(waterOnlyBytes);
        const pp::ZoneMap waterMap(waterReader);
        const auto qWaterOnly = pp::queryHuntInitialSlopePitch(waterMap, 150.0f, 100.0f, 150.0f, 0.0f);
        pp::require(!qWaterOnly.hasSurfaceNormal && qWaterOnly.pitchRadians == 0.0f,
                    "water-only zone (flags=2, slot0 clear) must fail-safe to hasSurfaceNormal=false, pitch=0");

        // Unmatched code 0x02 (none of stock slots {0x04, 0x43, 0x01, 0x08}): flags==0 triggers
        // 004E8CC9 bestAnyNormal fallback into all slots, resolving the sloped normal.
        const auto anyFallbackBytes = buildSyntheticZone(
            4u, 4u, 100.0f, {}, std::vector<SyntheticSurfaceLayer>{{0x02u, 25.0f, 0.0f, 0.5f}});
        pp::Reader anyReader(anyFallbackBytes);
        const pp::ZoneMap anyMap(anyReader);
        const auto qAnyFallback = pp::queryHuntInitialSlopePitch(anyMap, 150.0f, 100.0f, 150.0f, 0.0f);
        pp::require(qAnyFallback.hasSurfaceNormal && qAnyFallback.surfaceCode == 0x02u &&
                        nearFloat(qAnyFallback.pitchRadians, static_cast<float>(std::atan(0.5)), 1e-4f),
                    "flags==0 unmatched code must trigger 004E8CC9 bestAnyNormal fallback");
    }

    // 4. End-to-end spawnHuntDinosaurs on uphill (+0.5) and downhill (-0.5) sloped terrain,
    //    covering both terrestrial (Mission21) and frame-0 flyer (Mission31 Quetzalcoatlus).
    {
        const float expectedUp = static_cast<float>(std::atan(0.5));
        const float expectedDown = static_cast<float>(std::atan(-0.5));

        const auto upBytes = buildSyntheticZone(
            10u, 10u, 100.0f, buildSyntheticHuntRegions(),
            std::vector<SyntheticSurfaceLayer>{{0x07u, 20.0f, 0.0f, 0.5f}});
        pp::Reader upReader(upBytes);
        const pp::ZoneMap upMap(upReader);

        const auto downBytes = buildSyntheticZone(
            10u, 10u, 100.0f, buildSyntheticHuntRegions(),
            std::vector<SyntheticSurfaceLayer>{{0x07u, 600.0f, 0.0f, -0.5f}});
        pp::Reader downReader(downBytes);
        const pp::ZoneMap downMap(downReader);

        pp::HuntSpawnOptions opts{};
        opts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;

        const auto m31Up = pp::spawnHuntDinosaurs(missions, dinos, upMap, "Mission31", 0x3131u, opts);
        const auto m31UpRepeat = pp::spawnHuntDinosaurs(missions, dinos, upMap, "Mission31", 0x3131u, opts);
        const auto m31Down = pp::spawnHuntDinosaurs(missions, dinos, downMap, "Mission31", 0x3131u, opts);

        pp::require(sameHuntResultExact(m31Up, m31UpRepeat),
                    "sloped terrain Mission31 spawn orientation must be bit-deterministic");
        pp::require(!m31Up.spawns.empty() && m31Up.spawns.size() == m31Down.spawns.size() &&
                        m31Up.rngDraws == m31Down.rngDraws &&
                        m31Up.finalRngState == m31Down.finalRngState,
                    "initial slope pitch computation must consume 0 RNG draws");
        bool sawFlyer = false;
        bool sawTerrestrial = false;
        for (std::size_t i = 0u; i < m31Up.spawns.size(); ++i) {
            const auto& su = m31Up.spawns[i];
            const auto& sd = m31Down.spawns[i];
            if (su.species == pp::DinosaurSpecies::Quetzalcoatlus) {
                sawFlyer = true;
            } else {
                sawTerrestrial = true;
            }
            pp::require(su.yawRadians == 0.0f && su.rollRadians == 0.0f &&
                            su.hasInitialSlopePitch && nearFloat(su.pitchRadians, expectedUp, 1e-4f),
                        "uphill sloped spawn must have yaw=0, roll=0, pitch=+atan(0.5)");
            pp::require(sd.yawRadians == 0.0f && sd.rollRadians == 0.0f &&
                            sd.hasInitialSlopePitch && nearFloat(sd.pitchRadians, expectedDown, 1e-4f),
                        "downhill sloped spawn must have yaw=0, roll=0, pitch=-atan(0.5)");
        }
        pp::require(sawFlyer && sawTerrestrial,
                    "Mission31 sloped orientation regression must exercise both flyers and terrestrial dinos");
    }

    // 5. Stacked sloped 0x07 (y = 20 + 0.25*z <= 252.5) + flat 0x26 (y = 300):
    //    TerrainCode07Highest places terrestrial dinos on sloped 0x07 (pitch = +atan(0.25)),
    //    while StockSlotZeroHighest lifts them onto flat 0x26 (pitch = 0.0f).
    {
        const float expectedSlope = static_cast<float>(std::atan(0.25));
        const std::vector<SyntheticSurfaceLayer> stacked{
            {0x07u, 20.0f, 0.0f, 0.25f},
            {0x26u, 300.0f, 0.0f, 0.0f},
        };
        const auto bytes =
            buildSyntheticZone(10u, 10u, 100.0f, buildSyntheticHuntRegions(), stacked);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);

        pp::HuntSpawnOptions legacyOpts{};
        legacyOpts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::TerrainCode07Highest;
        pp::HuntSpawnOptions slot0Opts{};
        slot0Opts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;

        const auto rLegacy = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, legacyOpts);
        const auto rSlot0 = pp::spawnHuntDinosaurs(missions, dinos, map, "Mission21", 0x2121u, slot0Opts);
        pp::require(!rLegacy.spawns.empty() && rLegacy.spawns.size() == rSlot0.spawns.size(),
                    "stacked sloped Mission21 spawn counts must match");
        for (std::size_t i = 0u; i < rLegacy.spawns.size(); ++i) {
            const auto& leg = rLegacy.spawns[i];
            const auto& s0 = rSlot0.spawns[i];
            pp::require(leg.yawRadians == 0.0f && leg.rollRadians == 0.0f &&
                            leg.hasInitialSlopePitch && nearFloat(leg.pitchRadians, expectedSlope, 1e-4f),
                        "TerrainCode07Highest spawns on sloped 0x07 must align pitch to 0x07 normal");
            pp::require(s0.yawRadians == 0.0f && s0.rollRadians == 0.0f &&
                            s0.hasInitialSlopePitch && nearFloat(s0.pitchRadians, 0.0f, 1e-5f),
                        "StockSlotZeroHighest spawns lifted to flat 0x26 must resolve 0.0f pitch");
        }
    }
}

void runSyntheticTests() {
    testHuntRngAndStatRanges();
    testSyntheticSssParsingAndInheritance();
    testSyntheticRegionDecodingAndGroundQueries();
    testSyntheticHuntSpawnerCoreAndPolicies();
    testSyntheticPerGroupSkinAndVisibilityOverrides();
    testSyntheticFrillsMismatchAndMissedBindingAccounting();
    testSyntheticFrame0TransformBoundsNormalsAndVisibility();
    testSyntheticStockSlotZeroHighestGroundPolicy();
    testSyntheticInitialSpawnOrientation();
    std::cout << "hunt_synthetic ok tests=9\n";
}

// ---------------------------------------------------------------------------
// Corpus Tests: Missions.sss, Dinosaurs.sss, cretaceous13/24.zon, Dino.cat, SSM/STX
// ---------------------------------------------------------------------------

void verifyCorpusScripts(const pp::MissionScript& missions,
                         const pp::DinosaurScript& dinos) {
    // Missions.sss: 34 objects, 2 diagnostics (Mission37 dup numneed L565, Mission47 unterm quote L703).
    pp::require(missions.missions.size() == 34u, "expected 34 objects in Missions.sss");
    pp::require(missions.diagnostics.size() == 2u, "expected 2 diagnostics in Missions.sss");
    bool sawM37Dup = false;
    bool sawM47Quote = false;
    for (const auto& d : missions.diagnostics) {
        if (d.reason == pp::sss::Warning::duplicateKey && d.line == 565u && d.earlierLine == 533u) {
            sawM37Dup = true;
        }
        if (d.reason == pp::sss::Warning::unterminatedQuote && d.line == 703u) {
            sawM47Quote = true;
        }
    }
    pp::require(sawM37Dup && sawM47Quote, "Missions.sss expected diagnostics at L565 and L703");

    // Verify mission-to-map split across all 32 playable missions (Mission11..48).
    for (int block : {1, 2, 3, 4}) {
        const std::string expectedMap =
            (block == 1 || block == 3) ? "cretaceous13.zon" : "cretaceous24.zon";
        for (int idx = 1; idx <= 8; ++idx) {
            const std::string name = "Mission" + std::to_string(block * 10 + idx);
            const pp::MissionSpec* m = missions.findMission(name);
            pp::require(m != nullptr && toLowerAscii(m->mapName) == expectedMap,
                        "corpus mission mapName split mismatch");
        }
    }

    const pp::MissionSpec* m21 = missions.findMission("Mission21");
    pp::require(m21 != nullptr && toLowerAscii(m21->mapName) == "cretaceous24.zon" &&
                    m21->timeOfDayHour == 18 && m21->timeOfDayMinute == 0 &&
                    !m21->isRandom && !m21->isTrophyHunt && m21->numNeed == 0 &&
                    m21->triggers.size() == 1u &&
                    m21->triggers[0].targetSpecies == pp::DinosaurSpecies::Iguanodon &&
                    m21->triggers[0].otherDinosMask == 21u,
                "Mission21 authored Missions.sss trigger/map/tod parity check");
    const pp::MissionSpec* m11 = missions.findMission("Mission11");
    pp::require(m11 != nullptr && m11->winWeightLbs == 4000 && m11->winTimeSeconds == 200 &&
                    !m11->description.empty() && !m11->dinoDescription.empty(),
                "Mission11 winweight/wintime/desc/dinodesc corpus binding");
    const auto m21Species = pp::collectMissionSpeciesNames(*m21);
    const auto m21SpeciesDedup = pp::collectMissionSpeciesNames(
        *m21, std::nullopt, pp::HuntSpeciesListPolicy::DeduplicatedOrder);
    pp::require(m21Species == std::vector<std::string>(
                                  {"Iguanodon", "Gastonia", "Styracosaurus", "Troodon"}) &&
                    m21Species == m21SpeciesDedup,
                "Mission21 species list must be Iguanodon/Gastonia/Styracosaurus/Troodon with no duplicates");

    const pp::MissionSpec* m31 = missions.findMission("Mission31");
    const pp::MissionSpec* m37 = missions.findMission("Mission37");
    const pp::MissionSpec* m47 = missions.findMission("Mission47");
    const pp::MissionSpec* m48 = missions.findMission("Mission48");
    const pp::MissionSpec* m27 = missions.findMission("Mission27");
    pp::require(m31 != nullptr && toLowerAscii(m31->mapName) == "cretaceous13.zon",
                "Mission31 inherited mapName");
    pp::require(m37 != nullptr && m37->numNeed == 6 && m37->needGroups.size() == 6u,
                "Mission37 duplicate numneed resolves to 6");
    pp::require(m47 != nullptr && m47->numNeed == 7 && m47->needGroups.size() == 7u &&
                    m47->needGroups[6].triggers.size() == 1u &&
                    m47->needGroups[6].triggers[0].targetSpecies == pp::DinosaurSpecies::TRex,
                "Mission47 need7 trigger71 survives unterminated quote");
    pp::require(m48 != nullptr && m48->numNeed == 4 && m48->needGroups.size() == 4u,
                "Mission48 derived numNeed == 4");
    pp::require(m27 != nullptr && m27->numNeed == 8 && m27->needGroups.size() == 8u &&
                    !m27->needGroups[1].triggers.empty() &&
                    m27->needGroups[1].triggers[0].targetSpeciesRaw == "Iguanadon",
                "Mission27 preserves verbatim 'Iguanadon' typo");

    // Dinosaurs.sss: 12 objects, 1 diagnostic (TRex.Size dup L931/L929), all 9 species valid.
    pp::require(dinos.dinosaurs.size() == 12u, "expected 12 objects in Dinosaurs.sss");
    pp::require(dinos.diagnostics.size() == 1u &&
                    dinos.diagnostics[0].reason == pp::sss::Warning::duplicateKey &&
                    dinos.diagnostics[0].line == 931u &&
                    dinos.diagnostics[0].earlierLine == 929u,
                "Dinosaurs.sss expected TRex.Size duplicate diagnostic at L931/L929");

    constexpr std::array<pp::DinosaurSpecies, 9> kAllSpecies = {
        pp::DinosaurSpecies::Gastonia,
        pp::DinosaurSpecies::Utahraptor,
        pp::DinosaurSpecies::Styracosaurus,
        pp::DinosaurSpecies::Iguanodon,
        pp::DinosaurSpecies::Troodon,
        pp::DinosaurSpecies::Triceratops,
        pp::DinosaurSpecies::Quetzalcoatlus,
        pp::DinosaurSpecies::Lambeosaurus,
        pp::DinosaurSpecies::TRex,
    };
    for (pp::DinosaurSpecies sp : kAllSpecies) {
        const pp::DinosaurSpec* spec = dinos.findSpecies(sp);
        pp::require(spec != nullptr && spec->size.valid && spec->weight.valid &&
                        spec->herdSizeMin >= 1 && spec->herdSizeMax >= spec->herdSizeMin &&
                        !spec->standAnim.empty() &&
                        !spec->resolveFemaleSkinOverrides().empty(),
                    "corpus Dinosaurs.sss species completeness check failed");
    }

    const pp::DinosaurSpec* trex = dinos.findSpecies(pp::DinosaurSpecies::TRex);
    pp::require(nearFloat(trex->size.slots[0], 150.0f) &&
                    nearFloat(trex->size.slots[1], 170.0f) &&
                    nearFloat(trex->size.slots[2], 170.0f) &&
                    nearFloat(trex->size.slots[3], 190.0f) &&
                    trex->herdSizeMin == 1 && trex->herdSizeMax == 2,
                "corpus TRex L931 Size and HerdSize check");

    const pp::DinosaurSpec* quetz = dinos.findSpecies(pp::DinosaurSpecies::Quetzalcoatlus);
    pp::require(nearFloat(quetz->flightHeight, 50.0f) && quetz->standAnim == "fly" &&
                    quetz->resolveFemaleSkinOverrides().size() == 2u,
                "corpus Quetzalcoatlus FlightHeight=50, Animstand=fly, 2 female overrides");

    pp::require(dinos.findSpecies(pp::DinosaurSpecies::Gastonia)->resolveFemaleSkinOverrides().size() == 3u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Utahraptor)->resolveFemaleSkinOverrides().size() == 3u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Styracosaurus)->resolveFemaleSkinOverrides().size() == 3u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Iguanodon)->resolveFemaleSkinOverrides().size() == 2u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Troodon)->resolveFemaleSkinOverrides().size() == 2u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Triceratops)->resolveFemaleSkinOverrides().size() == 3u &&
                    dinos.findSpecies(pp::DinosaurSpecies::Lambeosaurus)->resolveFemaleSkinOverrides().size() == 3u &&
                    dinos.findSpecies(pp::DinosaurSpecies::TRex)->resolveFemaleSkinOverrides().size() == 3u,
                "corpus Dinosaurs.sss per-species female override counts");
}

void verifyCorpusRegionLayout(const pp::ZoneMap& map) {
    const auto regions = pp::decodeHuntRegions(map);
    pp::require(regions.size() == 51u, "expected 51 Section 10 regions in hunt zone");

    std::map<pp::HuntRegionKind, std::size_t> byKind;
    std::map<pp::DinosaurSpecies, std::size_t> terrBySpecies;
    for (const auto& r : regions) {
        ++byKind[r.kind];
        if (r.kind == pp::HuntRegionKind::Territory) {
            pp::require(r.hasValidPolygon && r.species != pp::DinosaurSpecies::Unknown,
                        "corpus Territory region must have valid polygon and species");
            ++terrBySpecies[r.species];
        }
    }
    pp::require(byKind[pp::HuntRegionKind::Territory] == 11u &&
                    byKind[pp::HuntRegionKind::Nest] == 6u &&
                    byKind[pp::HuntRegionKind::Food] == 14u &&
                    byKind[pp::HuntRegionKind::Fish] == 10u &&
                    byKind[pp::HuntRegionKind::Bland] == 6u &&
                    byKind[pp::HuntRegionKind::Visibility] == 3u &&
                    byKind[pp::HuntRegionKind::Unknown] == 1u,
                "corpus Section 10 region kind breakdown mismatch");
    pp::require(terrBySpecies.size() == 9u &&
                    terrBySpecies[pp::DinosaurSpecies::Troodon] == 2u &&
                    terrBySpecies[pp::DinosaurSpecies::Utahraptor] == 2u,
                "corpus Territory species coverage and Troodon/Utahraptor dual territories");
}

void verifyCorpusSpawnResultInvariants(
    const pp::HuntSpawnResult& res,
    const pp::DinosaurScript& dinos,
    bool expectCatalogModels,
    pp::HuntFlightHeightPolicy flightHeightPolicy =
        pp::HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight,
    float flyerCeilingSlack = pp::kHuntFlyerCeilingSlack) {
    pp::require(!res.herds.empty() && !res.spawns.empty(),
                "corpus script-driven hunt spawn must be nonempty");
    pp::require(res.rngDraws > 0u, "corpus hunt spawn must consume deterministic RNG draws");

    std::size_t sumMembers = 0u;
    std::map<std::size_t, const pp::HuntDinosaurSpawn*> leaderByHerd;
    for (const auto& h : res.herds) {
        const pp::DinosaurSpec* spec = dinos.findSpecies(h.species);
        pp::require(spec != nullptr &&
                        h.memberCount >= static_cast<std::size_t>(spec->herdSizeMin) &&
                        h.memberCount <= static_cast<std::size_t>(spec->herdSizeMax) &&
                        h.matchingTerritoryCount >= 1u &&
                        h.winningRegionIndex.has_value() &&
                        !h.usedMapFallback,
                    "corpus herd summary invariants");
        sumMembers += h.memberCount;
    }
    pp::require(sumMembers == res.spawns.size(), "herd memberCount sum must equal spawns.size()");

    for (const auto& s : res.spawns) {
        const pp::DinosaurSpec* spec = dinos.findSpecies(s.species);
        pp::require(spec != nullptr, "spawned species missing from Dinosaurs.sss");
        pp::require(std::isfinite(s.x) && std::isfinite(s.y) && std::isfinite(s.z) &&
                        std::isfinite(s.scale) && s.scale > 0.0f &&
                        nearFloat(s.scale, s.interpolatedSize / 100.0f, 1e-6f) &&
                        s.ssmBaseScale == pp::kHuntSsmBaseScale &&
                        nearFloat(s.ssmBaseScale / static_cast<float>(pp::kHuntWorldUnitScale),
                                  1.0f, 1e-6f),
                    "spawn transform must have finite positive Size/100 scale and 16.0f runtime ssmBaseScale");
        pp::require(s.x >= pp::kHuntClampMinX && s.x <= pp::kHuntClampMaxX &&
                        s.z >= pp::kHuntClampMinZ && s.z <= pp::kHuntClampMaxZ,
                    "corpus spawn must respect Stock0044DE11Clamp bounds");
        pp::require(s.hasResolvedGround && !s.usedMapFallback && !s.territorySampleExhausted,
                    "corpus spawn must resolve ground from authored Territory polygon");
        pp::require(s.yawRadians == pp::kHuntDefaultInitialYawRadians &&
                        s.rollRadians == pp::kHuntDefaultInitialRollRadians &&
                        s.hasInitialSlopePitch &&
                        std::isfinite(s.pitchRadians) &&
                        std::abs(s.pitchRadians) <= 1.5707964f + 1e-4f,
                    "corpus spawn must have verified yaw=0, roll=0, and finite slope pitch in [-pi/2, pi/2]");
        if (s.species == pp::DinosaurSpecies::Quetzalcoatlus) {
            if (flightHeightPolicy == pp::HuntFlightHeightPolicy::Stock0044E2FAPlusFlightHeight) {
                float yStart = pp::kHuntGroundQueryStartY;
                if (yStart < s.groundY) {
                    yStart = s.groundY;
                }
                if (yStart < s.groundY + pp::kHuntFlyerFloorOffset) {
                    yStart = s.groundY + pp::kHuntFlyerFloorOffset;
                }
                const float ceiling = s.groundY + spec->flightHeight + flyerCeilingSlack;
                if (yStart > ceiling) {
                    yStart = ceiling;
                }
                const float expectedY = yStart + spec->flightHeight;
                pp::require(s.groundY < pp::kHuntGroundQueryStartY - spec->flightHeight - flyerCeilingSlack &&
                                nearFloat(s.y, expectedY, 1e-3f) &&
                                nearFloat(s.y, s.groundY + 50.0f + flyerCeilingSlack + 50.0f, 1e-3f),
                            "corpus Quetzalcoatlus must spawn at groundY + 105 under Stock0044E2FAPlusFlightHeight");
            } else if (flightHeightPolicy == pp::HuntFlightHeightPolicy::GroundPlusFlightHeight) {
                pp::require(nearFloat(s.y, s.groundY + 50.0f, 1e-3f),
                            "corpus Quetzalcoatlus must spawn at groundY + 50 under GroundPlusFlightHeight");
            } else {
                pp::require(nearFloat(s.y, s.groundY, 1e-3f),
                            "corpus Quetzalcoatlus must spawn on groundY under GroundOnly");
            }
        } else {
            pp::require(nearFloat(s.y, s.groundY, 1e-3f),
                        "corpus terrestrial dinosaur must spawn on groundY");
        }
        if (s.species == pp::DinosaurSpecies::TRex) {
            pp::require(s.scale >= 1.50f - 1e-4f && s.scale <= 1.90f + 1e-4f,
                        "corpus TRex scale must use L931 duplicate-key range [1.50, 1.90]");
        }
        if (s.sex == pp::DinosaurSex::Female) {
            pp::require(!s.skinOverrides.empty(), "corpus female spawn must have skinOverrides");
        } else {
            pp::require(s.skinOverrides.empty(), "corpus male spawn must have empty skinOverrides");
        }
        if (expectCatalogModels) {
            pp::require(s.modelResolvedFromCatalog &&
                            toLowerAscii(s.model).find(".ssm") != std::string::npos,
                        "corpus spawn with Dino.cat must resolve .ssm path");
        }
        if (s.isLeader) {
            leaderByHerd[s.herdIndex] = &s;
        } else {
            const auto* leader = leaderByHerd.at(s.herdIndex);
            pp::require(std::abs(s.x - leader->x) <= pp::kHuntFollowerSpread + 1e-3f &&
                            std::abs(s.z - leader->z) <= pp::kHuntFollowerSpread + 1e-3f,
                        "corpus follower must lie within +/-10.0 of leader");
            if (s.memberIndexInHerd == 1u) {
                pp::require(s.sex != leader->sex, "corpus member 1 must be opposite sex of leader");
            }
        }
    }
}

void logConciseHuntResult(const pp::HuntSpawnResult& res) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1);
    oss << "hunt_spawn map=" << res.mapName
        << " mission=" << res.missionName
        << " seed=0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << res.seed
        << std::dec << std::nouppercase
        << " tod=" << std::setw(2) << std::setfill('0') << res.timeOfDayHour
        << ':' << std::setw(2) << std::setfill('0') << res.timeOfDayMinute
        << " herds=" << res.herds.size()
        << " spawns=" << res.spawns.size()
        << " draws=" << res.rngDraws
        << " candidates=[";
    bool first = true;
    for (const auto& s : res.spawns) {
        if (!s.isLeader) {
            continue;
        }
        if (!first) {
            oss << ", ";
        }
        first = false;
        oss << s.speciesName
            << "(" << (s.sex == pp::DinosaurSex::Female ? "F" : "M")
            << ",s=" << std::setprecision(2) << s.scale
            << ")@(" << std::setprecision(1) << s.x << "," << s.y << "," << s.z << ")";
    }
    oss << "]\n";
    std::cout << oss.str();
}

struct ExhaustiveSection23SurfaceSummary {
    bool foundAny = false;
    double bestAnyY = 0.0;
    unsigned bestAnyCode = 0u;

    bool foundTerrain07 = false;
    double bestTerrain07Y = 0.0;
    unsigned bestTerrain07Code = 0u;

    bool foundTerrainBit = false;
    double bestTerrainBitY = 0.0;
    unsigned bestTerrainBitCode = 0u;

    bool foundWater43 = false;
    double bestWater43Y = 0.0;

    bool foundCode26 = false;
    double bestCode26Y = 0.0;

    bool hasGround = false;
    double groundY = 0.0;
    unsigned groundCode = 0u;
    std::size_t crossingCount = 0u;
};

std::vector<ExhaustiveSection23SurfaceSummary> querySection23SurfacesExhaustive(
    const pp::ZoneMap& map,
    const std::vector<pp::HuntDinosaurSpawn>& spawns,
    double ceilingY) {
    const std::size_t pointCount = spawns.size();
    std::vector<ExhaustiveSection23SurfaceSummary> results(pointCount);
    if (pointCount == 0u || map.triangles.empty() || !std::isfinite(ceilingY)) {
        return results;
    }

    std::vector<double> xs(pointCount, 0.0);
    std::vector<double> zs(pointCount, 0.0);
    std::vector<bool> validPoint(pointCount, false);
    bool haveAnyValidPoint = false;
    double allMinX = 0.0;
    double allMaxX = 0.0;
    double allMinZ = 0.0;
    double allMaxZ = 0.0;

    for (std::size_t i = 0u; i < pointCount; ++i) {
        const double px = static_cast<double>(spawns[i].x);
        const double pz = static_cast<double>(spawns[i].z);
        if (!std::isfinite(px) || !std::isfinite(pz)) {
            continue;
        }
        xs[i] = px;
        zs[i] = pz;
        validPoint[i] = true;
        if (!haveAnyValidPoint) {
            allMinX = allMaxX = px;
            allMinZ = allMaxZ = pz;
            haveAnyValidPoint = true;
        } else {
            if (px < allMinX) allMinX = px;
            if (px > allMaxX) allMaxX = px;
            if (pz < allMinZ) allMinZ = pz;
            if (pz > allMaxZ) allMaxZ = pz;
        }
    }
    if (!haveAnyValidPoint) {
        return results;
    }

    constexpr double kTriAabbPad = 0.05;
    constexpr unsigned kCodeTerrain07 = 0x07u;
    constexpr unsigned kCodeTerrainBit = 0x04u;
    constexpr unsigned kCodeWater43 = 0x43u;
    constexpr unsigned kCodeSurface26 = 0x26u;

    // Independent of Section 18 (map.cells): scan every Section 23 triangle directly.
    for (const auto& face : map.triangles) {
        const auto& a = map.vertices[face.vertices[0]].position;
        const auto& b = map.vertices[face.vertices[1]].position;
        const auto& c = map.vertices[face.vertices[2]].position;

        const double ax = static_cast<double>(a.x);
        const double az = static_cast<double>(a.z);
        const double bxPos = static_cast<double>(b.x);
        const double bzPos = static_cast<double>(b.z);
        const double cxPos = static_cast<double>(c.x);
        const double czPos = static_cast<double>(c.z);

        const double triMinX = std::min(ax, std::min(bxPos, cxPos)) - kTriAabbPad;
        const double triMaxX = std::max(ax, std::max(bxPos, cxPos)) + kTriAabbPad;
        const double triMinZ = std::min(az, std::min(bzPos, czPos)) - kTriAabbPad;
        const double triMaxZ = std::max(az, std::max(bzPos, czPos)) + kTriAabbPad;
        if (triMaxX < allMinX || triMinX > allMaxX || triMaxZ < allMinZ || triMinZ > allMaxZ) {
            continue;
        }

        // Exact same barycentric test and Y interpolation as ZoneMap::surfaces.
        const double bx = bxPos - ax;
        const double bz = bzPos - az;
        const double cx = cxPos - ax;
        const double cz = czPos - az;
        const double det = bx * cz - cx * bz;
        if (std::abs(det) < 1e-12) {
            continue;
        }

        const unsigned code8 = face.code & 0xFFu;
        const double ay = static_cast<double>(a.y);
        const double byDiff = static_cast<double>(b.y) - ay;
        const double cyDiff = static_cast<double>(c.y) - ay;

        for (std::size_t i = 0u; i < pointCount; ++i) {
            if (!validPoint[i]) {
                continue;
            }
            const double px = xs[i];
            const double pz = zs[i];
            if (px < triMinX || px > triMaxX || pz < triMinZ || pz > triMaxZ) {
                continue;
            }
            const double u = ((px - ax) * cz - (pz - az) * cx) / det;
            const double v = ((pz - az) * bx - (px - ax) * bz) / det;
            if (u < -1e-9 || v < -1e-9 || u + v > 1.000000001) {
                continue;
            }
            const double y = ay + u * byDiff + v * cyDiff;
            if (!std::isfinite(y)) {
                continue;
            }

            auto& st = results[i];
            ++st.crossingCount;
            if (!st.foundAny || y > st.bestAnyY) {
                st.bestAnyY = y;
                st.bestAnyCode = face.code;
                st.foundAny = true;
            }
            if (!(y < ceilingY)) {
                continue;
            }
            if (code8 == kCodeTerrain07 && (!st.foundTerrain07 || y > st.bestTerrain07Y)) {
                st.bestTerrain07Y = y;
                st.bestTerrain07Code = face.code;
                st.foundTerrain07 = true;
            }
            if ((code8 & kCodeTerrainBit) == kCodeTerrainBit &&
                (!st.foundTerrainBit || y > st.bestTerrainBitY)) {
                st.bestTerrainBitY = y;
                st.bestTerrainBitCode = face.code;
                st.foundTerrainBit = true;
            }
            if (code8 == kCodeWater43 && (!st.foundWater43 || y > st.bestWater43Y)) {
                st.bestWater43Y = y;
                st.foundWater43 = true;
            }
            if (code8 == kCodeSurface26 && (!st.foundCode26 || y > st.bestCode26Y)) {
                st.bestCode26Y = y;
                st.foundCode26 = true;
            }
        }
    }

    // Apply exact TerrainCode07Highest selection semantics matching queryHuntGroundHeight.
    for (auto& st : results) {
        if (!st.foundAny) {
            continue;
        }
        double chosenY = st.bestAnyY;
        unsigned chosenCode = st.bestAnyCode;
        if (st.foundTerrain07) {
            chosenY = st.bestTerrain07Y;
            chosenCode = st.bestTerrain07Code;
        } else if (st.foundTerrainBit) {
            chosenY = st.bestTerrainBitY;
            chosenCode = st.bestTerrainBitCode;
        }
        const float outY = static_cast<float>(chosenY);
        if (std::isfinite(outY)) {
            st.hasGround = true;
            st.groundY = (chosenY == 0.0) ? 0.0 : chosenY;
            st.groundCode = chosenCode;
        }
    }

    return results;
}

void verifyMission21GroundQueryAgainstSection23(
    const pp::MissionScript& missions,
    const pp::DinosaurScript& dinos,
    const pp::ZoneMap& map24,
    const pp::HuntSpawnOptions& baseOpts) {
    // Same seed as verify-1215/21412-x64-still.run (--mission Mission21 --seed 305419896).
    constexpr std::uint32_t kSeedM21Still = 305419896u;
    constexpr double kMissedHigherFloorTol = 1e-4;

    const auto m21Still =
        pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21Still, baseOpts);
    pp::require(!m21Still.spawns.empty(),
                "Mission21 still-seed spawn must produce herd positions");

    const auto exhaustive = querySection23SurfacesExhaustive(
        map24, m21Still.spawns, pp::kHuntDefaultGroundQueryCeilingY);
    pp::require(exhaustive.size() == m21Still.spawns.size(),
                "exhaustive Section 23 summary count mismatch");

    auto formatHexCode = [](unsigned code) -> std::string {
        std::ostringstream hexOss;
        hexOss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0')
               << (code & 0xFFu);
        return hexOss.str();
    };

    std::size_t missedHigherFloorCount = 0u;
    std::size_t water43Count = 0u;
    std::size_t surface26Count = 0u;
    double maxPositiveGap = 0.0;

    std::ostringstream log;
    log << std::fixed << std::setprecision(4);

    for (std::size_t i = 0u; i < m21Still.spawns.size(); ++i) {
        const auto& s = m21Still.spawns[i];
        const auto& ex = exhaustive[i];
        const pp::HuntGroundQueryResult indexed = pp::queryHuntGroundHeight(
            map24,
            s.x,
            s.z,
            pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
            pp::kHuntDefaultGroundQueryCeilingY);

        pp::require(indexed.hasGround == s.hasResolvedGround &&
                        indexed.surfaceCode == s.groundSurfaceCode &&
                        floatBits(indexed.groundY) == floatBits(s.groundY),
                    "Mission21 indexed ground query must match spawnHuntDinosaurs ground record");
        pp::require(!indexed.hasGround || ex.hasGround,
                    "exhaustive Section 23 search must cover indexed ground");

        const bool hasBoth = indexed.hasGround && ex.hasGround;
        const double gap = hasBoth ? (ex.groundY - static_cast<double>(indexed.groundY)) : 0.0;
        const double displayGap = (std::abs(gap) < 5e-5) ? 0.0 : gap;
        if (hasBoth && gap > maxPositiveGap) {
            maxPositiveGap = gap;
        }

        const bool missedAllGround = ex.hasGround && !indexed.hasGround;
        const bool missedEligible07 =
            ex.foundTerrain07 &&
            (!indexed.hasGround || (indexed.surfaceCode & 0xFFu) != 0x07u);
        const bool missedHigherY = hasBoth && (gap > kMissedHigherFloorTol);
        const bool missedHigherFloor = missedAllGround || missedEligible07 || missedHigherY;
        if (missedHigherFloor) {
            ++missedHigherFloorCount;
        }
        if (ex.foundWater43) {
            ++water43Count;
        }
        if (ex.foundCode26) {
            ++surface26Count;
        }

        log << "hunt_m21_ground[" << i << "]"
            << " actor=" << s.actorName
            << " herd=" << s.herdIndex
            << " xz=(" << std::setprecision(2) << s.x << "," << s.z << ")"
            << std::setprecision(4)
            << " ground_idx=";
        if (indexed.hasGround) {
            log << indexed.groundY << "(" << formatHexCode(indexed.surfaceCode) << ")";
        } else {
            log << "none";
        }
        log << " ground_s23=";
        if (ex.hasGround) {
            log << ex.groundY << "(" << formatHexCode(ex.groundCode) << ")";
        } else {
            log << "none";
        }
        log << " gap=";
        if (hasBoth) {
            log << displayGap;
        } else {
            log << "none";
        }
        if (ex.foundWater43) {
            const double wY = (ex.bestWater43Y == 0.0) ? 0.0 : ex.bestWater43Y;
            log << " water43=" << wY;
            if (ex.hasGround) {
                const double dy = wY - ex.groundY;
                const double displayDy = (std::abs(dy) < 5e-5) ? 0.0 : dy;
                log << "(dy=" << std::showpos << displayDy << std::noshowpos << ")";
            }
        }
        if (ex.foundCode26) {
            const double s26Y = (ex.bestCode26Y == 0.0) ? 0.0 : ex.bestCode26Y;
            log << " s26=" << s26Y;
            if (ex.hasGround) {
                const double dy = s26Y - ex.groundY;
                const double displayDy = (std::abs(dy) < 5e-5) ? 0.0 : dy;
                log << "(dy=" << std::showpos << displayDy << std::noshowpos << ")";
            }
        }
        if (missedHigherFloor) {
            log << " MISSED_HIGHER_FLOOR=1";
        }
        log << '\n';
    }

    log << "hunt_m21_ground_summary mission=" << m21Still.missionName
        << " map=" << m21Still.mapName
        << " seed=" << m21Still.seed
        << " points=" << m21Still.spawns.size()
        << " water43_points=" << water43Count
        << " s26_points=" << surface26Count
        << " max_gap=" << ((std::abs(maxPositiveGap) < 5e-5) ? 0.0 : maxPositiveGap)
        << " missed_higher_floor=" << missedHigherFloorCount << '\n';

    std::cout << log.str();

    pp::require(missedHigherFloorCount == 0u,
                "Mission21 indexed ground query missed a higher eligible Section 23 floor");
}

void verifyMission21StockSlotZeroHighestAgainstSection23(
    const pp::MissionScript& missions,
    const pp::DinosaurScript& dinos,
    const pp::ZoneMap& map24,
    const pp::HuntSpawnOptions& baseOpts) {
    // Independent full 14-spawn comparison for StockSlotZeroHighest (0044DF01 -> 00403C99(pos, 0) ->
    // 004E84A0 -> 004E8450 -> 00403EEF: highest AllBits 0x04 strictly below ray origin) vs
    // exhaustive Section 23 eligible floor (independent of Section 18 cell indexing) and vs
    // unchanged legacy TerrainCode07Highest baseline on Mission21 (--seed 305419896).
    constexpr std::uint32_t kSeedM21Still = 305419896u;
    constexpr double kEligibleFloorTol = 1e-4;

    pp::require(baseOpts.groundSurfacePolicy == pp::HuntGroundSurfacePolicy::TerrainCode07Highest,
                "Mission21 legacy default groundSurfacePolicy must remain TerrainCode07Highest");

    const auto legacyStill =
        pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21Still, baseOpts);

    pp::HuntSpawnOptions slot0Opts = baseOpts;
    slot0Opts.groundSurfacePolicy = pp::HuntGroundSurfacePolicy::StockSlotZeroHighest;
    const auto slot0Still =
        pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21Still, slot0Opts);
    const auto slot0StillRepeat =
        pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21Still, slot0Opts);

    pp::require(sameHuntResultExact(slot0Still, slot0StillRepeat),
                "Mission21 StockSlotZeroHighest determinism failed");
    pp::require(legacyStill.spawns.size() == 14u && slot0Still.spawns.size() == 14u,
                "Mission21 still seed must produce exactly 14 spawns under both ground policies");
    pp::require(slot0Still.herds.size() == legacyStill.herds.size() &&
                    slot0Still.spawnedSpecies == legacyStill.spawnedSpecies &&
                    slot0Still.rngDraws == legacyStill.rngDraws &&
                    slot0Still.finalRngState == legacyStill.finalRngState,
                "Mission21 StockSlotZeroHighest must preserve herds, species list, and RNG state");
    verifyCorpusSpawnResultInvariants(slot0Still, dinos, baseOpts.catalog != nullptr);

    const auto exhaustive = querySection23SurfacesExhaustive(
        map24, slot0Still.spawns, pp::kHuntDefaultGroundQueryCeilingY);
    pp::require(exhaustive.size() == 14u,
                "exhaustive Section 23 summary count mismatch for Mission21 StockSlotZeroHighest");

    auto formatHexCode = [](unsigned code) -> std::string {
        std::ostringstream hexOss;
        hexOss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0')
               << (code & 0xFFu);
        return hexOss.str();
    };

    std::size_t iguanodonCount = 0u;
    std::size_t iguanodonAt83p7Count = 0u;
    std::size_t otherCount = 0u;
    std::size_t otherLegacyDriftCount = 0u;
    std::size_t missedHigherFloorCount = 0u;
    std::size_t mismatchCount = 0u;
    double maxPositiveGap = 0.0;
    double maxAbsDiff = 0.0;

    std::ostringstream log;
    log << std::fixed << std::setprecision(4);

    for (std::size_t i = 0u; i < slot0Still.spawns.size(); ++i) {
        const auto& leg = legacyStill.spawns[i];
        const auto& s = slot0Still.spawns[i];
        const auto& ex = exhaustive[i];

        // 1. Exact unchanged XZ and spawn identity vs legacy TerrainCode07Highest baseline.
        pp::require(s.actorName == leg.actorName &&
                        s.herdIndex == leg.herdIndex &&
                        s.memberIndexInHerd == leg.memberIndexInHerd &&
                        s.isLeader == leg.isLeader &&
                        s.species == leg.species &&
                        s.sex == leg.sex &&
                        floatBits(s.x) == floatBits(leg.x) &&
                        floatBits(s.z) == floatBits(leg.z) &&
                        floatBits(s.scale) == floatBits(leg.scale) &&
                        floatBits(s.yawRadians) == floatBits(leg.yawRadians),
                    "Mission21 StockSlotZeroHighest must keep XZ coordinates and spawn identity unchanged");

        // 2. Direct indexed queryHuntGroundHeight & queryHuntInitialSlopePitch parity with spawn record.
        const pp::HuntGroundQueryResult indexed = pp::queryHuntGroundHeight(
            map24,
            s.x,
            s.z,
            pp::HuntGroundSurfacePolicy::StockSlotZeroHighest,
            pp::kHuntDefaultGroundQueryCeilingY);
        const pp::HuntSlopePitchQueryResult slopePitch = pp::queryHuntInitialSlopePitch(
            map24, s.x, s.y, s.z, s.yawRadians);
        pp::require(indexed.hasGround &&
                        indexed.hasGround == s.hasResolvedGround &&
                        indexed.surfaceCode == s.groundSurfaceCode &&
                        floatBits(indexed.groundY) == floatBits(s.groundY) &&
                        floatBits(s.y) == floatBits(s.groundY) &&
                        slopePitch.hasSurfaceNormal == s.hasInitialSlopePitch &&
                        floatBits(slopePitch.pitchRadians) == floatBits(s.pitchRadians) &&
                        s.yawRadians == pp::kHuntDefaultInitialYawRadians &&
                        s.rollRadians == pp::kHuntDefaultInitialRollRadians,
                    "Mission21 StockSlotZeroHighest indexed ground and initial slope pitch must match spawn record");

        // 3. Independent exhaustive Section 23 eligible floor (highest AllBits 0x04 < rayStartY).
        pp::require(ex.foundTerrainBit && ex.crossingCount > 0u,
                    "Mission21 exhaustive Section 23 scan must find an eligible AllBits 0x04 floor");
        const double exFloorY = (ex.bestTerrainBitY == 0.0) ? 0.0 : ex.bestTerrainBitY;
        const unsigned exFloorCode = ex.bestTerrainBitCode;
        const double gap = exFloorY - static_cast<double>(indexed.groundY);
        const double absDiff = std::abs(gap);
        const double displayGap = (absDiff < 5e-5) ? 0.0 : gap;
        if (gap > maxPositiveGap) {
            maxPositiveGap = gap;
        }
        if (absDiff > maxAbsDiff) {
            maxAbsDiff = absDiff;
        }

        const bool missedEligibleBit = ((indexed.surfaceCode & 0x04u) != 0x04u);
        const bool codeMismatch = ((indexed.surfaceCode & 0xFFu) != (exFloorCode & 0xFFu));
        const bool missedHigherFloor = missedEligibleBit || (gap > kEligibleFloorTol);
        const bool anyMismatch = missedHigherFloor || codeMismatch || (absDiff > kEligibleFloorTol);
        if (missedHigherFloor) {
            ++missedHigherFloorCount;
        }
        if (anyMismatch) {
            ++mismatchCount;
        }

        // 4. Verify four Iguanodon spawns rise onto 0x26 floor at y=83.7, while 0x07-highest spawns stay unchanged.
        if (s.species == pp::DinosaurSpecies::Iguanodon) {
            ++iguanodonCount;
            const bool iguanodonOk =
                (s.groundSurfaceCode & 0xFFu) == 0x26u &&
                nearFloat(s.groundY, 83.7f, 1e-3f) &&
                nearFloat(s.y, 83.7f, 1e-3f) &&
                nearFloat(s.pitchRadians, 0.0f, 1e-4f) &&
                (leg.groundSurfaceCode & 0xFFu) == 0x07u &&
                s.groundY > leg.groundY + 3.0f &&
                ex.foundCode26 &&
                nearFloat(static_cast<float>(ex.bestCode26Y), 83.7f, 1e-3f) &&
                ex.foundWater43 &&
                s.y < static_cast<float>(ex.bestWater43Y);
            if (iguanodonOk) {
                ++iguanodonAt83p7Count;
            }
        } else {
            ++otherCount;
            if ((exFloorCode & 0xFFu) == 0x07u) {
                const bool matchesLegacy =
                    (s.groundSurfaceCode & 0xFFu) == 0x07u &&
                    floatBits(s.groundY) == floatBits(leg.groundY) &&
                    floatBits(s.y) == floatBits(leg.y);
                if (!matchesLegacy) {
                    ++otherLegacyDriftCount;
                }
            }
        }

        log << "hunt_m21_slot0[" << i << "]"
            << " actor=" << s.actorName
            << " herd=" << s.herdIndex
            << " xz=(" << std::setprecision(2) << s.x << "," << s.z << ")"
            << std::setprecision(4)
            << " legacy=" << leg.groundY << "(" << formatHexCode(leg.groundSurfaceCode) << ")"
            << " slot0_idx=" << indexed.groundY << "(" << formatHexCode(indexed.surfaceCode) << ")"
            << " slot0_s23=" << exFloorY << "(" << formatHexCode(exFloorCode) << ")"
            << " gap=" << displayGap;
        if (anyMismatch) {
            log << " MISMATCH=1";
        }
        log << '\n';
    }

    log << "hunt_m21_slot0_summary mission=" << slot0Still.missionName
        << " map=" << slot0Still.mapName
        << " seed=" << slot0Still.seed
        << " points=" << slot0Still.spawns.size()
        << " iguanodons_83p7=" << iguanodonAt83p7Count << '/' << iguanodonCount
        << " max_gap=" << ((std::abs(maxPositiveGap) < 5e-5) ? 0.0 : maxPositiveGap)
        << " max_abs_diff=" << ((maxAbsDiff < 5e-5) ? 0.0 : maxAbsDiff)
        << " missed_higher_floor=" << missedHigherFloorCount
        << " mismatches=" << mismatchCount << '\n';

    std::cout << log.str();

    pp::require(iguanodonCount == 4u && otherCount == 10u,
                "Mission21 still seed must validate 4 Iguanodon spawns and 10 other spawns (14 total)");
    pp::require(iguanodonAt83p7Count == 4u,
                "Mission21 four Iguanodon spawns under StockSlotZeroHighest must rest on 0x26 floor at y=83.7");
    pp::require(otherLegacyDriftCount == 0u,
                "Mission21 spawns where 0x07 is highest AllBits 0x04 must match legacy groundY");
    pp::require(missedHigherFloorCount == 0u && mismatchCount == 0u,
                "Mission21 StockSlotZeroHighest indexed ground query must match exhaustive AllBits 0x04 Section 23 floor across all 14 spawns");
}

void verifyCorpusPerGroupSkinsAndAssembly(
    const pp::DinosaurScript& dinos,
    const pp::Catalog& catalog,
    const fs::path& modelRoot,
    const fs::path& textureRoot,
    const pp::HuntSpawnResult& c13Spawns,
    const pp::HuntSpawnResult& c24Spawns) {
    const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelRoot);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(textureRoot);
    pp::require(modelCorpus.entries.size() == 113u, "expected 113 SSM files in PREY_MODEL_ROOT");
    pp::require(stxCorpus.entries.size() == 307u, "expected 307 STX files in PREY_TEXTURE_ROOT");

    // Verify stock styrachosaurus.SSM group layout directly: {"body", "Normal", "frills_alpha"}.
    // Dinosaurs.sss Styracosaurus SkinGroup01="frills" is a stock authoring miss with no alias
    // in 1.0.0.1 SSMInst::FindGroupByName (00517840).
    {
        const auto styIt = modelCorpus.filenameMap.find("styrachosaurus.ssm");
        pp::require(styIt != modelCorpus.filenameMap.end() && styIt->second.size() == 1u,
                    "corpus must contain unique styrachosaurus.SSM");
        pp::Reader styReader(modelCorpus.entries[styIt->second[0]].filePath);
        const pp::Model styModel(styReader);
        pp::require(styModel.groupNames ==
                        std::vector<std::string>({"body", "Normal", "frills_alpha"}),
                    "corpus styrachosaurus.SSM group names must be body/Normal/frills_alpha");
        pp::require(pp::findSsmGroupByName(styModel, "body") == 0u &&
                        pp::findSsmGroupByName(styModel, "Normal") == 1u &&
                        pp::findSsmGroupByName(styModel, "frills_alpha") == 2u &&
                        !pp::findSsmGroupByName(styModel, "frills").has_value(),
                    "corpus styrachosaurus.SSM findSsmGroupByName must reject absent 'frills' group");
    }

    struct SpeciesSkinExpectation {
        pp::DinosaurSpecies species;
        std::size_t expectedBatches;
        std::size_t expectedFemaleApplied;
        std::size_t expectedFemaleMissedGroup;
        std::size_t expectedFemaleUnresolvedTex;
        std::size_t expectedFemaleHiddenOrEmpty;
        const char* expectedMaleSampleTex;
        const char* expectedFemaleSampleTex;
    };

    const std::array<SpeciesSkinExpectation, 9> kExpectations{{
        {pp::DinosaurSpecies::Gastonia,       3u, 3u, 0u, 0u, 0u, "gas_m_body.stx",  "gas_f_body.stx"},
        {pp::DinosaurSpecies::Utahraptor,     3u, 3u, 0u, 0u, 0u, "uta_m_body.stx",  "uta_f_body.stx"},
        {pp::DinosaurSpecies::Styracosaurus,  2u, 2u, 1u, 0u, 0u, "sty_m.stx",       "sty_f.stx"},
        {pp::DinosaurSpecies::Iguanodon,      2u, 2u, 0u, 0u, 0u, "igu_m.stx",       "igu_f.stx"},
        {pp::DinosaurSpecies::Troodon,        2u, 1u, 0u, 1u, 0u, "tro_m.stx",       "tro_f.stx"},
        {pp::DinosaurSpecies::Triceratops,    3u, 3u, 0u, 0u, 0u, "tri_m_body.stx",  "tri_f_body.stx"},
        {pp::DinosaurSpecies::Quetzalcoatlus, 2u, 2u, 0u, 0u, 0u, "que_m_body.stx",  "que_f_body.stx"},
        {pp::DinosaurSpecies::Lambeosaurus,   2u, 2u, 0u, 0u, 1u, "lam_m_body.stx",  "lam_f_body.stx"},
        {pp::DinosaurSpecies::TRex,           3u, 3u, 0u, 0u, 0u, "trex_m_body.stx", "trex_f_body.stx"},
    }};

    pp::PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.missingMaterial = pp::MissingMaterialPolicy::Skip;

    std::size_t totalFemaleApplied = 0u;
    std::size_t totalFemaleMissedGroup = 0u;
    std::size_t totalFemaleUnresolved = 0u;
    std::size_t totalFemaleEmpty = 0u;

    for (const auto& exp : kExpectations) {
        const pp::DinosaurSpec* spec = dinos.findSpecies(exp.species);
        const auto catModel = pp::resolveDinosaurAnimalModel(catalog, exp.species);
        pp::require(spec != nullptr && catModel.has_value(),
                    "corpus species definition or Dino.cat ModelFiles/Animals missing");

        // Verify frame-0 Normal anchor length == 1.0f on all 9 live dinosaur .ssm models
        // so render-space ([0x5ED758]/anchorLen)*(Size/100) / [parser+0xA4] == Size/100 exact 1.0x.
        {
            const std::size_t slash = catModel->find_last_of("\\/");
            const std::string basenameLower = toLowerAscii(
                slash == std::string::npos ? std::string_view(*catModel)
                                           : std::string_view(*catModel).substr(slash + 1u));
            const auto modelIt = modelCorpus.filenameMap.find(basenameLower);
            pp::require(modelIt != modelCorpus.filenameMap.end() && modelIt->second.size() == 1u,
                        "corpus live dinosaur .ssm must resolve uniquely by filename");
            pp::Reader dinoReader(modelCorpus.entries[modelIt->second[0]].filePath);
            const pp::Model dinoModel(dinoReader);
            const auto anchor = pp::extractFrame0NormalAnchor(dinoModel);
            pp::require(anchor.has_value() && nearFloat(anchor->length, 1.0f, 1e-3f),
                        "corpus live dinosaur .ssm Normal anchor length must be 1.0f");
        }

        pp::PlacedModelSpec male{};
        male.model = *catModel;
        male.kind = "dinosaur";
        male.scale = 1.0f;

        pp::PlacedModelSpec female = male;
        for (const auto& ov : spec->resolveFemaleSkinOverrides()) {
            female.groupSkinOverrides.push_back(
                pp::PlacedModelGroupSkinOverride{ov.groupName, ov.textureKey});
        }

        const pp::PlacedModelScene scene = pp::assemblePlacedModels(
            std::vector<pp::PlacedModelSpec>{male, female}, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(scene.stats.assembledPlacements == 2u && scene.instances.size() == 2u,
                    "corpus male+female dinosaur pair must both assemble");

        const auto& mRep = scene.instances[0];
        const auto& fRep = scene.instances[1];
        pp::require(mRep.status == pp::PlacedModelStatus::Assembled &&
                        mRep.emittedBatches == exp.expectedBatches &&
                        mRep.hiddenGroups == 1u &&
                        mRep.explicitGroupSkinOverridesApplied == 0u,
                    "corpus male batch/hidden-Normal invariants");
        pp::require(fRep.status == pp::PlacedModelStatus::Assembled &&
                        fRep.emittedBatches == exp.expectedBatches &&
                        fRep.hiddenGroups == 1u &&
                        fRep.explicitGroupSkinOverridesApplied == exp.expectedFemaleApplied &&
                        fRep.explicitGroupSkinOverridesMissedGroup == exp.expectedFemaleMissedGroup &&
                        fRep.explicitGroupSkinOverridesUnresolvedTexture == exp.expectedFemaleUnresolvedTex &&
                        fRep.explicitGroupSkinOverridesHiddenOrEmptyGroup == exp.expectedFemaleHiddenOrEmpty,
                    "corpus female per-group skin override counts mismatch");

        bool sawMaleTex = false;
        bool sawFemaleTex = false;
        for (const auto& pmb : scene.batches) {
            const std::string lowerTex = toLowerAscii(pmb.batch.texture.name);
            if (pmb.placementIndex == 0u && lowerTex == exp.expectedMaleSampleTex) {
                sawMaleTex = true;
            }
            if (pmb.placementIndex == 1u && lowerTex == exp.expectedFemaleSampleTex) {
                sawFemaleTex = true;
            }
        }
        pp::require(sawMaleTex && sawFemaleTex,
                    "corpus male/female emitted batch texture binding mismatch");
        if (exp.species == pp::DinosaurSpecies::Styracosaurus) {
            std::map<std::uint32_t, std::string> maleByGroup;
            std::map<std::uint32_t, std::string> femaleByGroup;
            for (const auto& pmb : scene.batches) {
                if (pmb.placementIndex == 0u) {
                    maleByGroup[pmb.batch.materialGroup] = toLowerAscii(pmb.batch.texture.name);
                } else if (pmb.placementIndex == 1u) {
                    femaleByGroup[pmb.batch.materialGroup] = toLowerAscii(pmb.batch.texture.name);
                }
            }
            pp::require(maleByGroup[0u] == "sty_m.stx" && maleByGroup[2u] == "sty_m_a.stx" &&
                            femaleByGroup[0u] == "sty_f.stx" && femaleByGroup[2u] == "sty_f_a.stx",
                        "corpus Styracosaurus must bind both visible groups (body + frills_alpha) cleanly");
        }

        const pp::PlacedModelMissedBindingsSummary speciesMissed =
            pp::summarizePlacedModelMissedBindings(scene);
        const std::size_t expectedSpeciesExplicitMisses =
            exp.expectedFemaleMissedGroup + exp.expectedFemaleUnresolvedTex;
        pp::require(scene.stats.skippedUnboundGroups == 0u &&
                        scene.stats.explicitGroupSkinOverridesApplied == exp.expectedFemaleApplied &&
                        scene.stats.explicitGroupSkinOverridesMissedGroup == exp.expectedFemaleMissedGroup &&
                        scene.stats.explicitGroupSkinOverridesUnresolvedTexture ==
                            exp.expectedFemaleUnresolvedTex &&
                        scene.stats.explicitGroupSkinOverridesHiddenOrEmptyGroup ==
                            exp.expectedFemaleHiddenOrEmpty &&
                        speciesMissed.missedModelPlacements == 0u &&
                        speciesMissed.skippedUnboundGroups == 0u &&
                        speciesMissed.explicitSkinOverridesMissedGroup == exp.expectedFemaleMissedGroup &&
                        speciesMissed.explicitSkinOverridesUnresolvedTexture ==
                            exp.expectedFemaleUnresolvedTex &&
                        speciesMissed.explicitSkinOverridesHiddenOrEmptyGroup ==
                            exp.expectedFemaleHiddenOrEmpty &&
                        speciesMissed.missedExplicitSkinBindings == expectedSpeciesExplicitMisses &&
                        speciesMissed.missedSkinGroups == expectedSpeciesExplicitMisses,
                    "corpus per-species missed binding accounting mismatch");

        totalFemaleApplied += fRep.explicitGroupSkinOverridesApplied;
        totalFemaleMissedGroup += fRep.explicitGroupSkinOverridesMissedGroup;
        totalFemaleUnresolved += fRep.explicitGroupSkinOverridesUnresolvedTexture;
        totalFemaleEmpty += fRep.explicitGroupSkinOverridesHiddenOrEmptyGroup;
    }

    pp::require(totalFemaleApplied == 21u &&
                    totalFemaleMissedGroup == 1u &&
                    totalFemaleUnresolved == 1u &&
                    totalFemaleEmpty == 1u,
                "corpus 9-species female override aggregate mismatch");

    // End-to-end assembly of actual script-driven spawns on BOTH maps.
    auto assembleSpawns = [&](const pp::HuntSpawnResult& res) {
        std::vector<pp::PlacedModelSpec> specs;
        specs.reserve(res.spawns.size());
        for (const auto& s : res.spawns) {
            specs.push_back(toPlacedModelSpecFromHuntSpawn(s));
        }
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels(specs, modelCorpus, stxCorpus, opts, &catalog);
        pp::require(scene.stats.assembledPlacements == res.spawns.size() &&
                        scene.stats.batchesTotal > 0u &&
                        scene.stats.explicitGroupSkinOverridesApplied > 0u,
                    "end-to-end hunt spawn placed-model assembly failed");
        std::size_t expectedMissedGroup = 0u;
        std::size_t expectedUnresolvedTex = 0u;
        std::size_t expectedHiddenOrEmpty = 0u;
        for (std::size_t i = 0u; i < res.spawns.size(); ++i) {
            if (res.spawns[i].sex == pp::DinosaurSex::Female) {
                pp::require(scene.instances[i].explicitGroupSkinOverridesApplied >= 1u,
                            "assembled female hunt spawn must apply >= 1 per-group skin override");
                if (res.spawns[i].species == pp::DinosaurSpecies::Styracosaurus) {
                    ++expectedMissedGroup;
                } else if (res.spawns[i].species == pp::DinosaurSpecies::Troodon) {
                    ++expectedUnresolvedTex;
                } else if (res.spawns[i].species == pp::DinosaurSpecies::Lambeosaurus) {
                    ++expectedHiddenOrEmpty;
                }
            } else {
                pp::require(scene.instances[i].explicitGroupSkinOverridesApplied == 0u,
                            "assembled male hunt spawn must apply 0 per-group skin overrides");
            }
        }
        const pp::PlacedModelMissedBindingsSummary missed =
            pp::summarizePlacedModelMissedBindings(scene);
        const std::size_t expectedExplicitMisses = expectedMissedGroup + expectedUnresolvedTex;
        pp::require(missed.missedModelPlacements == 0u &&
                        missed.skippedUnboundGroups == 0u &&
                        missed.explicitSkinOverridesMissedGroup == expectedMissedGroup &&
                        missed.explicitSkinOverridesUnresolvedTexture == expectedUnresolvedTex &&
                        missed.explicitSkinOverridesHiddenOrEmptyGroup == expectedHiddenOrEmpty &&
                        missed.missedExplicitSkinBindings == expectedExplicitMisses &&
                        missed.missedSkinGroups == expectedExplicitMisses,
                    "end-to-end hunt spawn missed binding accounting mismatch");
        return scene.stats;
    };

    const auto c13Stats = assembleSpawns(c13Spawns);
    const auto c24Stats = assembleSpawns(c24Spawns);

    std::cout << "hunt_skins_corpus species=9 female_applied=" << totalFemaleApplied
              << " missed_grp=" << totalFemaleMissedGroup
              << " unresolved_tex=" << totalFemaleUnresolved
              << " empty_grp=" << totalFemaleEmpty
              << " c13_batches=" << c13Stats.batchesTotal
              << " c24_batches=" << c24Stats.batchesTotal << '\n';
}

void runSssCorpus(const fs::path& sssRoot) {
    const pp::MissionScript missions =
        pp::parseMissionScript(readTextFile(sssRoot / "Missions.sss"));
    const pp::DinosaurScript dinos =
        pp::parseDinosaurScript(readTextFile(sssRoot / "Dinosaurs.sss"));
    verifyCorpusScripts(missions, dinos);
    std::cout << "hunt_sss_corpus missions=" << missions.missions.size()
              << " dinosaurs=" << dinos.dinosaurs.size()
              << " mission_diags=" << missions.diagnostics.size()
              << " dino_diags=" << dinos.diagnostics.size() << '\n';
}

void runFullCorpus(const fs::path& sssRoot,
                   const fs::path& zoneRoot,
                   const std::optional<fs::path>& catalogPath,
                   const std::optional<fs::path>& modelRoot,
                   const std::optional<fs::path>& textureRoot) {
    const pp::MissionScript missions =
        pp::parseMissionScript(readTextFile(sssRoot / "Missions.sss"));
    const pp::DinosaurScript dinos =
        pp::parseDinosaurScript(readTextFile(sssRoot / "Dinosaurs.sss"));
    verifyCorpusScripts(missions, dinos);

    pp::Reader r13(zoneRoot / "cretaceous13.zon");
    const pp::ZoneMap map13(r13);
    pp::Reader r24(zoneRoot / "cretaceous24.zon");
    const pp::ZoneMap map24(r24);

    verifyCorpusRegionLayout(map13);
    verifyCorpusRegionLayout(map24);

    std::optional<pp::Catalog> catalog;
    if (catalogPath.has_value()) {
        pp::Reader catReader(*catalogPath);
        catalog.emplace(catReader);
    }

    pp::HuntSpawnOptions baseOpts{};
    baseOpts.catalog = catalog.has_value() ? &(*catalog) : nullptr;

    // 1. cretaceous13.zon: Mission11 (standard; target Gastonia + mask 13 => 4 herds under PreserveDuplicates,
    //    3 herds under DeduplicatedOrder) + Mission31 (inherited map, flyer, TRex, multi-territory Utahraptor).
    constexpr std::uint32_t kSeedM11 = 0x11001301u;
    constexpr std::uint32_t kSeedM31 = 0x31001301u;
    const auto m11A = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11, baseOpts);
    const auto m11B = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11, baseOpts);
    const auto m11Alt = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11 + 1u, baseOpts);
    pp::require(sameHuntResultExact(m11A, m11B), "Mission11 determinism failed");
    pp::require(!sameHuntResultExact(m11A, m11Alt), "Mission11 distinct seed must differ");
    pp::require(m11A.herds.size() == 4u &&
                    m11A.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Iguanodon}),
                "Mission11 expected 4 herds under default PreserveDuplicates");
    verifyCorpusSpawnResultInvariants(m11A, dinos, catalog.has_value());

    pp::HuntSpawnOptions m11DedupOpts = baseOpts;
    m11DedupOpts.speciesListPolicy = pp::HuntSpeciesListPolicy::DeduplicatedOrder;
    const auto m11Dedup = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11, m11DedupOpts);
    pp::require(m11Dedup.herds.size() == 3u &&
                    m11Dedup.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Iguanodon}),
                "Mission11 expected 3 herds under DeduplicatedOrder");
    verifyCorpusSpawnResultInvariants(m11Dedup, dinos, catalog.has_value());

    const auto m31A = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission31", kSeedM31, baseOpts);
    const auto m31B = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission31", kSeedM31, baseOpts);
    pp::require(sameHuntResultExact(m31A, m31B), "Mission31 determinism failed");
    pp::require(m31A.herds.size() == 4u &&
                    m31A.herds[2].species == pp::DinosaurSpecies::Utahraptor &&
                    m31A.herds[2].matchingTerritoryCount == 2u &&
                    m31A.herds[2].winningRegionIndex == 38u,
                "Mission31 Utahraptor multi-territory S10[38] winner under SectionOrderAddTail");
    verifyCorpusSpawnResultInvariants(m31A, dinos, catalog.has_value());

    pp::HuntSpawnOptions m31SingleOffsetOpts = baseOpts;
    m31SingleOffsetOpts.flightHeightPolicy = pp::HuntFlightHeightPolicy::GroundPlusFlightHeight;
    const auto m31SingleOffset =
        pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission31", kSeedM31, m31SingleOffsetOpts);
    verifyCorpusSpawnResultInvariants(
        m31SingleOffset, dinos, catalog.has_value(), pp::HuntFlightHeightPolicy::GroundPlusFlightHeight);

    pp::HuntSpawnOptions revOpts = baseOpts;
    revOpts.territoryOrderPolicy = pp::HuntTerritoryOrderPolicy::ReverseSectionOrderAddHead;
    const auto m31Rev = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission31", kSeedM31, revOpts);
    pp::require(m31Rev.herds[2].winningRegionIndex == 37u,
                "Mission31 Utahraptor S10[37] winner under ReverseSectionOrderAddHead");

    // 2. cretaceous24.zon: Mission21 (standard + multi-territory Troodon), Mission26 (4 triggers + flyer),
    //    Mission44 (TRex + Lambeosaurus), and Mission27 (random/need + 'Iguanadon' alias policy).
    constexpr std::uint32_t kSeedM21 = 0x21002401u;
    constexpr std::uint32_t kSeedM26 = 0x26002401u;
    constexpr std::uint32_t kSeedM44 = 0x44002401u;
    const auto m21A = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21, baseOpts);
    const auto m21B = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21, baseOpts);
    const auto m21Alt = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21 + 1u, baseOpts);
    pp::require(sameHuntResultExact(m21A, m21B), "Mission21 determinism failed");
    pp::require(!sameHuntResultExact(m21A, m21Alt), "Mission21 distinct seed must differ");
    pp::require(m21A.herds.size() == 4u &&
                    m21A.herds[3].species == pp::DinosaurSpecies::Troodon &&
                    m21A.herds[3].matchingTerritoryCount == 2u &&
                    m21A.herds[3].winningRegionIndex == 36u,
                "Mission21 Troodon multi-territory S10[36] winner under SectionOrderAddTail");
    verifyCorpusSpawnResultInvariants(m21A, dinos, catalog.has_value());

    const auto m21Rev = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission21", kSeedM21, revOpts);
    pp::require(m21Rev.herds[3].winningRegionIndex == 35u,
                "Mission21 Troodon S10[35] winner under ReverseSectionOrderAddHead");

    const auto m26A = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission26", kSeedM26, baseOpts);
    const auto m26B = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission26", kSeedM26, baseOpts);
    pp::require(sameHuntResultExact(m26A, m26B) && m26A.herds.size() == 7u &&
                    m26A.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Iguanodon,
                             pp::DinosaurSpecies::Iguanodon,
                             pp::DinosaurSpecies::Troodon,
                             pp::DinosaurSpecies::Troodon,
                             pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Quetzalcoatlus}),
                "Mission26 multi-trigger PreserveDuplicates and determinism failed");
    verifyCorpusSpawnResultInvariants(m26A, dinos, catalog.has_value());

    pp::HuntSpawnOptions m26DedupOpts = baseOpts;
    m26DedupOpts.speciesListPolicy = pp::HuntSpeciesListPolicy::DeduplicatedOrder;
    const auto m26Dedup = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission26", kSeedM26, m26DedupOpts);
    pp::require(m26Dedup.herds.size() == 5u &&
                    m26Dedup.spawnedSpecies ==
                        std::vector<pp::DinosaurSpecies>(
                            {pp::DinosaurSpecies::Iguanodon,
                             pp::DinosaurSpecies::Troodon,
                             pp::DinosaurSpecies::Gastonia,
                             pp::DinosaurSpecies::Styracosaurus,
                             pp::DinosaurSpecies::Quetzalcoatlus}),
                "Mission26 multi-trigger DeduplicatedOrder failed");
    verifyCorpusSpawnResultInvariants(m26Dedup, dinos, catalog.has_value());

    const auto m44A = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission44", kSeedM44, baseOpts);
    verifyCorpusSpawnResultInvariants(m44A, dinos, catalog.has_value());

    // Mission27 needIndex=2: StockExactUnlockCheck vs NormalizeKnownAliases + missing needIndex throws.
    expectThrowsRuntime([&] {
        (void)pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission27", 0x27002401u, baseOpts);
    }, "corpus Mission27 without needIndex must throw");
    expectThrowsRuntime([&] {
        (void)pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission48", 0x48002401u, baseOpts);
    }, "corpus Mission48 without needIndex must throw");

    pp::HuntSpawnOptions m27Stock = baseOpts;
    m27Stock.needIndex = 2;
    m27Stock.speciesAliasPolicy = pp::HuntSpeciesAliasPolicy::StockExactUnlockCheck;
    const auto rM27Stock = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission27", 0x27002401u, m27Stock);
    pp::require(rM27Stock.herds.size() == 3u && !rM27Stock.diagnostics.empty(),
                "corpus Mission27 StockExactUnlockCheck must skip 'Iguanadon'");

    pp::HuntSpawnOptions m27Norm = m27Stock;
    m27Norm.speciesAliasPolicy = pp::HuntSpeciesAliasPolicy::NormalizeKnownAliases;
    const auto rM27Norm = pp::spawnHuntDinosaurs(missions, dinos, map24, "Mission27", 0x27002401u, m27Norm);
    pp::require(rM27Norm.herds.size() == 4u &&
                    rM27Norm.herds[0].species == pp::DinosaurSpecies::Iguanodon,
                "corpus Mission27 NormalizeKnownAliases must spawn Iguanodon");
    verifyCorpusSpawnResultInvariants(rM27Norm, dinos, catalog.has_value());

    // MissionRankGate on Mission11 (rank=11 skips Iguanodon rank=21, never inventing spawns).
    // Under default PreserveDuplicates, Gastonia target + mask 13 yields 3 herds; under DeduplicatedOrder, 2 herds.
    pp::HuntSpawnOptions rankGateOpts = baseOpts;
    rankGateOpts.unlockPolicy = pp::HuntUnlockPolicy::MissionRankGate;
    const auto m11Gated = pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11, rankGateOpts);
    pp::require(m11Gated.spawnedSpecies ==
                    std::vector<pp::DinosaurSpecies>(
                        {pp::DinosaurSpecies::Gastonia,
                         pp::DinosaurSpecies::Gastonia,
                         pp::DinosaurSpecies::Styracosaurus}) &&
                    !m11Gated.diagnostics.empty(),
                "corpus Mission11 rank gate under PreserveDuplicates must skip locked Iguanodon");

    pp::HuntSpawnOptions rankGateDedupOpts = rankGateOpts;
    rankGateDedupOpts.speciesListPolicy = pp::HuntSpeciesListPolicy::DeduplicatedOrder;
    const auto m11GatedDedup =
        pp::spawnHuntDinosaurs(missions, dinos, map13, "Mission11", kSeedM11, rankGateDedupOpts);
    pp::require(m11GatedDedup.spawnedSpecies ==
                    std::vector<pp::DinosaurSpecies>(
                        {pp::DinosaurSpecies::Gastonia, pp::DinosaurSpecies::Styracosaurus}) &&
                    !m11GatedDedup.diagnostics.empty(),
                "corpus Mission11 rank gate under DeduplicatedOrder must skip locked Iguanodon");

    // Concise logs with mission seed and visible candidate coordinates for both maps.
    logConciseHuntResult(m11A);
    logConciseHuntResult(m31A);
    logConciseHuntResult(m21A);
    logConciseHuntResult(m26A);
    logConciseHuntResult(m44A);

    // 3. Optional full per-group skin & placed-model assembly corpus check.
    if (catalog.has_value() && modelRoot.has_value() && textureRoot.has_value()) {
        verifyCorpusPerGroupSkinsAndAssembly(
            dinos, *catalog, *modelRoot, *textureRoot, m11A, m21A);
    }

    // 4. Mission21 indexed vs exhaustive Section 23 ground validation (independent of Section 18).
    verifyMission21GroundQueryAgainstSection23(missions, dinos, map24, baseOpts);
    verifyMission21StockSlotZeroHighestAgainstSection23(missions, dinos, map24, baseOpts);
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            return 0;
        }

        std::optional<fs::path> sssRoot;
        std::optional<fs::path> zoneRoot;
        std::optional<fs::path> catalogPath;
        std::optional<fs::path> modelRoot;
        std::optional<fs::path> textureRoot;

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            auto needValue = [&](const char* flag) -> fs::path {
                pp::require(i + 1 < argc, flag);
                return fs::path(argv[++i]);
            };
            if (arg == "--sss") {
                sssRoot = needValue("missing value after --sss");
            } else if (arg == "--zones") {
                zoneRoot = needValue("missing value after --zones");
            } else if (arg == "--catalog") {
                catalogPath = needValue("missing value after --catalog");
            } else if (arg == "--models") {
                modelRoot = needValue("missing value after --models");
            } else if (arg == "--textures") {
                textureRoot = needValue("missing value after --textures");
            } else {
                throw std::runtime_error(
                    "usage: PreyHuntTests [--sss <dir>] [--zones <dir>] [--catalog <file>] [--models <dir>] [--textures <dir>]");
            }
        }

        pp::require(sssRoot.has_value(), "corpus mode requires --sss <dir>");
        if (!zoneRoot.has_value()) {
            runSssCorpus(*sssRoot);
            return 0;
        }
        runFullCorpus(*sssRoot, *zoneRoot, catalogPath, modelRoot, textureRoot);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
