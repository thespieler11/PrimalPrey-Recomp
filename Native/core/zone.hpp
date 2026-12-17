#pragma once
#include "assets.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace pp {
// Verified Section 20 tailDword0F flag bits (Hunt_Init 004F5D62, 0050C46E).
constexpr std::uint32_t kZoneTimeLightFlagBillboard = 0x1u;
constexpr std::uint32_t kZoneTimeLightFlagDirectional = 0x4u;

constexpr std::uint32_t kZoneMinutesPerDay = 1440u;
constexpr std::uint32_t kZoneSecondsPerMinute = 60u;
constexpr std::uint32_t kZoneSecondsPerDay = kZoneMinutesPerDay * kZoneSecondsPerMinute;

// Dispatch slots [0x79E080] and [0x79E07C] called in Hunt_Init 004F5A72..004F5B4B:
//   Y = (-f80(a0)) * f80(a1)
//   X = (-f80(a0) * f7c(a1)) * f80(a2) - (-f7c(a0)) * f7c(a2)
//   Z = (-f80(a0) * f7c(a1)) * f7c(a2) + (-f7c(a0)) * f80(a2)
// The sin/cos identity of [0x79E080] (0x5BA5E0/0x5BA6C0) vs [0x79E07C] (0x5BA440/0x5BA520)
// is unresolved in local traces. Keep Unresolved as the default so unverified trig
// ordering is never assumed; callers receive raw key values and radian angles only.
enum class ZoneLightTrigOrder : std::uint8_t {
    Unresolved = 0,
    Slot80Cos_Slot7cSin = 1, // Explicit hypothesis: [0x79E080]=cos, [0x79E07C]=sin
    Slot80Sin_Slot7cCos = 2, // Explicit alternate:  [0x79E080]=sin, [0x79E07C]=cos
};

struct ZoneLightDirection {
    Point rayDirection{};     // D3DLIGHT7::dvDirection (004F5A72..004F5B4B -> 0050A582..0050A591)
    Point toLightDirection{}; // -rayDirection (points from surface toward light source)
};

