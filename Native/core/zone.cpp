#include "core/zone.hpp"
#include <algorithm>

namespace pp {
namespace {
unsigned boundedCount(Reader& r, std::size_t stride) {
    const unsigned n = r.dword();
    require(n <= (r.bytes.size() - r.pos) / stride, "zone count exceeds available records");
    return n;
}

void skipPairs(Reader& r) {
    const auto pairs = r.word();
    for (unsigned i = 0; i < pairs; ++i) {
        const auto key = r.word();
        const auto value = r.word();
        r.take(key + value);
    }
}
} // namespace

ZoneMap::ZoneMap(Reader& r) : header(r) {
    require(header.width && header.height && header.scale > 0 &&
            std::uint64_t(header.width) * header.height <= 65536, "zone grid");
    require(header.origin.x == 0 && header.origin.y == 0 && header.origin.z == 0,
            "unreviewed zone origin");
    // Revisit the first section to retain the entire actor list. Zone alone
    // remains a lightweight header reader for the existing viewer.
    r.pos = header.firstSection;
    for (unsigned expected : {5u, 7u, 10u, 12u, 13u, 15u, 16u, 18u, 20u, 21u, 22u, 23u}) {
        const auto offset = r.pos;
        require(r.word() == expected, "unexpected zone section or version");
        const auto declared = r.dword();
        const auto begin = r.pos;
        std::uint64_t measuredExtra = 0, declaredExtra = 0;
        switch (expected) {
        case 5: {
            const auto count = boundedCount(r, 55);
            measuredExtra = 4;
            for (unsigned i = 0; i < count; ++i) {
                const auto at = r.pos;
                auto name = r.str();
                const float x = r.real(), z = r.real(), y = r.real();
                const std::array<float, 3> fields{r.real(), r.real(), r.real()};
                actors.push_back({std::move(name), {x, y, z}, at, fields});
                r.take(29);
            }
            require(!actors.empty() && actors.front().name == "PlayerStart", "zone spawn missing");
            break;
        }
        case 7: {
            const auto count = boundedCount(r, 46);
            measuredExtra = 11ull * count;
            for (unsigned i = 0; i < count; ++i) {
                const auto at = r.pos;
                r.take(4);
                records7.push_back({r.str(), at, 0});
                r.take(40);
            }
            break;
        }
        case 10: {
            const auto count = boundedCount(r, 14);
            for (unsigned i = 0; i < count; ++i) {
                const auto at = r.pos;
                auto name = r.str();
                skipPairs(r);
                r.take(8);
                const auto points = r.word();
                r.take(8 * points);
                areas.push_back({std::move(name), at, points});
            }
            break;
        }
        case 12:
            for (auto& table : placementNames) {
                const auto count = boundedCount(r, 2);
                for (unsigned i = 0; i < count; ++i) table.push_back(r.str());
            }
            break;
        case 13: {
            const auto names = placementNames[0].size() + placementNames[1].size();
            const auto count = boundedCount(r, 97);
            for (unsigned i = 0; i < count; ++i) {
                Placement entry{};
                entry.offset = r.pos;
                entry.requests = r.word();
                r.take(15);
                for (auto& choice : entry.choices) {
                    choice = r.word();
                    require(choice < names, "invalid placement choice");
                }
                r.take(58);
                entry.points = r.word();
                r.take(8 * entry.points);
                placements.push_back(entry);
            }
            break;
        }
        case 15: {
            declaredExtra = 2;
            const auto count = r.word();
            for (unsigned i = 0; i < count; ++i) {
                textures.push_back(r.str());
                require(!textures.back().empty(), "empty zone texture name");
            }
            break;
        }
        case 16: {
            const auto count = boundedCount(r, 24);
            vertices.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                vertices.push_back({{r.real(), r.real(), r.real()}, {r.real(), r.real(), r.real()}});
            }
            break;
        }
        case 18: {
            const auto count = boundedCount(r, 2);
            require(count == header.width * header.height, "zone grid list count");
            cells.resize(count);
            for (unsigned x = 0; x < header.width; ++x) {
                for (unsigned z = 0; z < header.height; ++z) {
                    auto& cell = cells[z * header.width + x];
                    const auto entries = r.word();
                    for (unsigned j = 0; j < entries; ++j) cell.push_back(r.dword());
                }
            }
            break;
        }
        case 20:
        case 21:
            r.take(declared); // Bounded but not decoded. Retain the section offsets.
            break;
        case 22:
            require(declared == 0 && r.dword() == 0, "nonempty zone section 22");
            measuredExtra = 4;
            break;
        case 23: {
            const auto count = boundedCount(r, 28);
            triangles.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                Triangle face{};
                face.offset = r.pos;
                r.take(1);
                face.code = r.get<std::uint8_t>();
                require(r.dword() == 3, "expected zone triangle");
                for (auto& vertex : face.vertices) {
                    vertex = r.dword();
                    require(vertex < vertices.size(), "invalid zone vertex");
                    r.take(3);
                }
                const auto& v = face.vertices;
                require(v[0] != v[1] && v[0] != v[2] && v[1] != v[2], "repeated zone vertex");
                const auto layers = r.get<std::uint8_t>();
                declaredExtra += 2u * layers;
                for (unsigned j = 0; j < layers; ++j) {
                    const auto layer = r.word();
                    require(layer < textures.size(), "invalid zone texture ID");
                    face.layers.push_back(layer);
                    r.take(27);
                }
                triangles.push_back(std::move(face));
            }
            break;
        }
        }
        require((r.pos - begin) + declaredExtra == declared + measuredExtra, "zone section size");
        sections.push_back({expected, offset, r.pos, declared});
    }
    require(r.get<std::uint8_t>() == 2 && r.pos == r.bytes.size(), "zone trailer");
    std::vector<std::size_t> seen(triangles.size(), cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        for (unsigned id : cells[i]) {
            require(id < triangles.size() && seen[id] != i, "unknown or repeated cell triangle");
            seen[id] = i;
        }
    }
}

