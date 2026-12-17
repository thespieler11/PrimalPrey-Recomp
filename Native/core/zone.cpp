#include "core/zone.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pp {
namespace {
constexpr double kInv255 = 1.0 / 255.0; // binary64 0x3F70101010101010 at 005C50A0

bool tryDecodeFiniteBinary32(std::uint32_t bits, float& out) noexcept {
    if ((bits & 0x7F800000u) == 0x7F800000u) {
        out = 0.f;
        return false;
    }
    float value = 0.f;
    std::memcpy(&value, &bits, sizeof value);
    if (!std::isfinite(value)) {
        out = 0.f;
        return false;
    }
    out = value;
    return true;
}

bool isValidTrigOrder(ZoneLightTrigOrder order) noexcept {
    return order == ZoneLightTrigOrder::Unresolved ||
           order == ZoneLightTrigOrder::Slot80Cos_Slot7cSin ||
           order == ZoneLightTrigOrder::Slot80Sin_Slot7cCos;
}

std::uint32_t normalizeTimeOfDaySeconds(std::int32_t timeOfDaySeconds) {
    require(timeOfDaySeconds >= 0 &&
            static_cast<std::uint32_t>(timeOfDaySeconds) <= kZoneSecondsPerDay,
            "zone time of day seconds out of range");
    const auto sec = static_cast<std::uint32_t>(timeOfDaySeconds);
    return (sec == kZoneSecondsPerDay) ? 0u : sec;
}

std::array<float, 3> decodeScaledRgb(const std::array<std::uint8_t, 3>& rgb) noexcept {
    return {
        static_cast<float>(static_cast<double>(rgb[0]) * kInv255),
        static_cast<float>(static_cast<double>(rgb[1]) * kInv255),
        static_cast<float>(static_cast<double>(rgb[2]) * kInv255),
    };
}

float decodeFiniteBinary32(std::uint32_t bits, const char* msg) {
    require((bits & 0x7F800000u) != 0x7F800000u, msg);
    float value = 0.f;
    std::memcpy(&value, &bits, sizeof value);
    require(std::isfinite(value), msg);
    return value;
}

float finiteBinary32(Reader& r, const char* msg) {
    return decodeFiniteBinary32(r.get<std::uint32_t>(), msg);
}

unsigned boundedCount(Reader& r, std::size_t stride) {
    const unsigned n = r.dword();
    require(n <= (r.bytes.size() - r.pos) / stride, "zone count exceeds available records");
    return n;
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

    float f32Finite(const char* truncMsg, const char* nanMsg) {
        return decodeFiniteBinary32(u32(truncMsg), nanMsg);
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
            // Loader span 005322CF..00532677 (ZonLoad_Sec10_Areas): u32 region count, then per
            // region: u16-prefixed C-string name, u16 pair count, pairs stored as
            // (u16 keyLen, u16 valLen, keyBytes, valBytes), 8 bytes (u32 -> area+0x1C != 0,
            // u32 skipped), u16 point count, and pointCount finite binary32 (X, Z) vertices.
            require(declared <= r.bytes.size() - begin, "truncated zone section 10");
            BoundedSlice slice{r, begin + declared};
            constexpr std::size_t kMinRegion10 = 14u;   // name u16 + pairs u16 + meta 8 + points u16
            constexpr std::size_t kMinPair10 = 4u;      // keyLen u16 + valLen u16
            constexpr std::size_t kAfterName10 = 12u;   // pairs u16 + meta 8 + points u16
            constexpr std::size_t kAfterPairs10 = 10u;  // meta 8 + points u16
            constexpr std::size_t kPointBytes10 = 8u;   // binary32 X + binary32 Z

            const std::uint32_t count = slice.u32("truncated zone section 10 count");
            require(count <= slice.remaining() / kMinRegion10,
                    "zone section 10 count exceeds declared length");
            areas.reserve(count);
            regions.reserve(count);

            for (std::uint32_t i = 0u; i < count; ++i) {
                const std::size_t remainingRegions =
                    static_cast<std::size_t>(count - 1u - i) * kMinRegion10;
                slice.need(kMinRegion10 + remainingRegions, "truncated zone section 10 record");

                Region entry{};
                entry.offset = r.pos;
                entry.name = slice.cstr(
                    kAfterName10 + remainingRegions,
                    "truncated zone section 10 name",
                    "embedded NUL in zone section 10 name");

                const unsigned pairCount = slice.u16("truncated zone section 10 pair count");
                const std::size_t minAfterPairs = kAfterPairs10 + remainingRegions;
                require(minAfterPairs <= slice.remaining() &&
                        static_cast<std::size_t>(pairCount) * kMinPair10 <=
                            slice.remaining() - minAfterPairs,
                        "zone section 10 pair count exceeds declared length");
                entry.pairs.reserve(pairCount);

                for (unsigned j = 0u; j < pairCount; ++j) {
                    const std::size_t afterPair =
                        static_cast<std::size_t>(pairCount - 1u - j) * kMinPair10 + minAfterPairs;
                    slice.need(kMinPair10 + afterPair, "truncated zone section 10 pair");
                    const std::size_t keyLen =
                        slice.u16("truncated zone section 10 pair key length");
                    const std::size_t valLen =
                        slice.u16("truncated zone section 10 pair value length");
                    require(afterPair <= slice.remaining() &&
                            keyLen <= slice.remaining() - afterPair &&
                            valLen <= slice.remaining() - afterPair - keyLen,
                            "truncated zone section 10 pair data");
                    std::string key(r.take(keyLen), keyLen);
                    require(key.find('\0') == std::string::npos,
                            "embedded NUL in zone section 10 pair key");
                    std::string value(r.take(valLen), valLen);
                    require(value.find('\0') == std::string::npos,
                            "embedded NUL in zone section 10 pair value");
                    entry.pairs.emplace_back(std::move(key), std::move(value));
                }

                entry.metaOffset = r.pos;
                entry.rawMeta[0] = slice.u32("truncated zone section 10 metadata");
                entry.rawMeta[1] = slice.u32("truncated zone section 10 metadata");

                const unsigned pointCount = slice.u16("truncated zone section 10 point count");
                require(remainingRegions <= slice.remaining() &&
                        static_cast<std::size_t>(pointCount) * kPointBytes10 <=
                            slice.remaining() - remainingRegions,
                        "zone section 10 point count exceeds declared length");
                entry.polygonOffset = r.pos;
                entry.polygon.reserve(pointCount);
                for (unsigned p = 0u; p < pointCount; ++p) {
                    const float x = slice.f32Finite(
                        "truncated zone section 10 polygon",
                        "non-finite zone section 10 polygon coordinate");
                    const float z = slice.f32Finite(
                        "truncated zone section 10 polygon",
                        "non-finite zone section 10 polygon coordinate");
                    entry.polygon.push_back({x, z});
                }

                areas.push_back({entry.name, entry.offset, pointCount});
                regions.push_back(std::move(entry));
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

ZoneMap::TimeLightKey decodeSection20Key(const ZoneMap::Record20& record,
                                         std::size_t recordIndex) {
    ZoneMap::TimeLightKey key{};
    key.recordIndex = recordIndex;
    key.offset = record.offset;
    key.bodyIndex = record.byte00;
    key.runtimeBodyId = static_cast<std::uint8_t>(record.byte00 + 1u);
    key.timeMinutes = record.word01;
    key.timeSeconds = static_cast<std::uint32_t>(record.word01) * kZoneSecondsPerMinute;
    key.rawAngleBits = record.dwords03;
    key.anglesFinite = true;
    for (std::size_t i = 0u; i < 3u; ++i) {
        if (!tryDecodeFiniteBinary32(record.dwords03[i], key.anglesRad[i])) {
            key.anglesFinite = false;
        }
    }
    key.primaryRgb8 = record.bytes0F;
    key.primaryRgb = decodeScaledRgb(record.bytes0F);
    key.rawTailDwords = record.tailDwords00;
    key.tailFloatsFinite = true;
    for (std::size_t i = 0u; i < 3u; ++i) {
        if (!tryDecodeFiniteBinary32(record.tailDwords00[i], key.tailFloats[i])) {
            key.tailFloatsFinite = false;
        }
    }
    key.tailRgb8 = record.tailBytes0C;
    key.tailRgb = decodeScaledRgb(record.tailBytes0C);
    key.flags = record.tailDword0F;
    key.strings = record.strings;
    return key;
}

std::optional<ZoneLightDirection> computeSection20Direction(
    const std::array<float, 3>& anglesRad,
    ZoneLightTrigOrder trigOrder) {
    require(isValidTrigOrder(trigOrder), "invalid section 20 trig order");
    if (trigOrder == ZoneLightTrigOrder::Unresolved) {
        return std::nullopt;
    }
    if (!std::isfinite(anglesRad[0]) || !std::isfinite(anglesRad[1]) ||
        !std::isfinite(anglesRad[2])) {
        return std::nullopt;
    }

    const double a0 = static_cast<double>(anglesRad[0]);
    const double a1 = static_cast<double>(anglesRad[1]);
    const double a2 = static_cast<double>(anglesRad[2]);
    double g0 = 0.0, h0 = 0.0;
    double g1 = 0.0, h1 = 0.0;
    double g2 = 0.0, h2 = 0.0;
    if (trigOrder == ZoneLightTrigOrder::Slot80Cos_Slot7cSin) {
        g0 = std::cos(a0);
        h0 = std::sin(a0);
        g1 = std::cos(a1);
        h1 = std::sin(a1);
        g2 = std::cos(a2);
        h2 = std::sin(a2);
    } else {
        g0 = std::sin(a0);
        h0 = std::cos(a0);
        g1 = std::sin(a1);
        h1 = std::cos(a1);
        g2 = std::sin(a2);
        h2 = std::cos(a2);
    }

    // Hunt_Init 004F5A72..004F5B4B:
    //   Y = (-f80(a0)) * f80(a1)
    //   X = (-f80(a0) * f7c(a1)) * f80(a2) - (-f7c(a0)) * f7c(a2)
    //   Z = (-f80(a0) * f7c(a1)) * f7c(a2) + (-f7c(a0)) * f80(a2)
    const double negG0 = -g0;
    const double negH0 = -h0;
    const double y = negG0 * g1;
    const double t = negG0 * h1;
    const double x = t * g2 - negH0 * h2;
    const double z = t * h2 + negH0 * g2;

    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    const float fz = static_cast<float>(z);
    if (!std::isfinite(fx) || !std::isfinite(fy) || !std::isfinite(fz)) {
        return std::nullopt;
    }
    return ZoneLightDirection{Point{fx, fy, fz}, Point{-fx, -fy, -fz}};
}

std::vector<ZoneMap::TimeLightKey> ZoneMap::timeLightKeys() const {
    std::vector<TimeLightKey> keys;
    keys.reserve(records20.size());
    for (std::size_t i = 0u; i < records20.size(); ++i) {
        keys.push_back(decodeSection20Key(records20[i], i));
    }
    return keys;
}

std::vector<ZoneMap::TimeLightTrack> ZoneMap::timeLightTracks() const {
    // Grouping and slot assignment follow Hunt_Init 004F5B4B..004F5BA4, 004DF7E0,
    // and 004F5D59..004F5D86: bodies are discovered in record order, bodyFlags comes
    // from the first record for that body, and bit 2 allocates sequential slots.
    std::vector<TimeLightTrack> tracks;
    for (std::size_t i = 0u; i < records20.size(); ++i) {
        TimeLightKey key = decodeSection20Key(records20[i], i);
        std::size_t trackIndex = tracks.size();
        for (std::size_t t = 0u; t < tracks.size(); ++t) {
            if (tracks[t].runtimeBodyId == key.runtimeBodyId) {
                trackIndex = t;
                break;
            }
        }
        if (trackIndex == tracks.size()) {
            TimeLightTrack track{};
            track.bodyIndex = key.bodyIndex;
            track.runtimeBodyId = key.runtimeBodyId;
            track.bodyFlags = key.flags;
            track.directionalLightSlot = -1;
            tracks.push_back(std::move(track));
        }
        tracks[trackIndex].fileOrderIndices.push_back(i);
        tracks[trackIndex].keys.push_back(std::move(key));
    }

    std::int32_t nextSlot = 0;
    for (auto& track : tracks) {
        if ((track.bodyFlags & kZoneTimeLightFlagDirectional) != 0u) {
            track.directionalLightSlot = nextSlot++;
        }
        std::sort(track.keys.begin(), track.keys.end(),
                  [](const TimeLightKey& a, const TimeLightKey& b) {
                      if (a.timeMinutes != b.timeMinutes) {
                          return a.timeMinutes < b.timeMinutes;
                      }
                      return a.recordIndex < b.recordIndex;
                  });
    }
    return tracks;
}

std::optional<ZoneMap::TimeLightSample> sampleTimeLightTrack(
    const ZoneMap::TimeLightTrack& track,
    std::int32_t timeOfDaySeconds,
    ZoneLightTrigOrder trigOrder) {
    require(isValidTrigOrder(trigOrder), "invalid section 20 trig order");
    const std::uint32_t querySeconds = normalizeTimeOfDaySeconds(timeOfDaySeconds);
    if (track.keys.empty()) {
        return std::nullopt;
    }

    std::vector<std::size_t> order(track.keys.size());
    for (std::size_t i = 0u; i < track.keys.size(); ++i) {
        const auto& key = track.keys[i];
        require(key.timeMinutes < kZoneMinutesPerDay,
                "zone section 20 key minute out of day range");
        const std::uint32_t expectedSeconds =
            static_cast<std::uint32_t>(key.timeMinutes) * kZoneSecondsPerMinute;
        require(key.timeSeconds == expectedSeconds,
                "zone section 20 key seconds mismatch");
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        const auto& a = track.keys[lhs];
        const auto& b = track.keys[rhs];
        if (a.timeMinutes != b.timeMinutes) {
            return a.timeMinutes < b.timeMinutes;
        }
        if (a.recordIndex != b.recordIndex) {
            return a.recordIndex < b.recordIndex;
        }
        return lhs < rhs;
    });

    ZoneMap::TimeLightSample sample{};
    sample.bodyIndex = track.bodyIndex;
    sample.runtimeBodyId = track.runtimeBodyId;
    sample.bodyFlags = track.bodyFlags;
    sample.directionalLightSlot = track.directionalLightSlot;
    sample.timeOfDaySeconds = static_cast<std::int32_t>(querySeconds);
    sample.trigOrder = trigOrder;

    // 1. Exact timestamp match (deterministic first key in sorted order on duplicate times).
    std::size_t exactPos = order.size();
    for (std::size_t i = 0u; i < order.size(); ++i) {
        if (track.keys[order[i]].timeSeconds == querySeconds) {
            exactPos = i;
            break;
        }
    }

    if (exactPos < order.size()) {
        sample.exactKeyMatch = true;
        sample.wrappedMidnight = false;
        sample.intervalFraction = 0.0;
        sample.prevKey = track.keys[order[exactPos]];
        sample.nextKey = sample.prevKey;
    } else if (order.size() == 1u) {
        sample.exactKeyMatch = false;
        sample.wrappedMidnight = true;
        sample.intervalFraction = 0.0;
        sample.prevKey = track.keys[order[0]];
        sample.nextKey = sample.prevKey;
    } else {
        std::size_t prevPos = order.size();
        std::size_t nextPos = order.size();
        for (std::size_t i = 0u; i < order.size(); ++i) {
            const std::uint32_t keySec = track.keys[order[i]].timeSeconds;
            if (keySec < querySeconds) {
                prevPos = i;
            } else if (keySec > querySeconds && nextPos == order.size()) {
                nextPos = i;
            }
        }
        if (prevPos < order.size() && nextPos < order.size()) {
            sample.prevKey = track.keys[order[prevPos]];
            sample.nextKey = track.keys[order[nextPos]];
            const std::uint32_t span = sample.nextKey.timeSeconds - sample.prevKey.timeSeconds;
            const std::uint32_t elapsed = querySeconds - sample.prevKey.timeSeconds;
            sample.exactKeyMatch = false;
            sample.wrappedMidnight = false;
            sample.intervalFraction =
                static_cast<double>(elapsed) / static_cast<double>(span);
        } else {
            sample.prevKey = track.keys[order.back()];
            sample.nextKey = track.keys[order.front()];
            sample.exactKeyMatch = false;
            sample.wrappedMidnight = true;
            if (sample.prevKey.timeSeconds == sample.nextKey.timeSeconds) {
                const std::uint32_t elapsed = (querySeconds > sample.prevKey.timeSeconds)
                    ? (querySeconds - sample.prevKey.timeSeconds)
                    : ((kZoneSecondsPerDay - sample.prevKey.timeSeconds) + querySeconds);
                sample.intervalFraction =
                    static_cast<double>(elapsed) / static_cast<double>(kZoneSecondsPerDay);
            } else {
                const std::uint32_t span =
                    (kZoneSecondsPerDay - sample.prevKey.timeSeconds) +
                    sample.nextKey.timeSeconds;
                const std::uint32_t elapsed = (querySeconds > sample.prevKey.timeSeconds)
                    ? (querySeconds - sample.prevKey.timeSeconds)
                    : ((kZoneSecondsPerDay - sample.prevKey.timeSeconds) + querySeconds);
                sample.intervalFraction =
                    static_cast<double>(elapsed) / static_cast<double>(span);
            }
        }
    }

    if (sample.exactKeyMatch || sample.intervalFraction == 0.0) {
        sample.primaryRgb = sample.prevKey.primaryRgb;
        sample.tailRgb = sample.prevKey.tailRgb;
    } else {
        const double f = sample.intervalFraction;
        for (std::size_t c = 0u; c < 3u; ++c) {
            sample.primaryRgb[c] = static_cast<float>(
                static_cast<double>(sample.prevKey.primaryRgb[c]) +
                (static_cast<double>(sample.nextKey.primaryRgb[c]) -
                 static_cast<double>(sample.prevKey.primaryRgb[c])) * f);
            sample.tailRgb[c] = static_cast<float>(
                static_cast<double>(sample.prevKey.tailRgb[c]) +
                (static_cast<double>(sample.nextKey.tailRgb[c]) -
                 static_cast<double>(sample.prevKey.tailRgb[c])) * f);
        }
    }

    if (trigOrder != ZoneLightTrigOrder::Unresolved) {
        if (sample.prevKey.anglesFinite) {
            sample.prevDirection =
                computeSection20Direction(sample.prevKey.anglesRad, trigOrder);
        }
        if (sample.exactKeyMatch) {
            sample.nextDirection = sample.prevDirection;
            sample.direction = sample.prevDirection;
        } else {
            if (sample.nextKey.anglesFinite) {
                sample.nextDirection =
                    computeSection20Direction(sample.nextKey.anglesRad, trigOrder);
            }
            if (sample.intervalFraction == 0.0) {
                sample.direction = sample.prevDirection;
            } else if (sample.prevDirection.has_value() && sample.nextDirection.has_value()) {
                const double f = sample.intervalFraction;
                const double oneMinusF = 1.0 - f;
                const double rx =
                    oneMinusF * static_cast<double>(sample.prevDirection->rayDirection.x) +
                    f * static_cast<double>(sample.nextDirection->rayDirection.x);
                const double ry =
                    oneMinusF * static_cast<double>(sample.prevDirection->rayDirection.y) +
                    f * static_cast<double>(sample.nextDirection->rayDirection.y);
                const double rz =
                    oneMinusF * static_cast<double>(sample.prevDirection->rayDirection.z) +
                    f * static_cast<double>(sample.nextDirection->rayDirection.z);
                const double lenSq = rx * rx + ry * ry + rz * rz;
                if (std::isfinite(lenSq) && lenSq > 1e-12) {
                    const double invLen = 1.0 / std::sqrt(lenSq);
                    const float fx = static_cast<float>(rx * invLen);
                    const float fy = static_cast<float>(ry * invLen);
                    const float fz = static_cast<float>(rz * invLen);
                    if (std::isfinite(fx) && std::isfinite(fy) && std::isfinite(fz)) {
                        sample.direction = ZoneLightDirection{
                            Point{fx, fy, fz},
                            Point{-fx, -fy, -fz},
                        };
                    }
                }
            }
        }
    }

    return sample;
}

std::optional<ZoneMap::TimeLightSample> ZoneMap::sampleTimeLight(
    std::uint8_t bodyIndex,
    std::int32_t timeOfDaySeconds,
    ZoneLightTrigOrder trigOrder) const {
    require(isValidTrigOrder(trigOrder), "invalid section 20 trig order");
    (void)normalizeTimeOfDaySeconds(timeOfDaySeconds);
    const auto tracks = timeLightTracks();
    for (const auto& track : tracks) {
        if (track.bodyIndex == bodyIndex) {
            return sampleTimeLightTrack(track, timeOfDaySeconds, trigOrder);
        }
    }
    return std::nullopt;
}

std::vector<ZoneMap::TimeLightSample> ZoneMap::sampleTimeLights(
    std::int32_t timeOfDaySeconds,
    ZoneLightTrigOrder trigOrder,
    bool directionalOnly) const {
    require(isValidTrigOrder(trigOrder), "invalid section 20 trig order");
    (void)normalizeTimeOfDaySeconds(timeOfDaySeconds);
    const auto tracks = timeLightTracks();
    std::vector<TimeLightSample> samples;
    samples.reserve(tracks.size());
    for (const auto& track : tracks) {
        if (directionalOnly && !track.allocatesDirectionalLight()) {
            continue;
        }
        auto sampled = sampleTimeLightTrack(track, timeOfDaySeconds, trigOrder);
        if (sampled.has_value()) {
            samples.push_back(std::move(*sampled));
        }
    }
    return samples;
}
} // namespace pp