struct ZoneMap {
    struct Section { unsigned type; std::size_t offset, end; unsigned declared; };
    struct Actor {
        std::string name;
        Point position;
        std::size_t offset;
        std::array<float, 3> fields{}; // parser record +10, +14, +18 (hex)
    };
    struct PlayerStart {
        std::size_t actorIndex;
        Point position;
        Point angles;
    };
    struct NamedRecord { std::string name; std::size_t offset; unsigned points; };
    struct RegionPoint {
        float x = 0.f;
        float z = 0.f;
    };
    // Lossless Section 10 region record (ZonLoad_Sec10_Areas 005322CF..00532677).
    // Preserves file-order key-value pairs, 8-byte post-pair metadata, and finite (X, Z)
    // polygon vertices without assigning unverified runtime spawn semantics.
    struct Region {
        std::size_t offset = 0;                                 // record start in file (matches areas[i].offset)
        std::string name;                                       // exact Section 10 name (matches areas[i].name)
        std::vector<std::pair<std::string, std::string>> pairs; // lossless file-order key-value pairs
        std::size_t metaOffset = 0;                             // start of 8-byte block after key-value pairs
        std::array<std::uint32_t, 2> rawMeta{};                 // [0] -> loader area+0x1C (!= 0), [1] skipped
        std::size_t polygonOffset = 0;                          // start of (X, Z) vertex array after u16 count
        std::vector<RegionPoint> polygon;                       // lossless file-order finite (X, Z) vertices
    };
    struct Placement {
        unsigned requests;
        std::array<unsigned, 10> choices;
        std::size_t offset;
        unsigned points;
    };
    struct Vertex { Point position; std::array<float, 3> extra; };
    struct LayerCornerMapping {
        float u = 0.f;
        float v = 0.f;
        std::uint8_t alpha = 0;
    };
    struct LayerAttributes {
        std::array<LayerCornerMapping, 3> corners{};
    };
    struct LayerCorner {
        std::size_t face = 0;
        std::size_t layer = 0;
        std::size_t corner = 0;
        unsigned faceCode = 0;
        unsigned vertex = 0;
        unsigned texture = 0;
        Point position{};
        std::array<float, 3> vertexExtra{};
        std::array<std::uint8_t, 3> color{}; // 3 file-order RGB bytes
        float u = 0.f;
        float v = 0.f;
        std::uint8_t alpha = 0;
    };
    struct Triangle {
        std::size_t offset = 0;
        unsigned code = 0;
        std::array<unsigned, 3> vertices{};
        std::vector<unsigned> layers;
        std::array<std::array<std::uint8_t, 3>, 3> colors{}; // per-corner 3 bytes in file order
        std::size_t firstLayer = 0;                          // start index in layerAttributes
    };
    struct Record20 {
        std::size_t offset = 0;                       // record start in file
        std::uint8_t byte00 = 0;                      // record +00, loader struct +00
        std::uint16_t word01 = 0;                     // record +01, loader struct +02
        std::array<std::uint32_t, 3> dwords03{};      // record +03, +07, +0B; struct +04, +08, +0C
        std::array<std::uint8_t, 3> bytes0F{};        // record +0F, +10, +11; struct +14, +15, +16
        std::vector<std::string> strings;             // u8 count at +12 (struct +17), u16-prefixed strings at +13
        std::size_t tailOffset = 0;                   // start of 19-byte tail after strings
        std::array<std::uint32_t, 3> tailDwords00{};  // tail +00, +04, +08; struct +1C, +20, +24
        std::array<std::uint8_t, 3> tailBytes0C{};    // tail +0C, +0D, +0E; struct +28, +29, +2A
        std::uint32_t tailDword0F = 0;                // tail +0F; struct +2C
    };
    struct Record21 {
        std::size_t offset = 0;                       // record start in file
        std::uint32_t dword00 = 0;                    // record +00, loader struct +00
        std::string text;                             // u16-prefixed string at +04, loader struct +04
        std::size_t tailOffset = 0;                   // start of 12-byte tail after text
        std::array<std::uint32_t, 3> tailDwords00{};  // tail +00, +04, +08; struct +08, +0C, +10
    };
    struct TimeLightKey {
        std::size_t recordIndex = 0;                  // index in ZoneMap::records20
        std::size_t offset = 0;                       // record start in file
        std::uint8_t bodyIndex = 0;                   // raw byte00 (0=Sun, 1=Moon in hunts)
        std::uint8_t runtimeBodyId = 0;               // Hunt_Init 004F590B: uint8_t(byte00 + 1)
        std::uint16_t timeMinutes = 0;                // raw word01 (minutes of day)
        std::uint32_t timeSeconds = 0;                // timeMinutes * 60
        std::array<std::uint32_t, 3> rawAngleBits{};  // raw dwords03 (struct +04, +08, +0C)
        std::array<float, 3> anglesRad{};             // binary32 radians from dwords03 (0 if non-finite)
        bool anglesFinite = false;                    // true iff all 3 dwords03 decode to finite binary32
        std::array<std::uint8_t, 3> primaryRgb8{};    // raw bytes0F (struct +14, +15, +16)
        std::array<float, 3> primaryRgb{};            // bytes0F * (1.0 / 255.0) (004F59A1..004F59BF)
        std::array<std::uint32_t, 3> rawTailDwords{}; // raw tailDwords00 (struct +1C, +20, +24)
        std::array<float, 3> tailFloats{};            // binary32 floats from tailDwords00 (0 if non-finite)
        bool tailFloatsFinite = false;                // true iff all 3 tailDwords00 decode to finite binary32
        std::array<std::uint8_t, 3> tailRgb8{};       // raw tailBytes0C (struct +28, +29, +2A)
        std::array<float, 3> tailRgb{};               // tailBytes0C * (1.0 / 255.0) (004F5A3D..004F5A6B)
        std::uint32_t flags = 0;                      // raw tailDword0F (struct +2C)
        std::vector<std::string> strings;             // sprite/model paths from Record20::strings

        bool enablesBillboard() const noexcept {
            return (flags & kZoneTimeLightFlagBillboard) != 0u;
        }
        bool allocatesDirectionalLight() const noexcept {
            return (flags & kZoneTimeLightFlagDirectional) != 0u;
        }
    };
    struct TimeLightTrack {
        std::uint8_t bodyIndex = 0;                // raw byte00
        std::uint8_t runtimeBodyId = 0;            // uint8_t(byte00 + 1)
        std::uint32_t bodyFlags = 0;               // first record's tailDword0F (004DF892)
        std::int32_t directionalLightSlot = -1;    // 0..N-1 if (bodyFlags & 4), else -1 (004F5D62..004F5D86)
        std::vector<TimeLightKey> keys;            // chronologically sorted by (timeMinutes, recordIndex)
        std::vector<std::size_t> fileOrderIndices; // original indices in ZoneMap::records20

