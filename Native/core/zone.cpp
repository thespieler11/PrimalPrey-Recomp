#include "core/zone.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pp {
namespace {
float finiteBinary32(Reader& r, const char* msg) {
    const std::uint32_t bits = r.get<std::uint32_t>();
    require((bits & 0x7F800000u) != 0x7F800000u, msg);
    float value = 0.f;
    std::memcpy(&value, &bits, sizeof value);
    require(std::isfinite(value), msg);
    return value;
}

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

struct BoundedSlice {
    Reader& r;
    std::size_t end;

    std::size_t remaining() const noexcept { return end - r.pos; }

    void need(std::size_t bytes, const char* msg) const {
        require(bytes <= remaining(), msg);
    }

    std::uint8_t u8(const char* msg) {
        need(1, msg);
        return r.get<std::uint8_t>();
    }

    std::uint16_t u16(const char* msg) {
        need(2, msg);
        return r.get<std::uint16_t>();
    }

    std::uint32_t u32(const char* msg) {
        need(4, msg);
        return r.get<std::uint32_t>();
    }

    std::string cstr(std::size_t reserveAfter, const char* truncMsg, const char* nulMsg) {
        require(reserveAfter <= remaining() && 2 <= remaining() - reserveAfter, truncMsg);
        const std::size_t len = r.get<std::uint16_t>();
        require(reserveAfter <= remaining() && len <= remaining() - reserveAfter, truncMsg);
        std::string value(r.take(len), len);
        require(value.find('\0') == std::string::npos, nulMsg);
        return value;
    }
};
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
        case 20: {
            // Loader span 00533220..005335D3: u8 record count, then per record
            // 19-byte prefix, u8-counted u16-prefixed C-strings, and 19-byte tail.
            require(declared <= r.bytes.size() - begin, "truncated zone section 20");
            BoundedSlice slice{r, begin + declared};
            constexpr std::size_t kMinRecord20 = 38;
            constexpr std::size_t kTail20 = 19;
            const unsigned count = slice.u8("truncated zone section 20 count");
            slice.need(std::size_t(count) * kMinRecord20,
                       "zone section 20 count exceeds declared length");
            records20.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                const std::size_t remainingRecords = std::size_t(count - 1u - i) * kMinRecord20;
                slice.need(kMinRecord20 + remainingRecords, "truncated zone section 20 record");
                Record20 entry{};
                entry.offset = r.pos;
                entry.byte00 = slice.u8("truncated zone section 20 prefix");
                entry.word01 = slice.u16("truncated zone section 20 prefix");
                for (auto& value : entry.dwords03) {
                    value = slice.u32("truncated zone section 20 prefix");
                }
                for (auto& value : entry.bytes0F) {
                    value = slice.u8("truncated zone section 20 prefix");
                }
                const unsigned stringCount = slice.u8("truncated zone section 20 string count");
                slice.need(std::size_t(stringCount) * 2u + kTail20 + remainingRecords,
                           "zone section 20 string count exceeds declared length");
                entry.strings.reserve(stringCount);
                for (unsigned j = 0; j < stringCount; ++j) {
                    const std::size_t afterString =
                        std::size_t(stringCount - 1u - j) * 2u + kTail20 + remainingRecords;
                    entry.strings.push_back(slice.cstr(
                        afterString, "truncated zone section 20 string",
                        "embedded NUL in zone section 20 string"));
                }
                entry.tailOffset = r.pos;
                for (auto& value : entry.tailDwords00) {
                    value = slice.u32("truncated zone section 20 tail");
                }
                for (auto& value : entry.tailBytes0C) {
                    value = slice.u8("truncated zone section 20 tail");
                }
                entry.tailDword0F = slice.u32("truncated zone section 20 tail");
                records20.push_back(std::move(entry));
            }
            break;
        }
        case 21: {
            // Loader span 005335D3..005337CD: u8 record count, then per record
            // u32, u16-prefixed C-string, and three u32 tail fields.
            require(declared <= r.bytes.size() - begin, "truncated zone section 21");
            BoundedSlice slice{r, begin + declared};
            constexpr std::size_t kMinRecord21 = 18;
            constexpr std::size_t kTail21 = 12;
            const unsigned count = slice.u8("truncated zone section 21 count");
            slice.need(std::size_t(count) * kMinRecord21,
                       "zone section 21 count exceeds declared length");
            records21.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                const std::size_t remainingRecords = std::size_t(count - 1u - i) * kMinRecord21;
                slice.need(kMinRecord21 + remainingRecords, "truncated zone section 21 record");
                Record21 entry{};
                entry.offset = r.pos;
                entry.dword00 = slice.u32("truncated zone section 21 prefix");
                entry.text = slice.cstr(
                    kTail21 + remainingRecords, "truncated zone section 21 string",
                    "embedded NUL in zone section 21 string");
                entry.tailOffset = r.pos;
                for (auto& value : entry.tailDwords00) {
                    value = slice.u32("truncated zone section 21 tail");
                }
                records21.push_back(std::move(entry));
            }
            break;
        }
        case 22:
            require(declared == 0 && r.dword() == 0, "nonempty zone section 22");
            measuredExtra = 4;
            break;
        case 23: {
            constexpr std::size_t kFaceFixedBytes = 28;
            constexpr std::size_t kLayerBytes = 29;
            const auto count = boundedCount(r, kFaceFixedBytes);
            triangles.reserve(count);
            layerAttributes.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                const std::size_t remainingFacesAfter =
                    std::size_t(count - 1u - i) * kFaceFixedBytes;
                require(r.bytes.size() - r.pos >= kFaceFixedBytes + remainingFacesAfter,
                        "truncated zone face");
                Triangle face{};
                face.offset = r.pos;
                r.take(1);
                face.code = r.get<std::uint8_t>();
                require(r.dword() == 3, "expected zone triangle");
                for (unsigned corner = 0; corner < 3u; ++corner) {
                    const unsigned vertex = r.dword();
                    require(vertex < vertices.size(), "invalid zone vertex");
                    face.vertices[corner] = vertex;
                    const char* rgb = r.take(3);
                    for (unsigned channel = 0; channel < 3u; ++channel) {
                        face.colors[corner][channel] = static_cast<std::uint8_t>(rgb[channel]);
                    }
                }
                const auto& v = face.vertices;
                require(v[0] != v[1] && v[0] != v[2] && v[1] != v[2], "repeated zone vertex");
                const unsigned layers = r.get<std::uint8_t>();
                const std::size_t remaining = r.bytes.size() - r.pos;
                require(remainingFacesAfter <= remaining &&
                        std::size_t(layers) * kLayerBytes <= remaining - remainingFacesAfter,
                        "truncated zone face layers");
                declaredExtra += 2u * std::uint64_t(layers);
                face.firstLayer = layerAttributes.size();
                face.layers.reserve(layers);
                for (unsigned j = 0; j < layers; ++j) {
                    const unsigned layer = r.word();
                    require(layer < textures.size(), "invalid zone texture ID");
                    LayerAttributes attrs{};
                    for (unsigned corner = 0; corner < 3u; ++corner) {
                        attrs.corners[corner].u = finiteBinary32(r, "non-finite zone UV");
                        attrs.corners[corner].v = finiteBinary32(r, "non-finite zone UV");
                        attrs.corners[corner].alpha = r.get<std::uint8_t>();
                    }
                    face.layers.push_back(layer);
                    layerAttributes.push_back(attrs);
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

ZoneMap::LayerCorner ZoneMap::layerCorner(std::size_t faceIndex, std::size_t layerIndex,
                                          std::size_t cornerIndex) const {
    require(faceIndex < triangles.size(), "zone face index out of range");
    const auto& face = triangles[faceIndex];
    require(layerIndex < face.layers.size(), "zone layer index out of range");
    require(cornerIndex < 3u, "zone corner index out of range");
    require(face.firstLayer <= layerAttributes.size() &&
            layerIndex < layerAttributes.size() - face.firstLayer,
            "zone layer attributes out of range");
    const unsigned vertexIndex = face.vertices[cornerIndex];
    require(vertexIndex < vertices.size(), "zone vertex index out of range");
    const unsigned textureIndex = face.layers[layerIndex];
    require(textureIndex < textures.size(), "zone texture index out of range");
    const auto& vertex = vertices[vertexIndex];
    const auto& mapping = layerAttributes[face.firstLayer + layerIndex].corners[cornerIndex];
    return LayerCorner{
        faceIndex,
        layerIndex,
        cornerIndex,
        face.code,
        vertexIndex,
        textureIndex,
        vertex.position,
        vertex.extra,
        face.colors[cornerIndex],
        mapping.u,
        mapping.v,
        mapping.alpha,
    };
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