std::vector<ZoneMap::PlayerStart> ZoneMap::playerStarts() const {
    // 00478EBE tests for a substring. 00478F20 and 00478F3F populate
    // separate vectors. This stage does not query the terrain.
    constexpr float toDegrees = 57.29577951308232f; // single at 005C2920
    std::vector<PlayerStart> starts;
    for (std::size_t i = 0; i < actors.size(); ++i) {
        const auto& actor = actors[i];
        if (actor.name.find("PlayerStart") == std::string::npos) continue;
        starts.push_back({i, {actor.position.x, 0.f, actor.position.z},
                             {0.f, actor.fields[1] * toDegrees, 0.f}});
    }
    return starts;
}

std::vector<ZoneMap::Crossing> ZoneMap::surfaces(double x, double z) const {
    std::vector<Crossing> result;
    const double gx = x / header.scale, gz = z / header.scale;
    if (!(gx >= 0 && gx < header.width && gz >= 0 && gz < header.height)) return result;
    const auto& cell = cells[static_cast<unsigned>(gz) * header.width + static_cast<unsigned>(gx)];
    for (unsigned id : cell) {
        const auto& face = triangles[id];
        const auto& a = vertices[face.vertices[0]].position;
        const auto& b = vertices[face.vertices[1]].position;
        const auto& c = vertices[face.vertices[2]].position;
        const double bx = double(b.x) - a.x, bz = double(b.z) - a.z;
        const double cx = double(c.x) - a.x, cz = double(c.z) - a.z;
        const double det = bx * cz - cx * bz;
        if (std::abs(det) < 1e-12) continue;
        const double u = ((x - a.x) * cz - (z - a.z) * cx) / det;
        const double v = ((z - a.z) * bx - (x - a.x) * bz) / det;
        if (u < -1e-9 || v < -1e-9 || u + v > 1.000000001) continue;
        result.push_back({id, face.code, a.y + u * (double(b.y) - a.y) + v * (double(c.y) - a.y)});
    }
    return result;
}

bool applyStartHeight(Point& position, const StartHeightQuery& query) noexcept {
    // 0040513E->00403F4D tests bit 0 (+00 via 00403EEF); 0040516E->00403F6B
    // tests bit 1 (+08 via 00403EC0); 00403154 writes binary32 at position+4.
    if ((query.flags & 1u) != 0u) {
        position.y = static_cast<float>(query.first);
        return true;
    }
    if ((query.flags & 2u) != 0u) {
        position.y = static_cast<float>(query.second);
        return true;
    }
    return false;
}
} // namespace pp