        bool allocatesDirectionalLight() const noexcept {
            return directionalLightSlot >= 0;
        }
    };
    struct TimeLightSample {
        std::uint8_t bodyIndex = 0;
        std::uint8_t runtimeBodyId = 0;
        std::uint32_t bodyFlags = 0;
        std::int32_t directionalLightSlot = -1;
        std::int32_t timeOfDaySeconds = 0;               // normalized into [0, 86400)
        ZoneLightTrigOrder trigOrder = ZoneLightTrigOrder::Unresolved;
        bool exactKeyMatch = false;                      // true iff query time == prevKey.timeSeconds
        bool wrappedMidnight = false;                    // true iff bracketing span crosses 86400 -> 0
        double intervalFraction = 0.0;                   // [0.0, 1.0) chronological fraction prevKey -> nextKey
        TimeLightKey prevKey{};                          // raw key values and decoded angles at/before query time
        TimeLightKey nextKey{};                          // raw key values and decoded angles after query time
        std::optional<ZoneLightDirection> prevDirection; // populated only when trigOrder != Unresolved
        std::optional<ZoneLightDirection> nextDirection; // populated only when trigOrder != Unresolved
        std::optional<ZoneLightDirection> direction;     // exact key dir or nlerp; nullopt when Unresolved
        std::array<float, 3> primaryRgb{};               // exact on exactKeyMatch; linear blend otherwise
        std::array<float, 3> tailRgb{};                  // exact on exactKeyMatch; linear blend otherwise

        bool allocatesDirectionalLight() const noexcept {
            return directionalLightSlot >= 0;
        }
        bool hasResolvedDirection() const noexcept {
            return direction.has_value();
        }
    };
    struct Crossing { unsigned face, code; double y; };

    Zone header;
    std::vector<Section> sections;
    std::vector<Actor> actors;
    std::vector<NamedRecord> records7, areas;
    std::vector<Region> regions; // Lossless Section 10 regions (1:1 index parity with areas).
    std::array<std::vector<std::string>, 2> placementNames;
    std::vector<Placement> placements;
    std::vector<std::string> textures;
    std::vector<Vertex> vertices;
    std::vector<std::vector<unsigned>> cells; // z * width + x
    std::vector<Record20> records20;
    std::vector<Record21> records21;
    std::vector<Triangle> triangles;
    std::vector<LayerAttributes> layerAttributes;

    explicit ZoneMap(Reader& reader);
    // Checked file-order attributes for a face, layer ordinal, and corner (0..2).
    LayerCorner layerCorner(std::size_t faceIndex, std::size_t layerIndex,
                            std::size_t cornerIndex) const;
    // Before selection or physics. The stored actor position remains unchanged.
    std::vector<PlayerStart> playerStarts() const;
    // Raw map units. Keep all intersections, including water or stacked layers.
    std::vector<Crossing> surfaces(double x, double z) const;
    // Decodes Section 20 records in file order without rejecting non-finite raw fields.
    std::vector<TimeLightKey> timeLightKeys() const;
    // Groups Section 20 keys by body in Hunt_Init discovery order with chronologically sorted keys.
    std::vector<TimeLightTrack> timeLightTracks() const;
    // Samples one body track at timeOfDaySeconds in [0, 86400]. Returns nullopt if absent.
    // Defaults to ZoneLightTrigOrder::Unresolved (exposes angles and raw key values only).
    std::optional<TimeLightSample> sampleTimeLight(
        std::uint8_t bodyIndex,
        std::int32_t timeOfDaySeconds,
        ZoneLightTrigOrder trigOrder = ZoneLightTrigOrder::Unresolved) const;
    // Samples all tracks (or only directional-light tracks when directionalOnly is true).
    // Returns empty when Section 20 has no matching tracks.
    std::vector<TimeLightSample> sampleTimeLights(
        std::int32_t timeOfDaySeconds,
        ZoneLightTrigOrder trigOrder = ZoneLightTrigOrder::Unresolved,
        bool directionalOnly = true) const;
};

// Decodes one Section 20 Record20 into raw and binary32 key fields without assuming trig order.
ZoneMap::TimeLightKey decodeSection20Key(const ZoneMap::Record20& record,
                                         std::size_t recordIndex = 0);

// Evaluates Hunt_Init 004F5A72..004F5B4B world-space direction for an explicit trig ordering.
// Returns std::nullopt when trigOrder is Unresolved or any input angle is non-finite.
std::optional<ZoneLightDirection> computeSection20Direction(
    const std::array<float, 3>& anglesRad,
    ZoneLightTrigOrder trigOrder = ZoneLightTrigOrder::Unresolved);

// Samples a single Section 20 body track at timeOfDaySeconds in [0, 86400].
// Returns std::nullopt when track.keys is empty. Defaults to ZoneLightTrigOrder::Unresolved.
std::optional<ZoneMap::TimeLightSample> sampleTimeLightTrack(
    const ZoneMap::TimeLightTrack& track,
    std::int32_t timeOfDaySeconds,
    ZoneLightTrigOrder trigOrder = ZoneLightTrigOrder::Unresolved);

struct StartHeightQuery {
    double first{};        // query +00 when bit 0 of flags is set
    double second{};       // query +08 when bit 0 is clear and bit 1 is set
    std::uint32_t flags{}; // query +80 bitmask
};

// Isolated 004050B8(position, query, 0, 1, 0) Y selection.
// Returns true when position.y is assigned; preserves X, Z and the unset case.
bool applyStartHeight(Point& position, const StartHeightQuery& query) noexcept;
} // namespace pp
