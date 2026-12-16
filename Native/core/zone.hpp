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
    struct Triangle {
        std::size_t offset;
        unsigned code;
        std::array<unsigned, 3> vertices;
        std::vector<unsigned> layers;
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
    std::vector<Triangle> triangles;

    explicit ZoneMap(Reader& reader);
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
