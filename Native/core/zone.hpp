#pragma once
#include "assets.hpp"
#include <array>
#include <cstdint>

namespace pp {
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
    struct Crossing { unsigned face, code; double y; };

    Zone header;
    std::vector<Section> sections;
    std::vector<Actor> actors;
    std::vector<NamedRecord> records7, areas;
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
};

struct StartHeightQuery {
    double first{};        // query +00 when bit 0 of flags is set
    double second{};       // query +08 when bit 0 is clear and bit 1 is set
    std::uint32_t flags{}; // query +80 bitmask
};

// Isolated 004050B8(position, query, 0, 1, 0) Y selection.
// Returns true when position.y is assigned; preserves X, Z and the unset case.
bool applyStartHeight(Point& position, const StartHeightQuery& query) noexcept;
} // namespace pp
